// One pass over a bounded, NUL-terminated text pipeline. No recursion or
// evaluation of SAC expressions. The caller owns the unpublished replay data.
typedef struct dihos_json_reader
{
    const char *start, *at, *error;
} dihos_json_reader;

static int json_error(dihos_json_reader *r, const char *why)
{
    r->error = why;
    return -1;
}

static int json_take(dihos_json_reader *r, char token)
{
    while (dihos_is_space(*r->at)) ++r->at;
    if (*r->at != token) return 0;
    ++r->at;
    return 1;
}

static int json_hex4(dihos_json_reader *r, unsigned *out)
{
    unsigned code = 0;
    for (unsigned i = 0; i < 4; ++i)
    {
        char ch = dihos_lower_ascii(*r->at);
        if (ch >= '0' && ch <= '9') code = 16 * code + ch - '0';
        else if (ch >= 'a' && ch <= 'f') code = 16 * code + ch - 'a' + 10;
        else return json_error(r, "invalid Unicode escape");
        ++r->at;
    }
    *out = code;
    return 0;
}

static int json_codepoint(dihos_json_reader *r, unsigned *code)
{
    unsigned c = (unsigned char)*r->at++;
    if (c < 32) return json_error(r, "unescaped control character");
    if (c == '\\')
    {
        c = (unsigned char)*r->at;
        if (!c) return json_error(r, "unfinished escape");
        ++r->at;
        switch (c)
        {
            case '"': case '\\': case '/': break;
            case 'b': c = '\b'; break;
            case 'f': c = '\f'; break;
            case 'n': c = '\n'; break;
            case 'r': c = '\r'; break;
            case 't': c = '\t'; break;
            case 'u':
                if (json_hex4(r, &c)) return -1;
                if (c >= 0xd800 && c <= 0xdbff)
                {
                    unsigned low;
                    if (r->at[0] != '\\' || r->at[1] != 'u') return json_error(r, "missing low surrogate");
                    r->at += 2;
                    if (json_hex4(r, &low)) return -1;
                    if (low < 0xdc00 || low > 0xdfff) return json_error(r, "invalid low surrogate");
                    c = 0x10000 + (c - 0xd800) * 1024 + low - 0xdc00;
                }
                break;
            default: return json_error(r, "invalid string escape");
        }
    }
    else if (c >= 128)
    {
        if (c < 0xc2 || c > 0xf4) return json_error(r, "invalid UTF-8");
        unsigned extra = c < 0xe0 ? 1 : c < 0xf0 ? 2 : 3;
        c &= 0x7f >> (extra + 1);
        for (unsigned i = 0; i < extra; ++i)
        {
            unsigned next = (unsigned char)*r->at;
            if ((next & 0xc0) != 0x80) return json_error(r, "invalid UTF-8 continuation");
            ++r->at;
            c = (c << 6) | (next & 63);
        }
        if ((extra == 2 && c < 0x800) || (extra == 3 && c < 0x10000))
            return json_error(r, "overlong UTF-8");
    }
    if (!c) return json_error(r, "table cells cannot contain NUL");
    if ((c >= 0xd800 && c <= 0xdfff) || c > 0x10ffff) return json_error(r, "invalid Unicode scalar");
    *code = c;
    return 0;
}

static int json_read_string(dihos_json_reader *r, char *out, unsigned cap)
{
    if (!json_take(r, '"')) return json_error(r, "expected quoted string");
    unsigned n = 0;
    while (*r->at != '"')
    {
        unsigned c;
        if (!*r->at) return json_error(r, "unclosed string");
        if (json_codepoint(r, &c)) return -1;
        unsigned bytes = c < 128 ? 1 : c < 2048 ? 2 : c < 65536 ? 3 : 4;
        if (n + bytes >= cap) return json_error(r, "decoded string too long");
        if (bytes == 1) out[n] = (char)c;
        else
        {
            for (unsigned i = bytes - 1; i; --i)
            {
                out[n + i] = (char)(0x80 | (c & 63));
                c >>= 6;
            }
            out[n] = (char)((bytes == 2 ? 0xc0 : bytes == 3 ? 0xe0 : 0xf0) | c);
        }
        n += bytes;
    }
    ++r->at;
    out[n] = 0;
    return 0;
}

static int json_read_cell(dihos_json_reader *r, char *out, unsigned cap, uint8_t *type)
{
    while (dihos_is_space(*r->at)) ++r->at;
    if (*r->at == '"')
    {
        *type = DIHOS_CELL_TEXT;
        return json_read_string(r, out, cap);
    }
    if (*r->at == '{' || *r->at == '[') return json_error(r, "nested values cannot fit in table cells");
    const char *start = r->at;
    while (*r->at && !dihos_is_space(*r->at) && !strchr(",}]", *r->at)) ++r->at;
    unsigned n = (unsigned)(r->at - start);
    if (!n || n >= cap) return json_error(r, "missing or oversized value");
    memcpy(out, start, n);
    out[n] = 0;
    if (!strcmp(out, "true") || !strcmp(out, "false")) *type = DIHOS_CELL_BOOL;
    else if (!strcmp(out, "null")) *type = DIHOS_CELL_NULL;
    else if (dihos_json_number(out)) *type = DIHOS_CELL_NUMBER;
    else return json_error(r, "invalid JSON value");
    return 0;
}

typedef struct dihos_json_schema
{
    char labels[512];
    const char *keys[DIHOS_TABLE_COLS];
    unsigned used, count;
} dihos_json_schema;

