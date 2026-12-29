/* Logical terminal output, retained-input transforms, and file utilities. */
#include "bearssl_hash.h"

int dihos_replay_append(dihos_replay_buffer *out, const dihos_replay_header *header,
                        const char *payload)
{
    const uint32_t size = sizeof(*header) + header->bytes;
    if (!out || out->length > out->capacity || size > out->capacity - out->length)
        return -1;
    memcpy(out->data + out->length, header, sizeof(*header));
    memcpy(out->data + out->length + sizeof(*header), payload, header->bytes);
    out->length += size;
    return 0;
}

int dihos_replay_next(const dihos_replay_buffer *input, uint32_t *offset,
                             dihos_replay_header *header, const char **payload)
{
    if (*offset >= input->length) return 0;
    if (input->length - *offset < sizeof(*header)) return -1;
    memcpy(header, input->data + *offset, sizeof(*header));
    *offset += sizeof(*header);
    if (header->bytes > input->length - *offset) return -1;
    *payload = input->data + *offset;
    *offset += header->bytes;
    return 1;
}

int dihos_replay_cells(const dihos_replay_header *header, const char *data, const char **cells)
{
    if (!header->columns || header->columns > DIHOS_TABLE_COLS) return -1;
    uint32_t byte = 0;
    for (uint32_t j = 0; j < header->columns; ++j)
    {
        if (byte >= header->bytes) return -1;
        cells[j] = data + byte;
        while (byte < header->bytes && data[byte]) ++byte;
        if (byte++ >= header->bytes) return -1;
    }
    return 0;
}

static void dihos_json_string(const char *value)
{
    static const char hex[] = "0123456789abcdef";
    char chunk[128];
    unsigned used = 0;
    chunk[used++] = '"';
    for (const unsigned char *p = (const unsigned char *)value; *p; ++p)
    {
        if (used + 6 >= sizeof(chunk))
        {
            chunk[used] = 0;
            terminal_print_inline(chunk);
            used = 0;
        }
        if (*p < 32)
        {
            chunk[used++] = '\\';
            chunk[used++] = 'u';
            chunk[used++] = '0';
            chunk[used++] = '0';
            chunk[used++] = hex[*p >> 4];
            chunk[used++] = hex[*p & 15];
        }
        else
        {
            if (*p == '"' || *p == '\\') chunk[used++] = '\\';
            chunk[used++] = (char)*p;
        }
    }
    chunk[used] = 0;
    terminal_print_inline(chunk);
    terminal_print_inline("\"");
}

// Preserve exact digits without converting through a floating-point value.
// Numeric columns may also contain placeholders such as "-" or formatted text.
static int dihos_json_number(const char *s)
{
    if (*s == '-') ++s;
    if (*s == '0') ++s;
    else
    {
        if (*s < '1' || *s > '9') return 0;
        do { ++s; } while (*s >= '0' && *s <= '9');
    }
    if (*s == '.')
    {
        ++s;
        if (*s < '0' || *s > '9') return 0;
        do { ++s; } while (*s >= '0' && *s <= '9');
    }
    if (*s == 'e' || *s == 'E')
    {
        ++s;
        if (*s == '+' || *s == '-') ++s;
        if (*s < '0' || *s > '9') return 0;
        do { ++s; } while (*s >= '0' && *s <= '9');
    }
    return !*s;
}

static void dihos_csv_row(const char *const *cells, uint32_t count)
{
    char text[64];
    for (uint32_t i = 0; i < count; ++i)
    {
        if (i) terminal_print_inline(",");
        terminal_print_inline("\"");
        uint32_t used = 0u;
        for (const char *p = cells[i]; *p; ++p)
        {
            if (*p == '"') text[used++] = '"';
            text[used++] = *p;
            if (used >= sizeof(text) - 2u)
            {
                text[used] = 0;
                terminal_print_inline(text);
                used = 0u;
            }
        }
        text[used] = 0;
        terminal_print_inline(text);
        terminal_print_inline("\"");
    }
    terminal_print_inline("\n");
}

