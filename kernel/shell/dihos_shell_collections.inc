/* Named collections owned by a shell session. */
enum { DIHOS_TABLE_STORE_MAX = 16 };

typedef struct dihos_named_table
{
    struct dihos_named_table *next;
    char name[64];
    uint32_t length, rows, cached_row, cached_offset;
    char data[];
} dihos_named_table;

static uint32_t dihos_named_table_pages(uint32_t length)
{
    return (uint32_t)((sizeof(dihos_named_table) + length + 4095u) / 4096u);
}

void dihos_shell_clear_tables(dihos_shell_session *session)
{
    while (session->tables)
    {
        dihos_named_table *table = session->tables;
        session->tables = table->next;
        pmem_free_pages(table, dihos_named_table_pages(table->length));
    }
}

static int dihos_capture_table_row(dihos_shell_stage *stage, const dihos_table_column *columns,
                                  uint32_t count, const char *const *cells)
{
    if (!count || count > DIHOS_TABLE_COLS) return -1;
    dihos_replay_header header = {0};
    header.kind = cells ? DIHOS_REPLAY_ROW : DIHOS_REPLAY_HEADER;
    header.columns = (uint8_t)count;
    const char *values[DIHOS_TABLE_COLS];
    for (uint32_t i = 0; i < count; ++i)
    {
        const char *value = cells ? cells[i] : columns[i].label;
        values[i] = value ? value : "";
    }
    return dihos_emit_transformed(stage, &header, values, columns, !cells);
}

static int dihos_cmd_lists(dihos_shell_stage *stage)
{
    if (stage->positional_count != 1u || stage->named_count)
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    const int collect = !strcmp(stage->name, "lists collect");
    if (collect && !stage->has_stdin)
    {
        terminal_error("lists collect needs piped or referenced text");
        return -1;
    }
    if (!collect)
    {
        int rc = dihos_script_value_command(stage->session, stage->name, stage->positional[0],
                                            0, 0, 0, 0, stage->typed_result);
        if (rc != 1) return rc;
    }
    return dihos_script_list_command(stage->session, stage->positional[0],
                                      collect ? stage->stdin_text : 0, stage->stdin_len,
                                      !strcmp(stage->name, "lists drop"));
}

static int dihos_table_name_valid(const char *name)
{
    if (!*name || strlen(name) >= sizeof(((dihos_named_table *)0)->name)) return 0;
    for (; *name; ++name)
    {
        const char lower = dihos_lower_ascii(*name);
        if ((lower < 'a' || lower > 'z') && (*name < '0' || *name > '9') && *name != '_' && *name != '-')
            return 0;
    }
    return 1;
}

// A zero index requests the row count. Cell pointers live until the named
// table is replaced or dropped. The language copies each row before yielding.
int dihos_shell_table_row(dihos_shell_session *session, const char *name, unsigned row,
                          const char **labels, const char **cells, dihos_replay_header *metadata)
{
    if (!session) return -1;
    dihos_named_table *table = session->tables;
    while (table && strcmp(table->name, name)) table = table->next;
    if (!table || row > table->rows) return -1;
    if (!row) return (int)table->rows;
    const dihos_replay_buffer input = {(char *)table->data, table->length, table->length};
    uint32_t offset = 0;
    dihos_replay_header header;
    const char *payload;
    if (dihos_replay_next(&input, &offset, &header, &payload) != 1 ||
        dihos_replay_cells(&header, payload, labels)) return -1;
    uint8_t numeric = header.right;
    // Tables are immutable until replaced. Resume sequential scans at the
    // next record, and restart after the header for backward access.
    unsigned previous = 0;
    if (table->cached_row && row > table->cached_row)
    {
        offset = table->cached_offset;
        previous = table->cached_row;
    }
    for (unsigned i = previous; i < row; ++i)
        if (dihos_replay_next(&input, &offset, &header, &payload) != 1) return -1;
    table->cached_row = row;
    table->cached_offset = offset;
    *metadata = header;
    metadata->right = numeric;
    return dihos_replay_cells(&header, payload, cells) ? -1 : header.columns;
}

