// Groups borrow their keys from the immutable replay input. The index
// contains one-based group IDs so iteration retains first-appearance order.
enum { DIHOS_GROUP_LIMIT = 4096 };
typedef struct
{
    const char *keys[DIHOS_TABLE_COLS];
    uint8_t types[DIHOS_TABLE_COLS];
    unsigned count;
    double sum, correction, low, high;
} dihos_group;

static unsigned dihos_group_hash(const char *const *keys, const uint8_t *types, unsigned count)
{
    unsigned hash = 2166136261u;
    for (unsigned i = 0; i < count; ++i)
    {
        hash = (hash ^ types[i]) * 16777619u;
        for (const unsigned char *p = (const unsigned char *)keys[i]; *p; ++p)
            hash = (hash ^ *p) * 16777619u;
        hash *= 16777619u;
    }
    return hash;
}

static dihos_group *dihos_group_slot(dihos_group *groups, uint16_t *index, unsigned capacity,
                                     unsigned *used, const char *const *keys, const uint8_t *types, unsigned n)
{
    unsigned mask = capacity * 2 - 1;
    unsigned slot = dihos_group_hash(keys, types, n) & mask;
    while (index[slot])
    {
        dihos_group *group = groups + index[slot] - 1;
        unsigned i = 0;
        while (i < n && group->types[i] == types[i] && !strcmp(group->keys[i], keys[i])) ++i;
        if (i == n) return group;
        slot = (slot + 1) & mask;
    }
    if (*used == capacity) return 0;
    dihos_group *group = groups + *used;
    memset(group, 0, sizeof(*group));
    index[slot] = (uint16_t)++*used;
    for (unsigned i = 0; i < n; ++i)
    {
        group->keys[i] = keys[i];
        group->types[i] = types[i];
    }
    return group;
}

static int dihos_group_emit(dihos_shell_stage *stage, dihos_table_column *columns,
                            unsigned keys, int aggregate, dihos_group *groups, unsigned used)
{
    const char *cells[DIHOS_TABLE_COLS];
    dihos_replay_header header = {0};
    header.columns = (uint8_t)(keys + (aggregate ? 5 : 1));
    header.kind = DIHOS_REPLAY_HEADER;
    for (unsigned i = 0; i < header.columns; ++i) cells[i] = columns[i].label;
    if (dihos_emit_transformed(stage, &header, cells, columns, 1)) return -1;
    header.kind = DIHOS_REPLAY_ROW;
    for (unsigned row = 0; row < used; ++row)
    {
        const dihos_group *group = groups + row;
        for (unsigned i = 0; i < keys; ++i)
        {
            cells[i] = group->keys[i];
            columns[i].type = group->types[i];
        }
        char values[5][40];
        dihos_u64_to_dec(group->count, values[0], sizeof(values[0]));
        cells[keys] = values[0];
        if (aggregate)
        {
            double sum = group->sum + group->correction;
            const double stats[] = {sum, group->count ? sum / group->count : 0, group->low, group->high};
            for (unsigned i = 0; i < 4; ++i)
            {
                int missing = !group->count && i;
                columns[keys + 1 + i].type = missing ? DIHOS_CELL_NULL : DIHOS_CELL_NUMBER;
                if (!missing) dihos_table_format(stats[i], values[i + 1], sizeof(values[i + 1]));
                cells[keys + 1 + i] = missing ? "null" : values[i + 1];
            }
        }
        if (dihos_emit_transformed(stage, &header, cells, columns, 0)) return -1;
    }
    return 0;
}