static int dihos_replay_plain(const dihos_replay_buffer *records, char *output, uint32_t cap,
                               uint32_t *length, int allow_tables)
{
    uint32_t offset = 0;
    ksb text;
    ksb_init(&text, output, cap);
    dihos_replay_header header;
    const char *payload;
    int next;
    while ((next = dihos_replay_next(records, &offset, &header, &payload)) > 0)
    {
        if (header.kind == DIHOS_REPLAY_TEXT)
        {
            for (uint32_t i = 0; i < header.bytes; ++i) ksb_putc(&text, payload[i]);
            if (!header.continued) ksb_putc(&text, '\n');
        }
        else
        {
            const char *cells[DIHOS_TABLE_COLS];
            if (!allow_tables || dihos_replay_cells(&header, payload, cells)) return -1;
            for (uint32_t i = 0; i < header.columns; ++i)
            {
                if (i) ksb_puts(&text, "  ");
                ksb_puts(&text, cells[i]);
            }
            ksb_putc(&text, '\n');
        }
    }
    *length = (uint32_t)text.len;
    return text.overflow || next < 0 ? -1 : 0;
}

static int dihos_emit_transformed(dihos_shell_stage *stage, const dihos_replay_header *header,
                                  const char *const *cells, const dihos_table_column *columns,
                                  int head)
{
    if (!stage->replay_out)
    {
        dihos_table_row(columns, header->columns, head ? 0 : cells);
        return 0;
    }
    dihos_replay_header encoded = *header;
    char data[512];
    uint32_t size = 0;
    for (uint32_t i = 0; i < header->columns; ++i)
    {
        const uint32_t len = (uint32_t)strlen(cells[i]) + 1u;
        if (len > sizeof(data) - size) return -1;
        encoded.types[i] = columns[i].type;
        encoded.widths[i] = (uint8_t)columns[i].width;
        if (columns[i].right) encoded.right |= (uint8_t)(1u << i);
        else encoded.right &= (uint8_t)~(1u << i);
        memcpy(data + size, cells[i], len);
        size += len;
    }
    encoded.bytes = (uint16_t)size;
    return dihos_replay_append(stage->replay_out, &encoded, data);
}

static int dihos_column_ids(const char *options, const char *const *labels,
                             uint32_t count, uint8_t *ids)
{
    uint32_t used = 0;
    while (*options)
    {
        const char *end = options;
        while (*end && *end != ',') ++end;
        const uint32_t len = (uint32_t)(end - options);
        uint32_t i = 0;
        for (; i < count; ++i)
        {
            if (strlen(labels[i]) != len) continue;
            uint32_t ch = 0;
            while (ch < len && dihos_lower_ascii(labels[i][ch]) == dihos_lower_ascii(options[ch])) ++ch;
            if (ch == len) break;
        }
        if (!len || i == count || used == DIHOS_TABLE_COLS) return -1;
        ids[used++] = (uint8_t)i;
        if (*end && !end[1]) return -1;
        options = *end ? end + 1 : end;
    }
    return (int)used;
}

static int dihos_match_cell(const char *text, const char *needle, int folded)
{
    return folded ? dihos_strstr_ci(text, needle) : strstr(text, needle) != 0;
}

#include "dihos_shell_aggregate.inc"
#include "dihos_shell_query.inc"

static int dihos_column_rows(dihos_shell_stage *stage, const dihos_replay_buffer *input);
static int dihos_join_rows(dihos_shell_stage *stage);

