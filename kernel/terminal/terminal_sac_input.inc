static bool sac_identifier(char ch)
{
    return (ch >= 'a' && ch <= 'z') || (ch >= 'A' && ch <= 'Z') ||
           (ch >= '0' && ch <= '9') || ch == '_';
}

static bool inline_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

static uint32_t draft_next(const char *text, uint32_t position)
{
    if (text[position])
        do { ++position; } while (((uint8_t)text[position] & 0xc0u) == 0x80u);
    return position;
}

static uint32_t draft_previous(const char *text, uint32_t position)
{
    if (position)
        do { --position; } while (position && ((uint8_t)text[position] & 0xc0u) == 0x80u);
    return position;
}

static uint32_t draft_start(const char *text, uint32_t position)
{
    while (position && text[position - 1u] != '\n') --position;
    return position;
}

static uint32_t draft_end(const char *text, uint32_t position)
{
    while (text[position] && text[position] != '\n') ++position;
    return position;
}

static uint32_t draft_column(const char *text, uint32_t first, uint32_t last)
{
    uint32_t column = 0;
    for (uint32_t i = first; i < last; i = draft_next(text, i)) ++column;
    return column;
}

static uint32_t draft_variable(const char *text, uint8_t *styles, uint32_t i)
{
    uint32_t j = i + 1u;
    const bool braced = text[j] == '{';
    if (braced) ++j;
    const uint32_t start = j;
    while (sac_identifier(text[j])) ++j;
    if (j == start || (braced && text[j] != '}')) return i;
    if (braced) ++j;
    while (i < j) styles[i++] = 4u;
    return j;
}

static void style_sac_input(const char *text, uint8_t *styles)
{
    bool first_word = true, expression = false, target = false;
    bool in_string = false;
    char quote = 0;
    for (uint32_t i = 0; text[i];)
    {
        const char ch = text[i];
        if (ch == '\n')
        {
            first_word = true;
            expression = target = in_string = false;
            ++i;
            continue;
        }
        const uint32_t variable_end = ch == '$' ? draft_variable(text, styles, i) : i;
        if (variable_end != i)
        {
            i = variable_end;
            first_word = false;
        }
        else if (in_string)
        {
            if (ch == '\\' && text[i + 1u] && text[i + 1u] != '\n')
            {
                styles[i++] = 3u;
                styles[i++] = 3u;
            }
            else
            {
                styles[i++] = 2u;
                if (ch == quote) in_string = false;
            }
        }
        else if (ch == '#')
            while (text[i] && text[i] != '\n') styles[i++] = 5u;
        else if (ch == '"' || ch == '\'')
        {
            quote = ch;
            in_string = true;
            styles[i++] = 2u;
            first_word = false;
        }
        else if (first_word && ch == ':')
        {
            styles[i++] = 4u;
            while (sac_identifier(text[i])) styles[i++] = 4u;
            first_word = false;
        }
        else if (sac_identifier(ch))
        {
            const uint32_t start = i++;
            while (sac_identifier(text[i])) ++i;
            const bool qualified = first_word && text[i] == ':';
            if (qualified)
            {
                ++i;
                while (sac_identifier(text[i]) || text[i] == '-') ++i;
            }
            const uint32_t length = i - start;
            const char *word = text + start;
            if (first_word)
            {
                expression = qualified || sac_keyword_token(word, length);
                if (expression || sac_edit_token_equals(word, length, "run") ||
                    sac_edit_token_equals(word, length, "status") || sac_edit_token_equals(word, length, "quit"))
                    memset(styles + start, 1, length);
                target = sac_keyword_assigns_first_arg(word, length) ||
                    sac_edit_token_equals(word, length, "gui:window") ||
                    sac_edit_token_equals(word, length, "gui:label") ||
                    sac_edit_token_equals(word, length, "gui:button") ||
                    sac_edit_token_equals(word, length, "gui:entry") ||
                    sac_edit_token_equals(word, length, "gui:radio") ||
                    sac_edit_token_equals(word, length, "gui:check") ||
                    sac_edit_token_equals(word, length, "gui:rect") ||
                    sac_edit_token_equals(word, length, "gui:circle") ||
                    sac_edit_token_equals(word, length, "gui:image") ||
                    sac_edit_token_equals(word, length, "gui:screen") ||
                    sac_edit_token_equals(word, length, "gui:define-style");
            }
            else if (target)
            {
                memset(styles + start, 4, length);
                target = false;
            }
            else if (expression && ch >= '0' && ch <= '9')
                memset(styles + start, 3, length);
            else if (expression && (sac_edit_token_equals(word, length, "as") ||
                     sac_edit_token_equals(word, length, "true") ||
                     sac_edit_token_equals(word, length, "false") || sac_edit_token_equals(word, length, "void")))
                memset(styles + start, 1, length);
            first_word = false;
        }
        else
        {
            if (strchr("=<>!&|(){}[];", ch) || (expression && strchr("+-*/", ch))) styles[i] = 3u;
            if (!inline_space(ch)) first_word = false;
            ++i;
        }
    }
}

