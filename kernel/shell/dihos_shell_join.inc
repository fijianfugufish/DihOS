// Index saved rows by their key without copying their payloads. Chains use
// one-based indices and are built backwards to preserve right-hand order.
typedef struct
{
    uint32_t offset, next, hash;
} dihos_join_entry;

typedef struct
{
    dihos_replay_buffer data;
    uint32_t offset;
    dihos_replay_header header;
    const char *cells[DIHOS_TABLE_COLS];
    unsigned columns, key;
} dihos_table_cursor;

static int dihos_cursor_read(dihos_table_cursor *in, unsigned kind)
{
    const char *payload;
    if (dihos_replay_next(&in->data, &in->offset, &in->header, &payload) != 1 ||
        in->header.kind != kind || (in->columns && in->header.columns != in->columns) ||
        dihos_replay_cells(&in->header, payload, in->cells)) return -1;
    in->columns = in->header.columns;
    return 0;
}

static int dihos_join_schema(dihos_table_cursor *in, const char *key)
{
    if (dihos_cursor_read(in, DIHOS_REPLAY_HEADER))
    {
        terminal_error("Expected a table with named columns.");
        return -1;
    }
    uint8_t ids[DIHOS_TABLE_COLS];
    if (dihos_column_ids(key, in->cells, in->columns, ids) != 1)
    {
        dihos_error3("Expected one existing column: ", key, 0);
        return -1;
    }
    in->key = ids[0];
    return 0;
}

static uint8_t dihos_cursor_type(const dihos_table_cursor *in, unsigned id)
{
    uint8_t type = in->header.types[id];
    if (type != DIHOS_CELL_AUTO) return type;
    if (!(in->header.right & (1u << id))) return DIHOS_CELL_TEXT;
    const char *value = in->cells[id];
    if (!strcmp(value, "-")) return DIHOS_CELL_NULL;
    return dihos_json_number(value) ? DIHOS_CELL_NUMBER : DIHOS_CELL_TEXT;
}