static int json_column(dihos_json_reader *r, dihos_json_schema *schema, const char *key, int add)
{
    unsigned len = (unsigned)strlen(key);
    if (!len) return json_error(r, "empty column name");
    for (unsigned i = 0; i < schema->count; ++i)
    {
        if (!strcmp(schema->keys[i], key)) return (int)i;
        if (strlen(schema->keys[i]) == len && dihos_strstr_ci(schema->keys[i], key))
            return json_error(r, "column names differ only in case");
    }
    if (!add) return json_error(r, "unknown column in object");
    if (schema->count == DIHOS_TABLE_COLS) return json_error(r, "more than eight columns");
    if (schema->used + len + 1 > sizeof(schema->labels)) return json_error(r, "header exceeds 512 bytes");
    char *label = schema->labels + schema->used;
    memcpy(label, key, len + 1);
    schema->keys[schema->count] = label;
    schema->used += len + 1;
    return (int)schema->count++;
}

static int json_parse_table(dihos_json_reader *r, const char *columns, dihos_replay_buffer *data)
{
    dihos_json_schema schema = {0};
    dihos_replay_header head = {0};
    head.kind = DIHOS_REPLAY_HEADER;
    char key[DIHOS_SCRIPT_VAR_NAME_CAP];
    if (columns)
    {
        for (;;)
        {
            const char *end = columns;
            while (*end && *end != ',') ++end;
            unsigned len = (unsigned)(end - columns);
            if (len >= sizeof(key)) return json_error(r, "column name too long");
            memcpy(key, columns, len);
            key[len] = 0;
            int expected = (int)schema.count;
            if (json_column(r, &schema, key, 1) != expected)
                return r->error ? -1 : json_error(r, "duplicate column name");
            if (!*end) break;
            columns = end + 1;
        }
    }
    if (!json_take(r, '[')) return json_error(r, "expected an array of objects");
    int empty = json_take(r, ']');
    if (empty && !columns) return json_error(r, "empty array needs columns=NAME,...");
    for (;;)
    {
        dihos_replay_header row = {0};
        row.kind = DIHOS_REPLAY_ROW;
        const char *cells[DIHOS_TABLE_COLS] = {0};
        char values[512];
        unsigned used = 0, fields = 0;
        if (!empty)
        {
            if (!json_take(r, '{')) return json_error(r, "expected a row object");
            do
            {
                if (json_read_string(r, key, sizeof(key))) return -1;
                int id = json_column(r, &schema, key, !columns && !data->length);
                if (id < 0) return -1;
                if (cells[id]) return json_error(r, "duplicate key in object");
                if (!json_take(r, ':')) return json_error(r, "expected colon after key");
                if (used >= sizeof(values)) return json_error(r, "record exceeds 512 bytes");
                cells[id] = values + used;
                if (json_read_cell(r, values + used, sizeof(values) - used, &row.types[id])) return -1;
                used += (unsigned)strlen(cells[id]) + 1;
                ++fields;
            } while (json_take(r, ','));
            if (!json_take(r, '}')) return json_error(r, "expected end of object");
            if (fields != schema.count) return json_error(r, "missing column in object");
        }
        if (!data->length)
        {
            head.columns = (uint8_t)schema.count;
            head.bytes = (uint16_t)schema.used;
            for (unsigned i = 0; i < schema.count; ++i)
            {
                unsigned width = (unsigned)strlen(schema.keys[i]);
                head.widths[i] = (uint8_t)(width > 40 ? 40 : width);
            }
            if (dihos_replay_append(data, &head, schema.labels)) return json_error(r, "header too large");
        }
        if (empty) break;
        // Reorder values to match the first object or explicit column list.
        char payload[512];
        row.columns = head.columns;
        for (unsigned i = 0; i < schema.count; ++i)
        {
            unsigned width = (unsigned)strlen(cells[i]);
            memcpy(payload + row.bytes, cells[i], width + 1);
            row.bytes += width + 1;
            if (width > 40) width = 40;
            if (width > head.widths[i]) head.widths[i] = (uint8_t)width;
            if (row.types[i] == DIHOS_CELL_NUMBER) head.right |= (uint8_t)(1u << i);
        }
        if (dihos_replay_append(data, &row, payload)) return json_error(r, "table exceeds pipeline limit");
        if (json_take(r, ']')) break;
        if (!json_take(r, ',')) return json_error(r, "expected comma or end of array");
    }
    while (dihos_is_space(*r->at)) ++r->at;
    if (*r->at) return json_error(r, "unexpected text after array");
    memcpy(data->data, &head, sizeof(head));
    return 0;
}

static int dihos_import_json(dihos_shell_stage *stage, dihos_named_table **slot,
                             const char *name, unsigned table_count)
{
    if (!stage->has_stdin || !stage->stdin_text)
    {
        terminal_error("tables import format=json needs piped JSON or < PATH");
        return -1;
    }
    unsigned pages = DIHOS_SHELL_CAPTURE_CAP / 4096u;
    dihos_replay_buffer data = {pmem_alloc_pages(pages), DIHOS_SHELL_CAPTURE_CAP, 0};
    if (!data.data) { terminal_error("could not allocate JSON import buffer"); return -1; }
    dihos_json_reader r = {stage->stdin_text, stage->stdin_text, 0};
    if (!strncmp(r.at, "\xef\xbb\xbf", 3)) r.at += 3;
    int rc = json_parse_table(&r, dihos_stage_named(stage, "columns"), &data);
    if (rc)
    {
        char offset[24], message[160];
        dihos_u64_to_dec((uint64_t)(r.at - r.start + 1), offset, sizeof(offset));
        ksb b;
        ksb_init(&b, message, sizeof(message));
        ksb_puts(&b, "JSON byte ");
        ksb_puts(&b, offset);
        ksb_puts(&b, ": ");
        ksb_puts(&b, r.error);
        terminal_error(message);
    }
    else rc = dihos_store_table(slot, name, &data, table_count);
    pmem_free_pages(data.data, pages);
    return rc;
}