static int dihos_transform_replay(dihos_shell_stage *stage)
{
    if (!strcmp(stage->name, "rows compute") || !strcmp(stage->name, "rows schema") ||
        !strcmp(stage->name, "rows transpose")) return dihos_column_rows(stage, stage->replayed);
    if (!strcmp(stage->name, "rows join") || !strcmp(stage->name, "rows rename"))
        return dihos_join_rows(stage);
    if (!strcmp(stage->name, "rows sort") || !strcmp(stage->name, "rows take") ||
        !strcmp(stage->name, "rows filter") || !strcmp(stage->name, "rows distinct"))
        return dihos_query_rows(stage);
    if (!strcmp(stage->name, "rows group") || !strcmp(stage->name, "rows aggregate"))
        return dihos_group_rows(stage);
    const int match = strcmp(stage->name, "text match") == 0;
    const int select = strcmp(stage->name, "rows select") == 0;
    const int csv = strcmp(stage->name, "rows csv") == 0;
    const int json = strcmp(stage->name, "rows json") == 0;
    if (json && (stage->positional_count || stage->named_count))
    {
        terminal_error("rows json takes no arguments. Use rows select to choose columns.");
        return -1;
    }
    const int names = strcmp(stage->name, "rows names") == 0;
    const int values = strcmp(stage->name, "rows values") == 0;
    const char *column = dihos_stage_named(stage, "column");
    const char *row = dihos_stage_named(stage, "row");
    uint32_t row_number = 0u, row_index = 0u;
    if (values && (stage->positional_count || stage->named_count != 1u ||
                   (column && (!*column || strchr(column, ','))) ||
                   (!column && (dihos_parse_u32(row, &row_number) || !row_number))))
    {
        terminal_error("usage: rows values column=NAME|row=N");
        return -1;
    }
    const char *needle = dihos_stage_named(stage, "needle");
    const char *wanted = dihos_stage_named(stage, "columns");
    const int invert = dihos_is_yes(dihos_stage_named(stage, "invert"));
    const int folded = dihos_is_yes(dihos_stage_named(stage, "ignore_case"));
    if (match && !needle) needle = dihos_stage_named(stage, "match");
    if (match && !needle && stage->positional_count) needle = stage->positional[0];
    if ((match && (!needle || !*needle)) || (select && (!wanted || !*wanted)) ||
        (!match && !select && !csv && !json && !names && !values))
    {
        terminal_error("missing or unsupported retained-output options");
        return -1;
    }

    /* Validate schemas before printing any export or projection. */
    if (csv || json || select || names || values)
    {
        uint32_t scan = 0u;
        dihos_replay_header check, schema = {0};
        const char *payload, *first_schema = 0;
        int next;
        while ((next = dihos_replay_next(stage->replayed, &scan, &check, &payload)) > 0)
        {
            if (check.kind == DIHOS_REPLAY_TEXT)
                goto schema_error;
            const char *labels[DIHOS_TABLE_COLS];
            if (check.kind != DIHOS_REPLAY_HEADER)
            {
                if (json && (check.kind != DIHOS_REPLAY_ROW || check.columns != schema.columns ||
                             dihos_replay_cells(&check, payload, labels))) goto schema_error;
                continue;
            }
            uint8_t ids[DIHOS_TABLE_COLS];
            if (dihos_replay_cells(&check, payload, labels)) goto schema_error;
            const char *projection = names ? "name" : select ? wanted : values ? column : 0;
            if (projection && dihos_column_ids(projection, labels, check.columns, ids) < 1)
                goto schema_error;
            if (json)
            {
                for (unsigned i = 0; i < check.columns; ++i)
                    for (unsigned j = 0; j < i; ++j)
                        if (!strcmp(labels[i], labels[j])) goto schema_error;
                if (first_schema && schema.right != check.right) goto schema_error;
            }
            if ((csv || json) && first_schema && (schema.columns != check.columns || schema.bytes != check.bytes ||
                                       memcmp(first_schema, payload, check.bytes))) goto schema_error;
            if (!first_schema) { first_schema = payload; schema = check; }
        }
        if (!first_schema || next < 0) goto schema_error;
    }

    uint32_t offset = 0;
    dihos_replay_header header, schema = {0};
    dihos_table_column columns[DIHOS_TABLE_COLS];
    const char *labels[DIHOS_TABLE_COLS];
    uint8_t indices[DIHOS_TABLE_COLS];
    uint32_t result_cols = 0;
    int seen_header = 0, table_printed = 0;
    if (json) terminal_print_inline("[");
    int next;
    const char *payload;
    while ((next = dihos_replay_next(stage->replayed, &offset, &header, &payload)) > 0)
    {
        if (header.kind == DIHOS_REPLAY_TEXT)
        {
            char line[DIHOS_SHELL_CAPTURE_CAP < 4096u ? DIHOS_SHELL_CAPTURE_CAP : 4096u];
            uint32_t used = 0u;
            do
            {
                if (header.bytes > sizeof(line) - 1u - used) goto limit_error;
                memcpy(line + used, payload, header.bytes);
                used += header.bytes;
                if (!header.continued) break;
                next = dihos_replay_next(stage->replayed, &offset, &header, &payload);
                if (next <= 0 || header.kind != DIHOS_REPLAY_TEXT) goto limit_error;
            } while (1);
            line[used] = 0;
            if (dihos_match_cell(line, needle, folded) != invert)
            {
                if (!stage->replay_out) terminal_print(line);
                else
                {
                    const dihos_replay_header text = {(uint16_t)used, DIHOS_REPLAY_TEXT, 0, {0}, 0, 0};
                    if (dihos_replay_append(stage->replay_out, &text, line)) goto limit_error;
                }
            }
            continue;
        }

        if (header.kind == DIHOS_REPLAY_HEADER)
        {
            const char *fields[DIHOS_TABLE_COLS];
            if (dihos_replay_cells(&header, payload, fields)) goto schema_error;
            schema = header;
            result_cols = header.columns;
            for (uint32_t i = 0; i < result_cols; ++i) indices[i] = (uint8_t)i;
            const char *projection = names ? "name" : select ? wanted : values ? column : 0;
            if (projection)
                result_cols = (uint32_t)dihos_column_ids(projection, fields, header.columns, indices);
            for (uint32_t i = 0; i < result_cols; ++i)
            {
                const uint32_t index = indices[i];
                labels[i] = fields[index];
                columns[i] = (dihos_table_column){labels[i], header.widths[index],
                                                (uint8_t)((header.right >> index) & 1u)};
            }
            table_printed = 0;
            if (csv && !seen_header) dihos_csv_row(labels, result_cols);
            if (select || (match && stage->replay_out))
            {
                dihos_replay_header head = schema;
                head.columns = (uint8_t)result_cols;
                if (dihos_emit_transformed(stage, &head, labels, columns, 1)) goto limit_error;
                table_printed = 1;
            }
            seen_header = 1;
            continue;
        }

        const char *fields[DIHOS_TABLE_COLS];
        if (header.kind != DIHOS_REPLAY_ROW || header.columns != schema.columns ||
            dihos_replay_cells(&header, payload, fields)) goto schema_error;
        if (match)
        {
            int found = 0;
            for (uint32_t i = 0; !found && i < header.columns; ++i)
                found = dihos_match_cell(fields[i], needle, folded);
            if (found == invert) continue;
        }
        const char *cells[DIHOS_TABLE_COLS];
        for (uint32_t i = 0; i < result_cols; ++i)
        {
            cells[i] = fields[indices[i]];
            columns[i].type = header.types[indices[i]];
        }
        if (json)
        {
            terminal_print_inline(row_index++ ? ",{" : "{");
            for (unsigned i = 0; i < result_cols; ++i)
            {
                if (i) terminal_print_inline(",");
                dihos_json_string(labels[i]);
                terminal_print_inline(":");
                unsigned type = columns[i].type;
                if (type == DIHOS_CELL_NULL) terminal_print_inline("null");
                else if (type == DIHOS_CELL_BOOL) terminal_print_inline(!strcmp(cells[i], "true") ? "true" : "false");
                else if ((type == DIHOS_CELL_NUMBER || (type == DIHOS_CELL_AUTO && columns[i].right)) &&
                         dihos_json_number(cells[i])) terminal_print_inline(cells[i]);
                else dihos_json_string(cells[i]);
            }
            terminal_print_inline("}");
            continue;
        }
        if (csv) { dihos_csv_row(cells, result_cols); continue; }
        if (names || (values && column)) { terminal_print(cells[0]); continue; }
        if (values)
        {
            if (++row_index == row_number)
                for (uint32_t i = 0; i < result_cols; ++i) terminal_print(cells[i]);
            continue;
        }
        if (!table_printed)
        {
            dihos_replay_header head = schema;
            head.columns = (uint8_t)result_cols;
            if (dihos_emit_transformed(stage, &head, labels, columns, 1)) goto limit_error;
            table_printed = 1;
        }
        header.columns = (uint8_t)result_cols;
        if (dihos_emit_transformed(stage, &header, cells, columns, 0)) goto limit_error;
    }
    if (next < 0) goto limit_error;
    if (json) terminal_print("]");
    if (row_number > row_index)
    {
        terminal_error("table row is out of range");
        return -1;
    }
    return 0;
schema_error:
    terminal_error("table schema or column does not match the command");
    return -1;
limit_error:
    terminal_error("retained output exceeds the pipeline limit");
    return -1;
}