static int dihos_join_rows(dihos_shell_stage *stage)
{
    const int rename = !strcmp(stage->name, "rows rename");
    const char *key = dihos_stage_named(stage, rename ? "from" : "on");
    const char *name = dihos_stage_named(stage, rename ? "to" : "table");
    const char *other = dihos_stage_named(stage, "right");
    const char *kind = dihos_stage_named(stage, "kind");
    if (stage->positional_count || !key || !*key || !name || !*name ||
        stage->named_count != 2 + !!other + !!kind ||
        (rename && (other || kind || !dihos_table_name_valid(name))) ||
        (kind && strcmp(kind, "left") && strcmp(kind, "inner")))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    dihos_table_cursor left = {.data = *stage->replayed}, right = {0};
    if (dihos_join_schema(&left, key)) return -1;
    unsigned rows = 0;
    if (!rename)
    {
        dihos_named_table *table = stage->session ? stage->session->tables : 0;
        while (table && strcmp(table->name, name)) table = table->next;
        if (!table) { dihos_error3("No saved table named ", name, 0); return -1; }
        right.data = (dihos_replay_buffer){table->data, table->length, table->length};
        if (dihos_join_schema(&right, other ? other : key)) return -1;
        rows = table->rows;
    }
    unsigned total = left.columns + (rename ? 0 : right.columns - 1);
    if (total > DIHOS_TABLE_COLS)
    {
        terminal_error("Join exceeds eight columns. Use rows select first.");
        return -1;
    }
    dihos_table_column cols[DIHOS_TABLE_COLS];
    const char *cells[DIHOS_TABLE_COLS];
    unsigned bytes = 0;
    for (unsigned i = 0; i < total; ++i)
    {
        const dihos_table_cursor *src = i < left.columns ? &left : &right;
        unsigned id = i;
        if (src == &right)
        {
            id -= left.columns;
            if (id >= right.key) ++id;
        }
        const char *label = rename && i == left.key ? name : src->cells[id];
        for (unsigned j = 0; j < i; ++j)
            if (strlen(label) == strlen(cells[j]) && dihos_strstr_ci(cells[j], label))
            {
                dihos_error3("Duplicate column ", label, ". Use rows rename first.");
                return -1;
            }
        cells[i] = label;
        bytes += (unsigned)strlen(label) + 1;
        unsigned width = src->header.widths[id];
        if (!width && i + 1 < total) width = 24;
        if (width && width < strlen(label)) width = strlen(label) > 40 ? 40 : (unsigned)strlen(label);
        cols[i] = (dihos_table_column){label, width,
                                      (src->header.right >> id) & 1u, src->header.types[id]};
    }
    if (bytes > 512) { terminal_error("Table header exceeds 512 bytes."); return -1; }

    unsigned slots = 1;
    while (slots < rows) slots *= 2;
    unsigned pages = (rows * sizeof(dihos_join_entry) + slots * sizeof(uint32_t) + 4095) / 4096;
    dihos_join_entry *entries = rows ? pmem_alloc_pages(pages) : 0;
    uint32_t *heads = entries ? (uint32_t *)(entries + rows) : 0;
    int rc = -1;
    dihos_replay_buffer display = {0};
    if (rows && !entries) goto memory;
    for (unsigned i = 0; i < rows; ++i)
    {
        entries[i].offset = right.offset;
        if (dihos_cursor_read(&right, DIHOS_REPLAY_ROW)) goto invalid;
        uint8_t type = dihos_cursor_type(&right, right.key);
        entries[i].hash = dihos_group_hash(right.cells + right.key, &type, 1);
        if (type == DIHOS_CELL_NULL) entries[i].offset = 0;
    }
    if (heads) memset(heads, 0, slots * sizeof(*heads));
    for (unsigned i = rows; i; --i)
    {
        dihos_join_entry *entry = entries + i - 1;
        if (!entry->offset) continue;
        unsigned bucket = entry->hash & (slots - 1);
        entry->next = heads[bucket];
        heads[bucket] = i;
    }

    // Bound many-to-many expansion even when printing directly to the prompt.
    if (!stage->replay_out && !rename)
    {
        display.capacity = DIHOS_SHELL_CAPTURE_CAP;
        display.data = pmem_alloc_pages(display.capacity / 4096);
        if (!display.data) goto memory;
        stage->replay_out = &display;
    }
    dihos_replay_header out = {.kind = DIHOS_REPLAY_HEADER, .columns = (uint8_t)total};
    if (dihos_emit_transformed(stage, &out, cells, cols, 1)) goto limit;
    out.kind = DIHOS_REPLAY_ROW;
    while (left.offset < left.data.length)
    {
        if (dihos_cursor_read(&left, DIHOS_REPLAY_ROW)) goto invalid;
        for (unsigned i = 0; i < left.columns; ++i)
        {
            cells[i] = left.cells[i];
            cols[i].type = left.header.types[i];
        }
        if (rename)
        {
            if (dihos_emit_transformed(stage, &out, cells, cols, 0)) goto limit;
            continue;
        }
        uint8_t type = dihos_cursor_type(&left, left.key);
        unsigned hash = dihos_group_hash(left.cells + left.key, &type, 1);
        unsigned link = heads && type != DIHOS_CELL_NULL ? heads[hash & (slots - 1)] : 0;
        int matched = 0;
        while (link)
        {
            const dihos_join_entry *entry = entries + link - 1;
            link = entry->next;
            if (entry->hash != hash) continue;
            right.offset = entry->offset;
            if (dihos_cursor_read(&right, DIHOS_REPLAY_ROW)) goto invalid;
            if (type != dihos_cursor_type(&right, right.key) || strcmp(left.cells[left.key], right.cells[right.key])) continue;
            unsigned n = left.columns;
            for (unsigned i = 0; i < right.columns; ++i)
                if (i != right.key)
                {
                    cells[n] = right.cells[i];
                    cols[n++].type = right.header.types[i];
                }
            if (dihos_emit_transformed(stage, &out, cells, cols, 0)) goto limit;
            matched = 1;
        }
        if (!matched && kind && !strcmp(kind, "left"))
        {
            for (unsigned i = left.columns; i < total; ++i)
            {
                cells[i] = "null";
                cols[i].type = DIHOS_CELL_NULL;
            }
            if (dihos_emit_transformed(stage, &out, cells, cols, 0)) goto limit;
        }
    }
    rc = display.data ? dihos_display_table(&display) : 0;
    goto done;
memory:
    terminal_error("Could not allocate join workspace.");
    goto done;
invalid:
    terminal_error("Expected one consistent table.");
    goto done;
limit:
    terminal_error("Result table exceeds the 512-byte row or pipeline size limit.");
done:
    if (display.data)
    {
        stage->replay_out = 0;
        pmem_free_pages(display.data, display.capacity / 4096);
    }
    if (entries) pmem_free_pages(entries, pages);
    return rc;
}
