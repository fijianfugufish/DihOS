/* Named collections owned by a shell session. */
enum { DIHOS_TABLE_STORE_MAX = 16 };

typedef struct dihos_named_table
{
    struct dihos_named_table *next;
    char name[64];
    uint32_t length;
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

static int dihos_store_table(dihos_named_table **slot, const char *name,
                             const dihos_replay_buffer *data, uint32_t count)
{
    uint32_t offset = 0u, columns = 0u;
    dihos_replay_header header;
    const char *payload, *cells[DIHOS_TABLE_COLS];
    int next = 0;
    while (data && (next = dihos_replay_next(data, &offset, &header, &payload)) > 0)
    {
        if (dihos_replay_cells(&header, payload, cells)) break;
        if (!columns && header.kind == DIHOS_REPLAY_HEADER) columns = header.columns;
        else if (!columns || header.kind != DIHOS_REPLAY_ROW || columns != header.columns) break;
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
    memcpy(table->data, data->data, data->length);
    table->next = *slot ? (*slot)->next : 0;
    if (*slot) pmem_free_pages(*slot, dihos_named_table_pages((*slot)->length));
    *slot = table;
    return 0;
}

static int dihos_cmd_tables(dihos_shell_stage *stage)
{
    const int list = !strcmp(stage->name, "tables list");
    if (stage->positional_count != !list || stage->named_count)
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
    if (!strcmp(stage->name, "tables collect"))
        return dihos_store_table(slot, name, stage->replayed, count);
    dihos_named_table *table = *slot;
    if (!table)
    {
        terminal_error("table does not exist");
        return -1;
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
    dihos_table_column columns[DIHOS_TABLE_COLS];
    uint32_t offset = 0u;
    dihos_replay_header header;
    const char *payload;
    while (dihos_replay_next(&input, &offset, &header, &payload) > 0)
    {
        const char *cells[DIHOS_TABLE_COLS];
        if (dihos_replay_cells(&header, payload, cells)) return -1;
        if (header.kind == DIHOS_REPLAY_HEADER)
            for (uint32_t i = 0u; i < header.columns; ++i)
                columns[i] = (dihos_table_column){cells[i], header.widths[i],
                                                  (uint8_t)((header.right >> i) & 1u)};
        dihos_table_row(columns, header.columns, header.kind == DIHOS_REPLAY_HEADER ? 0 : cells);
    }
    return 0;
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