static int dihos_directory_transform(dihos_shell_stage *stage)
{
    const uint32_t pages = DIHOS_SHELL_CAPTURE_CAP / 4096u;
    dihos_replay_buffer input = {(char *)pmem_alloc_pages(pages), DIHOS_SHELL_CAPTURE_CAP, 0u};
    if (!input.data) return -1;
    const char labels[] = "kind\0bytes\0name";
    dihos_replay_header header = {sizeof(labels), DIHOS_REPLAY_HEADER, 3, {6, 10, 0}, 2, 0};
    int rc = dihos_replay_append(&input, &header, labels);
    header.kind = DIHOS_REPLAY_ROW;
    for (uint32_t i = 0; rc == 0 && i < stage->rows->count; ++i)
    {
        const kdirent *entry = &stage->rows->entries[i];
        const char *kind = entry->is_dir ? "Dir" : "File";
        char bytes[16], record[290];
        dihos_u64_to_dec(entry->size, bytes, sizeof(bytes));
        const char *size = entry->is_dir ? "-" : bytes;
        const uint32_t length = (uint32_t)strlen(kind) + 1u;
        const uint32_t numeric = (uint32_t)strlen(size) + 1u;
        const uint32_t name = (uint32_t)strlen(entry->name) + 1u;
        memcpy(record, kind, length);
        memcpy(record + length, size, numeric);
        memcpy(record + length + numeric, entry->name, name);
        header.bytes = (uint16_t)(length + numeric + name);
        rc = dihos_replay_append(&input, &header, record);
    }
    if (rc == 0)
    {
        stage->replayed = &input;
        rc = dihos_transform_replay(stage);
        stage->replayed = 0;
    }
    pmem_free_pages(input.data, pages);
    return rc;
}