static int dihos_store_table(dihos_named_table **slot, const char *name,
                             const dihos_replay_buffer *data, uint32_t count)
{
    uint32_t offset = 0u, columns = 0u, rows = 0u;
    dihos_replay_header header;
    const char *payload, *cells[DIHOS_TABLE_COLS];
    int next = 0;
    while (data && (next = dihos_replay_next(data, &offset, &header, &payload)) > 0)
    {
        if (dihos_replay_cells(&header, payload, cells)) break;
        if (!columns && header.kind == DIHOS_REPLAY_HEADER) columns = header.columns;
        else if (!columns || header.kind != DIHOS_REPLAY_ROW || columns != header.columns) break;
        else ++rows;
    }
    if (next || !columns)
    {
        terminal_error("tables collect needs one table from a pipe or an output reference");
        return -1;
    }
    if (!*slot && count >= DIHOS_TABLE_STORE_MAX)
    {
        terminal_error("this session already has 16 saved tables");
        return -1;
    }
    dihos_named_table *table = (dihos_named_table *)pmem_alloc_pages(dihos_named_table_pages(data->length));
    if (!table)
    {
        terminal_error("could not allocate space for the saved table");
        return -1;
    }
    dihos_copy_trunc(table->name, sizeof(table->name), name);
    table->length = data->length;
    table->rows = rows;
    table->cached_row = table->cached_offset = 0;
    memcpy(table->data, data->data, data->length);
    table->next = *slot ? (*slot)->next : 0;
    if (*slot) pmem_free_pages(*slot, dihos_named_table_pages((*slot)->length));
    *slot = table;
    return 0;
}

// Decode into the same bounded records as a captured table. The destination
// is replaced only after every record, including the last, has been checked.
static const char *dihos_csv_record(const char **cursor, char *data, unsigned capacity,
                                    const char **cells, unsigned *count, unsigned *length)
{
    const char *at = *cursor;
    unsigned n = 0, used = 0;
    for (;;)
    {
        if (n == DIHOS_TABLE_COLS) return "more than eight columns";
        cells[n++] = data + used;
        int quoted = *at == '"';
        if (quoted) ++at;
        for (;;)
        {
            if (quoted)
            {
                if (!*at) return "unterminated quoted field";
                if (*at == '"')
                {
                    ++at;
                    if (*at != '"') break;
                }
            }
            else
            {
                if (!*at || *at == ',' || *at == '\r' || *at == '\n') break;
                if (*at == '"') return "quote inside unquoted field";
            }
            if (used + 1 >= capacity) return "record exceeds 512 bytes";
            data[used++] = *at++;
        }
        if (used >= capacity) return "record exceeds 512 bytes";
        data[used++] = 0;
        if (*at != ',') break;
        ++at;
    }
    if (*at && *at != '\r' && *at != '\n') return "unexpected text after closing quote";
    if (*at == '\r') ++at;
    if (*at == '\n') ++at;
    *cursor = at;
    *count = n;
    *length = used;
    return 0;
}

static int dihos_import_csv(dihos_shell_stage *stage, dihos_named_table **slot,
                            const char *name, uint32_t table_count)
{
    const char *at = stage->stdin_text, *numbers = dihos_stage_named(stage, "numbers");
    if (!stage->has_stdin || !at || !*at)
    {
        terminal_error("tables import needs CSV input with a header row");
        return -1;
    }
    if (!strncmp(at, "\xef\xbb\xbf", 3)) at += 3;
    const unsigned pages = DIHOS_SHELL_CAPTURE_CAP / 4096u;
    dihos_replay_buffer records = {pmem_alloc_pages(pages), DIHOS_SHELL_CAPTURE_CAP, 0};
    if (!records.data) { terminal_error("could not allocate CSV import buffer"); return -1; }
    dihos_replay_header header = {0};
    unsigned row = 0;
    const char *error = 0;
    while (*at)
    {
        const char *cells[DIHOS_TABLE_COLS];
        char data[512];
        unsigned count, bytes;
        ++row;
        error = dihos_csv_record(&at, data, sizeof(data), cells, &count, &bytes);
        if (error) break;
        if (row == 1)
        {
            header.kind = DIHOS_REPLAY_HEADER;
            header.columns = (uint8_t)count;
            for (unsigned i = 0; i < count; ++i)
            {
                size_t len = strlen(cells[i]);
                if (!len) { error = "empty column name"; break; }
                for (unsigned j = 0; j < i; ++j)
                    if (strlen(cells[j]) == len && dihos_strstr_ci(cells[j], cells[i]))
                        error = "duplicate column name";
            }
            if (error) break;
            if (numbers)
            {
                uint8_t ids[DIHOS_TABLE_COLS];
                int selected = dihos_column_ids(numbers, cells, count, ids);
                if (selected < 1) { error = "unknown or missing numeric column"; break; }
                for (int i = 0; i < selected; ++i) header.right |= 1u << ids[i];
            }
        }
        else if (count != header.columns) { error = "column count differs from header"; break; }
        else header.kind = DIHOS_REPLAY_ROW;
        for (unsigned i = 0; i < count; ++i)
        {
            size_t width = strlen(cells[i]);
            if (width > 40) width = 40;
            if (width > header.widths[i]) header.widths[i] = (uint8_t)width;
            if (row > 1 && ((header.right >> i) & 1u) && width &&
                strcmp(cells[i], "-") && !dihos_json_number(cells[i]))
                error = "invalid number in numeric column";
        }
        if (error) break;
        header.bytes = (uint16_t)bytes;
        if (dihos_replay_append(&records, &header, data)) { error = "table exceeds pipeline limit"; break; }
    }
    int rc = -1;
    if (!row) terminal_error("missing CSV header");
    else if (error)
    {
        char number[24];
        dihos_u64_to_dec(row, number, sizeof(number));
        char message[128];
        ksb b;
        ksb_init(&b, message, sizeof(message));
        ksb_puts(&b, "CSV record ");
        ksb_puts(&b, number);
        ksb_puts(&b, ": ");
        ksb_puts(&b, error);
        terminal_error(message);
    }
    else
    {
        dihos_replay_header first;
        memcpy(&first, records.data, sizeof(first));
        memcpy(first.widths, header.widths, sizeof(first.widths));
        memcpy(records.data, &first, sizeof(first));
        rc = dihos_store_table(slot, name, &records, table_count);
    }
    pmem_free_pages(records.data, pages);
    return rc;
}

