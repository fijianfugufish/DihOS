int Terminal::OpenToolMode(uint32_t kind, const char *path)
{
    if (kind == DIHOS_MODE_PICK_FILES)
        return OpenPicker(false, path);
    if (ProgramActive() || visual_active || !Visible())
        return -1;
    tool_mode.kind = kind;
    return 0;
}

// Copy display text while the transcript is stable. Background output can
// recycle transcript storage while a picker is open.
void Terminal::CollectRows(Picker &state) const
{
    int last = line_count - 1;
    while (last >= 0 && Line(last).table_style != 1u) --last;
    if (last < 0) return;
    const auto *table = Line(last).table;
    int first = last;
    while (first && Line(first-1).table_style == 1u && Line(first-1).table == table) --first;
    // The replay payload is a sequence of NUL-terminated cells. One logical
    // row may occupy several lines on narrow screens, with just one record.
    auto cells = [&](char *out, const TableRecord *record) {
        const uint32_t length = record->header.bytes;
        uint32_t offset = 0;
        for (uint32_t i = 0; i < record->header.columns; ++i)
        {
            const uint32_t span = (uint32_t)strlen(record->payload + offset) + 2u;
            if (span > state.widths[i]) state.widths[i] = span;
            offset += span - 1u;
        }
        for (uint32_t i = 0; i + 1 < length; ++i)
            out[i] = record->payload[i] ? record->payload[i] : '\t';
        out[length ? length-1 : 0] = 0;
    };
    if (table) cells(state.header, table);
    else if (first && Line(first-1).table_style == 2u)
        memcpy(state.header, Line(first-1).text, Line(first-1).len + 1u);
    for (int i = first; i <= last; ++i)
    {
        const auto &line = Line(i);
        if (table && !line.record) continue;
        if (state.count == Picker::capacity) { state.limited = true; break; }
        if (table) cells(state.rows[state.count++], line.record);
        else
        {
            if (state.width < line.len) state.width = line.len;
            memcpy(state.rows[state.count++], line.text, line.len + 1u);
        }
    }
    for (auto width : state.widths) state.width += width;
}

int Terminal::OpenPicker(bool history, const char *path, Browse browse)
{
    if (((history || browse != Browse::Normal) ? (script_active && !script.active_prompt) || sacx_active || picker || pager : ProgramActive()) ||
        visual_active || !Visible())
        return -1;
    const uint64_t pages = (sizeof(Picker) + 4095u) / 4096u;
    auto *state = static_cast<Picker *>(pmem_alloc_pages(pages));
    if (!state)
    {
        Error("Not enough memory for the picker.");
        return -1;
    }
    memset(state, 0, sizeof(*state));
    state->history = history;
    state->browse = browse;
    if (browse == Browse::Commands)
    {
        const bool draft = sac && sac->editing;
        const char *text = draft ? sac->draft + draft_start(sac->draft, sac->draft_caret) : ktextbox_text(input_box);
        if (!text) text = "";
        while (*text == ' ' || *text == '\t') ++text;
        const uint32_t len = draft ? (uint32_t)(sac->draft + sac->draft_caret - text) : (uint32_t)strlen(text);
        uint32_t cursor = 0;
        const char *usage;
        while (const char *name = dihos_shell_next_command(&cursor, &usage))
        {
            if (strncmp(name, text, len)) continue;
            if (state->count == Picker::capacity) { state->limited = true; break; }
            state->commands[state->count++] = {name, usage};
        }
        state->prefix_length = len;
    }
    else if (browse == Browse::Rows)
        CollectRows(*state);
    else if (history)
    {
        const auto *mode_history = ActiveModeHistory();
        state->count = mode_history ? mode_history->count : shell.history_count;
    }
    else
    {
        char friendly[DIHOS_SHELL_PATH_CAP];
        KDir directory;
        if (dihos_path_resolve_raw(shell.cwd, path ? path : shell.cwd,
                                   friendly, sizeof(friendly), state->directory, sizeof(state->directory)) ||
            kdir_open(&directory, state->directory))
        {
            pmem_free_pages(state, pages);
            Error("Could not open that directory.");
            return -1;
        }
        int result;
        kdirent entry;
        while ((result = kdir_next(&directory, &entry)) > 0)
        {
            if (entry.is_dir) continue;
            if (state->count == Picker::capacity)
            {
                state->limited = true;
                break;
            }
            state->files[state->count++] = entry;
        }
        kdir_close(&directory);
        if (result < 0)
        {
            pmem_free_pages(state, pages);
            Error("Could not read that directory.");
            return -1;
        }
    }

    picker = state;
    VisualBeginEx("", TERMINAL_VISUAL_FLAG_FULLSCREEN, 0u);
    if (!VisualEnsureSurface())
    {
        ClosePicker();
        Error("Could not open the picker grid.");
        return -1;
    }
    DrawPicker();
    return 0;
}