typedef struct dihos_output_file
{
    FIL file;
    FSIZE_t start;
    int append;
    char path[DIHOS_SHELL_PATH_CAP];
} dihos_output_file;

static int dihos_output_open(dihos_output_file *out, const char *path, int append, int override, const char *source)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    if (!kfile_storage_writable() || dihos_resolve_raw_path(path, friendly, out->path))
    {
        terminal_error("redirection needs writable storage and a file path");
        return -1;
    }
    if (dihos_check_write_path(friendly, override, 0)) return -1;
    if (source && dihos_strstr_ci(out->path, source) && strlen(source) == strlen(out->path))
    {
        terminal_error("stream output must use a different file from its input");
        return -1;
    }
    const FRESULT result = f_open(&out->file, out->path, FA_WRITE | (append ? FA_OPEN_APPEND : FA_CREATE_NEW));
    if (result != FR_OK)
    {
        terminal_error(!append && result == FR_EXIST ? "output file already exists; use >> to append" :
                                                      "could not open the output file");
        return -1;
    }
    out->start = f_size(&out->file);
    out->append = append;
    return 0;
}

static int dihos_output_write(dihos_output_file *out, const char *text, uint32_t length)
{
    UINT written = 0;
    return length && (f_write(&out->file, text, length, &written) != FR_OK || written != length);
}

static int dihos_output_close_impl(dihos_output_file *out, int failed, int cancelled)
{
    if (!failed && f_sync(&out->file) != FR_OK) failed = 1;
    if (failed && out->append)
    {
        if (f_lseek(&out->file, out->start) != FR_OK || f_truncate(&out->file) != FR_OK ||
            f_sync(&out->file) != FR_OK)
            terminal_warn("could not undo a partial append");
    }
    if (f_close(&out->file) != FR_OK) failed = 1;
    if (failed)
    {
        if (!out->append && kfile_unlink(out->path) != 0) terminal_warn("partial output file remains on disk");
        if (!cancelled) terminal_error("could not finish writing output");
        return -1;
    }
    return 0;
}

static int dihos_output_close(dihos_output_file *out, int failed)
{
    return dihos_output_close_impl(out, failed, 0);
}

// Diagnostics commit even on command failure. Only an actual log I/O
// failure rolls back the log. Keep it separate from stdout capture buffers.
typedef struct dihos_diagnostic_log
{
    dihos_output_file file;
    int failed;
} dihos_diagnostic_log;

enum { DIHOS_LOG_PAGES = (sizeof(dihos_diagnostic_log) + 4095) / 4096 };