#include "dihos_shell_json.inc"

static int dihos_display_table(const dihos_replay_buffer *input)
{
    dihos_table_column columns[DIHOS_TABLE_COLS];
    uint32_t offset = 0u;
    dihos_replay_header header;
    const char *payload;
    while (dihos_replay_next(input, &offset, &header, &payload) > 0)
    {
        const char *cells[DIHOS_TABLE_COLS];
        if (dihos_replay_cells(&header, payload, cells)) return -1;
        if (header.kind == DIHOS_REPLAY_HEADER)
            for (uint32_t i = 0u; i < header.columns; ++i)
                columns[i] = (dihos_table_column){cells[i], header.widths[i],
                                                  (uint8_t)((header.right >> i) & 1u)};
        for (unsigned i = 0; i < header.columns; ++i) columns[i].type = header.types[i];
        dihos_table_row(columns, header.columns, header.kind == DIHOS_REPLAY_HEADER ? 0 : cells);
    }
    return 0;
}

static int dihos_cmd_tables(dihos_shell_stage *stage)
{
    const int list = !strcmp(stage->name, "tables list");
    const int importing = !strcmp(stage->name, "tables import");
    const char *format = dihos_stage_named(stage, "format");
    int json = format && !strcmp(format, "json");
    if (stage->positional_count != !list ||
        (format && !json && strcmp(format, "csv")) ||
        stage->named_count != (importing ? (format != 0) + (dihos_stage_named(stage, json ? "columns" : "numbers") != 0) : 0))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    dihos_named_table **slot = &stage->session->tables;
    if (list)
    {
        for (const dihos_named_table *table = *slot; table; table = table->next)
            terminal_print(table->name);
        return 0;
    }

    const char *name = stage->positional[0];
    if (!dihos_table_name_valid(name))
    {
        terminal_error("table names need 1-63 letters, digits, underscores or hyphens");
        return -1;
    }
    uint32_t count = 0u;
    while (*slot && strcmp((*slot)->name, name))
    {
        slot = &(*slot)->next;
        ++count;
    }
    if (importing) return json ? dihos_import_json(stage, slot, name, count) : dihos_import_csv(stage, slot, name, count);
    if (!strcmp(stage->name, "tables collect"))
        return dihos_store_table(slot, name, stage->replayed, count);
    dihos_named_table *table = *slot;
    if (!table)
    {
        terminal_error("table does not exist");
        return -1;
    }
    if (!strcmp(stage->name, "tables schema"))
    {
        const dihos_replay_buffer input = {table->data, table->length, table->length};
        return dihos_column_rows(stage, &input);
    }
    if (!strcmp(stage->name, "tables drop"))
    {
        *slot = table->next;
        pmem_free_pages(table, dihos_named_table_pages(table->length));
        return 0;
    }
    if (stage->replay_out)
    {
        if (table->length > stage->replay_out->capacity)
        {
            terminal_error("saved table exceeds the pipeline limit");
            return -1;
        }
        memcpy(stage->replay_out->data, table->data, table->length);
        stage->replay_out->length = table->length;
        return 0;
    }

    const dihos_replay_buffer input = {table->data, table->length, table->length};
    return dihos_display_table(&input);
}

static int dihos_save_mode_table(dihos_shell_stage *stage)
{
    const uint32_t pages = DIHOS_SHELL_CAPTURE_CAP / 4096u;
    dihos_replay_buffer data = {(char *)pmem_alloc_pages(pages), DIHOS_SHELL_CAPTURE_CAP, 0u};
    if (!data.data)
    {
        terminal_error("could not allocate table input");
        return -1;
    }
    dihos_shell_stage *previous = G_table_capture;
    stage->replay_out = &data;
    G_table_capture = stage;
    dihos_show_rows(stage->rows);
    G_table_capture = previous;

    int rc = -1;
    if (stage->table_overflow) terminal_error("table exceeds the pipeline limit");
    else
    {
        stage->replay_out = 0;
        stage->replayed = &data;
        rc = dihos_cmd_tables(stage);
    }
    pmem_free_pages(data.data, pages);
    return rc;
}