static void style_shell_variables(const char *text, uint8_t *styles)
{
    for (uint32_t i = 0; text[i]; ++i)
    {
        if (text[i] != '$') continue;
        if (text[i + 1u] == '$') { ++i; continue; }
        const uint32_t end = draft_variable(text, styles, i);
        if (end != i) i = end - 1u;
    }
}

static void style_prompt_draft(const char *text, uint8_t *styles)
{
    char line[DIHOS_SHELL_LINE_CAP];
    for (uint32_t start = 0; text[start];)
    {
        const uint32_t end = draft_end(text, start);
        const uint32_t length = end - start;
        if (length < sizeof(line))
        {
            memcpy(line, text + start, length);
            line[length] = 0;
            if (dihos_script_is_statement(line))
                style_sac_input(line, styles + start);
            else
            {
                style_shell_input(line, styles + start, true);
                style_shell_variables(line, styles + start);
            }
        }
        if (!text[end]) break;
        start = end + 1u;
    }
}

static int terminal_edit_request(const dihos_shell_session *session, uint32_t op, sacx_terminal_edit &edit)
{
    if (op == SACX_TERMINAL_COPY_TEXT)
        return edit.text && edit.length && edit.length < 16384u &&
            kclipboard_set_text(edit.text, edit.length) == edit.length ? 0 : -1;
    if (!edit.output || !edit.capacity) return -1;
    if (op == SACX_TERMINAL_PASTE_TEXT)
    {
        if (kclipboard_length() >= edit.capacity) return -1;
        return (int)kclipboard_copy_text(edit.output, edit.capacity);
    }
    if (!edit.text) return -1;
    char line[DIHOS_SHELL_LINE_CAP];
    if (op == SACX_TERMINAL_SAC_STYLE)
    {
        if (edit.length >= sizeof(line) || edit.length > edit.capacity) return -1;
        memcpy(line, edit.text, edit.length);
        line[edit.length] = 0;
        memset(edit.output, 0, edit.length);
        style_prompt_draft(line, reinterpret_cast<uint8_t *>(edit.output));
        return 0;
    }
    if (!edit.prefix || edit.length > SACX_TERMINAL_FILE_CAP || edit.text[edit.length] ||
        strlen(edit.prefix) >= sizeof(line)) return -1;
    char directory[DIHOS_PATH_CAP];
    const char *cwd = session->cwd;
    if (edit.path && edit.path[0] &&
        (!dihos_path_raw_to_friendly(edit.path, directory, sizeof(directory)) ||
         !dihos_path_resolve_friendly(cwd, edit.path, directory, sizeof(directory))))
    {
        size_t len = strlen(directory);
        while (len > 1u && directory[len - 1u] != '/') --len;
        directory[len > 1u ? len - 1u : len] = 0;
        cwd = directory;
    }
    edit.output[0] = 0;
    const char *prefix = edit.prefix;
    while (*prefix == ' ' || *prefix == '\t') ++prefix;
    if (dihos_script_complete_imports(cwd, edit.text, prefix, edit.output, edit.capacity) ||
        dihos_shell_complete_arguments_at(session, cwd, DIHOS_MODE_NONE, prefix, edit.output, edit.capacity))
        return (int)strlen(edit.output);
    if (!dihos_shell_mode_complete(DIHOS_MODE_SAC, prefix, line, sizeof(line))) return 0;
    const char *suffix = line + strlen(prefix);
    const size_t len = strlen(suffix);
    if (len >= edit.capacity) return 0;
    memcpy(edit.output, suffix, len + 1u);
    return (int)len;
}

