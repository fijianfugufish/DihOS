// Keep offsets into the immutable replay so ordering never converts typed cells to text.
typedef struct
{
    const char *text;
    double number;
    uint32_t offset;
    uint8_t rank;
} dihos_order_key;

static int dihos_compare_key(const dihos_order_key *a, const dihos_order_key *b)
{
    if (a->rank != b->rank) return (int)a->rank - (int)b->rank;
    if (!a->rank) return (a->number > b->number) - (a->number < b->number);
    return strcmp(a->text, b->text);
}

static dihos_order_key *dihos_order_rows(dihos_order_key *rows, dihos_order_key *scratch,
                                         unsigned count, int descending)
{
    // Stable, iterative merge sort. Equal values keep their original order.
    for (unsigned width = 1; width < count; width *= 2)
    {
        for (unsigned start = 0; start < count; start += 2 * width)
        {
            unsigned mid = start + width, end = mid + width;
            if (mid > count) mid = count;
            if (end > count) end = count;
            unsigned a = start, b = mid;
            for (unsigned i = start; i < end; ++i)
            {
                int left = b == end;
                if (!left && a < mid)
                {
                    int cmp = dihos_compare_key(rows + a, rows + b);
                    left = descending ? cmp >= 0 : cmp <= 0;
                }
                scratch[i] = rows[left ? a++ : b++];
            }
        }
        dihos_order_key *swap = rows;
        rows = scratch;
        scratch = swap;
    }
    return rows;
}