void Terminal::ClosePicker()
{
    pmem_free_pages(picker, (sizeof(Picker) + 4095u) / 4096u);
    picker = nullptr;
    app_keyboard_focused = app_event_overflow = app_repeat_key = 0u;
    app_event_head = app_event_count = 0u;
    VisualEnd();
}

const char *Terminal::PickerItem(uint32_t index) const
{
    if (picker->browse == Browse::Rows) return picker->rows[index];
    if (picker->browse == Browse::Commands) return picker->commands[index].name;
    return picker->files[index].name;
}

const char *Terminal::PickerChoice(uint32_t position)
{
    for (uint32_t i = 0u; i < picker->count; ++i)
    {
        const char *candidate = picker->history ? HistoryEntry(picker->count - i - 1u) : PickerItem(i);
        const char *source = picker->history ? HistoryScript(candidate) : nullptr;
        if (picker_matches(source ? source : candidate, picker->query) && position-- == 0u)
            return candidate;
    }
    return nullptr;
}

uint32_t Terminal::PickerCount()
{
    uint32_t matches = 0u;
    for (uint32_t i = 0u; i < picker->count; ++i)
    {
        const char *candidate = picker->history ? HistoryEntry(i) : PickerItem(i);
        const char *source = picker->history ? HistoryScript(candidate) : nullptr;
        if (picker_matches(source ? source : candidate, picker->query)) ++matches;
    }
    return matches;
}

void Terminal::DrawPicker()
{
    VisualClear();
    const kcolor paper = window_style.body_fill;
    const kcolor accent = rgb(145, 230, 208);
    const kcolor band = rgb(31, 57, 64);
    const int rows = VisualRows();
    const int cols = VisualCols();
    if (picker->left && picker->width <= (uint32_t)cols) picker->left = 0;
    const bool commands = picker->browse == Browse::Commands;
    const bool table = picker->browse == Browse::Rows;
    const char *usage = nullptr;
    auto draw_row = [&](const char *text, int y, kcolor fg, kcolor bg) {
        uint32_t column = 0, offset = 0;
        int x = -(int)picker->left;
        for (int i = 0; i < cols; ++i) VisualPut(i, y, ' ', fg, bg);
        for (; *text && x < cols; ++text)
        {
            if (*text == '\t' && column < DIHOS_TABLE_COLS)
            {
                offset += picker->widths[column++];
                x = (int)offset - (int)picker->left;
                continue;
            }
            if (x >= 0) VisualPut(x, y, *text >= ' ' && *text <= '~' ? *text : '?', fg, bg);
            ++x;
        }
    };
    if (rows >= 3 && table && picker->header[0])
        draw_row(picker->header, 0, accent, band);
    else if (rows >= 3)
        VisualText(0, 0, commands ? "Commands   Enter inserts   Esc back" :
                   table ? "Table rows" : picker->history ? "Command history" : "Open in Dite", accent, band);
    const int prompt_row = rows >= 3 ? 1 : 0;
    VisualText(0, prompt_row, "> ", accent, paper);
    const int query_width = cols - 3;
    const char *query = picker->query;
    if (query_width > 0 && (int)picker->query_length > query_width)
        query += picker->query_length - (uint32_t)query_width;
    if (query_width > 0)
        VisualText(2, prompt_row, query, white, paper);

    const uint32_t matches = PickerCount();
    const uint32_t visible_rows = rows > 3 ? (uint32_t)(rows - 3) : 1u;
    if (picker->selection >= matches) picker->selection = matches ? matches - 1u : 0u;
    if (picker->selection < picker->top) picker->top = picker->selection;
    if (picker->selection >= picker->top + visible_rows)
        picker->top = picker->selection - visible_rows + 1u;
    uint32_t match = 0u;
    for (uint32_t i = 0u; rows > 3 && i < picker->count; ++i)
    {
        const char *candidate = picker->history ? HistoryEntry(picker->count - i - 1u) : PickerItem(i);
        const char *source = picker->history ? HistoryScript(candidate) : nullptr;
        if (!picker_matches(source ? source : candidate, picker->query)) continue;
        const uint32_t index = match++;
        if (index < picker->top) continue;
        const uint32_t row = 2u + index - picker->top;
        if (row >= (uint32_t)(rows - 1)) break;
        const bool selected = index == picker->selection;
        if (commands && selected) usage = picker->commands[i].usage;
        const kcolor background = selected ? rgb(52, 78, 99) : paper;
        if (table)
        {
            draw_row(candidate, (int)row, white, background);
            continue;
        }
        const int length = (int)strlen(candidate);
        const bool clipped_script = source && length > cols && cols >= 3;
        for (int x = 0; x < cols; ++x)
        {
            const uint8_t ch = clipped_script && x >= cols - 3 ? '.' :
                               x < length ? (uint8_t)candidate[x] : ' ';
            VisualPut(x, (int32_t)row, ch == '\t' ? '|' : ch >= ' ' && ch <= '~' ? (char)ch : '?', white, background);
        }
    }
    if (rows > 3 && !matches)
        VisualText(0, 2, "No matches", rgb(154, 171, 181), paper);
    if (rows > 2)
        VisualText(0, rows - 1, commands ? (usage ? usage : "Esc back") :
                   table ? (picker->limited ? "First 512 rows   Enter copies" : "Enter copies row   Esc back") :
                   picker->limited ? "First 512 files  |  Enter opens  Esc cancels" :
                   picker->history ? "Enter recalls   Esc cancels" : "Enter opens   Esc cancels", accent, paper);
    VisualPresent();
}