void Terminal::OpenInlineDraft(const char *text, bool wait_for_enter)
{
    if (!EnsurePromptScript()) return;
    if (text)
    {
        sac->draft[0] = 0;
        sac->draft_length = sac->draft_caret = sac->draft_anchor = 0;
        ReplaceDraft(0, 0, text, (uint32_t)strlen(text));
        sac->journal.Reset();
        sac->draft_top = sac->draft_left = 0;
    }
    sac->draft_goal = UINT32_MAX;
    sac->draft_blink = dihos_time_monotonic_ms();
    sac->editing = true;
    sac->wait_enter_release = wait_for_enter;
    app_event_head = app_event_count = app_repeat_key = 0u;
    if (input_box.idx >= 0) ktextbox_clear(input_box);
    ScrollToBottom();
    RefreshVisibleLines();
}

void Terminal::ReplaceDraft(uint32_t first, uint32_t last, const char *text, uint32_t length)
{
    argument_completion.valid = false;
    sac->fold = {};
    sac->signature[0] = 0;
    sac->journal.Replace(sac->Buffer(), first, last, text, length);
}

int Terminal::InlineRows() const
{
    if (!sac || !sac->editing) return 0;
    int rows = 1;
    for (uint32_t i = 0; i < sac->draft_length; ++i)
        if (sac->draft[i] == '\n') ++rows;
    rows -= (int)sac->fold.hidden;
    const int available = VisibleLineCapacity();
    const int limit = available > 1 ? available - 1 : 1;
    return rows < limit ? rows : limit;
}

void Terminal::CompleteDraftLine(uint32_t start, uint32_t end, char *suffix, uint32_t capacity) const
{
    char line[DIHOS_MODE_HISTORY_LINE_CAP];
    if (end - start >= sizeof(line)) return;
    memcpy(line, sac->draft + start, end - start);
    line[end - start] = 0;
    uint8_t styles[sizeof(line)] = {};
    const char *prefix = style_shell_input(line, styles, true);
    CompleteMainInput(line, prefix, suffix, capacity);
    // A completed command may suggest only a separator. Leave Tab available for indentation.
    if (capacity && suffix[0] == ' ' && !suffix[1]) suffix[0] = 0;
}

