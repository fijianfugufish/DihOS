// A collection is a self-contained value. Its printable prefix is followed by
// a byte count and records (name, kind, number, payload size, payload). The
// payload starts with a NUL-terminated display string and can itself be a collection.
// No pointers survive a frame pop, session copy, or parser scratch reset.
static int sac_collection(int kind)
{
    return kind == SAC_LIST || kind == SAC_DICT;
}

static unsigned sac_payload_size(sac_value v)
{
    unsigned len = (unsigned)strlen(v.text) + 1;
    if (sac_collection(v.kind))
    {
        uint16_t bytes;
        memcpy(&bytes, v.text + len, sizeof(bytes));
        len += sizeof(bytes) + bytes;
    }
    return len;
}

static const char *sac_records(sac_value v)
{
    return v.text + strlen(v.text) + 1 + sizeof(uint16_t);
}

static sac_value sac_next_record(const char **cursor, const char **key)
{
    const char *p = *cursor;
    *key = p;
    p += strlen(p) + 1;
    sac_value item = {.kind = *p++};
    memcpy(&item.number, p, sizeof(item.number));
    p += sizeof(item.number);
    uint16_t size;
    memcpy(&size, p, sizeof(size));
    item.text = p + sizeof(size);
    *cursor = item.text + size;
    return item;
}

static sac_value sac_lookup(sac_value collection, const char *key, unsigned index)
{
    const char *cursor = sac_records(collection);
    for (unsigned i = 1; i <= (unsigned)collection.number; ++i)
    {
        const char *name;
        sac_value v = sac_next_record(&cursor, &name);
        if (key ? !strcmp(name, key) : i == index) return v;
    }
    return (sac_value){0};
}

static int sac_pack(char *dst, unsigned capacity, sac_value value)
{
    if (sac_collection(value.kind))
    {
        unsigned size = sac_payload_size(value);
        if (size > capacity) return -1;
        memcpy(dst, value.text, size);
        return 0;
    }
    ksb out;
    ksb_init(&out, dst, capacity);
    sac_print(&out, value);
    return out.overflow ? -1 : 0;
}

static sac_value sac_finish_collection(sac_parser *p, unsigned start, unsigned count, int dict)
{
    char close = dict ? '}' : ']';
    uint16_t bytes = (uint16_t)(p->used - start);
    const char *cursor = p->strings + start;
    ksb b;
    ksb_init(&b, p->display, sizeof(p->display));
    ksb_putc(&b, dict ? '{' : '[');
    for (unsigned i = 0; i < count; ++i)
    {
        const char *name;
        sac_value item = sac_next_record(&cursor, &name);
        if (i) ksb_puts(&b, ", ");
        if (dict) { ksb_puts(&b, name); ksb_puts(&b, ": "); }
        if (item.kind == SAC_STRING) ksb_putc(&b, '"');
        sac_print(&b, item);
        if (item.kind == SAC_STRING) ksb_putc(&b, '"');
    }
    ksb_putc(&b, close);
    unsigned prefix = (unsigned)b.len + 1;
    if (b.overflow || prefix + bytes + 2 > DIHOS_SCRIPT_VAR_VALUE_CAP ||
        p->used + prefix + 2 > sizeof(p->strings))
        return sac_fail(p, "collection too large");
    char *data = p->strings + start;
    memmove(data + prefix + 2, data, bytes);
    memcpy(data, p->display, prefix);
    memcpy(data + prefix, &bytes, sizeof(bytes));
    p->used += prefix + 2;
    return (sac_value){dict ? SAC_DICT : SAC_LIST, count, data};
}

// A parsed child can occupy the same arena bytes as its final record.
static int sac_append_record(sac_parser *p, const char *key, sac_value item)
{
    unsigned mark = p->used;
    unsigned header = (unsigned)strlen(key) + 2 + sizeof(double) + sizeof(uint16_t);
    char *record = p->strings + mark;
    unsigned capacity = sizeof(p->strings) - mark;
    if (header >= capacity) return -1;
    char *payload = record + header;
    unsigned bytes;
    if (sac_collection(item.kind) || item.kind == SAC_STRING || item.kind == SAC_TABLE)
    {
        bytes = sac_payload_size(item);
        if (bytes > capacity - header) return -1;
        memmove(payload, item.text, bytes);
    }
    else
    {
        if (sac_pack(payload, capacity - header, item)) return -1;
        bytes = (unsigned)strlen(payload) + 1;
    }
    memcpy(record, key, strlen(key) + 1);
    record += strlen(key) + 1;
    *record++ = (char)item.kind;
    memcpy(record, &item.number, sizeof(double));
    uint16_t size = (uint16_t)bytes;
    memcpy(record + sizeof(double), &size, sizeof(size));
    p->used = mark + header + bytes;
    return 0;
}

