uint32_t WordLeft(uint32_t offset)
{
    while (offset && EditorSpace(Previous(offset))) offset = Previous(offset);
    while (offset && !EditorSpace(Previous(offset))) offset = Previous(offset);
    return offset;
}

uint32_t WordRight(uint32_t offset)
{
    while (offset < bytes && !EditorSpace(offset)) offset = Next(offset);
    while (offset < bytes && EditorSpace(offset)) offset = Next(offset);
    return offset;
}

void ClipboardKey(uint8_t usage)
{
    sacx_terminal_edit edit{};
    if (usage != SACX_KEY_V)
    {
        const uint32_t first = SelectionStart(), last = SelectionEnd();
        if (first == last) return;
        edit.text = data + first;
        edit.length = last - first;
        if (EditIO(SACX_TERMINAL_COPY_TEXT, edit))
            Copy(status, sizeof(status), "Could not copy selection (clipboard text limit is 16 KiB).");
        else if (usage == SACX_KEY_X)
            Erase(first, last);
        return;
    }
    edit.output = clipboard;
    edit.capacity = sizeof(clipboard);
    const int amount = EditIO(SACX_TERMINAL_PASTE_TEXT, edit);
    if (amount <= 0 || (uint32_t)amount >= sizeof(clipboard)) return;
    uint32_t n = 0;
    for (uint32_t i = 0; i < (uint32_t)amount; ++i)
    {
        const char ch = clipboard[i];
        if (ch == '\r' || ch == '\n')
        {
            if (ch == '\r' && i + 1u < (uint32_t)amount && clipboard[i + 1u] == '\n') ++i;
            if (crlf) paste[n++] = '\r';
            paste[n++] = '\n';
        }
        else if (ch == '\t' || ((uint8_t)ch >= 32u && ch != 127))
            paste[n++] = ch;
    }
    if (n) Insert(paste, n);
}

bool Complete()
{
    suggestion[0] = 0;
    if (anchor != caret || caret != LineEnd(caret)) return false;
    const uint32_t start = LineStart(caret), n = caret - start;
    char prefix[2048];
    if (!n || n >= sizeof(prefix)) return false;
    memcpy(prefix, data + start, n);
    prefix[n] = 0;
    sacx_terminal_edit edit{};
    edit.text = data;
    edit.length = bytes;
    edit.output = suggestion;
    edit.capacity = sizeof(suggestion);
    edit.prefix = prefix;
    edit.path = path;
    const int amount = EditIO(SACX_TERMINAL_SAC_COMPLETE, edit);
    if (amount <= 0 || (uint32_t)amount >= sizeof(suggestion) || (amount == 1 && suggestion[0] == ' '))
    {
        suggestion[0] = 0;
        return false;
    }
    suggestion[amount] = 0;
    return true;
}

uint32_t FirstWord(uint32_t start, uint32_t limit)
{
    while (start < limit && (data[start] == ' ' || data[start] == '\t')) ++start;
    return start;
}

void Enter(bool sac)
{
    const uint32_t first = SelectionStart(), last = SelectionEnd();
    const uint32_t start = LineStart(first);
    const uint32_t word = FirstWord(start, first);
    uint32_t end = word;
    while (end < first && !EditorSpace(end)) end = Next(end);
    const bool complete_line = first == LineEnd(first);
    const bool block = sac && complete_line && sac_edit_opens_block(data + word, end - word);
    const bool branch = sac && complete_line && sac_edit_token_equals(data + word, end - word, "else");
    const uint32_t indent = sac ? Column(start, word) : 0u;
    // Only add a closing statement at the end of the document.
    const bool close = block && first == last && last == bytes;
    const uint32_t newline = crlf ? 2u : 1u;
    const bool pipeline = sac && sac_pipe_indent(data, start, first);
    const uint32_t body = newline + indent + (block || branch || pipeline ? 4u : 0u);
    const uint32_t size = body + (close ? newline + indent + 3u : 0u);
    if (size > sizeof(paste))
    {
        Copy(status, sizeof(status), "Indentation is too long.");
        return;
    }
    memcpy(paste, crlf ? "\r\n" : "\n", newline);
    memset(paste + newline, ' ', body - newline);
    if (close)
    {
        memcpy(paste + body, crlf ? "\r\n" : "\n", newline);
        memset(paste + body + newline, ' ', indent);
        memcpy(paste + body + newline + indent, "end", 3u);
    }
    if (Insert(paste, size))
    {
        caret = anchor = first + body;
        RememberEditSelection();
    }
}

void Outdent()
{
    const uint32_t start = LineStart(SelectionStart());
    if (start == bytes) return;
    uint32_t end = start;
    if (data[end] == '\t') ++end;
    else while (end < bytes && end - start < 4u && data[end] == ' ') ++end;
    if (end == start) return;
    const uint32_t old_caret = caret, old_anchor = anchor;
    Erase(start, end);
    caret = old_caret < end ? start : old_caret - (end - start);
    anchor = old_anchor < end ? start : old_anchor - (end - start);
    RememberEditSelection();
}

void Type(char ch, bool sac)
{
    const uint32_t first = SelectionStart(), last = SelectionEnd();
    const char close = sac ? sac_edit_pair(ch) : 0;
    const bool quote = ch == '"' || ch == '\'';
    bool escaped = false;
    if (quote)
        for (uint32_t i = first; i && data[i - 1u] == '\\'; --i) escaped = !escaped;
    if (sac && first == last && caret < bytes && data[caret] == ch && !escaped &&
        (quote || ch == ')' || ch == ']' || ch == '}'))
    {
        caret = anchor = Next(caret);
        return;
    }
    bool comment = false;
    char in_quote = 0;
    if (close && !escaped)
        for (uint32_t i = LineStart(first); i < first; i = Next(i))
        {
            if (in_quote && data[i] == '\\' && Next(i) < first) i = Next(i);
            else if (in_quote && data[i] == in_quote) in_quote = 0;
            else if (!in_quote && (data[i] == '"' || data[i] == '\'')) in_quote = data[i];
            else if (!in_quote && data[i] == '#') { comment = true; break; }
        }
    if (!close || escaped || comment || in_quote)
    {
        Insert(&ch, 1u);
        return;
    }
    if (cap - bytes < 2u)
    {
        Copy(status, sizeof(status), "Document limit reached.");
        return;
    }
    const uint32_t length = last - first;
    paste[0] = ch;
    memcpy(paste + 1u, data + first, length);
    paste[length + 1u] = close;
    if (Replace(first, last, paste, length + 2u))
    {
        anchor = first + 1u;
        caret = last + 1u;
        RememberEditSelection();
    }
}