void Terminal::DrawInlineEditor(int slot, int rows)
{
    static const char *const tags[] = {
        KTEXT_INLINE_COLOR_RESET, KTEXT_INLINE_COLOR("82DCCC"), KTEXT_INLINE_COLOR("C4A8F0"),
        KTEXT_INLINE_COLOR("E6C484"), KTEXT_INLINE_COLOR("8DBAF3"), KTEXT_INLINE_COLOR("84909D")
    };
    uint8_t *const styles = sac->draft_styles;
    memset(styles, 0, sac->draft_length);
    style_prompt_draft(sac->draft, styles);
    const char *const draft = sac->draft;
    const uint32_t caret = sac->draft_caret;
    const uint32_t anchor = sac->draft_anchor;
    const uint32_t first = caret < anchor ? caret : anchor;
    const uint32_t last = caret > anchor ? caret : anchor;
    const uint32_t caret_line_start = draft_start(draft, caret);
    int caret_row = 0;
    for (uint32_t i = 0; i < caret_line_start; ++i)
        if (draft[i] == '\n') ++caret_row;
    const auto &fold = sac->fold;
    if (caret_line_start > fold.close) caret_row -= (int)fold.hidden;
    int max_top = caret_row + 1 - rows;
    for (uint32_t i = draft_end(draft, fold.Last(caret_line_start)); draft[i] && max_top < sac->draft_top; ++i)
        if (draft[i] == '\n') ++max_top;
    if (max_top < 0) max_top = 0;
    if (sac->draft_top > max_top) sac->draft_top = max_top;
    if (caret_row < sac->draft_top) sac->draft_top = caret_row;
    if (caret_row >= sac->draft_top + rows) sac->draft_top = caret_row - rows + 1;
    const int caret_column = (int)draft_column(draft, caret_line_start, caret);
    const int columns = GridColumns();
    const char *prompt = GridPrompt(InputPrompt());
    const int prompt_width = (int)strlen(prompt);
    const int gutter = columns > prompt_width + 8 ? prompt_width + 7 : 0;
    const int width = GridColumns() - gutter;
    const int step = (int)ktext_measure_line_px(font_ptr, "M", scale, 1) + 1;
    if (caret_column < sac->draft_left) sac->draft_left = caret_column;
    if (caret_column >= sac->draft_left + width) sac->draft_left = caret_column - width + 1;

    if (draft_cursor.idx < 0)
    {
        draft_cursor = kgfx_obj_add_rect(content_x, content_y, 1, line_height_px, 2, rgb(160, 232, 221), 0);
        kgfx_obj_set_parent(draft_cursor, kwindow_root(window));
        kgfx_obj_set_clip_to_parent(draft_cursor, 1);
    }
    if (auto *cursor = kgfx_obj_ref(draft_cursor))
    {
        cursor->u.rect.x = content_x + (gutter + caret_column - sac->draft_left) * step;
        cursor->u.rect.y = content_y + (slot + caret_row - sac->draft_top) * line_height_px;
        cursor->u.rect.h = line_height_px;
        cursor->visible = active && kwindow_focused(window) &&
                          ktext_caret_phase(dihos_time_monotonic_ms(), sac->draft_blink) == 0u;
    }

    uint32_t byte = 0u;
    for (int row = 0; row < sac->draft_top; ++row) byte = draft_end(draft, fold.Last(byte)) + 1u;
    for (int i = 0; i < rows; ++i)
    {
        const int index = slot + i;
        if (!EnsureVisibleHandle(index)) break;
        kgfx_obj *obj = kgfx_obj_ref(visible_handles[index]);
        if (!obj || obj->kind != KGFX_OBJ_TEXT) break;
        const int number = sac->draft_top + i + 1 + (byte > fold.close ? (int)fold.hidden : 0);
        const uint32_t end = draft_end(draft, byte);
        const char *issue = sac_line_issue(draft + byte, end - byte);
        const bool hint = byte == caret_line_start && sac->signature[0];
        const bool folded = fold.hidden && byte == fold.start;
        ksb out;
        ksb_init(&out, visible_text[index], sizeof(visible_text[index]));
        if (gutter)
        {
            ksb_puts(&out, number == 1 ? tags[1] : tags[5]);
            if (number == 1) ksb_puts(&out, prompt);
            else for (int j = 0; j < prompt_width; ++j) ksb_putc(&out, ' ');
            ksb_puts(&out, issue ? KTEXT_INLINE_COLOR("FF968E") : tags[5]);
            int place = 10000;
            int padding = 0;
            while (place > number) { place /= 10; ++padding; }
            for (; place; place /= 10) ksb_putc(&out, (char)('0' + (number / place) % 10));
            for (; padding; --padding) ksb_putc(&out, ' ');
            ksb_puts(&out, "  ");
            ksb_puts(&out, tags[0]);
        }
        uint8_t previous = 0u;
        int column = 0;
        const int right = sac->draft_left + width;
        int selection_start = -1, selection_end = 0;
        for (uint32_t p = byte; p <= end && column < right; ++column)
        {
            const char ch = draft[p];
            if (column >= sac->draft_left)
            {
                if (p >= first && p < last)
                {
                    if (selection_start < 0) selection_start = column;
                    selection_end = column + 1;
                }
                if (p < end)
                {
                    if (previous != styles[p])
                    {
                        previous = styles[p];
                        ksb_puts(&out, tags[previous]);
                    }
                    ksb_putc(&out, ch >= ' ' && ch <= '~' ? ch : ch == '\t' ? ' ' : '?');
                }
                else if (folded || issue || hint)
                {
                    ksb_puts(&out, issue ? KTEXT_INLINE_COLOR("FF968E") : tags[5]);
                    const char *note = folded ? " [+]" : hint ? sac->signature : issue;
                    if (!folded) { ksb_putc(&out, ' '); ++column; }
                    for (int j = 0; note[j] && column + j < right; ++j) ksb_putc(&out, note[j]);
                }
                else if (p == caret && first == last)
                {
                    char suffix[64] = {};
                    CompleteDraftLine(byte, end, suffix, sizeof(suffix));
                    if (suffix[0])
                    {
                        ksb_puts(&out, tags[5]);
                        for (int j = 0; suffix[j] && column + j < right; ++j) ksb_putc(&out, suffix[j]);
                    }
                }
            }
            if (p == end) break;
            p = draft_next(draft, p);
        }
        if (selection_start >= 0)
        {
            const int x0 = content_x + (gutter + selection_start - sac->draft_left) * step;
            const int y0 = content_y + index * line_height_px;
            const int w = (selection_end - selection_start) * step;
            const kcolor color = rgb(51, 74, 104);
            if (row_backgrounds[index].idx < 0)
            {
                row_backgrounds[index] = kgfx_obj_add_rect(x0, y0, w, line_height_px, 0, color, 0);
                kgfx_obj_set_parent(row_backgrounds[index], kwindow_root(window));
                kgfx_obj_set_clip_to_parent(row_backgrounds[index], 1);
            }
            if (auto *selection = kgfx_obj_ref(row_backgrounds[index]))
            {
                selection->fill = color;
                selection->u.rect.x = x0;
                selection->u.rect.y = y0;
                selection->u.rect.w = w;
                selection->u.rect.h = line_height_px;
                selection->visible = active;
            }
        }
        byte = draft_end(draft, fold.Last(byte)) + 1u;
        obj->u.text.font = font_ptr;
        obj->u.text.text = visible_text[index];
        obj->u.text.x = content_x;
        obj->u.text.y = content_y + index * line_height_px;
        obj->u.text.scale = scale;
        obj->u.text.char_spacing = 1;
        obj->u.text.line_spacing = 0;
        obj->u.text.align = KTEXT_ALIGN_LEFT;
        obj->fill = white;
        obj->alpha = 255;
        obj->visible = active ? 1u : 0u;
        obj->clip_to_parent = 1;
    }
}