static int dihos_group_rows(dihos_shell_stage *stage)
{
    const int aggregate = !strcmp(stage->name, "rows aggregate");
    const char *by = dihos_stage_named(stage, "by"), *column = dihos_stage_named(stage, "column");
    if (stage->positional_count || stage->named_count != !!by + !!column ||
        (aggregate ? !column : (!by || column)) || (by && !*by))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    const dihos_replay_buffer *input = stage->replayed;
    uint32_t offset = 0;
    dihos_replay_header schema, row;
    const char *payload, *labels[DIHOS_TABLE_COLS];
    if (dihos_replay_next(input, &offset, &schema, &payload) != 1 ||
        schema.kind != DIHOS_REPLAY_HEADER || dihos_replay_cells(&schema, payload, labels))
    {
        terminal_error("grouping needs a table with column names");
        return -1;
    }
    uint8_t ids[DIHOS_TABLE_COLS], value_ids[DIHOS_TABLE_COLS];
    int n = by ? dihos_column_ids(by, labels, schema.columns, ids) : 0;
    if (n < 0 || n > (aggregate ? 3 : 7))
    {
        terminal_error("unknown grouping column or too many keys");
        return -1;
    }
    if (aggregate && dihos_column_ids(column, labels, schema.columns, value_ids) != 1)
    {
        terminal_error("choose one existing numeric column with column=NAME");
        return -1;
    }
    unsigned keys = (unsigned)n;
    static const char *const stats[] = {"count", "sum", "average", "min", "max"};
    dihos_table_column columns[DIHOS_TABLE_COLS] = {0};
    for (unsigned i = 0; i < keys; ++i)
    {
        unsigned id = ids[i];
        for (unsigned j = 0; j < i; ++j)
            if (ids[j] == id) { terminal_error("duplicate grouping column"); return -1; }
        columns[i] = (dihos_table_column){labels[id], schema.widths[id], (schema.right >> id) & 1u, 0};
    }
    for (unsigned i = 0; i < (aggregate ? 5u : 1u); ++i)
    {
        const char *label = stats[i];
        for (unsigned j = 0; j < keys; ++j)
            if (strlen(label) == strlen(columns[j].label) && dihos_strstr_ci(columns[j].label, label))
            {
                terminal_error("grouping key conflicts with a summary column name");
                return -1;
            }
        columns[keys + i] = (dihos_table_column){label, i ? 12 : 7, 1, DIHOS_CELL_NUMBER};
    }

    unsigned capacity = 1;
    while (keys && capacity < DIHOS_GROUP_LIMIT && capacity < input->length / sizeof(row)) capacity *= 2;
    unsigned pages = (capacity * (sizeof(dihos_group) + 2 * sizeof(uint16_t)) + 4095) / 4096;
    dihos_group *groups = pmem_alloc_pages(pages);
    if (!groups) { terminal_error("could not allocate group storage"); return -1; }
    uint16_t *index = (uint16_t *)(groups + capacity);
    memset(index, 0, capacity * 2 * sizeof(*index));
    unsigned used = 0, line = 0;
    const char *parts[DIHOS_TABLE_COLS];
    uint8_t types[DIHOS_TABLE_COLS];
    if (!keys) dihos_group_slot(groups, index, capacity, &used, parts, types, 0);
    int next, rc = -1;
    while ((next = dihos_replay_next(input, &offset, &row, &payload)) > 0)
    {
        const char *fields[DIHOS_TABLE_COLS];
        ++line;
        if (row.kind != DIHOS_REPLAY_ROW || row.columns != schema.columns ||
            dihos_replay_cells(&row, payload, fields)) goto invalid;
        for (unsigned i = 0; i < keys; ++i)
        {
            parts[i] = fields[ids[i]];
            types[i] = row.types[ids[i]];
        }
        dihos_group *group = dihos_group_slot(groups, index, capacity, &used, parts, types, keys);
        if (!group) { terminal_error("table exceeds 4096 distinct groups"); goto done; }
        if (!aggregate) { ++group->count; continue; }
        unsigned id = value_ids[0];
        const char *value = fields[id];
        if (row.types[id] == DIHOS_CELL_NULL || !*value ||
            (row.types[id] == DIHOS_CELL_AUTO && !strcmp(value, "-"))) continue;
        double x;
        if (!dihos_json_number(value) || dihos_table_number(value, &x))
        {
            char number[24];
            dihos_u64_to_dec(line, number, sizeof(number));
            dihos_error3("invalid or out-of-range number in data row ", number, 0);
            goto done;
        }
        if (!group->count || x < group->low) group->low = x;
        if (!group->count || x > group->high) group->high = x;
        // Neumaier summation retains low-order terms across cancellation.
        double sum = group->sum, total = sum + x;
        group->correction += (sum < 0 ? -sum : sum) >= (x < 0 ? -x : x) ?
                             (sum - total) + x : (x - total) + sum;
        group->sum = total;
        ++group->count;
    }
    if (next < 0) goto invalid;
    for (unsigned i = 0; i < used; ++i)
    {
        double sum = groups[i].sum + groups[i].correction;
        if (!(sum >= -1e12 && sum <= 1e12))
        {
            terminal_error("group sum exceeds the SAC numeric range");
            goto done;
        }
    }
    rc = dihos_group_emit(stage, columns, keys, aggregate, groups, used);
    if (rc) terminal_error("group result exceeds the table record or pipeline limit");
    goto done;
invalid:
    terminal_error("grouping needs one consistent table");
done:
    pmem_free_pages(groups, pages);
    return rc;
}
