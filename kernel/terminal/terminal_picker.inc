int Terminal::OpenToolMode(uint32_t kind, const char *path)
{
    if (kind == DIHOS_MODE_PICK_FILES)
        return OpenPicker(false, path);
    if (ProgramActive() || visual_active || !Visible())
        return -1;
    tool_mode.kind = kind;
    return 0;
}

int Terminal::OpenPicker(bool history, const char *path)
{
    if ((history ? script_active || sacx_active || picker || pager : ProgramActive()) ||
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
    if (history)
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

const char *Terminal::PickerChoice(uint32_t position)
{
    for (uint32_t i = 0u; i < picker->count; ++i)
    {
        const char *candidate = picker->history ? HistoryEntry(picker->count - i - 1u) : picker->files[i].name;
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
        const char *candidate = picker->history ? HistoryEntry(i) : picker->files[i].name;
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
    if (rows >= 3)
        VisualText(0, 0, picker->history ? "Command history" : "Open in Dite", accent, band);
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
        const char *candidate = picker->history ? HistoryEntry(picker->count - i - 1u) : picker->files[i].name;
        const char *source = picker->history ? HistoryScript(candidate) : nullptr;
        if (!picker_matches(source ? source : candidate, picker->query)) continue;
        const uint32_t index = match++;
        if (index < picker->top) continue;
        const uint32_t row = 2u + index - picker->top;
        if (row >= (uint32_t)(rows - 1)) break;
        const bool selected = index == picker->selection;
        const kcolor background = selected ? rgb(52, 78, 99) : paper;
        const int length = (int)strlen(candidate);
        const bool clipped_script = source && length > cols && cols >= 3;
        for (int x = 0; x < cols; ++x)
        {
            const uint8_t ch = clipped_script && x >= cols - 3 ? '.' :
                               x < length ? (uint8_t)candidate[x] : ' ';
            VisualPut(x, (int32_t)row, ch >= ' ' && ch <= '~' ? (char)ch : '?', white, background);
        }
    }
    if (rows > 3 && !matches)
        VisualText(0, 2, "No matches", rgb(154, 171, 181), paper);
    if (rows > 2)
        VisualText(0, rows - 1, picker->limited ? "First 512 files  |  Enter opens  Esc cancels" :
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
            if (picker->history)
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
        if (key.usage == KEY_UP && picker->selection)
            --picker->selection;
        else if (key.usage == KEY_DOWN && picker->selection + 1u < PickerCount())
            ++picker->selection;
        else if (key.usage == KEY_BACKSPACE && picker->query_length)
        {
            picker->query[--picker->query_length] = 0;
            picker->selection = picker->top = 0u;
        }
        else if (key.text && picker->query_length + 1u < sizeof(picker->query))
        {
            picker->query[picker->query_length++] = (char)key.text;
            picker->query[picker->query_length] = 0;
            picker->selection = picker->top = 0u;
        }
        redraw = true;
    }
    if (redraw)
        DrawPicker();
}