static int draft_word_class(char ch)
{
    if (inline_space(ch)) return 0;
    return sac_identifier(ch) || (uint8_t)ch >= 128u ? 1 : 2;
}

static uint32_t draft_word_left(const char *text, uint32_t caret)
{
    while (caret && inline_space(text[draft_previous(text, caret)])) caret = draft_previous(text, caret);
    if (!caret) return caret;
    const int word = draft_word_class(text[draft_previous(text, caret)]);
    while (caret && draft_word_class(text[draft_previous(text, caret)]) == word)
        caret = draft_previous(text, caret);
    return caret;
}

static uint32_t draft_word_right(const char *text, uint32_t caret)
{
    if (text[caret] && !inline_space(text[caret]))
    {
        const int word = draft_word_class(text[caret]);
        while (text[caret] && draft_word_class(text[caret]) == word) caret = draft_next(text, caret);
    }
    while (inline_space(text[caret])) caret = draft_next(text, caret);
    return caret;
}

static uint32_t normalize_draft_paste(char *text, uint32_t size, uint32_t room)
{
    uint32_t compact = 0, length = 0;
    for (uint32_t i = 0; i < size; ++i)
    {
        const char ch = text[i];
        if (ch == '\r' && i + 1u < size && text[i + 1u] == '\n') continue;
        text[compact++] = ch == '\r' ? '\n' : ch;
        length += ch == '\t' ? 4u : 1u;
    }
    if (length >= room) return 0;
    uint32_t write = length;
    while (compact)
    {
        const char ch = text[--compact];
        if (ch == '\t')
            for (unsigned j = 0; j < 4u; ++j) text[--write] = ' ';
        else text[--write] = ch;
    }
    return length;
}

void Terminal::PasteDraft(uint32_t first, uint32_t last)
{
    char *const paste = sac->draft_scratch;
    const uint32_t size = kclipboard_copy_text(paste, sizeof(sac->draft_scratch));
    if (!size) return;
    const uint32_t room = sizeof(sac->draft) - (sac->draft_length - (last - first));
    const uint32_t length = normalize_draft_paste(paste, size, room);
    if (length) ReplaceDraft(first, last, paste, length);
    else Warn("The pasted text is too large for this SAC draft.");
}

uint32_t Terminal::PasteIntoSacPrompt(const char *text, uint32_t first, uint32_t last)
{
    if (InputMode() != DIHOS_MODE_NONE || script_active || sacx_active || (sac && sac->editing)) return 0;
    char scan[256];
    const uint32_t available = kclipboard_length();
    if (available >= sizeof(scan) && !EnsurePromptScript()) return available;
    if (!sac)
    {
        kclipboard_copy_text(scan, sizeof(scan));
        if (!strchr(scan, '\n') && !strchr(scan, '\r')) return 0;
        if (!EnsurePromptScript()) return available;
    }
    char *const paste = sac->draft_scratch;
    const uint32_t size = kclipboard_copy_text(paste, sizeof(sac->draft_scratch));
    if (!strchr(paste, '\n') && !strchr(paste, '\r')) return 0;
    const uint32_t original_length = (uint32_t)strlen(text);
    const uint32_t room = sizeof(sac->draft) - (original_length - (last - first));
    const uint32_t length = normalize_draft_paste(paste, size, room);
    if (!length)
    {
        Warn("The pasted text is too large for this SAC draft.");
        return size;
    }
    memcpy(sac->draft, text, original_length + 1u);
    sac->draft_length = original_length;
    sac->draft_anchor = first;
    sac->draft_caret = last;
    sac->journal.Reset();
    ReplaceDraft(first, last, paste, length);
    sac->draft_top = sac->draft_left = 0;
    OpenInlineDraft(nullptr, false);
    return size;
}

