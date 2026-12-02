#include "sacx_api.h"
#include "../../../../kernel/include/shell/sac_edit.h"

extern "C" void *memset(void *dst, int value, size_t count)
{
    volatile unsigned char *bytes = static_cast<unsigned char *>(dst);
    for (size_t i = 0; i < count; ++i) bytes[i] = (unsigned char)value;
    return dst;
}

extern "C" void *memcpy(void *dst, const void *src, size_t count)
{
    volatile unsigned char *out = static_cast<unsigned char *>(dst);
    const unsigned char *in = static_cast<const unsigned char *>(src);
    for (size_t i = 0; i < count; ++i) out[i] = in[i];
    return dst;
}

#ifndef TERMINAL_TOOL
#define TERMINAL_TOOL 1
#endif

namespace {
constexpr uint32_t cap = SACX_TERMINAL_FILE_CAP;
constexpr uint32_t path_cap = SACX_TERMINAL_PATH_CAP;
constexpr uint32_t entry_cap = 512;
constexpr sacx_color ink{226, 234, 240}, dim{154, 171, 181}, accent{145, 230, 208};
constexpr sacx_color paper{14, 18, 24}, band{29, 52, 62}, selected{52, 78, 99}, warning{253, 200, 139};
enum class View { Editor = 1, Browser, Monitor, Preview };
enum class Prompt { None, SaveAs, Search, Quit };

const sacx_api *api;
View view = static_cast<View>(TERMINAL_TOOL);
Prompt prompt;
bool return_to_browser, dirty, exists, crlf, quit_after_save, listing_limited;
char data[cap + 1u], path[path_cap], folder[path_cap], editor_folder[path_cap];
char entry[path_cap], pattern[96], status[path_cap];
uint32_t bytes, caret, anchor, top, left, goal_column, entry_length;
char suggestion[256], clipboard[16384], paste[cap];
struct Edit
{
    uint32_t offset, start, removed, inserted;
    uint32_t before_caret, before_anchor, after_caret, after_anchor;
    uint64_t before_revision, after_revision;
};
constexpr uint32_t history_limit = 128;
Edit history[history_limit];
char history_text[2u * cap];
uint32_t history_count, history_position, history_used;
uint64_t revision, saved_revision, next_revision;
uint32_t cols, rows, selection, browser_top, count, monitor_top;
uint64_t original_hash, next_sample;
bool vertical_motion;
sacx_dirent entries[entry_cap];
sacx_terminal_monitor monitor;

uint32_t Length(const char *s)
{
    uint32_t n = 0;
    if (s) while (s[n]) ++n;
    return n;
}

bool Copy(char *dst, uint32_t n, const char *src)
{
    const uint32_t length = Length(src);
    if (length >= n) return false;
    if (dst == src) return true;
    for (uint32_t i = 0; i < length; ++i) dst[i] = src[i];
    dst[length] = 0;
    return true;
}

bool Join(char *dst, const char *base, const char *name)
{
    if (!name || !*name) return false;
    if (name[0] == '/' || (name[0] == '0' && name[1] == ':'))
        return Copy(dst, path_cap, name);
    uint32_t size = Length(base);
    if (size + Length(name) + 2u > path_cap) return false;
    Copy(dst, path_cap, base);
    if (size && dst[size - 1u] != '/') dst[size++] = '/';
    return Copy(dst + size, path_cap - size, name);
}

void Parent(char *value)
{
    uint32_t n = Length(value);
    const uint32_t root = value[0] == '/' ? 1u : 3u;
    while (n > root && value[n - 1u] == '/') --n;
    while (n > root && value[n - 1u] != '/') --n;
    if (n > root) --n;
    value[n] = 0;
}

uint64_t Hash(const char *buffer, uint32_t n)
{
    uint64_t hash = 14695981039346656037ull;
    for (uint32_t i = 0; i < n; ++i) hash = (hash ^ (uint8_t)buffer[i]) * 1099511628211ull;
    return hash;
}

bool TextFile()
{
    for (uint32_t i = 0; i < bytes;)
    {
        const uint8_t c = (uint8_t)data[i++];
        if (c < 0x80)
        {
            if ((c < 32u && c != '\n' && c != '\r' && c != '\t') || c == 127u ||
                (c == '\r' && (i == bytes || data[i] != '\n'))) return false;
            continue;
        }
        const uint32_t extra = c >= 0xc2 && c <= 0xdf ? 1u : c >= 0xe0 && c <= 0xef ? 2u :
                               c >= 0xf0 && c <= 0xf4 ? 3u : 0u;
        if (!extra || i + extra > bytes) return false;
        const uint8_t first = (uint8_t)data[i];
        if ((c == 0xe0 && first < 0xa0) || (c == 0xed && first >= 0xa0) ||
            (c == 0xf0 && first < 0x90) || (c == 0xf4 && first >= 0x90)) return false;
        for (uint32_t j = 0; j < extra; ++j)
            if (((uint8_t)data[i++] & 0xc0u) != 0x80u) return false;
    }
    return true;
}

bool Load(const char *file, bool allow_new)
{
    bytes = caret = anchor = top = left = goal_column = 0;
    suggestion[0] = data[0] = 0;
    history_count = history_position = history_used = 0;
    revision = saved_revision = next_revision = 0;
    dirty = exists = crlf = vertical_motion = quit_after_save = false;
    status[0] = 0;
    prompt = Prompt::None;
    if (!Copy(path, sizeof(path), file))
    {
        Copy(status, sizeof(status), "Path is too long.");
        return false;
    }
    if (!path[0]) return true;
    uint32_t handle = 0;
    if (api->file_open(path, SACX_FILE_READ, &handle) != 0)
    {
        Copy(status, sizeof(status), allow_new ? "New file" : "Cannot open file.");
        return allow_new;
    }
    exists = true;
    const uint64_t size = api->file_size(handle);
    uint32_t got = 0;
    const bool read = size <= cap && (!size ||
                      (api->file_read(handle, data, (uint32_t)size, &got) == 0 && got == size));
    api->file_close(handle);
    if (!read)
    {
        Copy(status, sizeof(status), size > cap ? "File exceeds 256 KiB." : "Could not read the whole file.");
        return false;
    }
    bytes = (uint32_t)size;
    data[bytes] = 0;
    if (!TextFile())
    {
        Copy(status, sizeof(status), "This file is not valid UTF-8 text.");
        return false;
    }
    for (uint32_t i = 0; i < bytes; ++i)
        if (data[i] == '\n') { crlf = i && data[i - 1u] == '\r'; break; }
    original_hash = Hash(data, bytes);
    return true;
}

bool Save(const char *target)
{
    sacx_terminal_save save{};
    save.path = target;
    save.data = data;
    save.length = bytes;
    save.original_exists = exists;
    save.original_hash = original_hash;
    sacx_terminal_io io{};
    io.save = &save;
    const int result = api->terminal(SACX_TERMINAL_SAVE, &io);
    if (result != 0)
    {
        Copy(status, sizeof(status), result == -2 ? "File changed on disk. Save stopped." : "Save failed. Your changes are still here.");
        if (save.recovery[0])
            Copy(status, sizeof(status), save.recovery);
        return false;
    }
    Copy(path, sizeof(path), target);
    saved_revision = revision;
    dirty = false;
    exists = true;
    original_hash = Hash(data, bytes);
    Copy(status, sizeof(status), save.recovery[0] ? save.recovery : "Saved");
    return true;
}

uint32_t Next(uint32_t i)
{
    if (i >= bytes) return bytes;
    if (data[i] == '\r' && i + 1 < bytes && data[i + 1] == '\n') return i + 2;
    ++i;
    while (i < bytes && ((uint8_t)data[i] & 0xc0u) == 0x80u) ++i;
    return i;
}

uint32_t Previous(uint32_t i)
{
    if (!i) return 0;
    --i;
    if (i && data[i] == '\n' && data[i - 1] == '\r') return i - 1;
    while (i && ((uint8_t)data[i] & 0xc0u) == 0x80u) --i;
    return i;
}

bool Newline(uint32_t i)
{
    return i < bytes && (data[i] == '\r' || data[i] == '\n');
}

uint32_t LineStart(uint32_t i)
{
    while (i && data[i - 1u] != '\n') --i;
    return i;
}

uint32_t LineEnd(uint32_t i)
{
    while (i < bytes && !Newline(i)) i = Next(i);
    return i;
}

uint32_t GlyphWidth(uint32_t offset, uint32_t column)
{
    return data[offset] == '\t' ? 4u - column % 4u : 1u;
}

uint32_t Column(uint32_t start, uint32_t end)
{
    uint32_t column = 0;
    while (start < end)
    {
        column += GlyphWidth(start, column);
        start = Next(start);
    }
    return column;
}

uint32_t LineNumber(uint32_t end)
{
    uint32_t line = 0;
    for (uint32_t i = 0; i < end; ++i) if (data[i] == '\n') ++line;
    return line;
}

uint32_t SelectionStart() { return caret < anchor ? caret : anchor; }
uint32_t SelectionEnd() { return caret > anchor ? caret : anchor; }

void ReplaceBytes(uint32_t begin, uint32_t end, const char *text, uint32_t n)
{
    const uint32_t retained = bytes - (end - begin);
    if (begin + n > end)
        for (uint32_t i = bytes; i > end; --i) data[begin + n + i - end - 1u] = data[i - 1u];
    else
        for (uint32_t i = end; i < bytes; ++i) data[begin + n + i - end] = data[i];
    if (n) memcpy(data + begin, text, n);
    bytes = retained + n;
    data[bytes] = 0;
    caret = anchor = begin + n;
}

bool Replace(uint32_t begin, uint32_t end, const char *text, uint32_t n)
{
    const uint32_t removed = end - begin;
    if (n > cap - (bytes - removed))
    {
        Copy(status, sizeof(status), "Document limit reached.");
        return false;
    }
    if (!removed && !n) return true;

    if (history_position < history_count)
    {
        history_used = history[history_position].offset;
        history_count = history_position;
    }

    const uint32_t needed = removed + n;
    uint32_t discard = history_count == history_limit ? history_limit / 4u : 0u;
    uint32_t freed = discard ? history[discard].offset : 0u;
    while (needed > sizeof(history_text) - (history_used - freed))
    {
        const auto &oldest = history[discard++];
        freed = oldest.offset + oldest.removed + oldest.inserted;
    }
    if (discard)
    {
        history_used -= freed;
        for (uint32_t i = 0; i < history_used; ++i) history_text[i] = history_text[freed + i];
        history_count -= discard;
        for (uint32_t i = 0; i < history_count; ++i)
        {
            history[i] = history[i + discard];
            history[i].offset -= freed;
        }
    }

    auto &edit = history[history_count++];
    edit = {history_used, begin, removed, n, caret, anchor, begin + n, begin + n,
            revision, ++next_revision};
    if (removed) memcpy(history_text + history_used, data + begin, removed);
    if (n) memcpy(history_text + history_used + removed, text, n);
    history_used += needed;
    history_position = history_count;
    ReplaceBytes(begin, end, text, n);
    revision = edit.after_revision;
    dirty = revision != saved_revision;
    return true;
}

void RememberEditSelection()
{
    auto &edit = history[history_position - 1u];
    edit.after_caret = caret;
    edit.after_anchor = anchor;
}

void ReplayEdit(bool redo)
{
    if (redo ? history_position == history_count : !history_position) return;
    const auto &edit = history[redo ? history_position++ : --history_position];
    if (redo)
    {
        ReplaceBytes(edit.start, edit.start + edit.removed,
                     history_text + edit.offset + edit.removed, edit.inserted);
        caret = edit.after_caret;
        anchor = edit.after_anchor;
        revision = edit.after_revision;
    }
    else
    {
        ReplaceBytes(edit.start, edit.start + edit.inserted, history_text + edit.offset, edit.removed);
        caret = edit.before_caret;
        anchor = edit.before_anchor;
        revision = edit.before_revision;
    }
    dirty = revision != saved_revision;
    vertical_motion = false;
    status[0] = 0;
}

bool Insert(const char *text, uint32_t n) { return Replace(SelectionStart(), SelectionEnd(), text, n); }
void Erase(uint32_t begin, uint32_t end) { Replace(begin, end, nullptr, 0); }

bool SacFile()
{
    const uint32_t n = Length(path);
    return n >= 4u && sac_edit_token_equals(path + n - 4u, 4u, ".sac");
}

int EditIO(uint32_t operation, sacx_terminal_edit &edit)
{
    sacx_terminal_io io{};
    io.edit = &edit;
    return api->terminal(operation, &io);
}

void Seek(const char *query)
{
    const uint32_t n = Length(query);
    if (!n || n > bytes) return;
    uint32_t i = Next(caret);
    for (uint32_t iter = 0; iter <= bytes; ++iter)
    {
        if (i >= bytes) i = 0;
        uint32_t j = 0;
        while (j < n && i + j < bytes && data[i + j] == query[j]) ++j;
        if (j == n) { caret = anchor = i; Copy(status, sizeof(status), "Found"); return; }
        i = Next(i);
    }
    Copy(status, sizeof(status), "No match");
}

void Cell(uint32_t x, uint32_t y, char ch, sacx_color fg = ink, sacx_color bg = paper)
{
    if (x >= cols || y >= rows) return;
    sacx_terminal_io io{};
    io.x = (int32_t)x;
    io.y = (int32_t)y;
    io.character = (uint8_t)(ch >= ' ' && ch <= '~' ? ch : '?');
    io.foreground = fg;
    io.background = bg;
    api->terminal(SACX_TERMINAL_PUT, &io);
}

uint32_t Text(uint32_t x, uint32_t y, const char *text, sacx_color fg = ink, sacx_color bg = paper)
{
    for (uint32_t i = 0; text[i] && x < cols; ++i)
    {
        if (((uint8_t)text[i] & 0xc0u) != 0x80u) Cell(x++, y, text[i], fg, bg);
    }
    return x;
}

uint32_t Number(uint32_t x, uint32_t y, uint64_t n, sacx_color fg = accent)
{
    char digits[24];
    uint32_t i = 0;
    do { digits[i++] = (char)('0' + n % 10u); n /= 10u; } while (n);
    while (i && x < cols) Cell(x++, y, digits[--i], fg, band);
    return x;
}

void Bar(uint32_t y, const char *label, sacx_color fg = accent)
{
    uint32_t x = Text(0, y, label, fg, band);
    while (x < cols) Cell(x++, y, ' ', ink, band);
}

uint32_t BodyRows() { return rows > 3 ? rows - 3 : 1; }

void DrawEditor()
{
    const bool preview = view == View::Preview;
    const bool sac = SacFile();
    const uint32_t caret_line = LineNumber(caret);
    const uint32_t col = Column(LineStart(caret), caret);
    if (!preview)
    {
        if (caret_line < top) top = caret_line;
        if (caret_line >= top + BodyRows()) top = caret_line - BodyRows() + 1;
        if (col < left) left = col;
        if (col >= left + cols) left = col - cols + 1;
    }
    Bar(0, preview ? "Preview  " : dirty ? "Dite *  " : "Dite  ");
    Text(preview ? 9u : dirty ? 8u : 6u, 0, path[0] ? path : "Untitled", ink, band);
    uint32_t i = 0;
    for (uint32_t line = 0; line < top && i < bytes; ++line)
        i = Next(LineEnd(i));
    for (uint32_t y = 1; y <= BodyRows() && y + 1 < rows; ++y)
    {
        const uint32_t start = i, end = LineEnd(i);
        char styles[2048];
        const sacx_color palette[] = {ink, accent, {196, 168, 240}, warning, {141, 186, 243}, dim};
        sacx_terminal_edit edit{};
        edit.text = data + start;
        edit.length = end - start;
        edit.output = styles;
        edit.capacity = sizeof(styles);
        const bool styled = sac && edit.length && edit.length < sizeof(styles) &&
            EditIO(SACX_TERMINAL_SAC_STYLE, edit) == 0;
        uint32_t column = 0;
        const uint32_t first = SelectionStart(), last = SelectionEnd();
        for (; i < end && column < left + cols; i = Next(i))
        {
            const bool marked = !preview && (i == caret || (i >= first && i < last));
            const uint8_t style = styled ? (uint8_t)styles[i - start] : 0u;
            const sacx_color fg = style < sizeof(palette) / sizeof(*palette) ? palette[style] : ink;
            const uint32_t stop = column + GlyphWidth(i, column);
            for (; column < stop; ++column)
                if (column >= left) Cell(column - left, y, data[i] == '\t' ? ' ' : data[i], fg, marked ? selected : paper);
        }
        if (!preview && i == end && column >= left && column - left < cols)
        {
            if (end == caret || (end >= first && end < last))
                Cell(column - left, y, ' ', ink, selected);
            if (end == caret && suggestion[0])
                Text(column - left, y, suggestion, dim, selected);
        }
        if (end == bytes) break;
        i = Next(end);
    }
    if (rows < 3) return;
    Bar(rows - 2, status, warning);
    if (!status[0] && !preview)
    {
        uint32_t x = Text(0, rows - 2, "Line ", dim, band);
        x = Number(x, rows - 2, caret_line + 1u);
        x = Text(x, rows - 2, "  Col ", dim, band);
        Number(x, rows - 2, col + 1u);
    }
    if (preview) { Bar(rows - 1, "Arrows scroll   Enter edit   Esc back"); return; }
    if (prompt == Prompt::Quit) { Bar(rows - 1, "Unsaved   S save   D discard   Esc cancel"); return; }
    if (prompt != Prompt::None)
    {
        Bar(rows - 1, prompt == Prompt::Search ? "Find  " : "Save as  ");
        Text(prompt == Prompt::Search ? 6u : 9u, rows - 1, entry, ink, band);
    }
    else Bar(rows - 1, sac ? "^S Save  ^Z Undo  ^Y Redo  ^Space Complete  ^Q Quit" :
                             "^S Save  ^Z Undo  ^Y Redo  ^F Find  ^Q Quit");
}

bool List(const char *target)
{
    uint32_t handle = 0;
    if (api->dir_open(target, &handle) != 0)
    {
        Copy(status, sizeof(status), "Cannot open folder.");
        return false;
    }
    Copy(folder, sizeof(folder), target);
    count = selection = browser_top = 0;
    status[0] = 0;
    listing_limited = false;
    sacx_dirent item{};
    int rc;
    while ((rc = api->dir_next(handle, &item)) > 0)
    {
        if (item.name[0] == '.' && (!item.name[1] || (item.name[1] == '.' && !item.name[2]))) continue;
        if (count == entry_cap) { listing_limited = true; break; }
        entries[count++] = item;
    }
    if (rc < 0) Copy(status, sizeof(status), "Directory listing stopped early.");
    api->dir_close(handle);
    return true;
}

void DrawBrowser()
{
    Bar(0, "Files  ");
    Text(7, 0, folder, ink, band);
    if (selection < browser_top) browser_top = selection;
    if (selection >= browser_top + BodyRows()) browser_top = selection - BodyRows() + 1;
    for (uint32_t y = 1; y <= BodyRows() && browser_top + y - 1 < count && y + 1 < rows; ++y)
    {
        const uint32_t i = browser_top + y - 1;
        const sacx_color bg = i == selection ? selected : paper;
        uint32_t x = Text(0, y, entries[i].is_dir ? "[dir]  " : "       ", accent, bg);
        x = Text(x, y, entries[i].name, ink, bg);
        if (i == selection) while (x < cols) Cell(x++, y, ' ', ink, bg);
    }
    if (rows > 2) Bar(rows - 2, status[0] ? status : listing_limited ? "Listing limited to 512 entries." : !count ? "Empty folder" : "", warning);
    if (rows > 1) Bar(rows - 1, "Enter open   E edit   Backspace up   Esc quit");
}

void DrawMonitor()
{
    Bar(0, "System monitor");
    if (rows > 2)
    {
        Bar(1, "Up ");
        uint32_t x = Number(3, 1, monitor.uptime_seconds);
        x = Text(x, 1, " s  |  RAM ", dim, band);
        const uint64_t used = monitor.free_bytes <= monitor.total_bytes ? monitor.total_bytes - monitor.free_bytes : 0;
        x = Number(x, 1, used / 1048576u);
        x = Text(x, 1, "/", dim, band);
        x = Number(x, 1, monitor.total_bytes / 1048576u);
        Text(x, 1, " MiB", dim, band);
    }
    static const char *const sacx_states[] = {"unused", "ready", "sleep", "exited", "fault"};
    static const char *const job_states[] = {"?", "copying", "done", "failed", "cancelled", "running", "waiting input"};
    static const char *const user_states[] = {"empty", "ready", "sleep", "exited", "fault", "stopped", "loading"};
    for (uint32_t y = 2; y + 1 < rows && monitor_top + y - 2 < monitor.task_count; ++y)
    {
        const auto &task = monitor.tasks[monitor_top + y - 2];
        const char *label = "SACX ";
        const char *state = task.state < 5 ? sacx_states[task.state] : "?";
        if (task.kind == SACX_TERMINAL_TASK_EL0)
        {
            label = "EL0  ";
            state = task.state < 7 ? user_states[task.state] : "?";
        }
        else if (task.kind == SACX_TERMINAL_TASK_JOB)
        {
            label = "Job  ";
            state = task.state < sizeof(job_states) / sizeof(*job_states) ? job_states[task.state] : "?";
        }
        uint32_t x = Text(0, y, label, accent);
        x = Number(x, y, task.id);
        x = Text(x, y, "  ");
        x = Text(x, y, state, dim);
        x = Text(x, y, "  ");
        Text(x, y, task.name);
    }
    if (rows > 1) Bar(rows - 1, status[0] ? status : "Arrows scroll   Esc quit");
}

void Draw()
{
    sacx_terminal_io size{};
    if (api->terminal(SACX_TERMINAL_SIZE, &size) != 0 || !size.rows || !size.columns) return;
    cols = size.columns;
    rows = size.rows;
    api->terminal(SACX_TERMINAL_CLEAR, nullptr);
    if (view == View::Browser) DrawBrowser();
    else if (view == View::Monitor) DrawMonitor();
    else DrawEditor();
    api->terminal(SACX_TERMINAL_PRESENT, nullptr);
}

bool exiting;

void Close()
{
    if (return_to_browser)
    {
        view = View::Browser;
        return_to_browser = false;
        prompt = Prompt::None;
        status[0] = 0;
        return;
    }
    exiting = true;
    api->terminal(SACX_TERMINAL_LEAVE, nullptr);
    api->app_exit(0, "");
}

void StartPrompt(Prompt mode)
{
    prompt = mode;
    entry_length = 0;
    entry[0] = 0;
}

void TrySave(bool quit)
{
    if (!path[0])
    {
        quit_after_save = quit;
        StartPrompt(Prompt::SaveAs);
    }
    else if (Save(path) && quit) Close();
}

void PromptKey(const sacx_terminal_event &key)
{
    if (key.usage == SACX_KEY_ESCAPE) { prompt = Prompt::None; quit_after_save = false; return; }
    if (prompt == Prompt::Quit)
    {
        if (key.usage == SACX_KEY_S) { prompt = Prompt::None; TrySave(true); }
        if (key.usage == SACX_KEY_D) Close();
        return;
    }
    if (key.usage == SACX_KEY_ENTER || key.usage == SACX_KEY_KP_ENTER)
    {
        const Prompt mode = prompt;
        prompt = Prompt::None;
        if (mode == Prompt::Search)
        {
            if (entry_length) Copy(pattern, sizeof(pattern), entry);
            Seek(pattern);
        }
        else
        {
            char target[path_cap];
            if (!Join(target, editor_folder, entry)) Copy(status, sizeof(status), "Enter a valid filename.");
            else if (Save(target) && quit_after_save) Close();
            quit_after_save = false;
        }
    }
    else if (key.usage == SACX_KEY_BACKSPACE && entry_length) entry[--entry_length] = 0;
    else if (key.text && entry_length + 1u < (prompt == Prompt::Search ? sizeof(pattern) : sizeof(entry)))
    {
        entry[entry_length++] = (char)key.text;
        entry[entry_length] = 0;
    }
}

bool EditorSpace(uint32_t offset)
{
    return Newline(offset) || data[offset] == ' ' || data[offset] == '\t';
}

void DeleteEditorWord()
{
    uint32_t first = caret;
    if (first == bytes) return;
    if (EditorSpace(first))
        while (first < bytes && EditorSpace(first)) first = Next(first);
    else
        while (first && !EditorSpace(Previous(first))) first = Previous(first);
    uint32_t last = first;
    while (last < bytes && !EditorSpace(last)) last = Next(last);
    Erase(first, last);
}

#include "dite_edit.inc"

void EditorKey(const sacx_terminal_event &key)
{
    if (prompt != Prompt::None) { PromptKey(key); return; }
    const bool shift = (key.modifiers & SACX_TERMINAL_SHIFT) != 0;
    const bool ctrl = (key.modifiers & SACX_TERMINAL_CTRL) != 0;
    const bool sac = SacFile();
    if (key.usage != SACX_KEY_TAB || !sac || shift) suggestion[0] = 0;
    if (ctrl)
    {
        if (key.usage == SACX_KEY_Z || key.usage == SACX_KEY_Y)
        {
            ReplayEdit(key.usage == SACX_KEY_Y || shift);
            return;
        }
        if (key.usage == SACX_KEY_S) { TrySave(false); return; }
        if (key.usage == SACX_KEY_F) { StartPrompt(Prompt::Search); return; }
        if (key.usage == SACX_KEY_Q) { if (dirty) prompt = Prompt::Quit; else Close(); return; }
        if (key.usage == SACX_KEY_A) { anchor = 0; caret = bytes; vertical_motion = false; return; }
        if (key.usage == SACX_KEY_C || key.usage == SACX_KEY_X || key.usage == SACX_KEY_V)
        {
            ClipboardKey(key.usage);
            vertical_motion = false;
            return;
        }
        if (key.usage == SACX_KEY_SPACE && sac) { Complete(); return; }
    }
    const bool up = key.usage == SACX_KEY_UP || key.usage == SACX_KEY_PAGEUP;
    const bool down = key.usage == SACX_KEY_DOWN || key.usage == SACX_KEY_PAGEDOWN;
    if (up || down)
    {
        uint32_t start = LineStart(caret);
        if (!vertical_motion) goal_column = Column(start, caret);
        vertical_motion = true;
        const uint32_t distance = key.usage == SACX_KEY_PAGEUP || key.usage == SACX_KEY_PAGEDOWN ? BodyRows() : 1;
        for (uint32_t row = 0; row < distance; ++row)
        {
            if (up)
            {
                if (!start) break;
                start = LineStart(Previous(start));
            }
            else
            {
                uint32_t end = LineEnd(start);
                if (end == bytes) break;
                start = Next(end);
            }
        }
        caret = start;
        uint32_t column = 0;
        while (caret < bytes && !Newline(caret))
        {
            const uint32_t next_column = column + GlyphWidth(caret, column);
            if (next_column > goal_column) break;
            caret = Next(caret);
            column = next_column;
        }
        if (!shift) anchor = caret;
        return;
    }
    vertical_motion = false;
    switch (key.usage)
    {
    case SACX_KEY_LEFT:
        caret = !shift && !ctrl && caret != anchor ? SelectionStart() : ctrl ? WordLeft(caret) : Previous(caret);
        break;
    case SACX_KEY_RIGHT:
        caret = !shift && !ctrl && caret != anchor ? SelectionEnd() : ctrl ? WordRight(caret) : Next(caret);
        break;
    case SACX_KEY_HOME: caret = ctrl ? 0u : LineStart(caret); break;
    case SACX_KEY_END: caret = ctrl ? bytes : LineEnd(caret); break;
    case SACX_KEY_BACKSPACE:
        if (caret != anchor) Insert(nullptr, 0);
        else if (sac && caret && caret < bytes && sac_edit_pair(data[Previous(caret)]) == data[caret])
            Erase(Previous(caret), Next(caret));
        else Erase(ctrl ? WordLeft(caret) : Previous(caret), caret);
        return;
    case SACX_KEY_DELETE:
        if (caret != anchor) Insert(nullptr, 0);
        else if (shift) DeleteEditorWord();
        else Erase(caret, ctrl ? WordRight(caret) : Next(caret));
        return;
    case SACX_KEY_ENTER:
    case SACX_KEY_KP_ENTER:
        if (!ctrl) Enter(sac);
        return;
    case SACX_KEY_TAB:
        if (ctrl) return;
        if (shift) Outdent();
        else if (sac && (suggestion[0] || Complete()))
        {
            if (Insert(suggestion, Length(suggestion))) suggestion[0] = 0;
        }
        else
        {
            const uint32_t width = 4u - Column(LineStart(SelectionStart()), SelectionStart()) % 4u;
            Insert("    ", width);
        }
        return;
    default:
        if (!ctrl && key.text) Type((char)key.text, sac);
        return;
    }
    if (!shift) anchor = caret;
}

void BrowserKey(const sacx_terminal_event &key)
{
    if (key.usage == SACX_KEY_ESCAPE) { Close(); return; }
    if (key.usage == SACX_KEY_UP && selection) { --selection; return; }
    if (key.usage == SACX_KEY_DOWN && selection + 1 < count) { ++selection; return; }
    if (key.usage == SACX_KEY_BACKSPACE)
    {
        char target[path_cap];
        Copy(target, sizeof(target), folder);
        Parent(target);
        List(target);
        return;
    }
    if (!count || (key.usage != SACX_KEY_ENTER && key.usage != SACX_KEY_KP_ENTER && key.usage != SACX_KEY_E)) return;
    char target[path_cap];
    if (!Join(target, folder, entries[selection].name)) { Copy(status, sizeof(status), "Path is too long."); return; }
    if (entries[selection].is_dir) { List(target); return; }
    if (!Load(target, false)) return;
    Copy(editor_folder, sizeof(editor_folder), folder);
    return_to_browser = true;
    view = key.usage == SACX_KEY_E ? View::Editor : View::Preview;
}

int Update(const sacx_api *)
{
    bool redraw = false;
    if (view == View::Monitor && api->time_seconds() >= next_sample)
    {
        next_sample = api->time_seconds() + 1u;
        sacx_terminal_io request{};
        request.monitor = &monitor;
        if (api->terminal(SACX_TERMINAL_MONITOR, &request) != 0)
            Copy(status, sizeof(status), "System snapshot unavailable.");
        if (monitor_top >= monitor.task_count) monitor_top = monitor.task_count ? monitor.task_count - 1u : 0u;
        redraw = true;
    }
    sacx_terminal_io io{};
    while (!exiting && api->terminal(SACX_TERMINAL_POLL, &io) == 1)
    {
        if (io.event.type == SACX_TERMINAL_KEY_DOWN || io.event.type == SACX_TERMINAL_KEY_REPEAT)
        {
            const auto &key = io.event;
            switch (view)
            {
            case View::Editor: EditorKey(key); break;
            case View::Browser: BrowserKey(key); break;
            case View::Preview:
                if (key.usage == SACX_KEY_ESCAPE) Close();
                else if (key.usage == SACX_KEY_ENTER || key.usage == SACX_KEY_KP_ENTER) view = View::Editor;
                else if (key.usage == SACX_KEY_UP && top) --top;
                else if (key.usage == SACX_KEY_DOWN && top < LineNumber(bytes)) ++top;
                break;
            case View::Monitor:
                if (key.usage == SACX_KEY_ESCAPE) Close();
                else if (key.usage == SACX_KEY_UP && monitor_top) --monitor_top;
                else if (key.usage == SACX_KEY_DOWN && monitor_top + 1 < monitor.task_count) ++monitor_top;
                break;
            }
        }
        redraw = true;
    }
    if (redraw && !exiting) Draw();
    return 0;
}
}

extern "C" int sacx_main(const sacx_api *context)
{
    api = context;
    if (!SACX_API_HAS(api, terminal) || api->terminal(SACX_TERMINAL_ENTER, nullptr) != 0)
        return api->app_exit(-1, "This app needs a foreground terminal.");
    const char *arg = sacx_app_arg_raw_path(api);
    if (view == View::Browser && !List(arg && *arg ? arg : "0:/"))
        return api->app_exit(-1, status);
    if (view == View::Editor)
    {
        Copy(editor_folder, sizeof(editor_folder), "0:/");
        uint32_t dir = 0;
        if (arg && *arg && api->dir_open(arg, &dir) == 0)
        {
            api->dir_close(dir);
            if (!Copy(editor_folder, sizeof(editor_folder), arg)) return api->app_exit(-1, "Path is too long.");
            arg = "";
        }
        if (!Load(arg, true)) return api->app_exit(-1, status);
    }
    Draw();
    return api->app_set_update(Update);
}