static int dihos_query_rows(dihos_shell_stage *stage)
{
    int sort = !strcmp(stage->name, "rows sort"), take = !strcmp(stage->name, "rows take");
    int distinct = !strcmp(stage->name, "rows distinct");
    int filter = !sort && !take && !distinct;
    const char *by = dihos_stage_named(stage, filter ? "column" : "by");
    const char *order = dihos_stage_named(stage, "order");
    const char *value = dihos_stage_named(stage, "value"), *op = dihos_stage_named(stage, "op");
    uint32_t limit = UINT32_MAX;
    static const char *const operators[] = {"eq", "ne", "contains", "lt", "le", "gt", "ge"};
    enum { EQ, NE, CONTAINS, LT, LE, GT, GE };
    unsigned test = EQ;
    double threshold = 0;
    if (stage->positional_count || (by && !*by)) goto usage;
    if (take)
    {
        if (stage->named_count != 1 || dihos_parse_u32(dihos_stage_named(stage, "count"), &limit)) goto usage;
    }
    else if (sort)
    {
        if (!by || stage->named_count != 1 + !!order ||
            (order && strcmp(order, "asc") && strcmp(order, "desc"))) goto usage;
    }
    else if (distinct)
    {
        if (stage->named_count != !!by) goto usage;
    }
    else
    {
        if (!by || !value || stage->named_count != 2 + !!op) goto usage;
        if (op) while (test <= GE && strcmp(op, operators[test])) ++test;
        if (test > GE) goto usage;
        if (test >= LT && (!dihos_json_number(value) || dihos_table_number(value, &threshold)))
        {
            terminal_error("Numeric comparisons need a number in value=.");
            return -1;
        }
    }

    const dihos_replay_buffer *input = stage->replayed;
    uint32_t offset = 0;
    dihos_replay_header schema, row;
    const char *payload, *labels[DIHOS_TABLE_COLS], *cells[DIHOS_TABLE_COLS];
    if (dihos_replay_next(input, &offset, &schema, &payload) != 1 ||
        schema.kind != DIHOS_REPLAY_HEADER || dihos_replay_cells(&schema, payload, labels))
    {
        terminal_error("This command needs a table with column names.");
        return -1;
    }
    uint8_t ids[DIHOS_TABLE_COLS];
    dihos_table_column cols[DIHOS_TABLE_COLS];
    for (unsigned i = 0; i < schema.columns; ++i)
    {
        ids[i] = (uint8_t)i;
        cols[i] = (dihos_table_column){labels[i], schema.widths[i], (schema.right >> i) & 1, schema.types[i]};
    }
    int keys = by ? dihos_column_ids(by, labels, schema.columns, ids) : schema.columns;
    if (keys <= 0 || (!distinct && !take && keys != 1))
    {
        terminal_error("Choose existing table columns. Only distinct accepts multiple keys.");
        return -1;
    }

    unsigned capacity = input->length / sizeof(row);
    unsigned slots = 1;
    while (slots < capacity && slots < DIHOS_GROUP_LIMIT) slots *= 2;
    if (take && limit < capacity) capacity = limit ? limit : 1;
    unsigned bytes = sort ? capacity * 2 * sizeof(dihos_order_key) :
                            ((capacity + 1u) & ~1u) * sizeof(uint32_t);
    if (distinct) bytes += slots * (sizeof(dihos_group) + 2 * sizeof(uint16_t));
    unsigned pages = (bytes + 4095) / 4096;
    void *workspace = pmem_alloc_pages(pages);
    dihos_order_key *items = workspace;
    uint32_t *offsets = workspace;
    if (!items) { terminal_error("Could not allocate table workspace."); return -1; }
    dihos_group *groups = 0;
    uint16_t *index = 0;
    if (distinct)
    {
        groups = (dihos_group *)(offsets + ((capacity + 1u) & ~1u));
        index = (uint16_t *)(groups + slots);
        memset(index, 0, slots * 2 * sizeof(*index));
    }
    unsigned used = 0, count = 0, line = 0;
    int rc = -1;
    while (offset < input->length)
    {
        uint32_t start = offset;
        if (dihos_replay_next(input, &offset, &row, &payload) != 1 || row.kind != DIHOS_REPLAY_ROW ||
            row.columns != schema.columns || dihos_replay_cells(&row, payload, cells)) goto invalid;
        ++line;
        if (count >= limit) continue;
        unsigned id = ids[0];
        const char *cell = cells[id];
        int automatic = row.types[id] == DIHOS_CELL_AUTO && (row.right & (1u << id));
        int missing = row.types[id] == DIHOS_CELL_NULL || (automatic && !strcmp(cell, "-"));
        dihos_order_key key = {.text = cell, .offset = start};
        if (distinct)
        {
            const char *parts[DIHOS_TABLE_COLS];
            uint8_t types[DIHOS_TABLE_COLS];
            for (int j = 0; j < keys; ++j)
            {
                parts[j] = cells[ids[j]];
                types[j] = row.types[ids[j]];
            }
            dihos_group *entry = dihos_group_slot(groups, index, slots, &used, parts, types, keys);
            if (!entry) { terminal_error("Table exceeds 4096 distinct keys."); goto done; }
            if (entry->count++) continue;
        }
        if (sort)
        {
            if (missing) key.rank = 3;
            else if (row.types[id] == DIHOS_CELL_BOOL) key.rank = 1;
            else if (row.types[id] != DIHOS_CELL_NUMBER && !automatic) key.rank = 2;
            else if (dihos_table_number(cell, &key.number)) goto number;
        }
        if (filter)
        {
            if (missing) continue;
            if (test == EQ && strcmp(cell, value)) continue;
            if (test == NE && !strcmp(cell, value)) continue;
            if (test == CONTAINS && !strstr(cell, value)) continue;
            if (test >= LT)
            {
                double x;
                if (!*cell) continue;
                if (!dihos_json_number(cell) || dihos_table_number(cell, &x)) goto number;
                if ((test == LT && x >= threshold) || (test == LE && x > threshold) ||
                    (test == GT && x <= threshold) || (test == GE && x < threshold)) continue;
            }
        }
        if (sort) items[count++] = key;
        else offsets[count++] = start;
    }
    dihos_order_key *ordered = sort ? dihos_order_rows(items, items + capacity, count,
                                                       order && !strcmp(order, "desc")) : items;
    if (dihos_emit_transformed(stage, &schema, labels, cols, 1)) goto overflow;
    for (unsigned i = 0; i < count; ++i)
    {
        offset = sort ? ordered[i].offset : offsets[i];
        if (dihos_replay_next(input, &offset, &row, &payload) != 1 ||
            dihos_replay_cells(&row, payload, cells)) goto invalid;
        for (unsigned j = 0; j < row.columns; ++j) cols[j].type = row.types[j];
        if (dihos_emit_transformed(stage, &row, cells, cols, 0)) goto overflow;
    }
    rc = 0;
    goto done;
number:
    {
        char n[16];
        dihos_u64_to_dec(line, n, sizeof(n));
        dihos_error3("Invalid or out-of-range number in data row ", n, 0);
        goto done;
    }
invalid:
    terminal_error("Expected one consistent table.");
    goto done;
overflow:
    terminal_error("Table result exceeds the pipeline limit.");
done:
    pmem_free_pages(workspace, pages);
    return rc;
usage:
    dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
    return -1;
}