static dihos_diagnostic_log *dihos_diagnostic_open(const char *path, int append, int override,
                                                  const char *output, const char *input)
{
    char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP], other[DIHOS_SHELL_PATH_CAP];
    if (!*path || dihos_resolve_raw_path(path, friendly, raw))
    {
        terminal_error("invalid error log path");
        return 0;
    }
    const char *paths[] = {output, input};
    for (unsigned i = 0; i < 2; ++i)
        if (paths[i] && !dihos_resolve_raw_path(paths[i], friendly, other) &&
            strlen(raw) == strlen(other) && dihos_strstr_ci(raw, other))
        {
            terminal_error("use a separate file for the error log");
            return 0;
        }
    dihos_diagnostic_log *log = pmem_alloc_pages(DIHOS_LOG_PAGES);
    if (!log) { terminal_error("could not allocate error log"); return 0; }
    if (dihos_output_open(&log->file, path, append, override, 0))
    {
        pmem_free_pages(log, DIHOS_LOG_PAGES);
        return 0;
    }
    log->failed = 0;
    return log;
}

static int dihos_diagnostic_write(dihos_diagnostic_log *log, const char *prefix, const char *text)
{
    if (!text) text = "";
    if (log->failed || dihos_output_write(&log->file, prefix, strlen(prefix)) ||
        dihos_output_write(&log->file, text, strlen(text)) || dihos_output_write(&log->file, "\n", 1))
        return log->failed = 1;
    return 0;
}

static int dihos_diagnostic_close(dihos_diagnostic_log *log)
{
    int rc = dihos_output_close(&log->file, log->failed);
    pmem_free_pages(log, DIHOS_LOG_PAGES);
    return rc;
}

static int dihos_redirect_output(const char *path, int append, int override, const char *text, uint32_t length)
{
    dihos_output_file out;
    if (dihos_output_open(&out, path, append, override, 0)) return -1;
    return dihos_output_close(&out, dihos_output_write(&out, text, length));
}

static int dihos_open_input(const char *path, KFile *file)
{
    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    if (!path || dihos_resolve_raw_path(path, friendly, raw) || kfile_open(file, raw, KFILE_READ))
    {
        terminal_error("could not open the input file");
        return -1;
    }
    return 0;
}

static int dihos_cmd_text_page(dihos_shell_stage *stage)
{
    if (stage->capture_only || !stage->session->terminal_command || !stage->session->io.page ||
        stage->positional_count > 1u || (stage->has_stdin && stage->positional_count))
    {
        terminal_error("text page needs a terminal and one file or input stream");
        return -1;
    }
    if (stage->has_stdin)
        return stage->session->io.page(0, stage->stdin_text, stage->stdin_len, stage->session->io.user);
    if (stage->positional_count == 1u)
    {
        char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
        if (!dihos_resolve_raw_path(stage->positional[0], friendly, raw))
            return stage->session->io.page(raw, 0, 0, stage->session->io.user);
    }
    terminal_error("usage: text page [path]");
    return -1;
}

static int dihos_cmd_file_hash(dihos_shell_stage *stage)
{
    KFile file;
    if (stage->positional_count != 1u || dihos_open_input(stage->positional[0], &file))
        return -1;
    br_sha256_context hash;
    br_sha256_init(&hash);
    uint64_t remaining = kfile_size(&file);
    uint8_t buffer[4096];
    while (remaining)
    {
        const uint32_t take = remaining > sizeof(buffer) ? sizeof(buffer) : (uint32_t)remaining;
        uint32_t got = 0;
        if (kfile_read(&file, buffer, take, &got) || got != take)
        {
            kfile_close(&file);
            terminal_error("file read failed while hashing");
            return -1;
        }
        br_sha256_update(&hash, buffer, got);
        remaining -= got;
    }
    kfile_close(&file);
    uint8_t digest[32];
    br_sha256_out(&hash, digest);
    static const char hex[] = "0123456789abcdef";
    char result[65];
    for (uint32_t i = 0; i < sizeof(digest); ++i)
    {
        result[i * 2u] = hex[digest[i] >> 4];
        result[i * 2u + 1u] = hex[digest[i] & 15u];
    }
    result[64] = 0;
    terminal_print(result);
    return 0;
}

typedef struct dihos_compare_reader
{
    KFile file;
    uint64_t remaining;
    uint32_t offset, used;
    char data[2048];
} dihos_compare_reader;