void Terminal::UpdatePicker(bool resized)
{
    UpdateAppKeys();
    bool redraw = resized;
    while (app_event_count)
    {
        const sacx_terminal_event key = app_events[app_event_head];
        app_event_head = (app_event_head + 1u) % APP_EVENT_CAP;
        --app_event_count;
        if (key.type != SACX_TERMINAL_KEY_DOWN && key.type != SACX_TERMINAL_KEY_REPEAT)
            continue;
        if (key.usage == KEY_ESCAPE)
        {
            ClosePicker();
            return;
        }
        if (key.usage == KEY_ENTER || key.usage == KEY_KP_ENTER)
        {
            const char *choice = PickerChoice(picker->selection);
            if (!choice) continue;
            if (picker->browse == Browse::Rows)
            {
                if (kclipboard_set_text(choice, (uint32_t)strlen(choice)) == strlen(choice)) ClosePicker();
            }
            else if (picker->browse == Browse::Commands)
            {
                const char *suffix = choice + picker->prefix_length;
                const uint32_t n = (uint32_t)strlen(suffix);
                char line[DIHOS_SHELL_LINE_CAP];
                const bool draft = sac && sac->editing;
                const char *original = draft ? "" : ktextbox_text(input_box);
                const uint32_t size = (uint32_t)strlen(original);
                if (size + n + 1u >= sizeof(line) ||
                    (draft ? sac->draft_length + n + 1u >= sizeof(sac->draft) :
                     size + n + 1u > ktextbox_max_len(input_box))) continue;
                memcpy(line, original, size);
                memcpy(line + size, suffix, n);
                line[size+n] = ' ';
                line[size+n+1] = 0;
                ClosePicker();
                if (draft) ReplaceDraft(sac->draft_caret, sac->draft_caret, line, n + 1u);
                else ktextbox_set_text(input_box, line);
                RefreshVisibleLines();
            }
            else if (picker->history)
            {
                if (const char *source = HistoryScript(choice))
                {
                    ClosePicker();
                    OpenInlineDraft(source, true);
                    return;
                }
                if (sac) sac->editing = false;
                char line[DIHOS_SHELL_LINE_CAP];
                strncpy(line, choice, sizeof(line) - 1u);
                line[sizeof(line) - 1u] = 0;
                ClosePicker();
                ScrollToBottom();
                RefreshVisibleLines();
                ktextbox_set_text(input_box, line);
            }
            else
            {
                char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
                const bool resolved = dihos_path_join_raw(picker->directory, choice, raw, sizeof(raw)) == 0 &&
                                      dihos_path_raw_to_friendly(raw, friendly, sizeof(friendly)) == 0;
                ClosePicker();
                if (!resolved || LaunchForeground("0:/OS/System/Programs/dite.sacx",
                                                  "/OS/System/Programs/dite.sacx", raw, friendly))
                    Error("Could not open the file in Dite.");
            }
            return;
        }
        if (picker->browse == Browse::Rows && key.usage == KEY_RIGHT && picker->left + (uint32_t)VisualCols() < picker->width)
            ++picker->left;
        else if (picker->browse == Browse::Rows && key.usage == KEY_LEFT && picker->left)
            --picker->left;
        else if (key.usage == KEY_PAGEUP || key.usage == KEY_PAGEDOWN)
        {
            const uint32_t step = VisualRows() > 3 ? VisualRows() - 3 : 1;
            if (key.usage == KEY_PAGEDOWN) picker->selection += step;
            else picker->selection = picker->selection > step ? picker->selection - step : 0;
        }
        else if (key.usage == KEY_UP && picker->selection)
            --picker->selection;
        else if (key.usage == KEY_DOWN && picker->selection + 1u < PickerCount())
            ++picker->selection;
        else if (key.usage == KEY_BACKSPACE && picker->query_length)
        {
            picker->query[--picker->query_length] = 0;
            picker->selection = picker->top = picker->left = 0u;
        }
        else if (key.text && picker->query_length + 1u < sizeof(picker->query))
        {
            picker->query[picker->query_length++] = (char)key.text;
            picker->query[picker->query_length] = 0;
            picker->selection = picker->top = picker->left = 0u;
        }
        redraw = true;
    }
    if (redraw)
        DrawPicker();
}
