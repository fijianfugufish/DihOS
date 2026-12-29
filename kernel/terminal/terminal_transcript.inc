Terminal::TableRecord *Terminal::AllocateRecord()
{
    static_assert(sizeof(TablePage) <= 4096u, "Table records must fit in one page");
    TablePage *page = table_pages;
    while (page && page->used == 0x7fu) page = page->next;
    if (!page)
    {
        page = static_cast<TablePage *>(pmem_alloc_pages(1u));
        if (!page) return nullptr;
        page->next = table_pages;
        page->used = 0u;
        table_pages = page;
    }
    unsigned slot = 0;
    while (page->used & (1u << slot)) ++slot;
    page->used |= (uint8_t)(1u << slot);
    TableRecord *record = &page->records[slot];
    record->header = {};
    record->refs = 1u;
    return record;
}

void Terminal::ReleaseRecord(TableRecord *record)
{
    if (!record || --record->refs) return;
    auto *page = reinterpret_cast<TablePage *>(reinterpret_cast<uintptr_t>(record) & ~(uintptr_t)4095u);
    page->used &= (uint8_t)~(1u << (record - page->records));
}

void Terminal::ClearRecords()
{
    while (table_pages)
    {
        TablePage *next = table_pages->next;
        pmem_free_pages(table_pages, 1u);
        table_pages = next;
    }
    active_table = pending_record = nullptr;
    oldest_line = 0u;
}

void Terminal::PresentTable(const char *text, const dihos_table_column *columns, uint32_t count,
                            const char *const *values)
{
    if (terminal_quiet) return;
    if (!values)
    {
        ReleaseRecord(active_table);
        active_table = nullptr;
    }
    if (count && count <= DIHOS_TABLE_COLS && (!values || active_table))
    {
        TableRecord *record = AllocateRecord();
        if (record)
        {
            record->header.kind = values ? DIHOS_REPLAY_ROW : DIHOS_REPLAY_HEADER;
            record->header.columns = (uint8_t)count;
            bool complete = true;
            for (uint32_t i = 0; i < count; ++i)
            {
                const char *cell = values ? values[i] : columns[i].label;
                if (!cell) cell = "";
                const size_t len = strlen(cell) + 1u;
                if (len > sizeof(record->payload) - record->header.bytes)
                {
                    complete = false;
                    break;
                }
                memcpy(record->payload + record->header.bytes, cell, len);
                record->header.bytes += (uint16_t)len;
                record->header.types[i] = columns[i].type;
                record->header.widths[i] = (uint8_t)columns[i].width;
                if (columns[i].right) record->header.right |= (uint8_t)(1u << i);
            }
            if (!complete)
                ReleaseRecord(record);
            else
            {
                if (!values)
                {
                    record->first_line = oldest_line + (uint32_t)line_count;
                    active_table = record;
                    ++record->refs;
                }
                pending_record = record;
            }
        }
    }
    uint32_t required = 12u;
    for (uint32_t i = 0; i + 1u < count; ++i)
        required += columns[i].width + 2u;
    char narrow[LINE_TEXT_CAP * 3];
    if (values && required > (uint32_t)GridColumns())
    {
        ksb row;
        ksb_init(&row, narrow, sizeof(narrow));
        for (uint32_t i = 0; i < count; ++i)
        {
            ksb_puts(&row, columns[i].label);
            ksb_puts(&row, ": ");
            if (values[i]) ksb_puts(&row, values[i]);
            ksb_putc(&row, '\n');
        }
        if (!row.overflow) text = narrow;
    }
    presenting_table = pending_record != nullptr;
    PrintTable(text, !values);
    presenting_table = false;
    line_open = 0;
    ReleaseRecord(pending_record);
    pending_record = nullptr;
}

const Terminal::TableRecord *Terminal::StickyHeader(int line_index) const
{
    if (line_index < 0 || line_index >= line_count || Line(line_index).table_style != 1u)
        return nullptr;
    const TableRecord *table = Line(line_index).table;
    if (!table) return nullptr;
    const uint32_t head_index = table->first_line - oldest_line;
    return head_index >= (uint32_t)line_count || LineRow((int)head_index) < (uint32_t)view_top_line
           ? table : nullptr;
}

void Terminal::FormatHeader(const TableRecord *table, char *text, uint32_t capacity) const
{
    ksb out;
    ksb_init(&out, text, capacity);
    const char *label = table->payload;
    uint32_t required = 12u;
    for (uint32_t i = 0; i + 1u < table->header.columns; ++i)
        required += table->header.widths[i] + 2u;
    const bool narrow = required > (uint32_t)GridColumns();
    for (uint32_t i = 0; i < table->header.columns; ++i)
    {
        if (i) ksb_puts(&out, narrow ? " / " : "  ");
        const uint32_t len = (uint32_t)strlen(label);
        const uint32_t width = narrow ? 0u : table->header.widths[i];
        const bool right = (table->header.right & (1u << i)) != 0u;
        if (right)
            for (uint32_t j = len; j < width; ++j) ksb_putc(&out, ' ');
        ksb_puts(&out, label);
        if (!right && i + 1u < table->header.columns)
            for (uint32_t j = len; j < width; ++j) ksb_putc(&out, ' ');
        label += len + 1u;
    }
}

uint32_t Terminal::ReplayResult(uint32_t selector) const
{
    uint32_t result = 0u;
    for (int i = line_count - 1; i >= 0; --i)
    {
        const TerminalLine &line = Line(i);
        if (!line.result || line.result == current_result || line.result == result ||
            line.replay_excluded || (!line.len && !line.record) || (line.table && !line.record))
            continue;
        result = line.result;
        if (--selector == 0u) return result;
    }
    return 0u;
}

uint32_t Terminal::ReplayColumns(uint32_t selector, char *labels, uint32_t capacity) const
{
    if (!selector || selector == DIHOS_REPLAY_ALL) return 0u;
    const uint32_t result = ReplayResult(selector);
    if (!result) return 0u;
    const TableRecord *schema = nullptr;
    for (int i = line_count - 1; i >= 0; --i)
    {
        const TerminalLine &line = Line(i);
        if (line.result != result || line.replay_excluded) continue;
        if (!line.table || (schema && schema != line.table)) return 0u;
        schema = line.table;
    }
    if (!schema || schema->header.bytes > capacity) return 0u;
    memcpy(labels, schema->payload, schema->header.bytes);
    return schema->header.columns;
}

int Terminal::ReplayOutput(uint32_t selector, dihos_replay_buffer *out) const
{
    const uint32_t result = selector == DIHOS_REPLAY_ALL ? 0u : ReplayResult(selector);
    if (!result && selector != DIHOS_REPLAY_ALL) return -1;

    const TableRecord *last_table = nullptr;
    for (int i = 0; i < line_count; ++i)
    {
        const TerminalLine &line = Line(i);
        if (line.replay_excluded || (current_result && line.result == current_result) ||
            (result && line.result != result))
            continue;
        if (line.table)
        {
            if (!line.record) continue;
            if (line.table != last_table)
            {
                if (dihos_replay_append(out, &line.table->header, line.table->payload)) return -1;
                last_table = line.table;
            }
            if (line.record != line.table &&
                dihos_replay_append(out, &line.record->header, line.record->payload)) return -1;
        }
        else
        {
            last_table = nullptr;
            dihos_replay_header header = {};
            header.kind = DIHOS_REPLAY_TEXT;
            header.bytes = line.len;
            header.continued = line.continued;
            if (dihos_replay_append(out, &header, line.text)) return -1;
        }
    }
    return out->length ? 0 : -1;
}
