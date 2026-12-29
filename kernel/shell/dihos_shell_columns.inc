// The schema and transpose commands both walk one input table once.
// A transposed cell borrows its text from the immutable replay.
static int dihos_inspect_columns(dihos_shell_stage *stage, dihos_table_cursor *in, const char **labels)
{
    const int transpose = !strcmp(stage->name, "rows transpose");
    const char *matrix[DIHOS_TABLE_COLS][DIHOS_TABLE_COLS];
    uint8_t types[DIHOS_TABLE_COLS][DIHOS_TABLE_COLS];
    unsigned observed[DIHOS_TABLE_COLS] = {0}, nulls[DIHOS_TABLE_COLS] = {0};
    unsigned count = 0;
    while (in->offset < in->data.length)
    {
        if (dihos_cursor_read(in, DIHOS_REPLAY_ROW)) goto invalid;
        if (transpose && count >= DIHOS_TABLE_COLS - 1)
        {
            terminal_error("Transpose accepts up to seven rows. Use rows take count=7 first.");
            return -1;
        }
        for (unsigned i = 0; i < in->columns; ++i)
        {
            unsigned type = dihos_cursor_type(in, i);
            if (type > DIHOS_CELL_NULL) goto invalid;
            if (transpose)
            {
                types[i][count] = (uint8_t)type;
                matrix[i][count] = in->cells[i];
            }
            else if (type == DIHOS_CELL_NULL) ++nulls[i];
            else if (!observed[i]) observed[i] = type;
            else if (observed[i] != type) observed[i] = DIHOS_CELL_NULL + 1;
        }
        ++count;
    }

    const char *cells[DIHOS_TABLE_COLS] = {"name", "type", "values", "nulls"};
    dihos_table_column cols[DIHOS_TABLE_COLS];
    char names[DIHOS_TABLE_COLS][16];
    dihos_replay_header out = {.kind = DIHOS_REPLAY_HEADER, .columns = transpose ? count + 1 : 4};
    if (transpose) cells[0] = "column";
    for (unsigned i = 0; i < out.columns; ++i)
    {
        if (transpose && i)
        {
            memcpy(names[i], "row", 3);
            dihos_u64_to_dec(i, names[i] + 3, sizeof(names[i]) - 3);
            cells[i] = names[i];
        }
        int numeric = !transpose && i >= 2;
        cols[i] = (dihos_table_column){cells[i], i ? 12 : 20, numeric,
                                      numeric ? DIHOS_CELL_NUMBER : DIHOS_CELL_TEXT};
    }
    if (dihos_emit_transformed(stage, &out, cells, cols, 1)) goto overflow;
    out.kind = DIHOS_REPLAY_ROW;
    for (unsigned i = 0; i < in->columns; ++i)
    {
        cells[0] = labels[i];
        if (transpose)
        {
            for (unsigned j = 0; j < count; ++j)
            {
                cells[j + 1] = matrix[i][j];
                cols[j + 1].type = types[i][j];
            }
        }
        else
        {
            static const char *const kinds[] = {"unknown", "text", "number", "bool", "null", "mixed"};
            cells[1] = !observed[i] && nulls[i] ? "null" : kinds[observed[i]];
            dihos_u64_to_dec(count - nulls[i], names[2], sizeof(names[2]));
            dihos_u64_to_dec(nulls[i], names[3], sizeof(names[3]));
            cells[2] = names[2];
            cells[3] = names[3];
        }
        if (dihos_emit_transformed(stage, &out, cells, cols, 0)) goto overflow;
    }
    return 0;
invalid:
    terminal_error("Expected one consistent table.");
    return -1;
overflow:
    terminal_error("Result exceeds the 512-byte record or pipeline size limit.");
    return -1;
}