static int dihos_compare_byte(dihos_compare_reader *reader)
{
    if (reader->offset == reader->used)
    {
        if (!reader->remaining) return -1;
        const uint32_t count = reader->remaining > sizeof(reader->data) ? sizeof(reader->data) : (uint32_t)reader->remaining;
        if (kfile_read(&reader->file, reader->data, count, &reader->used) || reader->used != count) return -2;
        reader->remaining -= count;
        reader->offset = 0;
    }
    return (uint8_t)reader->data[reader->offset++];
}

static int dihos_binary_byte(int ch)
{
    return (ch >= 0 && ch < 32 && ch != '\t' && ch != '\r' && ch != '\n') || ch == 127;
}

static int dihos_compare_line(dihos_compare_reader *left, dihos_compare_reader *right,
                              char *a, uint32_t a_cap, char *b, uint32_t b_cap)
{
    uint32_t a_bytes = 0u, b_bytes = 0u;
    int a_done = 0, b_done = 0, different = 0, nonempty = 0;
    while (!a_done || !b_done)
    {
        const int x = a_done ? -1 : dihos_compare_byte(left);
        const int y = b_done ? -1 : dihos_compare_byte(right);
        if (x == -2 || y == -2) return -1;
        if (x != y) different = 1;
        if (x >= 0 || y >= 0) nonempty = 1;
        a_done = x < 0 || x == '\n';
        b_done = y < 0 || y == '\n';
        if (!a_done && x != '\r' && a_bytes < a_cap) a[a_bytes++] = (char)x;
        if (!b_done && y != '\r' && b_bytes < b_cap) b[b_bytes++] = (char)y;
    }
    if (a_bytes == a_cap) { memcpy(a + a_cap - 4u, "...", 3u); a_bytes = a_cap - 1u; }
    if (b_bytes == b_cap) { memcpy(b + b_cap - 4u, "...", 3u); b_bytes = b_cap - 1u; }
    a[a_bytes] = 0;
    b[b_bytes] = 0;
    return !nonempty ? 0 : different ? 2 : 1;
}

static int dihos_cmd_file_compare(dihos_shell_stage *stage)
{
    dihos_compare_reader left = {0}, right = {0};
    if (stage->positional_count != 2u || dihos_open_input(stage->positional[0], &left.file))
        return -1;
    if (dihos_open_input(stage->positional[1], &right.file))
    {
        kfile_close(&left.file);
        return -1;
    }
    const uint64_t left_size = kfile_size(&left.file), right_size = kfile_size(&right.file);
    left.remaining = left_size;
    right.remaining = right_size;
    int different = 0, binary = 0, rc = -1;
    for (;;)
    {
        const int a = dihos_compare_byte(&left), b = dihos_compare_byte(&right);
        if (a == -2 || b == -2) goto done;
        if (a < 0 && b < 0) break;
        if (a != b) different = 1;
        if (dihos_binary_byte(a) || dihos_binary_byte(b)) binary = 1;
    }
    rc = different;
    if (!different) terminal_print("Files are identical.");
    else if (binary) terminal_print("Binary files differ.");
    else
    {
        if (kfile_seek(&left.file, 0) || kfile_seek(&right.file, 0)) { rc = -1; goto done; }
        left.offset = left.used = right.offset = right.used = 0u;
        left.remaining = left_size;
        right.remaining = right_size;
        static const dihos_table_column columns[] = {{"Line", 8u, 1u}, {"Left", 34u, 0u}, {"Right", 0u, 0u}};
        dihos_table_row(columns, 3u, 0);
        for (uint32_t line = 1u, shown = 0u;; ++line)
        {
            char a[34] = {0}, b[96] = {0}, number[16];
            const int compared = dihos_compare_line(&left, &right, a, sizeof(a), b, sizeof(b));
            if (compared < 0) { rc = -1; break; }
            if (!compared) break;
            if (compared == 1) continue;
            if (shown++ == 128u) { terminal_warn("Only the first 128 differences are shown."); break; }
            dihos_u64_to_dec(line, number, sizeof(number));
            const char *values[] = {number, a, b};
            dihos_table_row(columns, 3u, values);
        }
    }
done:
    kfile_close(&left.file);
    kfile_close(&right.file);
    if (rc < 0) terminal_error("file read failed during comparison");
    return rc;
}