// Reserve records in the parser arena and append a display prefix on completion.
static __attribute__((noinline)) sac_value sac_literal(sac_parser *p, int run)
{
    int dict = *p->at++ == '{';
    char close = dict ? '}' : ']';
    unsigned start = p->used, count = 0;
    sac_skip(p);
    while (*p->at != close)
    {
        char key[DIHOS_SCRIPT_VAR_NAME_CAP] = {0};
        if (dict)
        {
            if (!sac_name(p, key)) return sac_fail(p, "expected dictionary key");
            sac_skip(p);
            if (*p->at != ':') return sac_fail(p, "expected : after key");
            ++p->at;
        }
        unsigned mark = p->used;
        sac_value item = sac_parse(p, 1, run);
        if (p->error) return item;
        if (run)
        {
            if (dict)
            {
                const char *cursor = p->strings + start;
                for (unsigned i = 0; i < count; ++i)
                {
                    const char *name;
                    sac_next_record(&cursor, &name);
                    if (!strcmp(name, key)) return sac_fail(p, "duplicate dictionary key");
                }
            }
            p->used = mark;
            if (sac_append_record(p, key, item)) return sac_fail(p, "collection too large");
        }
        ++count;
        sac_skip(p);
        if (*p->at == close) break;
        if (*p->at != ',') return sac_fail(p, "expected comma or collection terminator");
        ++p->at;
        sac_skip(p);
    }
    ++p->at;
    if (!run) { p->used = start; return (sac_value){0}; }
    return sac_finish_collection(p, start, count, dict);
}

static sac_value sac_row_value(sac_parser *p, const char **keys, const char **values,
                               int columns, uint8_t numeric, const uint8_t *types)
{
    unsigned start = p->used;
    for (int i = 0; i < columns; ++i)
    {
        unsigned key_len = (unsigned)strlen(keys[i]);
        char key[DIHOS_SCRIPT_VAR_NAME_CAP];
        if (key_len >= sizeof(key)) return sac_fail(p, "table column name too long");
        for (unsigned k = 0; k < key_len; ++k) key[k] = script_lower_ascii(keys[i][k]);
        key[key_len] = 0;
        double n = 0;
        unsigned type = types ? types[i] : DIHOS_CELL_AUTO;
        int number = (type == DIHOS_CELL_NUMBER || (type == DIHOS_CELL_AUTO && (numeric & (1u << i)))) &&
                     !script_parse_double(values[i], &n) &&
                     n >= -1e12 && n <= 1e12;
        int kind = number ? (int64_t)n == n ? SAC_INT : SAC_FLOAT : SAC_STRING;
        if (type == DIHOS_CELL_NUMBER && !number) return sac_fail(p, "table number outside SAC range");
        if (type == DIHOS_CELL_BOOL) { kind = SAC_BOOL; n = !strcmp(values[i], "true"); }
        if (type == DIHOS_CELL_NULL) kind = SAC_NULL;
        if (sac_append_record(p, key, (sac_value){kind, kind == SAC_STRING ? 0 : n, values[i]}))
            return sac_fail(p, "table row too large");
    }
    return sac_finish_collection(p, start, (unsigned)columns, 1);
}

static sac_value sac_table_item(sac_parser *p, const char *name, unsigned row)
{
    const char *keys[DIHOS_TABLE_COLS], *values[DIHOS_TABLE_COLS];
    dihos_replay_header metadata;
    int columns = dihos_shell_table_row(p->runner ? p->runner->session : p->session, name, row, keys, values, &metadata);
    if (columns < 1) return sac_fail(p, "table row is out of range");
    return sac_row_value(p, keys, values, columns, metadata.right, metadata.types);
}

static sac_value sac_access(sac_parser *p, sac_value value, int run)
{
    while (!p->error && (*p->at == '[' || *p->at == '.'))
    {
        if (*p->at++ == '.')
        {
            char key[DIHOS_SCRIPT_VAR_NAME_CAP];
            if (!sac_name(p, key)) return sac_fail(p, "expected property name");
            if (!run) continue;
            if (!strcmp(key, "length") && (sac_collection(value.kind) || value.kind == SAC_STRING || value.kind == SAC_TABLE))
                value = sac_numeric(p, value.kind == SAC_STRING ? (double)strlen(value.text) : value.number, 0);
            else if (value.kind == SAC_DICT) value = sac_lookup(value, key, 0);
            else return sac_fail(p, "expected dictionary");
        }
        else
        {
            sac_value index = sac_parse(p, 1, run);
            sac_skip(p);
            if (*p->at != ']') return sac_fail(p, "expected ]");
            ++p->at;
            if (!run) continue;
            if (value.kind == SAC_TABLE && index.kind == SAC_INT && index.number >= 1 && index.number <= value.number)
                value = sac_table_item(p, value.text, (unsigned)index.number);
            else if (value.kind == SAC_DICT && index.kind == SAC_STRING)
                value = sac_lookup(value, index.text, 0);
            else if (value.kind == SAC_LIST && index.kind == SAC_INT &&
                     index.number >= 1 && index.number <= value.number)
                value = sac_lookup(value, 0, (unsigned)index.number);
            else return sac_fail(p, "invalid key or list index (starts at 1)");
        }
        if (!value.kind) return sac_fail(p, "missing dictionary key");
    }
    return value;
}