static int dihos_compute_rows(dihos_shell_stage *stage, dihos_table_cursor *in, const char **labels,
                              const char *name, const char *expr)
{
    if (in->columns >= DIHOS_TABLE_COLS)
    {
        terminal_error("No room for a ninth column. Use rows select first.");
        return -1;
    }
    dihos_table_column cols[DIHOS_TABLE_COLS];
    for (unsigned i = 0; i < in->columns; ++i)
    {
        if (strlen(labels[i]) == strlen(name) && dihos_strstr_ci(labels[i], name))
        {
            dihos_error3("Column already exists: ", name, 0);
            return -1;
        }
        cols[i] = (dihos_table_column){labels[i], in->header.widths[i] ? in->header.widths[i] : 20,
                                      (in->header.right >> i) & 1, in->header.types[i]};
    }
    unsigned id = in->columns;
    cols[id] = (dihos_table_column){name, 14, 0, DIHOS_CELL_AUTO};
    labels[id] = name;
    dihos_replay_header out = {.kind = DIHOS_REPLAY_HEADER, .columns = id + 1};
    if (dihos_emit_transformed(stage, &out, labels, cols, 1)) goto overflow;
    out.kind = DIHOS_REPLAY_ROW;
    char result[512];
    unsigned line = 0;
    if (in->offset == in->data.length &&
        dihos_compute_cell(stage->session, expr, labels, 0, 0, result, sizeof(result), &cols[id].type))
    {
        terminal_error(result);
        return -1;
    }
    while (in->offset < in->data.length)
    {
        ++line;
        if (dihos_cursor_read(in, DIHOS_REPLAY_ROW))
        {
            terminal_error("Expected one consistent table.");
            return -1;
        }
        for (unsigned i = 0; i < id; ++i) cols[i].type = in->header.types[i];
        if (dihos_compute_cell(stage->session, expr, labels, in->cells, &in->header,
                               result, sizeof(result), &cols[id].type))
        {
            char location[32] = "Data row ";
            dihos_u64_to_dec(line, location + 9, sizeof(location) - 9);
            dihos_error3(location, ", ", result);
            return -1;
        }
        in->cells[id] = result;
        if (dihos_emit_transformed(stage, &out, in->cells, cols, 0)) goto overflow;
    }
    return 0;
overflow:
    terminal_error("Computed table exceeds the 512-byte record or pipeline size limit.");
    return -1;
}

static int dihos_column_rows(dihos_shell_stage *stage, const dihos_replay_buffer *input)
{
    const int compute = !strcmp(stage->name, "rows compute");
    const char *name = dihos_stage_named(stage, "name"), *expr = dihos_stage_named(stage, "expr");
    if (compute ? (stage->positional_count || stage->named_count != 2 || !name ||
                   !dihos_table_name_valid(name) || !expr || !*expr) :
                  (stage->named_count || stage->positional_count != !strcmp(stage->name, "tables schema")))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    dihos_table_cursor in = {.data = *input};
    if (dihos_cursor_read(&in, DIHOS_REPLAY_HEADER))
    {
        terminal_error("Expected a table with column names.");
        return -1;
    }
    const char *labels[DIHOS_TABLE_COLS];
    memcpy(labels, in.cells, in.columns * sizeof(*labels));

    // Delay display until the entire result is valid, including late expression errors.
    dihos_replay_buffer display = {0};
    if (!stage->replay_out)
    {
        display.capacity = compute ? DIHOS_SHELL_CAPTURE_CAP : 8192;
        display.data = pmem_alloc_pages(display.capacity / 4096);
        if (!display.data) { terminal_error("Could not allocate column workspace."); return -1; }
        stage->replay_out = &display;
    }
    int rc = compute ? dihos_compute_rows(stage, &in, labels, name, expr) :
                       dihos_inspect_columns(stage, &in, labels);
    if (display.data)
    {
        stage->replay_out = 0;
        if (!rc) rc = dihos_display_table(&display);
        pmem_free_pages(display.data, display.capacity / 4096);
    }
    return rc;
}
