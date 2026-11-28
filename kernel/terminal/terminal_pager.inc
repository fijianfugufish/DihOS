int Terminal::OpenPage(const char *path, const char *text, uint32_t length)
{
    if (ProgramActive() || visual_active || !Visible()) return -1;
    constexpr uint32_t limit = 2u * 1024u * 1024u;
    KFile file;
    if (path && kfile_open(&file, path, KFILE_READ))
    {
        Error("Could not open the file.");
        return -1;
    }
    const uint64_t bytes = path ? kfile_size(&file) : length;
    if (bytes > limit)
    {
        if (path) kfile_close(&file);
        Error("Text pager input exceeds 2 MiB.");
        return -1;
    }
    const uint64_t pages = (sizeof(Pager) + bytes + 4095u) / 4096u;
    auto *state = static_cast<Pager *>(pmem_alloc_pages(pages));
    if (!state)
    {
        if (path) kfile_close(&file);
        Error("Not enough memory for the text pager.");
        return -1;
    }
    memset(state, 0, sizeof(*state));
    state->pages = pages;
    state->length = (uint32_t)bytes;
    if (path)
    {
        uint32_t actual = 0;
        const int result = kfile_read(&file, state->Text(), state->length, &actual);
        kfile_close(&file);
        if (result || actual != state->length)
        {
            pmem_free_pages(state, pages);
            Error("Could not read the file.");
            return -1;
        }
    }
    else if (bytes)
        memcpy(state->Text(), text, bytes);

    pager = state;
    VisualBeginEx("", TERMINAL_VISUAL_FLAG_FULLSCREEN, 0u);
    if (!VisualEnsureSurface())
    {
        ClosePage();
        Error("Could not open the pager grid.");
        return -1;
    }
    DrawPage();
    return 0;
}

void Terminal::ClosePage()
{
    Pager *state = pager;
    pager = nullptr;
    pmem_free_pages(state, state->pages);
    app_keyboard_focused = app_event_overflow = app_repeat_key = 0u;
    app_event_head = app_event_count = 0u;
    VisualEnd();
}

static uint32_t page_next(const char *text, uint32_t length, uint32_t offset)
{
    while (offset < length && text[offset++] != '\n') {}
    return offset;
}

static uint32_t page_previous(const char *text, uint32_t offset)
{
    if (offset) --offset;
    while (offset && text[offset - 1u] != '\n') --offset;
    return offset;
}

static bool page_matches(const char *text, uint32_t begin, uint32_t end, const char *query)
{
    const unsigned size = (unsigned)strlen(query);
    if (!size) return false;
    while (begin + size <= end)
    {
        unsigned i = 0u;
        while (i < size && picker_fold(text[begin + i]) == picker_fold(query[i])) ++i;
        if (i == size) return true;
        ++begin;
    }
    return false;
}

void Terminal::DrawPage()
{
    VisualClear();
    const int width = VisualCols();
    const int rows = VisualRows();
    const char *text = pager->Text();
    const kcolor paper = window_style.body_fill;
    const kcolor band = rgb(31, 57, 64);
    const kcolor accent = rgb(145, 230, 208);
    uint32_t start = pager->top;
    for (int row = 0; row < rows - 1 && start < pager->length; ++row)
    {
        const uint32_t end = page_next(text, pager->length, start);
        const kcolor fg = page_matches(text, start, end, pager->previous_query) ? accent : white;
        uint32_t p = start;
        uint32_t col = 0;
        for (; p < end && text[p] != '\n'; ++p)
        {
            const unsigned char ch = (unsigned char)text[p];
            if (ch == '\r' || (ch & 0xc0u) == 0x80u) continue;
            if (col >= pager->left)
                VisualPut((int)(col - pager->left), row,
                          ch >= ' ' && ch <= '~' ? (char)ch : ch == '\t' ? ' ' : '?', fg, paper);
            if (++col >= pager->left + (uint32_t)width) break;
        }
        start = end;
    }
    if (pager->searching)
    {
        VisualText(0, rows - 1, "/", accent, band);
        const uint32_t available = width > 1 ? (uint32_t)(width - 1) : 0u;
        VisualText(1, rows - 1, pager->query + (pager->query_length > available
                                              ? pager->query_length - available : 0u), white, band);
    }
    else
        VisualText(0, rows - 1, pager->missing ? "No match  |  / search  Esc close" :
                   "/ search   n next   N previous   Esc close", accent, band);
    VisualPresent();
}

void Terminal::UpdatePage(bool resized)
{
    UpdateAppKeys();
    bool redraw = resized;
    while (app_event_count)
    {
        const sacx_terminal_event key = app_events[app_event_head];
        app_event_head = (app_event_head + 1u) % APP_EVENT_CAP;
        --app_event_count;
        if (key.type != SACX_TERMINAL_KEY_DOWN && key.type != SACX_TERMINAL_KEY_REPEAT) continue;
        Pager &state = *pager;
        const char *text = state.Text();
        const bool enter = key.usage == KEY_ENTER || key.usage == KEY_KP_ENTER;
        const bool search = state.searching ? enter : key.text == 'n' || key.text == 'N';
        const bool include_top = state.searching && enter;
        state.missing = false;
        if (key.usage == KEY_ESCAPE)
        {
            if (state.searching) state.searching = false;
            else { ClosePage(); return; }
        }
        else if (state.searching)
        {
            if (enter)
            {
                state.searching = false;
                memcpy(state.previous_query, state.query, state.query_length + 1u);
            }
            else if (key.usage == KEY_BACKSPACE && state.query_length)
                state.query[--state.query_length] = 0;
            else if (key.text >= ' ' && state.query_length + 1u < sizeof(state.query))
            {
                state.query[state.query_length++] = (char)key.text;
                state.query[state.query_length] = 0;
            }
        }
        else if (key.text == '/')
        {
            state.searching = true;
            state.query_length = 0;
            state.query[0] = 0;
        }
        else if (key.usage == KEY_HOME) state.top = state.left = 0u;
        else if (key.usage == KEY_END) state.top = page_previous(text, state.length);
        else if (key.usage == KEY_LEFT && state.left) --state.left;
        else if (key.usage == KEY_RIGHT && state.left < state.length) ++state.left;
        else if (key.usage == KEY_UP || key.usage == KEY_DOWN ||
                 key.usage == KEY_PAGEUP || key.usage == KEY_PAGEDOWN)
        {
            const bool up = key.usage == KEY_UP || key.usage == KEY_PAGEUP;
            const int count = key.usage == KEY_UP || key.usage == KEY_DOWN ? 1 : VisualRows() - 1;
            for (int i = 0; i < count; ++i)
            {
                const uint32_t next = up ? page_previous(text, state.top) :
                                      page_next(text, state.length, state.top);
                if (next == state.top || next == state.length) break;
                state.top = next;
            }
        }
        if (search && state.previous_query[0])
        {
            const bool backward = key.text == 'N';
            uint32_t p = include_top ? state.top : backward ? page_previous(text, state.top) :
                         page_next(text, state.length, state.top);
            state.missing = true;
            while (p < state.length && (include_top || p != state.top))
            {
                const uint32_t end = page_next(text, state.length, p);
                if (page_matches(text, p, end, state.previous_query))
                {
                    state.top = p;
                    state.left = 0;
                    state.missing = false;
                    break;
                }
                if (backward && !p) break;
                p = backward ? page_previous(text, p) : end;
            }
        }
        redraw = true;
    }
    if (redraw && VisualEnsureSurface()) DrawPage();
}