void Terminal::IndentDraft(uint32_t first, uint32_t last, bool unindent)
{
    const char *const text = sac->draft;
    uint32_t start = draft_start(text, first);
    uint32_t end = last > first && text[last - 1u] == '\n' ? last - 1u : draft_end(text, last);
    if (first == last && unindent)
    {
        end = start;
        while (end - start < 4u && text[end] == ' ') ++end;
        if (start == end) return;
        const uint32_t caret = first - (first < end ? first - start : end - start);
        ReplaceDraft(start, end, nullptr, 0);
        sac->draft_anchor = sac->draft_caret = caret;
        sac->journal.RememberEditSelection(sac->draft_caret, sac->draft_anchor);
        return;
    }

    const bool reversed = sac->draft_anchor > sac->draft_caret;
    char *const output = sac->draft_scratch;
    uint32_t used = 0;
    for (uint32_t i = start; i <= end;)
    {
        if (unindent)
        {
            uint32_t spaces = 0;
            while (i < end && spaces < 4u && text[i] == ' ') { ++i; ++spaces; }
        }
        else
        {
            if (used + 4u >= sizeof(sac->draft_scratch)) return;
            memset(output + used, ' ', 4u);
            used += 4u;
        }
        const uint32_t stop = draft_end(text, i);
        const uint32_t size = stop - i + (stop < end ? 1u : 0u);
        if (size >= sizeof(sac->draft_scratch) - used) return;
        memcpy(output + used, text + i, size);
        used += size;
        if (stop >= end) break;
        i = stop + 1u;
    }
    if (used >= sizeof(sac->draft) - (sac->draft_length - (end - start))) return;
    ReplaceDraft(start, end, output, used);
    sac->draft_anchor = reversed ? start + used : start;
    sac->draft_caret = reversed ? start : start + used;
    sac->journal.RememberEditSelection(sac->draft_caret, sac->draft_anchor);
}

void Terminal::InsertDraftNewline(uint32_t first, uint32_t last)
{
    const char *const draft = sac->draft;
    const uint32_t start = draft_start(draft, first);
    uint32_t word = start;
    while (word < first && draft[word] == ' ') ++word;
    uint32_t end = word;
    while (end < first && sac_identifier(draft[end])) ++end;
    const bool block = sac_edit_opens_block(draft + word, end - word);
    const bool indent = sac_pipe_indent(draft, start, first) || block || sac_edit_token_equals(draft + word, end - word, "else");
    const uint32_t spaces = word - start;
    const uint32_t body = 1u + spaces + (indent ? 4u : 0u);
    const bool close = block && last == sac->draft_length;
    const uint32_t size = body + (close ? spaces + 4u : 0u);
    if (size >= sizeof(sac->draft) - (sac->draft_length - (last - first))) return;
    char *const insert = sac->draft_scratch;
    insert[0] = '\n';
    memset(insert + 1u, ' ', body - 1u);
    if (close)
    {
        insert[body] = '\n';
        memset(insert + body + 1u, ' ', spaces);
        memcpy(insert + body + 1u + spaces, "end", 3u);
    }
    ReplaceDraft(first, last, insert, size);
    sac->draft_caret = sac->draft_anchor = first + body;
    sac->journal.RememberEditSelection(sac->draft_caret, sac->draft_anchor);
}

void Terminal::UpdateInlineEditor()
{
    if (sac->wait_enter_release)
    {
        if (kinput_key_down(KEY_ENTER) || kinput_key_down(KEY_KP_ENTER)) return;
        sac->wait_enter_release = false;
    }
    UpdateAppKeys();
    bool redraw = false;
    while (app_event_count)
    {
        const sacx_terminal_event key = app_events[app_event_head];
        app_event_head = (app_event_head + 1u) % APP_EVENT_CAP;
        --app_event_count;
        if (key.type != SACX_TERMINAL_KEY_DOWN && key.type != SACX_TERMINAL_KEY_REPEAT)
            continue;
        sac->signature[0] = 0;
        const bool enter = key.usage == KEY_ENTER || key.usage == KEY_KP_ENTER;
        if (key.usage == KEY_ESCAPE)
        {
            sac->editing = false;
            break;
        }
        if (enter && (key.modifiers & SACX_TERMINAL_CTRL))
        {
            if (key.type != SACX_TERMINAL_KEY_DOWN || !sac->draft_length) continue;
            if (++last_result == 0u) ++last_result;
            current_result = last_result;
            const char *prompt = GridPrompt(InputPrompt());
            if (!StartPromptScript(sac->draft))
            {
                argument_completion.valid = false;
                RememberModeLine(sac->draft, strchr(sac->draft, '\n') ||
                                             sac->draft_length >= DIHOS_MODE_HISTORY_LINE_CAP);
                const char *preview = ActiveModeHistory()->count ? HistoryEntry(ActiveModeHistory()->count - 1u) : nullptr;
                if (preview && !dihos_history_sensitive(sac->draft)) dihos_shell_remember(&shell, preview);
                sac->editing = false;
                PrintInputEcho(prompt, sac->draft, true);
                line_open = 0;
                sac->draft_length = sac->draft_caret = sac->draft_anchor = 0u;
                sac->fold = {};
                sac->draft[0] = 0;
                sac->journal.Reset();
            }
            current_result = 0u;
            redraw = true;
            break;
        }

        const bool shift = (key.modifiers & SACX_TERMINAL_SHIFT) != 0;
        const bool ctrl = (key.modifiers & SACX_TERMINAL_CTRL) != 0;
        uint32_t &caret = sac->draft_caret;
        uint32_t &anchor = sac->draft_anchor;
        const uint32_t length = sac->draft_length;
        const char *const draft = sac->draft;
        uint32_t first = caret < anchor ? caret : anchor;
        uint32_t last = caret > anchor ? caret : anchor;
        const bool selected = first != last;
        const uint32_t start = draft_start(draft, caret);
        const uint32_t end = draft_end(draft, caret);
        const bool vertical = key.usage == KEY_UP || key.usage == KEY_DOWN;
        if (!vertical) sac->draft_goal = UINT32_MAX;

        if (key.usage == KEY_F6)
        {
            sac->fold.Toggle(draft, length, start);
            anchor = caret;
            sac->draft_top = 0;
        }
        else if (key.usage == KEY_LEFT || key.usage == KEY_RIGHT || vertical ||
            key.usage == KEY_HOME || key.usage == KEY_END)
        {
            if (shift) sac->fold = {};
            if (key.usage == KEY_LEFT)
                caret = selected && !shift && !ctrl ? first : ctrl ? draft_word_left(draft, caret) : draft_previous(draft, caret);
            else if (key.usage == KEY_RIGHT)
                caret = selected && !shift && !ctrl ? last : ctrl ? draft_word_right(draft, caret) : draft_next(draft, caret);
            else if (key.usage == KEY_HOME) caret = ctrl ? 0u : start;
            else if (key.usage == KEY_END) caret = ctrl ? length : end;
            else
            {
                if (sac->draft_goal == UINT32_MAX)
                    sac->draft_goal = draft_column(draft, start, caret);
                const bool up = key.usage == KEY_UP;
                const uint32_t bottom = draft_end(draft, sac->fold.Last(start));
                if ((up && start) || (!up && bottom < length))
                {
                    caret = up ? sac->fold.First(draft_start(draft, start - 1u)) : bottom + 1u;
                    const uint32_t stop = draft_end(draft, caret);
                    for (uint32_t col = 0; col < sac->draft_goal && caret < stop; ++col)
                        caret = draft_next(draft, caret);
                }
                else if (shift) caret = up ? 0u : length;
            }
            if (sac->fold.hidden && caret > draft_end(draft, sac->fold.start) &&
                caret <= draft_end(draft, sac->fold.close)) sac->fold = {};
            if (!shift) anchor = caret;
        }
        else if (ctrl && (key.usage == KEY_Z || key.usage == KEY_Y))
        {
            sac->fold = {};
            sac->journal.ReplayEdit(sac->Buffer(), key.usage == KEY_Y || shift);
            argument_completion.valid = false;
        }
        else if (key.usage == KEY_F2 && !selected && caret == end)
        {
            if (!sac_local_signature(draft, length, start, sac->signature, sizeof(sac->signature)) &&
                !OpenPicker(false, nullptr, Browse::Commands)) return;
        }
        else if (ctrl && key.usage == KEY_R)
        {
            if (OpenPicker(true, nullptr) == 0) return;
        }
        else if (ctrl && key.usage == KEY_A)
        {
            sac->fold = {};
            anchor = 0u;
            caret = length;
        }
        else if (ctrl && (key.usage == KEY_C || key.usage == KEY_X))
        {
            if (selected && kclipboard_set_text(draft + first, last - first) == last - first &&
                key.usage == KEY_X) ReplaceDraft(first, last, nullptr, 0);
        }
        else if (ctrl && key.usage == KEY_V)
            PasteDraft(first, last);
        else if (key.usage == KEY_BACKSPACE || key.usage == KEY_DELETE)
        {
            if (!selected && key.usage == KEY_BACKSPACE)
            {
                first = ctrl ? draft_word_left(draft, caret) : draft_previous(draft, caret);
                if (!ctrl && caret > start && sac_edit_pair(draft[first]) == draft[caret] && draft[caret])
                    last = draft_next(draft, caret);
                else if (!ctrl && caret > start && draft[first] == ' ')
                {
                    uint32_t i = start;
                    while (i < caret && draft[i] == ' ') ++i;
                    if (i == caret) first = start + ((caret - start - 1u) / 4u) * 4u;
                }
            }
            else if (!selected && shift)
            {
                if (inline_space(draft[first]))
                    while (inline_space(draft[first])) first = draft_next(draft, first);
                else if (draft[first])
                {
                    const int word = draft_word_class(draft[first]);
                    while (first && draft_word_class(draft[draft_previous(draft, first)]) == word)
                        first = draft_previous(draft, first);
                }
                last = first;
                const int word = draft_word_class(draft[last]);
                while (draft[last] && draft_word_class(draft[last]) == word) last = draft_next(draft, last);
            }
            else if (!selected)
                last = ctrl ? draft_word_right(draft, caret) : draft_next(draft, caret);
            if (first != last) ReplaceDraft(first, last, nullptr, 0);
        }
        else if ((key.usage == KEY_TAB && !ctrl) || (ctrl && key.usage == KEY_SPACE && !shift))
        {
            const bool tab = key.usage == KEY_TAB;
            if (tab && (shift || selected))
            {
                IndentDraft(first, last, shift);
            }
            else if (!selected)
            {
                char suffix[64] = {};
                if (caret == end) CompleteDraftLine(start, end, suffix, sizeof(suffix));
                if (suffix[0]) ReplaceDraft(caret, caret, suffix, (uint32_t)strlen(suffix));
                else if (tab) ReplaceDraft(caret, caret, "    ", 4u - draft_column(draft, start, caret) % 4u);
            }
        }
        else if (enter)
            InsertDraftNewline(first, last);
        else if (key.text >= ' ')
        {
            const char ch = (char)key.text;
            const char close = sac_edit_pair(ch);
            uint32_t escape = first;
            while (escape > start && draft[escape - 1u] == '\\') --escape;
            const bool escaped = (ch == '"' || ch == '\'') && (first - escape) % 2u;
            if (!escaped && !selected && draft[caret] == ch && strchr(")]}\"'", ch))
                anchor = ++caret;
            else if (!escaped && close && (selected || !draft[caret] || inline_space(draft[caret]) ||
                                            strchr(")]},;", draft[caret])))
            {
                const uint32_t size = last - first;
                if (length + 2u < sizeof(sac->draft))
                {
                    char *const pair = sac->draft_scratch;
                    pair[0] = ch;
                    memcpy(pair + 1u, draft + first, size);
                    pair[size + 1u] = close;
                    ReplaceDraft(first, last, pair, size + 2u);
                    caret = first + size + 1u;
                    anchor = first + 1u;
                    sac->journal.RememberEditSelection(sac->draft_caret, sac->draft_anchor);
                }
            }
            else ReplaceDraft(first, last, &ch, 1u);
        }
        sac->draft_blink = dihos_time_monotonic_ms();
        redraw = true;
    }
    if (!sac->editing)
    {
        app_event_head = app_event_count = app_repeat_key = 0u;
        RefreshVisibleLines();
    }
    else if (redraw || (!argument_completion.valid && argument_completion.ready_at &&
                        kwindow_focused(window) && sac->draft_anchor == sac->draft_caret &&
                        draft_end(sac->draft, sac->draft_caret) == sac->draft_caret &&
                        dihos_time_monotonic_ms() >= argument_completion.ready_at))
    {
        if (!redraw) argument_completion.ready_at = 0;
        RefreshVisibleLines();
    }
    else if (auto *cursor = kgfx_obj_ref(draft_cursor))
        cursor->visible = active && kwindow_focused(window) &&
                          ktext_caret_phase(dihos_time_monotonic_ms(), sac->draft_blink) == 0u;
}
