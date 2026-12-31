#include "terminal/terminal.hpp"
#include "terminal/terminal_api.h"
#include "shell/dihos_shell.h"
#include "apps/sacx_runtime.h"
#include "apps/desktop_shell_api.h"
#include "filesystem/dihos_path.h"
#include "shell/sac_editor_view.hpp"

extern "C"
{
#include "kwrappers/kgfx.h"
#include "kwrappers/ktext.h"
#include "kwrappers/ktext_timing.h"
#include "kwrappers/colors.h"
#include "kwrappers/kfile.h"
#include "kwrappers/kimg.h"
#include "kwrappers/kinput.h"
#include "kwrappers/string.h"
#include "kwrappers/kwindow.h"
#include "kwrappers/kmouse.h"
#include "memory/pmem.h"
#include "process/dihos_user_runtime.h"
#include "system/dihos_time.h"
#include "system/kclipboard.h"
}

#include "shell/sac_edit_history.hpp"

static char g_log_line[16384];
static int g_log_line_len = 0;
static int g_log_line_open = 0;

static char g_log_pending[262144];
static int g_log_pending_len = 0;

struct Terminal::SacSession
{
    dihos_script_var vars[DIHOS_SCRIPT_MAX_VARS];
    uint32_t var_count;
    bool editing, wait_enter_release;
    char definitions[65536];
    char draft[16384], draft_scratch[16384];
    SacFold fold;
    char signature[256];
    SacEditHistory<sizeof(draft) - 1u> journal;
    SacEditBuffer Buffer() { return {draft, draft_length, draft_caret, draft_anchor}; }
    uint8_t draft_styles[16384];
    uint32_t draft_length, draft_caret, draft_anchor, draft_goal;
    uint64_t draft_blink;
    int draft_top, draft_left;
};

bool Terminal::SessionBusy() const
{
    return script_active || (session_open && sac && sac->draft_length);
}

struct Terminal::TableRecord
{
    dihos_replay_header header;
    uint32_t refs, first_line;
    char payload[LINE_TEXT_CAP];
};

struct Terminal::TablePage
{
    TablePage *next;
    uint8_t used;
    TableRecord records[7];
};

struct Terminal::Pager
{
    uint64_t pages;
    uint32_t length, top, left, query_length;
    char query[96], previous_query[96];
    bool searching, missing;
    char *Text() { return reinterpret_cast<char *>(this + 1); }
};

struct Terminal::Picker
{
    static constexpr uint32_t capacity = 512u;
    Browse browse;
    union
    {
        kdirent files[capacity];
        char rows[capacity][LINE_TEXT_CAP];
        struct { const char *name, *usage; } commands[capacity];
    };
    uint32_t prefix_length, left, width, widths[DIHOS_TABLE_COLS];
    char header[LINE_TEXT_CAP];
    char directory[DIHOS_SHELL_PATH_CAP];
    char query[96];
    uint32_t count, selection, top, query_length;
    bool history, limited;
};

static char picker_fold(char ch)
{
    return ch >= 'A' && ch <= 'Z' ? (char)(ch + ('a' - 'A')) : ch;
}

static bool picker_matches(const char *value, const char *query)
{
    for (; *value && *query; ++value)
        if (picker_fold(*value) == picker_fold(*query)) ++query;
    return !*query;
}

static int terminal_quiet = 0;

static int terminal_session_app_terminal(uint32_t task_id, uint32_t operation,
                                        sacx_terminal_io *request, void *user)
{
    return static_cast<Terminal *>(user)->AppTerminal(task_id, operation, request);
}

static char lower_ascii(char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return (char)(ch - 'A' + 'a');
    return ch;
}

static int has_extension(const char *path, const char *ext)
{
    uint32_t path_len = 0u;
    uint32_t ext_len = 0u;

    if (!path || !ext)
        return 0;

    path_len = (uint32_t)strlen(path);
    ext_len = (uint32_t)strlen(ext);
    if (path_len < ext_len || ext_len == 0u)
        return 0;

    path += path_len - ext_len;
    for (uint32_t i = 0u; i < ext_len; ++i)
        if (lower_ascii(path[i]) != lower_ascii(ext[i]))
            return 0;
    return 1;
}

static void log_line_clear(void)
{
    g_log_line_len = 0;
    g_log_line_open = 0;
    g_log_line[0] = 0;
}

static void log_pending_clear(void)
{
    g_log_pending_len = 0;
    g_log_pending[0] = 0;
}

static void log_line_append_char(char ch)
{
    if (g_log_line_len >= (int)sizeof(g_log_line) - 1)
        return;

    g_log_line[g_log_line_len++] = ch;
    g_log_line[g_log_line_len] = 0;
}

static void log_line_append_cstr(const char *text)
{
    if (!text)
        return;

    while (*text)
        log_line_append_char(*text++);
}

static void log_pending_append_raw(const char *text, int len)
{
    int i = 0;

    while (text && i < len && g_log_pending_len < (int)sizeof(g_log_pending) - 1)
    {
        g_log_pending[g_log_pending_len++] = text[i++];
    }

    g_log_pending[g_log_pending_len] = 0;
}

static void log_commit_open_line(void)
{
    if (!g_log_line_open)
        return;

    log_pending_append_raw(g_log_line, g_log_line_len);
    log_pending_append_raw("\r\n", 2);
    log_line_clear();
}

static void terminal_log_write_text(const char *prefix, const char *text, int newline)
{
    if (prefix && *prefix)
        log_commit_open_line();

    if (!text)
        return;

    while (*text)
    {
        if (*text == '\n')
        {
            g_log_line_open = 1;
            log_commit_open_line();
            ++text;
            continue;
        }

        if (!g_log_line_open)
        {
            if (prefix)
                log_line_append_cstr(prefix);
            g_log_line_open = 1;
        }

        if (*text != '\r' || text[1] != '\n')
            log_line_append_char(*text);
        ++text;
    }
    if (newline && g_log_line_open)
        log_commit_open_line();
}

extern "C" void terminal_debug_log(const char *text)
{
    terminal_log_write_text("[DEBUG] ", text, 1);
}

static void terminal_log_flush_pending(void)
{
    log_commit_open_line();

    if (g_log_pending_len <= 0)
        return;
    if (!kfile_storage_writable())
    {
        log_pending_clear();
        return;
    }

    KFile f;
    if (kfile_open(&f, "0:/OS/System/Logs/terminal.txt",
                   KFILE_WRITE | KFILE_CREATE | KFILE_APPEND) != 0)
        return;

    uint32_t written = 0;
    kfile_write(&f, g_log_pending, (uint32_t)g_log_pending_len, &written);
    kfile_close(&f);

    log_pending_clear();
}

static void terminal_input_submit(ktextbox_handle textbox, const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    (void)textbox;

    if (!terminal)
        return;

    terminal->SubmitInput(text);
}

static void terminal_session_print(const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->Print(text);
}

static void terminal_session_console_visible(uint8_t visible, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->SetWindowVisible(visible ? 1u : 0u);
}

static void terminal_session_print_inline(const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->PrintInline(text);
}

static void terminal_session_warn(const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->Warn(text);
}

static void terminal_session_error(const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->Error(text);
}

static void terminal_session_success(const char *text, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->Success(text);
}

static void terminal_session_clear(void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->ClearNoFlush();
}

static int terminal_session_console_text(char *out, uint32_t out_cap, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (!terminal)
        return -1;
    return terminal->CopyConsoleText(out, out_cap);
}

static void terminal_session_set_title(const char *title, void *user)
{
    Terminal *terminal = (Terminal *)user;
    if (terminal)
        terminal->SetTitle(title);
}

static void terminal_i32_to_dec(int value, char *out, uint32_t cap)
{
    char tmp[16];
    uint32_t len = 0u;
    uint32_t i = 0u;
    uint32_t magnitude = 0u;

    if (!out || cap == 0u)
        return;

    if (value < 0)
    {
        out[0] = '-';
        if (cap <= 1u)
            return;
        out++;
        cap--;
        magnitude = (uint32_t)(-value);
    }
    else
    {
        magnitude = (uint32_t)value;
    }

    if (magnitude == 0u)
    {
        if (cap > 1u)
        {
            out[0] = '0';
            out[1] = 0;
        }
        else
        {
            out[0] = 0;
        }
        return;
    }

    while (magnitude && len < sizeof(tmp))
    {
        tmp[len++] = (char)('0' + (magnitude % 10u));
        magnitude /= 10u;
    }

    while (len > 0u && i + 1u < cap)
        out[i++] = tmp[--len];
    out[i] = 0;
}

static kcolor rgb(uint8_t r, uint8_t g, uint8_t b)
{
    kcolor c = {r, g, b};
    return c;
}

Terminal::Terminal()
{
    script_gui = nullptr;
    script_gui_next_id = 0u;
    script.gui = nullptr;
    script_active = 0u;
    shell.job_owner = 0;
    shell.tables = nullptr;
    sac = nullptr;
    picker = nullptr;
    tool_mode = {};
    visual_argb = 0;
    visual_argb_pages = 0u;
    visual_image.idx = -1;
    table_pages = nullptr;
    memset(history_scripts, 0, sizeof(history_scripts));
    shell.settings = {};
    draft_cursor.idx = -1;
    pager = nullptr;
    ResetState();
}

void Terminal::FlushLog()
{
    terminal_log_flush_pending();
}

void Terminal::ResetState()
{
    if (script_active) dihos_script_cancel(&script);
    argument_completion = {};
    if (visual_image.idx >= 0)
    {
        (void)kgfx_obj_destroy(visual_image);
        visual_image.idx = -1;
    }
    if (visual_argb && visual_argb_pages)
    {
        pmem_free_pages(visual_argb, visual_argb_pages);
        visual_argb = 0;
        visual_argb_pages = 0u;
    }

    if (pager) ClosePage();
    ClearRecords();
    for (auto &source : history_scripts)
    {
        if (source) pmem_free_pages(source, (strlen(source) + 4096u) / 4096u);
        source = nullptr;
    }
    if (draft_cursor.idx >= 0) kgfx_obj_destroy(draft_cursor);
    draft_cursor.idx = -1;
    memset(subshell_history, 0, sizeof(subshell_history));
    last_result = current_result = row_origin = 0;
    output_batch = output_changed = false;
    batch_columns = 0;
    replay_excluded = presenting_table = false;
    dihos_script_release_gui(&script);
    ReleasePromptScript();
    if (shell.job_owner) dihos_shell_jobs_close(&shell);
    dihos_shell_clear_tables(&shell);
    dihos_shell_mode_close(&tool_mode);
    foreground_app = false;
    table_style = 0u;
    output_background = black;
    for (int i = 0; i < MAX_VISIBLE_LINES; ++i)
        row_backgrounds[i].idx = -1;
    session_open = profile_running = history_dirty = history_blocked = settings_blocked = false;
    history_due = settings_generation = history_generation = 0;
    initialized = 0;
    slot_index = 0;
    x = 1000;
    y = 10;
    z = 20;
    width = 600;
    height = 300;
    scale = kwindow_ui_text_scale(1u);
    active = 1;

    padding_x = kwindow_ui_scale_i32(8);
    padding_y = kwindow_ui_scale_i32(8);
    if (padding_x < 2)
        padding_x = 2;
    if (padding_y < 2)
        padding_y = 2;
    line_spacing = padding_y / 2;
    line_height_px = 1;
    content_x = padding_x;
    content_y = padding_y;
    content_width = 1;
    content_height = 1;
    view_top_line = 0;
    follow_output = true;
    line_open = 0;
    line_count = 0;
    transcript_rows = 0;
    visible_handle_count = 0;
    last_root_w = 0;
    last_root_h = 0;
    prev_mouse_buttons = 0;
    font_ptr = 0;
    window_style = kwindow_style_default();
    window_style.theme_app = ui_theme_key("Terminal");
    window_style.remember_bounds = 1;

    window_style.body_fill = rgb(14, 18, 24);
    window_style.body_outline = rgb(98, 122, 166);
    window_style.titlebar_fill = rgb(26, 35, 48);
    window_style.title_color = rgb(239, 243, 248);
    window_style.close_button_style.fill = rgb(128, 46, 46);
    window_style.close_button_style.hover_fill = rgb(154, 58, 58);
    window_style.close_button_style.pressed_fill = rgb(99, 35, 35);
    window_style.close_button_style.outline = rgb(255, 225, 225);
    window_style.fullscreen_button_style.fill = rgb(214, 168, 64);
    window_style.fullscreen_button_style.hover_fill = rgb(232, 186, 82);
    window_style.fullscreen_button_style.pressed_fill = rgb(182, 138, 50);
    window_style.fullscreen_button_style.outline = rgb(254, 246, 222);
    window_style.title_scale = 2u;

    window.idx = -1;
    input_box.idx = -1;
    script_active = 0u;
    interactive_script_result = 0u;
    prompt_status = 0;
    prompt_script = false;
    script_done_reported = 0u;
    sacx_active = 0u;
    sacx_done_reported = 0u;
    program_window_expected_visible = 0u;
    sacx_task_id = 0u;
    app_terminal = 0u;
    app_keyboard_focused = 0u;
    app_event_head = app_event_count = 0u;
    app_event_overflow = app_repeat_key = 0u;
    app_resize_pending = 0u;
    app_columns = app_rows = 0;
    memset(app_held_keys, 0, sizeof(app_held_keys));
    app_repeat_at = 0u;
    memset(&shell, 0, sizeof(shell));
    memset(&script, 0, sizeof(script));

    for (int i = 0; i < LINE_HISTORY_MAX; ++i)
    {
        Line(i).len = 0;
        Line(i).color = white;
        Line(i).text[0] = 0;
    }

    for (int i = 0; i < MAX_VISIBLE_LINES; ++i)
        visible_handles[i].idx = -1;

    VisualResetState();

    log_line_clear();
    log_pending_clear();
}

int Terminal::VisibleLineCapacity() const
{
    int capacity = 1;

    if (line_height_px > 0)
        capacity = content_height / line_height_px;

    if (capacity < 1)
        capacity = 1;
    if (capacity > MAX_VISIBLE_LINES)
        capacity = MAX_VISIBLE_LINES;
    return capacity;
}

int Terminal::HistoryVisibleCapacity() const
{
    const bool accepts_input = !sacx_active && (!script_active || dihos_script_waiting_input(&script));
    const int editor_rows = InlineRows();
    int capacity = VisibleLineCapacity() - (editor_rows ? editor_rows : accepts_input ? 1 : 0);

    if (capacity < 0)
        capacity = 0;
    return capacity;
}

int Terminal::MaxTopLine() const
{
    int capacity = HistoryVisibleCapacity();

    if (transcript_rows <= capacity)
        return 0;
    return transcript_rows - capacity;
}

int Terminal::IsAtBottom() const
{
    return follow_output;
}

void Terminal::ScrollToBottom()
{
    follow_output = true;
    view_top_line = MaxTopLine();
}

const char *Terminal::InputPrompt()
{
    if (sacx_active)
        return nullptr;
    if (script_active)
        return dihos_script_waiting_input(&script) ? ScriptInputTail() : nullptr;
    if (tool_mode.attached_job) return "job input> ";
    if (tool_mode.job_control == DIHOS_JOB_WAIT) return "waiting> ";
    if (tool_mode.job_control == DIHOS_JOB_FOREGROUND) return "foreground> ";
    if (tool_mode.kind == DIHOS_MODE_PROCESS) return "process> ";
    if (tool_mode.kind == DIHOS_MODE_NETWORK) return "network> ";
    if (tool_mode.kind != DIHOS_MODE_NONE)
        return tool_mode.kind == DIHOS_MODE_ARCHIVE ? "archive> " : tool_mode.kind == DIHOS_MODE_MATH ? "math> " : tool_mode.kind == DIHOS_MODE_DATA ? "data> " : "jobs> ";
    return dihos_shell_session_prompt(&shell);
}

const char *Terminal::ScriptInputTail() const
{
    const char *prompt = dihos_script_input_prompt(&script);
    while (const char *newline = strchr(prompt, '\n')) prompt = newline + 1;
    return prompt;
}

uint32_t Terminal::InputMode() const
{
    return script_active && script.active_prompt ? DIHOS_MODE_CUSTOM : tool_mode.kind;
}

dihos_mode_history *Terminal::ActiveModeHistory()
{
    switch (InputMode())
    {
    case DIHOS_MODE_CUSTOM: return &script.prompts[script.active_prompt - 1].history;
    case DIHOS_MODE_NONE: return &subshell_history[0];
    case DIHOS_MODE_DATA: return &subshell_history[1];
    case DIHOS_MODE_JOBS: return &subshell_history[2];
    case DIHOS_MODE_MATH: return &subshell_history[3];
    case DIHOS_MODE_ARCHIVE: return &subshell_history[4];
    case DIHOS_MODE_NETWORK: return &subshell_history[5];
    case DIHOS_MODE_PROCESS: return &subshell_history[6];
    default: return nullptr;
    }
}

const char *Terminal::HistoryEntry(uint32_t index)
{
    if (const auto *history = ActiveModeHistory()) return dihos_mode_history_at(history, index);
    return shell.history[index];
}

const char *Terminal::HistoryScript(const char *entry) const
{
    if (InputMode() != DIHOS_MODE_NONE || !entry) return nullptr;
    const auto &history = subshell_history[0];
    for (uint32_t i = 0; i < history.count; ++i)
    {
        const uint32_t index = (history.start + i) % DIHOS_MODE_HISTORY_CAP;
        if (history.entries[index] == entry) return history_scripts[index];
    }
    return nullptr;
}

void Terminal::RememberModeLine(const char *line, bool multiline)
{
    auto *history = ActiveModeHistory();
    if (!history || shell.settings.private_history || dihos_history_sensitive(line)) return;
    if (line && InputMode() == DIHOS_MODE_NONE && strlen(line) >= DIHOS_MODE_HISTORY_LINE_CAP)
        multiline = true;
    char preview[DIHOS_MODE_HISTORY_LINE_CAP];
    const char *const newest = InputMode() == DIHOS_MODE_NONE && history->count ?
        history_scripts[(history->start + history->count - 1u) % DIHOS_MODE_HISTORY_CAP] : nullptr;
    if (multiline)
    {
        if (newest && !strcmp(newest, line)) { history->back = 0; return; }
        uint32_t i = 0;
        while (line[i] && line[i] != '\n' && i < sizeof(preview) - 5u)
        {
            preview[i] = line[i];
            ++i;
        }
        memcpy(preview + i, " ...", 5u);
    }
    char *source = nullptr;
    if (multiline)
    {
        const size_t length = strlen(line);
        source = static_cast<char *>(pmem_alloc_pages((length + 4096u) / 4096u));
        if (!source) { Warn("Could not keep this script in history."); return; }
        memcpy(source, line, length + 1u);
    }
    const int index = dihos_mode_history_append(history, multiline ? preview : line, !multiline && !newest);
    if (index < 0)
    {
        if (source) pmem_free_pages(source, (strlen(source) + 4096u) / 4096u);
        return;
    }
    if (InputMode() == DIHOS_MODE_NONE)
    {
        auto &old = history_scripts[index];
        if (old) pmem_free_pages(old, (strlen(old) + 4096u) / 4096u);
        old = source;
    }
    if (session_open && !history_blocked)
    {
        history_dirty = true;
        history_due = dihos_time_monotonic_ms() + 3000u;
    }
}

bool Terminal::CompleteArguments(const dihos_shell_session &session, const char *text,
                                 char *suffix, uint32_t cap) const
{
    if (!cap) return false;
    auto &cache = argument_completion;
    const uint32_t mode = InputMode();
    const uint64_t now = dihos_time_monotonic_ms();
    if (cache.mode != mode || strcmp(cache.cwd, session.cwd) || strcmp(cache.text, text))
    {
        cache.valid = false;
        if (strlen(text) >= sizeof(cache.text)) return false;
        strcpy(cache.text, text);
        strcpy(cache.cwd, session.cwd);
        cache.mode = mode;
        cache.ready_at = now + 120u;
    }
    if (kinput_key_down(KEY_BACKSPACE) || kinput_key_down(KEY_DELETE))
    {
        cache.ready_at = now + 120u;
        return false;
    }
    if (!cache.valid)
    {
        if (now < cache.ready_at) return false;
        cache.suffix[0] = 0;
        if (mode != DIHOS_MODE_NONE || !sac || !sac->editing ||
            !dihos_script_complete_imports(session.cwd, sac->draft, text, cache.suffix, sizeof(cache.suffix)))
            (void)dihos_shell_complete_arguments(&session, mode, text, cache.suffix, sizeof(cache.suffix));
        cache.valid = true;
    }
    const size_t length = strlen(cache.suffix);
    if (!length || length >= cap) return false;
    memcpy(suffix, cache.suffix, length + 1u);
    return true;
}

void Terminal::CompleteSubshell(const char *text, char *suffix, uint32_t cap) const
{
    if (!cap) return;
    while (*text == ' ' || *text == '\t') ++text;
    if (CompleteArguments(shell, text, suffix, cap)) return;
    char complete[DIHOS_SHELL_LINE_CAP];
    if (dihos_shell_mode_complete(InputMode(), text, complete, sizeof(complete)))
    {
        strncpy(suffix, complete + strlen(text), cap - 1u);
        suffix[cap - 1u] = 0;
    }
}

int Terminal::GridColumns() const
{
    uint32_t step = font_ptr ? ktext_measure_line_px(font_ptr, "M", scale, 1) + 1u : 1u;
    int cols = content_width / (int)step;
    return cols > 0 ? cols : 1;
}

Terminal::TerminalLine &Terminal::Line(int position)
{
    return lines[(oldest_line + (uint32_t)position) % LINE_HISTORY_MAX];
}

const Terminal::TerminalLine &Terminal::Line(int position) const
{
    return lines[(oldest_line + (uint32_t)position) % LINE_HISTORY_MAX];
}

uint32_t Terminal::LineRow(int position) const
{
    return Line(position).row - row_origin;
}

void Terminal::ReflowRows(int first)
{
    const uint32_t columns = (uint32_t)(output_batch ? batch_columns : GridColumns());
    const auto rows = [columns](const TerminalLine &line) {
        return line.cells ? (line.cells + columns - 1u) / columns : 1u;
    };
    uint32_t next = first > 0 ? Line(first - 1).row + rows(Line(first - 1)) : row_origin;
    for (int i = first; i < line_count; ++i)
    {
        Line(i).row = next;
        next += rows(Line(i));
    }
    transcript_rows = (int)(next - row_origin);
}

int Terminal::LineAtRow(int row) const
{
    int first = 0, last = line_count;
    while (first < last)
    {
        const int middle = first + (last - first) / 2;
        if ((int)LineRow(middle) <= row)
            first = middle + 1;
        else
            last = middle;
    }
    return first - 1;
}

const char *Terminal::GridPrompt(const char *prompt)
{
    uint32_t limit = (uint32_t)GridColumns() / 2u;
    uint32_t length = (uint32_t)strlen(prompt);
    if (length <= limit)
        return prompt;
    if (limit < 5u)
        return "> ";
    memcpy(grid_prompt, "...", 3u);
    memcpy(grid_prompt + 3u, prompt + length - (limit - 3u), limit - 3u);
    grid_prompt[limit] = 0;
    return grid_prompt;
}

void Terminal::LayoutInputBox(int placeholder_y, const char *prompt)
{
    kgfx_obj *root = 0;
    uint32_t prompt_px = 0u;
    uint32_t input_w = 1u;
    uint32_t input_h = 1u;
    int32_t input_x = content_x;

    if (input_box.idx < 0 || !font_ptr)
        return;

    root = kgfx_obj_ref(kwindow_root(window));
    if (!root || root->kind != KGFX_OBJ_RECT)
        return;

    if (prompt && prompt[0])
        prompt_px = ktext_measure_line_px(font_ptr, prompt, scale, 1) + 1u;

    if (root->u.rect.w > (uint32_t)(padding_x * 2) + prompt_px)
        input_w = root->u.rect.w - (uint32_t)(padding_x * 2) - prompt_px;
    input_h = (line_height_px > 0) ? (uint32_t)line_height_px : 1u;
    input_x += (int32_t)prompt_px;

    ktextbox_set_font(input_box, font_ptr);
    ktextbox_set_bounds(input_box, input_x, placeholder_y, input_w, input_h);
}

int Terminal::SyncLayoutFromWindow()
{
    kgfx_obj *root = 0;
    int changed = 0;
    int was_at_bottom = IsAtBottom();
    const int old_columns = GridColumns();
    const int anchor_line = LineAtRow(view_top_line);
    const int anchor_cell = anchor_line >= 0 ?
        (view_top_line - (int)LineRow(anchor_line)) * old_columns : 0;
    int new_root_w = 0;
    int new_root_h = 0;
    int new_line_height = 1;
    int new_content_x = padding_x;
    int new_content_y = padding_y;
    int new_content_width = 1;
    int new_content_height = 1;
    int titlebar_h = (int)kwindow_ui_scale_u32(window_style.titlebar_height);

    root = kgfx_obj_ref(kwindow_root(window));
    if (!root || root->kind != KGFX_OBJ_RECT)
        return 0;

    new_root_w = (int)root->u.rect.w;
    new_root_h = (int)root->u.rect.h;
    new_line_height = font_ptr ? (int)ktext_line_height(font_ptr, scale, line_spacing) : 1;
    if (titlebar_h < 24)
        titlebar_h = 24;
    new_content_y = titlebar_h + padding_y;
    new_content_width = new_root_w - (padding_x * 2);
    new_content_height = new_root_h - titlebar_h - (padding_y * 2);

    if (new_line_height < 1)
        new_line_height = 1;
    if (new_content_width < 1)
        new_content_width = 1;
    if (new_content_height < 1)
        new_content_height = 1;

    if (last_root_w != new_root_w || last_root_h != new_root_h ||
        line_height_px != new_line_height ||
        content_x != new_content_x || content_y != new_content_y ||
        content_width != new_content_width ||
        content_height != new_content_height)
    {
        changed = 1;
    }

    last_root_w = new_root_w;
    last_root_h = new_root_h;
    line_height_px = new_line_height;
    content_x = new_content_x;
    content_y = new_content_y;
    content_width = new_content_width;
    content_height = new_content_height;

    if (changed)
    {
        const int new_columns = GridColumns();
        if (old_columns != new_columns)
            ReflowRows(0);
        if (was_at_bottom)
            ScrollToBottom();
        else if (anchor_line >= 0)
            view_top_line = (int)LineRow(anchor_line) + anchor_cell / new_columns;
        if (view_top_line > MaxTopLine())
            view_top_line = MaxTopLine();
    }
    else if (view_top_line > MaxTopLine())
    {
        view_top_line = MaxTopLine();
    }

    return changed;
}

void Terminal::DropOldestLine()
{
    if (line_count <= 0)
        return;

    ReleaseRecord(Line(0).record);
    ReleaseRecord(Line(0).table);
    ReleaseRecord(Line(0).echo_style);
    const int removed_rows = line_count > 1 ? (int)LineRow(1) : transcript_rows;

    --line_count;
    ++oldest_line;
    row_origin += (uint32_t)removed_rows;
    transcript_rows -= removed_rows;
    view_top_line = view_top_line > removed_rows ? view_top_line - removed_rows : 0;

    if (visual_start_line > 0)
        --visual_start_line;
    else if (visual_start_line == 0)
        visual_start_line = -1;

    if (line_count <= 0)
        line_open = 0;
}

int Terminal::EnsureEditableLine(kcolor color)
{
    TerminalLine *line = 0;

    if (line_open && line_count > 0)
        return line_count - 1;

    if (line_count >= LINE_HISTORY_MAX)
        DropOldestLine();

    if (line_count >= LINE_HISTORY_MAX)
        return -1;

    line = &Line(line_count++);
    line->len = 0;
    line->cells = 0;
    line->continued = 0u;
    line->table_style = table_style;
    line->result = current_result;
    line->replay_excluded = replay_excluded;
    line->table = presenting_table ? active_table : nullptr;
    if (line->table) ++line->table->refs;
    line->record = pending_record;
    line->echo_style = nullptr;
    pending_record = nullptr;
    line->background = output_background;
    line->row = row_origin + (uint32_t)transcript_rows++;
    line->color = color;
    line->text[0] = 0;
    line_open = 1;
    return line_count - 1;
}

int Terminal::EnsureVisibleHandle(int slot_idx)
{
    while (visible_handle_count <= slot_idx && visible_handle_count < MAX_VISIBLE_LINES)
    {
        kgfx_obj_handle handle;
        kgfx_obj *obj = 0;

        handle = kgfx_obj_add_text(font_ptr, "",
                                   content_x, content_y, 1,
                                   white, 255,
                                   scale,
                                   1, 0,
                                   KTEXT_ALIGN_LEFT,
                                   active ? 1u : 0u);
        if (handle.idx < 0)
            return 0;

        kgfx_obj_set_parent(handle, kwindow_root(window));
        obj = kgfx_obj_ref(handle);
        if (obj && obj->kind == KGFX_OBJ_TEXT)
        {
            obj->outline_width = 0;
            obj->clip_to_parent = 1;
        }

        visible_handles[visible_handle_count++] = handle;
    }

    return visible_handle_count > slot_idx;
}

void Terminal::RefreshVisibleLines()
{
    const char *prompt = 0;
    int total_slots = 0;
    int history_capacity = 0;
    int visible_count = 0;
    int placeholder_slot = 0;
    int base_y = 0;
    int placeholder_y = 0;

    if (!font_ptr)
        return;

    if (auto *cursor = kgfx_obj_ref(draft_cursor)) cursor->visible = 0;
    (void)SyncLayoutFromWindow();
    if (visual_active && visual_fullscreen)
    {
        VisualHideNormalObjects();
        (void)VisualEnsureSurface();
        return;
    }

    prompt = InputPrompt();
    if (follow_output)
        ScrollToBottom();

    if (view_top_line < 0)
        view_top_line = 0;
    if (view_top_line > MaxTopLine())
        view_top_line = MaxTopLine();

    total_slots = VisibleLineCapacity();
    const int editor_rows = InlineRows();
    const bool show_prompt = !editor_rows && IsAtBottom() && prompt;
    history_capacity = total_slots - (editor_rows ? editor_rows : show_prompt ? 1 : 0);
    base_y = content_y;
    visible_count = transcript_rows - view_top_line;
    if (visible_count < 0)
        visible_count = 0;
    if (visible_count > history_capacity)
        visible_count = history_capacity;
    int line_index = LineAtRow(view_top_line);
    const TableRecord *sticky = history_capacity >= 2 ? StickyHeader(line_index) : nullptr;
    const bool pin_uses_history_row = sticky && visible_count == history_capacity;
    if (sticky && !pin_uses_history_row) ++visible_count;
    TerminalLine pinned_header = {};
    if (sticky)
    {
        FormatHeader(sticky, pinned_header.text, sizeof(pinned_header.text));
        pinned_header.len = (uint16_t)strlen(pinned_header.text);
        pinned_header.table_style = 2u;
        pinned_header.background = rgb(31, 57, 64);
        pinned_header.color = rgb(160, 232, 221);
    }
    placeholder_slot = show_prompt ? visible_count : -1;
    placeholder_y = base_y + (visible_count * line_height_px);
    if (input_box.idx >= 0)
    {
        uint8_t allow_input = show_prompt && !sacx_active &&
                              (!script_active || dihos_script_waiting_input(&script));
        ktextbox_set_enabled(input_box, allow_input);
        kgfx_obj *input_root = kgfx_obj_ref(ktextbox_root(input_box));
        if (input_root)
            input_root->visible = allow_input && active;
        if (allow_input && kwindow_focused(window))
            ktextbox_set_focus(input_box, 1u);
    }

    for (int i = 0; i < visible_handle_count; ++i)
    {
        if (row_backgrounds[i].idx >= 0)
        {
            kgfx_obj *background = kgfx_obj_ref(row_backgrounds[i]);
            if (background) background->visible = 0;
        }
        kgfx_obj *obj = kgfx_obj_ref(visible_handles[i]);
        if (obj)
            obj->visible = 0;
    }

    const int columns = GridColumns();
    for (int i = 0; i < visible_count; ++i)
    {
        kgfx_obj *obj = 0;
        TerminalLine *line = 0;
        int slot_idx = i;

        if (!EnsureVisibleHandle(slot_idx))
            break;

        obj = kgfx_obj_ref(visible_handles[slot_idx]);
        if (!obj || obj->kind != KGFX_OBJ_TEXT)
            break;

        const bool pinned = i == 0 && sticky;
        const int row = view_top_line + i - (sticky && !(follow_output && pin_uses_history_row));
        if (!pinned)
            while (line_index + 1 < line_count && (int)LineRow(line_index + 1) <= row)
                ++line_index;
        line = pinned ? &pinned_header : &Line(line_index);
        const int start = pinned ? 0 : (row - (int)LineRow(line_index)) * columns;
        int cell = 0, used = 0, shown = 0;
        static const char *const tags[] = {
            KTEXT_INLINE_COLOR_RESET, KTEXT_INLINE_COLOR("82DCCC"), KTEXT_INLINE_COLOR("C4A8F0"),
            KTEXT_INLINE_COLOR("E6C484"), KTEXT_INLINE_COLOR("8DBAF3"), KTEXT_INLINE_COLOR("84909D")
        };
        uint8_t previous_style = 0u;
        auto emit = [&](char ch, uint8_t style) {
            if (cell++ < start || shown >= columns ||
                (size_t)used + sizeof(KTEXT_INLINE_COLOR("FFFFFF")) >= sizeof(visible_text[i])) return;
            if (style != previous_style)
            {
                const size_t bytes = strlen(tags[style]);
                memcpy(visible_text[i] + used, tags[style], bytes);
                used += (int)bytes;
                previous_style = style;
            }
            ++shown;
            visible_text[i][used++] = ch;
        };
        const TableRecord *echo = line->echo_style;
        const uint32_t number = echo ? echo->first_line : 0u;
        bool numeric_field = false;
        for (uint16_t byte = 0; byte <= line->len && shown < columns; ++byte)
        {
            if (number && byte == (number == 1u ? echo->header.widths[0] : 0u))
            {
                if (number != 1u)
                    for (unsigned gap = 0; gap < echo->header.widths[0]; ++gap) emit(' ', 5u);
                int place = 10000;
                int padding = 7;
                while ((uint32_t)place > number) place /= 10;
                for (; place; place /= 10, --padding) emit((char)('0' + (number / (uint32_t)place) % 10u), 5u);
                while (padding--) emit(' ', 5u);
            }
            if (byte == line->len) break;
            const uint8_t ch = (uint8_t)line->text[byte];
            if ((ch & 0xc0u) == 0x80u) continue;
            uint8_t style = echo ? (uint8_t)echo->payload[byte] : 0u;
            if (line->table_style == 1u)
            {
                if (ch == ' ') numeric_field = false;
                if (ch >= '0' && ch <= '9' && (!byte || line->text[byte - 1u] == ' '))
                    numeric_field = true;
                if (numeric_field) style = 3u;
            }
            emit(ch >= ' ' && ch <= '~' ? (char)ch : ch == '\t' ? ' ' : '?', style);
        }
        visible_text[i][used] = 0;
        obj->u.text.font = font_ptr;
        obj->u.text.text = visible_text[i];
        obj->u.text.x = content_x;
        obj->u.text.y = base_y + (slot_idx * line_height_px);
        obj->u.text.scale = scale;
        obj->u.text.char_spacing = 1;
        obj->u.text.line_spacing = 0;
        obj->u.text.align = KTEXT_ALIGN_LEFT;
        obj->fill = line->color;
        if (line->table_style == 2u)
        {
            if (row_backgrounds[i].idx < 0)
            {
                row_backgrounds[i] = kgfx_obj_add_rect(content_x, obj->u.text.y, content_width,
                                                      line_height_px, 0, line->background, 0);
                kgfx_obj_set_parent(row_backgrounds[i], kwindow_root(window));
                kgfx_obj_set_clip_to_parent(row_backgrounds[i], 1);
            }
            kgfx_obj *background = kgfx_obj_ref(row_backgrounds[i]);
            if (background)
            {
                background->fill = line->background;
                background->u.rect.x = content_x;
                background->u.rect.y = obj->u.text.y;
                background->u.rect.w = content_width;
                background->u.rect.h = line_height_px;
                background->visible = active ? 1u : 0u;
            }
        }
        obj->alpha = 255;
        obj->visible = active ? 1u : 0u;
        obj->clip_to_parent = 1;
    }

    if (placeholder_slot >= 0 && EnsureVisibleHandle(placeholder_slot))
    {
        prompt = GridPrompt(prompt);
        kgfx_obj *obj = kgfx_obj_ref(visible_handles[placeholder_slot]);
        if (obj && obj->kind == KGFX_OBJ_TEXT)
        {
            obj->u.text.font = font_ptr;
            obj->u.text.text = prompt ? prompt : "";
            obj->u.text.x = content_x;
            obj->u.text.y = base_y + (placeholder_slot * line_height_px);
            obj->u.text.scale = scale;
            obj->u.text.char_spacing = 1;
            obj->u.text.line_spacing = 0;
            obj->u.text.align = KTEXT_ALIGN_LEFT;
            obj->fill = rgb(123, 218, 199);
            obj->alpha = 255;
            obj->visible = active ? 1u : 0u;
            obj->clip_to_parent = 1;
        }
    }

    if (show_prompt)
        LayoutInputBox(placeholder_y, prompt);
    if (editor_rows)
        DrawInlineEditor(visible_count, editor_rows);
}

void Terminal::Initialize(kfont *font, const char *title, int new_slot_index)
{
    dihos_shell_io io;

    ResetState();
    slot_index = new_slot_index;
    x = 1000 - (new_slot_index * 34);
    y = 10 + (new_slot_index * 34);
    if (x < 40)
        x = 40 + (new_slot_index * 12);
    if (y > 180)
        y = 30 + (new_slot_index * 18);

    memset(&io, 0, sizeof(io));
    io.print = terminal_session_print;
    io.print_inline = terminal_session_print_inline;
    io.warn = terminal_session_warn;
    io.error = terminal_session_error;
    io.success = terminal_session_success;
    io.clear = terminal_session_clear;
    io.console_text = terminal_session_console_text;
    io.set_title = terminal_session_set_title;
    io.columns = [](void *user) -> uint32_t {
        return (uint32_t)static_cast<Terminal *>(user)->GridColumns();
    };
    io.foreground = [](const char *raw, const char *friendly, const char *arg_raw,
                       const char *arg_friendly, void *user) {
        return static_cast<Terminal *>(user)->LaunchForeground(raw, friendly, arg_raw, arg_friendly);
    };
    io.table = [](const char *text, uint8_t header, void *user) {
        static_cast<Terminal *>(user)->PrintTable(text, header != 0u);
    };
    io.present_table = [](const char *text, const dihos_table_column *columns, uint32_t count,
                          const char *const *values, void *user) {
        static_cast<Terminal *>(user)->PresentTable(text, columns, count, values);
    };
    io.environment = [](int clear, void *user) {
        return static_cast<Terminal *>(user)->EnvironmentCommand(clear != 0);
    };
    io.run_script = [](const char *raw, const char *friendly, const char *const *args,
                       uint32_t count, void *user) {
        return static_cast<Terminal *>(user)->StartInteractiveScript(raw, friendly, args, count);
    };
    io.replay_columns = [](uint32_t selector, char *labels, uint32_t cap, void *user) {
        return static_cast<Terminal *>(user)->ReplayColumns(selector, labels, cap);
    };
    io.page = [](const char *path, const char *text, uint32_t length, void *user) {
        return static_cast<Terminal *>(user)->OpenPage(path, text, length);
    };
    io.replay = [](uint32_t selector, dihos_replay_buffer *out, void *user) {
        return static_cast<Terminal *>(user)->ReplayOutput(selector, out);
    };
    io.mode = [](uint32_t kind, const char *path, void *user) {
        return static_cast<Terminal *>(user)->OpenToolMode(kind, path);
    };
    io.colored = [](const char *text, uint32_t fg, uint32_t bg, void *user) {
        static_cast<Terminal *>(user)->PrintColored(text, fg, bg);
    };
    io.user = this;
    if (!slot_index)
        io.preferences = [](const char *action, void *user) {
            return static_cast<Terminal *>(user)->Preferences(action);
        };
    io.variables = [](uint32_t **count, void *user) -> dihos_script_var * {
        auto &terminal = *static_cast<Terminal *>(user);
        if (!terminal.EnsurePromptScript()) return nullptr;
        *count = &terminal.sac->var_count;
        return terminal.sac->vars;
    };
    dihos_shell_session_init(&shell, &io);

    if (font)
    {
        grid_font = *font;
        grid_font.fixed_advance = 1u;
        font_ptr = &grid_font;
    }
    window = kwindow_create(x, y, width, height, z + new_slot_index, font_ptr, title ? title : "Terminal", &window_style);
    if (window.idx < 0)
        return;

    initialized = 1;

    if (font_ptr)
    {
        ktextbox_style input_style = ktextbox_style_default();
        input_style.fill = window_style.body_fill;
        input_style.hover_fill = window_style.body_fill;
        input_style.focus_fill = window_style.body_fill;
        input_style.outline = window_style.body_fill;
        input_style.focus_outline = window_style.body_fill;
        input_style.outline_width = 0;
        input_style.padding_x = 0;
        input_style.padding_y = 0;
        input_style.text_scale = scale;
        input_box = ktextbox_add_rect(0, 0, 10, 10, 2, font_ptr, &input_style,
                                      terminal_input_submit, this);
        if (input_box.idx >= 0)
        {
            kgfx_obj_set_parent(ktextbox_root(input_box), kwindow_root(window));
            ktextbox_set_decoration(input_box, [](const char *text, uint8_t *styles, char *suffix,
                                                  uint32_t cap, void *user) {
                static_cast<Terminal *>(user)->DecorateInput(text, styles, suffix, cap);
            });
            ktextbox_set_paste_callback(input_box, [](const char *text, uint32_t first, uint32_t last, void *user) {
                return static_cast<Terminal *>(user)->PasteIntoSacPrompt(text, first, last);
            });
            ktextbox_set_focus(input_box, 1);
        }
    }

    (void)SyncLayoutFromWindow();
    RefreshVisibleLines();

    KFile f;
    if (slot_index == 0 &&
        kfile_storage_writable() &&
        kfile_open(&f, "0:/OS/System/Logs/terminal.txt",
                   KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC) == 0)
    {
        kfile_close(&f);
    }

    log_line_clear();
    log_pending_clear();
}

void Terminal::Clear()
{
    argument_completion.valid = false;
    terminal_log_flush_pending();
    ClearRecords();
    row_origin = 0u;
    line_count = 0;
    transcript_rows = 0;
    line_open = 0;
    view_top_line = 0;
    follow_output = true;
    if (input_box.idx >= 0)
        ktextbox_clear(input_box);
    RefreshVisibleLines();
}

void Terminal::ClearNoFlush()
{
    argument_completion.valid = false;
    ClearRecords();
    row_origin = 0u;
    line_count = 0;
    transcript_rows = 0;
    line_open = 0;
    view_top_line = 0;
    follow_output = true;
    if (input_box.idx >= 0)
        ktextbox_clear(input_box);
    RefreshVisibleLines();
}

static bool prompt_uses_variables(const char *text)
{
    if (strchr(text, '$')) return true;
    for (const char *p = text; (p = strchr(p, '%')); ++p)
    {
        if (p[1] == '%') return true;
        const char *end = p + 1;
        while ((*end >= 'a' && *end <= 'z') || (*end >= 'A' && *end <= 'Z') || *end == '_') ++end;
        if (end > p + 1 && *end == '%') return true;
    }
    return false;
}

void Terminal::SubmitInput(const char *text)
{
    argument_completion.valid = false;
    const char *prompt = InputPrompt();
    char echoed[DIHOS_SHELL_PROMPT_CAP + DIHOS_SHELL_LINE_CAP];
    char submitted[DIHOS_SHELL_LINE_CAP];

    echoed[0] = 0;
    submitted[0] = 0;
    if (text)
        strncpy(submitted, text, sizeof(submitted) - 1u);
    submitted[sizeof(submitted) - 1u] = 0;

    if (InputMode() == DIHOS_MODE_NONE && !script_active && !sacx_active &&
        (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)))
    {
        OpenInlineDraft(submitted[0] || !sac || !sac->draft_length ? submitted : nullptr, true);
        return;
    }

    if (script_active && script.active_prompt)
    {
        if (input_box.idx >= 0) ktextbox_clear(input_box);
        PrintInputEcho(prompt, submitted);
        line_open = 0;
        dihos_script_submit_input(&script, submitted);
        RefreshVisibleLines();
        return;
    }
    if (script_active && dihos_script_waiting_input(&script))
    {
        ksb builder;
        ksb_init(&builder, echoed, sizeof(echoed));
        ksb_puts(&builder, ScriptInputTail());
        ksb_puts(&builder, submitted);
        if (dihos_script_submit_input(&script, submitted))
        {
            Error("SAC could not store the input.");
            return;
        }
        if (input_box.idx >= 0) ktextbox_clear(input_box);
        line_open = 0;
        replay_excluded = true;
        Print(echoed);
        replay_excluded = false;
        return;
    }
    if (input_box.idx >= 0) ktextbox_clear(input_box);

    if (sacx_active)
    {
        Print("sacx app is running; shell input is disabled in this terminal");
        RefreshVisibleLines();
        return;
    }

    if (tool_mode.attached_job)
    {
        (void)dihos_shell_mode_execute(&shell, &tool_mode, submitted);
        RefreshVisibleLines();
        return;
    }
    PrintInputEcho(prompt, submitted);
    if (++last_result == 0u) ++last_result;
    current_result = last_result;

    if (ActiveModeHistory())
    {
        const char *command = submitted;
        while (*command == ' ' || *command == '\t') ++command;
        RememberModeLine(strcmp(command, "quit") == 0 ? nullptr : submitted);
    }
    if (tool_mode.kind != DIHOS_MODE_NONE)
    {
        if (dihos_shell_mode_execute(&shell, &tool_mode, submitted) == 1)
            dihos_shell_mode_close(&tool_mode);
    }
    else if (submitted[0])
    {
        if (strchr(submitted, '&') && dihos_shell_background_prompt(&shell, submitted, &prompt_status))
        {
            current_result = 0u;
            line_open = 0;
            RefreshVisibleLines();
            return;
        }
        if (dihos_script_is_statement(submitted) || ProfileCall(submitted))
        {
            dihos_shell_remember(&shell, submitted);
            prompt_status = StartPromptScript(submitted);
        }
        else
        {
            char expanded[DIHOS_SHELL_LINE_CAP];
            const char *command = submitted;
            if (prompt_uses_variables(submitted))
            {
                const int result = dihos_script_expand_prompt(&script, &shell, sac ? sac->vars : nullptr,
                    sac ? sac->var_count : 0u, prompt_status, submitted, expanded, sizeof(expanded));
                command = result ? nullptr : expanded;
            }
            if (command)
            {
                BeginOutputBatch();
                prompt_status = dihos_shell_execute_prompt(&shell, command, submitted);
                output_batch = false;
            }
            else
            {
                dihos_shell_remember(&shell, submitted);
                prompt_status = -1;
            }
        }
    }
    current_result = 0u;
    line_open = 0;
    RefreshVisibleLines();
}

static const char *style_shell_input(const char *text, uint8_t *styles, bool grouped);
#include "terminal_sac_input.inc"

static const char *style_shell_input(const char *text, uint8_t *styles, bool grouped)
{
    uint32_t word = 0u, offset = 0u;
    const char *prefix = text;
    while (text[offset])
    {
        const char ch = text[offset];
        if (ch == ' ' || ch == '\t') { ++offset; continue; }
        if (ch == '|' || ch == '&' || ch == ';' || ch == '>')
        {
            styles[offset++] = 3u;
            word = 0u;
            prefix = text + offset;
            continue;
        }
        if (word == 0u && ch == '^')
        {
            uint32_t end = offset + 1u;
            if (text[end] == '^') ++end;
            else while (text[end] >= '0' && text[end] <= '9') ++end;
            if (!text[end] || text[end] == ' ' || text[end] == '\t')
            {
                while (offset < end) styles[offset++] = 3u;
                prefix = text + offset;
                continue;
            }
        }
        const uint32_t begin = offset;
        uint32_t equal = 0u;
        char quote = 0;
        while (text[offset])
        {
            const char c = text[offset];
            if (!quote && (c == ' ' || c == '\t' || c == '|' || c == '&' || c == ';' || c == '>'))
                break;
            if (!quote && c == '=' && !equal) equal = offset + 1u;
            if (c == '\\' && text[offset + 1u])
            {
                styles[offset++] = quote ? 2u : 0u;
                styles[offset++] = quote ? 2u : 0u;
                continue;
            }
            if (c == quote)
            {
                styles[offset++] = 2u;
                quote = 0;
                continue;
            }
            if (!quote && (c == '"' || c == '\''))
                quote = c;
            styles[offset++] = quote ? 2u : 0u;
        }
        if (word == 0u || (word == 1u && grouped))
        {
            for (uint32_t i = begin; i < offset; ++i)
                if (!styles[i]) styles[i] = 1u;
        }
        if (equal)
            for (uint32_t i = begin; i < equal; ++i)
                if (!styles[i]) styles[i] = 4u;
        ++word;
    }

    return prefix;
}

void Terminal::CompleteMainInput(const char *text, const char *prefix, char *suffix, uint32_t cap) const
{
    if (!cap) return;
    if (dihos_shell_complete_reference(&shell, sac ? sac->vars : nullptr, sac ? sac->var_count : 0,
                                       text, suffix, cap)) return;
    if (sac)
    {
        const char *end = text + strlen(text);
        const char *name = end;
        while (name > text && sac_identifier(name[-1])) --name;
        const bool braces = name > text && name[-1] == '{';
        const char *marker = braces ? name - 1 : name;
        if (marker > text && marker[-1] == '$' && (marker - text < 2 || marker[-2] != '$'))
        {
            const size_t typed = (size_t)(end - name);
            const char *first = nullptr;
            size_t shared = 0;
            unsigned matches = 0;
            for (uint32_t i = 0; i < sac->var_count; ++i)
            {
                const char *candidate = sac->vars[i].name;
                if (strncmp(candidate, name, typed)) continue;
                if (!matches)
                {
                    first = candidate;
                    shared = strlen(candidate);
                }
                else
                {
                    size_t same = typed;
                    while (same < shared && first[same] == candidate[same]) ++same;
                    shared = same;
                }
                ++matches;
            }
            const bool close = braces && matches == 1;
            if (matches && shared - typed + close < cap)
            {
                memcpy(suffix, first + typed, shared - typed);
                if (close) suffix[shared++ - typed] = '}';
                suffix[shared - typed] = 0;
            }
            return;
        }
    }
    if (CompleteArguments(shell, text, suffix, cap)) return;
    while (*prefix == ' ' || *prefix == '\t') ++prefix;
    char complete[DIHOS_SHELL_LINE_CAP];
    if (dihos_shell_complete(prefix, complete, sizeof(complete)) ||
        dihos_shell_mode_complete(DIHOS_MODE_SAC, prefix, complete, sizeof(complete)))
    {
        strncpy(suffix, complete + strlen(prefix), cap - 1u);
        suffix[cap - 1u] = 0;
    }
}

void Terminal::DecorateInput(const char *text, uint8_t *styles, char *suggestion, uint32_t cap)
{
    if (script_active && script.active_prompt)
    {
        style_shell_input(text, styles, false);
        dihos_script_prompt_complete(&script, text, suggestion, cap);
        return;
    }
    if (script_active || tool_mode.attached_job || tool_mode.job_control) return;
    if (tool_mode.kind != DIHOS_MODE_NONE)
    {
        style_shell_input(text, styles, false);
        CompleteSubshell(text, suggestion, cap);
        return;
    }
    const char *prefix = style_shell_input(text, styles, true);
    if (dihos_script_is_statement(text))
    {
        memset(styles, 0, strlen(text));
        style_sac_input(text, styles);
    }
    else
    {
        style_shell_variables(text, styles);
    }
    CompleteMainInput(text, prefix, suggestion, cap);
}

void Terminal::PrintInputEcho(const char *prompt, const char *text, bool numbered)
{
    if (terminal_quiet) return;
    uint8_t single_line_styles[DIHOS_SHELL_LINE_CAP];
    uint8_t *styles = numbered ? sac->draft_styles : single_line_styles;
    memset(styles, 0, strlen(text));
    if (numbered) style_prompt_draft(text, styles);
    else DecorateInput(text, styles, nullptr, 0u);

    BeginOutputBatch();
    line_open = 0;
    replay_excluded = true;
    const uint32_t prefix = prompt ? (uint32_t)strlen(prompt) : 0u;
    if (prefix)
    {
        terminal_log_write_text("", prompt, 0);
        WriteStyledText(prompt, white, 0, nullptr, prefix);
    }
    terminal_log_write_text("", text, 1);
    WriteStyledText(text, white, 1, styles, prefix, numbered);
    replay_excluded = false;
    EndOutputBatch();
}

void Terminal::PrintTable(const char *text, bool header)
{
    if (terminal_quiet) return;
    terminal_log_write_text("", text, 0);
    line_open = 0;
    table_style = header ? 2u : 1u;
    output_background = rgb(31, 57, 64);
    WriteStyledText(text, header ? rgb(160, 232, 221) : white, 0);
    table_style = 0u;
}

void Terminal::PrintColored(const char *text, uint32_t fg, uint32_t bg)
{
    if (terminal_quiet) return;
    terminal_log_write_text("", text, 1);
    line_open = 0;
    const kcolor foreground = fg < 0x1000000u ? rgb(fg >> 16, fg >> 8, fg) : white;
    if (bg < 0x1000000u)
    {
        table_style = 2u;
        output_background = rgb(bg >> 16, bg >> 8, bg);
    }
    WriteStyledText(text, foreground, 1);
    table_style = 0u;
}

int Terminal::LaunchForeground(const char *raw, const char *friendly,
                               const char *arg_raw, const char *arg_friendly)
{
    if (!raw || ProgramActive() || visual_active || !Visible()) return -1;
    return StartProgramWithArg(raw, friendly, arg_raw, arg_friendly, TERMINAL_OPEN_FLAG_FOREGROUND);
}

#include "terminal_script_gui.inc"

bool Terminal::EnsurePromptScript()
{
    if (sac) return true;
    const uint64_t pages = (sizeof(*sac) + 4095u) / 4096u;
    sac = static_cast<SacSession *>(pmem_alloc_pages(pages));
    if (!sac)
    {
        Error("Could not allocate space for the terminal environment.");
        return false;
    }
    memset(sac, 0, sizeof(*sac));
    return true;
}

void Terminal::ReleasePromptScript()
{
    if (!sac) return;
    pmem_free_pages(sac, (sizeof(*sac) + 4095u) / 4096u);
    sac = nullptr;
}

#include "terminal_store.inc"
#include "terminal_session.inc"

int Terminal::EnvironmentCommand(bool clear)
{
    if (clear)
    {
        if (sac)
        {
            memset(sac->vars, 0, sac->var_count * sizeof(sac->vars[0]));
            sac->var_count = 0u;
        }
        Success("Cleared this terminal's variables.");
    }
    else if (!sac || !sac->var_count)
        Print("This terminal has no variables.");
    else
    {
        for (uint32_t i = 0; i < sac->var_count; ++i)
        {
            const auto &var = sac->vars[i];
            PrintInline(var.name);
            PrintInline(" = ");
            Print(var.value);
        }
    }
    return 0;
}

int Terminal::StartPromptScript(const char *text)
{
    if (!EnsurePromptScript()) return -1;
    char *combined = nullptr;
    uint64_t pages = 0;
    if (*sac->definitions)
    {
        const size_t length = strlen(text), extra = strlen(sac->definitions);
        pages = (length + extra + 2 + 4095u) / 4096u;
        combined = static_cast<char *>(pmem_alloc_pages(pages));
        if (!combined) { Error("Not enough memory for profile functions."); return -1; }
        memcpy(combined, text, length);
        combined[length] = '\n';
        memcpy(combined + length + 1, sac->definitions, extra + 1);
        text = combined;
    }
    const int result = dihos_script_load_text(&script, &shell, text, sac->vars, sac->var_count);
    if (combined) pmem_free_pages(combined, pages);
    if (result) return result;
    EnableScriptGui();
    prompt_script = true;
    interactive_script_result = current_result;
    script_active = program_window_expected_visible = 1u;
    script_done_reported = 0u;
    return 0;
}

int Terminal::StartInteractiveScript(const char *raw, const char *friendly,
                                     const char *const *args, uint32_t count)
{
    if (script_active || sacx_active) return -1;
    const int rc = dihos_script_load_file_with_args(&script, &shell, raw, friendly, "", args, count);
    if (rc) return rc;
    EnableScriptGui();
    prompt_script = false;
    script_active = program_window_expected_visible = 1u;
    script_done_reported = 0u;
    interactive_script_result = current_result;
    return 0;
}

void Terminal::BeginOutputBatch()
{
    (void)SyncLayoutFromWindow();
    batch_columns = GridColumns();
    output_batch = true;
    output_changed = false;
}

void Terminal::EndOutputBatch()
{
    output_batch = false;
    if (output_changed) RefreshVisibleLines();
}

void Terminal::WriteStyledText(const char *text, kcolor color, int force_new_line,
                               const uint8_t *styles, uint32_t prompt_bytes, bool numbered)
{
    if (!font_ptr || !text) return;

    if (!output_batch) (void)SyncLayoutFromWindow();
    const bool was_at_bottom = IsAtBottom();
    const int columns = output_batch ? batch_columns : GridColumns();
    uint32_t number = numbered ? 1u : 0u;
    auto append_cells = [&](TerminalLine &line, uint16_t cells) {
        const int previous = line.cells ? (line.cells - 1) / columns : 0;
        line.cells += cells;
        transcript_rows += (line.cells - 1) / columns - previous;
    };
    auto assign_number = [&](TerminalLine &line, uint32_t number) {
        if (!line.echo_style || !number || line.echo_style->first_line) return;
        line.echo_style->first_line = number;
        line.echo_style->header.widths[0] = (uint8_t)prompt_bytes;
        append_cells(line, (uint16_t)(number == 1u ? 7u : 7u + prompt_bytes));
    };

    if (line_open)
    {
        const kcolor previous = Line(line_count - 1).color;
        if (previous.r != color.r || previous.g != color.g || previous.b != color.b ||
            Line(line_count - 1).result != current_result ||
            Line(line_count - 1).replay_excluded != replay_excluded)
            line_open = 0;
    }

    bool start_of_line = true;
    for (const char *p = text; *p; ++p)
    {
        if (*p == '\r' && p[1] == '\n')
            continue;
        if (line_open && Line(line_count - 1).len == LINE_TEXT_CAP - 1 && *p != '\n')
        {
            Line(line_count - 1).continued = 1u;
            line_open = 0;
        }
        const int idx = EnsureEditableLine(color);
        if (idx < 0)
            break;
        TerminalLine &line = Line(idx);
        if ((styles || prompt_bytes) && !line.echo_style)
        {
            line.echo_style = AllocateRecord();
            if (line.echo_style)
            {
                line.echo_style->first_line = 0u;
                memset(line.echo_style->payload, 0, line.len);
            }
        }
        if (start_of_line) assign_number(line, number);
        start_of_line = *p == '\n';
        if (start_of_line)
        {
            if (number) ++number;
            line_open = 0;
            continue;
        }
        if (line.echo_style)
            line.echo_style->payload[line.len] = styles ? (char)styles[p - text] : 1;
        line.text[line.len++] = *p;
        line.text[line.len] = 0;
        if (((uint8_t)*p & 0xc0u) != 0x80u)
            append_cells(line, 1u);
    }
    if (force_new_line && (!*text || text[strlen(text) - 1u] != '\n'))
    {
        (void)EnsureEditableLine(color);
        line_open = 0;
    }
    if (was_at_bottom) ScrollToBottom();

    if (output_batch) output_changed = true;
    else RefreshVisibleLines();
}

void Terminal::PrintInline(const char *text)
{
    if (terminal_quiet)
        return;

    terminal_log_write_text("", text, 0);
    WriteStyledText(text, white, 0);
}

void Terminal::Print(const char *text)
{
    if (terminal_quiet)
        return;

    terminal_log_write_text("", text, 1);
    WriteStyledText(text, white, 1);
}

void Terminal::Warn(const char *text)
{
    if (terminal_quiet)
        return;

    terminal_log_write_text("[WARN] ", text, 1);
    WriteStyledText(text, orange, 1);
}

void Terminal::Error(const char *text)
{
    if (terminal_quiet)
        return;

    terminal_log_write_text("[ERROR] ", text, 1);
    const bool old_exclusion = replay_excluded;
    replay_excluded = true;
    line_open = 0;
    WriteStyledText(text, red, 1);
    replay_excluded = old_exclusion;
}

void Terminal::Success(const char *text)
{
    if (terminal_quiet)
        return;

    terminal_log_write_text("[SUCCESS] ", text, 1);
    WriteStyledText(text, green, 1);
}

int Terminal::CopyConsoleText(char *out, uint32_t cap) const
{
    uint32_t total = 0u;
    uint32_t skip = 0u;
    uint32_t len = 0u;

    if (!out || cap == 0u)
        return -1;

    out[0] = 0;
    for (int i = 0; i < line_count; ++i)
        total += (uint32_t)Line(i).len + (Line(i).continued ? 0u : 1u);

    if (total + 1u > cap)
        skip = total - (cap - 1u);

    for (int i = 0; i < line_count && len + 1u < cap; ++i)
    {
        for (uint32_t j = 0u; j < Line(i).len && len + 1u < cap; ++j)
        {
            if (skip)
            {
                --skip;
                continue;
            }
            out[len++] = Line(i).text[j];
        }

        if (!Line(i).continued && len + 1u < cap)
        {
            if (skip)
            {
                --skip;
            }
            else
            {
                out[len++] = '\n';
            }
        }
    }

    out[len] = 0;
    return 0;
}

uint32_t Terminal::VisualPackArgb(kcolor color) const
{
    return 0xFF000000u | ((uint32_t)color.r << 16) | ((uint32_t)color.g << 8) | (uint32_t)color.b;
}

void Terminal::VisualResetState()
{
    visual_active = 0u;
    visual_dirty = 0u;
    visual_fullscreen = 0u;
    visual_title[0] = 0;
    visual_cols = 0;
    visual_rows = 0;
    visual_requested_rows = 0;
    visual_start_line = -1;
    visual_reserved_rows = 0;
    visual_cell_w = 1;
    visual_cell_h = 1;
    visual_argb_w = 0u;
    visual_argb_h = 0u;
    if (visual_image.idx >= 0)
    {
        kgfx_obj *obj = kgfx_obj_ref(visual_image);
        if (obj)
            obj->visible = 0u;
    }

    for (int i = 0; i < VISUAL_MAX_COLS * VISUAL_MAX_ROWS; ++i)
    {
        visual_cells[i].ch = ' ';
        visual_cells[i].fg = white;
        visual_cells[i].bg = window_style.body_fill;
    }
}

void Terminal::VisualHideNormalObjects()
{
    if (auto *cursor = kgfx_obj_ref(draft_cursor)) cursor->visible = 0;
    for (int i = 0; i < visible_handle_count; ++i)
    {
        if (row_backgrounds[i].idx >= 0)
        {
            kgfx_obj *background = kgfx_obj_ref(row_backgrounds[i]);
            if (background) background->visible = 0;
        }
        kgfx_obj *obj = kgfx_obj_ref(visible_handles[i]);
        if (obj)
            obj->visible = 0u;
    }

    if (input_box.idx >= 0)
    {
        ktextbox_set_focus(input_box, 0u);
        ktextbox_set_enabled(input_box, 0u);
        kgfx_obj *root = kgfx_obj_ref(ktextbox_root(input_box));
        if (root)
            root->visible = 0u;
    }
}

void Terminal::VisualRestoreNormalObjects()
{
    if (input_box.idx >= 0)
    {
        kgfx_obj *root = kgfx_obj_ref(ktextbox_root(input_box));
        uint8_t visible = (window.idx >= 0 && kwindow_visible(window)) ? 1u : 0u;
        if (root)
            root->visible = visible;
        ktextbox_set_enabled(input_box, visible);
    }
}

void Terminal::VisualFillRect(uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, kcolor color)
{
    if (!visual_argb || x0 >= visual_argb_w || y0 >= visual_argb_h)
        return;
    if (x0 + w > visual_argb_w)
        w = visual_argb_w - x0;
    if (y0 + h > visual_argb_h)
        h = visual_argb_h - y0;

    uint32_t px = VisualPackArgb(color);
    for (uint32_t y = 0u; y < h; ++y)
    {
        uint32_t *row = visual_argb + (uint64_t)(y0 + y) * visual_argb_w + x0;
        for (uint32_t x = 0u; x < w; ++x)
            row[x] = px;
    }
}

int Terminal::VisualEnsureSurface()
{
    if (visual_fullscreen)
        return VisualEnsureFullscreenSurface();
    return VisualEnsureInlineSurface();
}

int Terminal::VisualEnsureInlineSurface()
{
    int new_cols = 0;
    int new_rows = visual_requested_rows > 0 ? visual_requested_rows : 16;

    if (!font_ptr || window.idx < 0)
        return 0;

    (void)SyncLayoutFromWindow();
    visual_cell_w = (int)ktext_scale_mul_px(font_ptr->w, scale) + 1;
    visual_cell_h = line_height_px;
    if (visual_cell_w < 1)
        visual_cell_w = 1;
    if (visual_cell_h < 1)
        visual_cell_h = 1;

    new_cols = content_width / visual_cell_w;
    if (new_cols < 1)
        new_cols = 1;
    if (new_cols > VISUAL_MAX_COLS)
        new_cols = VISUAL_MAX_COLS;
    if (new_rows < 1)
        new_rows = 1;
    if (new_rows > VISUAL_MAX_ROWS)
        new_rows = VISUAL_MAX_ROWS;

    if (visual_cols != new_cols || visual_rows != new_rows)
    {
        visual_cols = new_cols;
        visual_rows = new_rows;
        VisualClear();
    }

    if (visual_start_line < 0)
    {
        line_open = 0;
        while (line_count + new_rows >= LINE_HISTORY_MAX)
            DropOldestLine();
        visual_start_line = line_count;
        visual_reserved_rows = new_rows;
        for (int i = 0; i < new_rows && line_count < LINE_HISTORY_MAX; ++i)
        {
            TerminalLine *line = &Line(line_count++);
            *line = {};
            line->replay_excluded = true;
            line->continued = 0u;
            line->table_style = 0u;
            line->color = white;
            line->text[0] = 0;
        }
        ReflowRows(visual_start_line);
        ScrollToBottom();
    }

    return visual_start_line >= 0;
}

int Terminal::VisualEnsureFullscreenSurface()
{
    kgfx_obj *root = 0;
    int new_cols = 0;
    int new_rows = 0;
    int new_cell_w = 1;
    int new_cell_h = 1;
    uint32_t new_w = 0u;
    uint32_t new_h = 0u;
    uint64_t bytes = 0u;
    uint64_t pages = 0u;

    if (!font_ptr || window.idx < 0)
        return 0;

    root = kgfx_obj_ref(kwindow_root(window));
    if (!root || root->kind != KGFX_OBJ_RECT)
        return 0;

    (void)SyncLayoutFromWindow();
    new_cell_w = (int)ktext_scale_mul_px(font_ptr->w, scale) + 1;
    new_cell_h = line_height_px;
    if (new_cell_w < 1)
        new_cell_w = 1;
    if (new_cell_h < 1)
        new_cell_h = 1;

    new_cols = content_width / new_cell_w;
    new_rows = content_height / new_cell_h;
    if (new_cols < 1)
        new_cols = 1;
    if (new_rows < 1)
        new_rows = 1;
    if (new_cols > VISUAL_MAX_COLS)
        new_cols = VISUAL_MAX_COLS;
    if (new_rows > VISUAL_MAX_ROWS)
        new_rows = VISUAL_MAX_ROWS;

    new_w = (uint32_t)(new_cols * new_cell_w);
    new_h = (uint32_t)(new_rows * new_cell_h);
    bytes = (uint64_t)new_w * (uint64_t)new_h * 4u;
    pages = (bytes + 4095u) / 4096u;
    if (!pages)
        return 0;

    if (visual_argb_w != new_w || visual_argb_h != new_h)
    {
        if (visual_image.idx >= 0)
        {
            (void)kgfx_obj_destroy(visual_image);
            visual_image.idx = -1;
        }
        if (visual_argb && visual_argb_pages)
        {
            pmem_free_pages(visual_argb, visual_argb_pages);
            visual_argb = 0;
            visual_argb_pages = 0u;
        }
        visual_argb = (uint32_t *)pmem_alloc_pages(pages);
        if (!visual_argb)
        {
            visual_argb_w = 0u;
            visual_argb_h = 0u;
            return 0;
        }
        visual_argb_pages = pages;
        visual_argb_w = new_w;
        visual_argb_h = new_h;
        visual_dirty = 1u;
    }

    if (visual_cols != new_cols || visual_rows != new_rows ||
        visual_cell_w != new_cell_w || visual_cell_h != new_cell_h)
    {
        visual_cols = new_cols;
        visual_rows = new_rows;
        visual_cell_w = new_cell_w;
        visual_cell_h = new_cell_h;
        VisualClear();
        if (visual_title[0])
        {
            int title_len = (int)strlen(visual_title);
            int title_x = (visual_cols - title_len) / 2;
            if (title_x < 0)
                title_x = 0;
            VisualText(title_x, 0, visual_title, green_yellow, window_style.body_fill);
        }
    }

    if (visual_image.idx < 0)
    {
        visual_image = kgfx_obj_add_image(visual_argb, visual_argb_w, visual_argb_h,
                                          content_x, content_y, visual_argb_w);
        if (visual_image.idx < 0)
            return 0;
        kgfx_obj_set_parent(visual_image, kwindow_root(window));
    }

    {
        kgfx_obj *obj = kgfx_obj_ref(visual_image);
        if (obj && obj->kind == KGFX_OBJ_IMAGE)
        {
            obj->u.image.x = content_x;
            obj->u.image.y = content_y;
            obj->u.image.w = visual_argb_w;
            obj->u.image.h = visual_argb_h;
            obj->u.image.src_w = visual_argb_w;
            obj->u.image.src_h = visual_argb_h;
            obj->u.image.argb = visual_argb;
            obj->u.image.stride_px = visual_argb_w;
            obj->visible = visual_active ? 1u : 0u;
            obj->clip_to_parent = 1u;
        }
    }

    return 1;
}

void Terminal::VisualRenderToImage()
{
    char glyph[2];

    if (!VisualEnsureSurface() || !visual_argb || !font_ptr)
        return;

    for (int row = 0; row < visual_rows; ++row)
    {
        for (int col = 0; col < visual_cols; ++col)
        {
            VisualCell *cell = &visual_cells[row * VISUAL_MAX_COLS + col];
            uint32_t px = (uint32_t)(col * visual_cell_w);
            uint32_t py = (uint32_t)(row * visual_cell_h);
            VisualFillRect(px, py, (uint32_t)visual_cell_w, (uint32_t)visual_cell_h, cell->bg);
        }
    }

    if (kgfx_target_argb_begin(visual_argb, visual_argb_w, visual_argb_h, visual_argb_w) == 0)
    {
        glyph[1] = 0;
        for (int row = 0; row < visual_rows; ++row)
        {
            for (int col = 0; col < visual_cols; ++col)
            {
                VisualCell *cell = &visual_cells[row * VISUAL_MAX_COLS + col];
                if (cell->ch == ' ' || cell->ch == 0)
                    continue;
                glyph[0] = cell->ch;
                ktext_draw_str(font_ptr, col * visual_cell_w, row * visual_cell_h,
                               glyph, cell->fg, 255u, scale);
            }
        }
        kgfx_target_argb_end();
    }

    if (visual_image.idx >= 0)
        kgfx_image_touch(visual_image);
    visual_dirty = 0u;
}

void Terminal::VisualPresentInline()
{
    int was_at_bottom = IsAtBottom();

    if (!VisualEnsureInlineSurface())
        return;

    for (int row = 0; row < visual_rows && row < visual_reserved_rows; ++row)
    {
        int line_idx = visual_start_line + row;
        TerminalLine *line = 0;
        if (line_idx < 0 || line_idx >= line_count)
            continue;
        line = &Line(line_idx);
        line->len = 0;
        line->color = white;
        for (int col = 0; col < visual_cols && line->len + 1 < LINE_TEXT_CAP; ++col)
        {
            VisualCell *cell = &visual_cells[row * VISUAL_MAX_COLS + col];
            line->text[line->len++] = cell->ch ? cell->ch : ' ';
        }
        while (line->len > 0 && line->text[line->len - 1u] == ' ')
            --line->len;
        line->text[line->len] = 0;
        line->cells = line->len;
    }

    if (visual_start_line >= 0)
        ReflowRows(visual_start_line);
    if (was_at_bottom)
        ScrollToBottom();
    visual_dirty = 0u;
    RefreshVisibleLines();
}

void Terminal::VisualBegin(const char *title)
{
    VisualBeginEx(title, 0u, 0u);
}

void Terminal::VisualBeginEx(const char *title, uint32_t flags, uint32_t rows)
{
    visual_active = 1u;
    visual_fullscreen = (flags & TERMINAL_VISUAL_FLAG_FULLSCREEN) ? 1u : 0u;
    visual_requested_rows = rows ? (int)rows : (visual_fullscreen ? 0 : 16);
    visual_start_line = -1;
    visual_reserved_rows = 0;
    strncpy(visual_title, title ? title : "", sizeof(visual_title) - 1u);
    visual_title[sizeof(visual_title) - 1u] = 0;
    if (visual_fullscreen && visual_title[0])
        SetTitle(visual_title);
    if (visual_fullscreen)
        VisualHideNormalObjects();
    else
        VisualRestoreNormalObjects();
    (void)VisualEnsureSurface();
    VisualClear();
    if (visual_title[0])
    {
        int title_len = (int)strlen(visual_title);
        int title_x = (visual_cols - title_len) / 2;
        if (title_x < 0)
            title_x = 0;
        VisualText(title_x, 0, visual_title, green_yellow, window_style.body_fill);
    }
    VisualPresent();
}

void Terminal::VisualEnd()
{
    uint8_t was_fullscreen = visual_fullscreen;
    visual_active = 0u;
    visual_fullscreen = 0u;
    visual_start_line = -1;
    visual_reserved_rows = 0;
    if (was_fullscreen && visual_title[0] && !foreground_app)
        SetTitle("Terminal");
    if (visual_image.idx >= 0)
    {
        kgfx_obj *obj = kgfx_obj_ref(visual_image);
        if (obj)
            obj->visible = 0u;
    }
    VisualRestoreNormalObjects();
    RefreshVisibleLines();
}

void Terminal::VisualClear()
{
    int rows = visual_rows > 0 ? visual_rows : VISUAL_MAX_ROWS;
    int cols = visual_cols > 0 ? visual_cols : VISUAL_MAX_COLS;

    if (rows > VISUAL_MAX_ROWS)
        rows = VISUAL_MAX_ROWS;
    if (cols > VISUAL_MAX_COLS)
        cols = VISUAL_MAX_COLS;

    for (int y = 0; y < rows; ++y)
    {
        for (int x = 0; x < cols; ++x)
        {
            VisualCell *cell = &visual_cells[y * VISUAL_MAX_COLS + x];
            cell->ch = ' ';
            cell->fg = white;
            cell->bg = window_style.body_fill;
        }
    }
    visual_dirty = 1u;
}

void Terminal::VisualPut(int32_t grid_x, int32_t grid_y, char ch, kcolor fg, kcolor bg)
{
    if (grid_x < 0 || grid_y < 0 || grid_x >= visual_cols || grid_y >= visual_rows)
        return;
    VisualCell *cell = &visual_cells[grid_y * VISUAL_MAX_COLS + grid_x];
    cell->ch = ch ? ch : ' ';
    cell->fg = fg;
    cell->bg = bg;
    visual_dirty = 1u;
}

void Terminal::VisualText(int32_t grid_x, int32_t grid_y, const char *text, kcolor fg, kcolor bg)
{
    int32_t x = grid_x;
    if (!text)
        return;
    while (*text)
    {
        if (*text == '\n')
        {
            ++grid_y;
            x = grid_x;
            ++text;
            continue;
        }
        VisualPut(x, grid_y, *text, fg, bg);
        ++x;
        ++text;
    }
}

void Terminal::VisualProgress(uint32_t id, int32_t grid_x, int32_t grid_y, int32_t grid_w,
                              uint32_t percent, uint32_t style)
{
    (void)id;
    char pct[16];
    int bar_w = grid_w - 7;
    int filled = 0;
    char fill_ch = style == 1u ? '=' : '#';

    if (percent > 100u)
        percent = 100u;
    if (bar_w < 3)
        return;

    filled = (bar_w * (int)percent) / 100;
    VisualPut(grid_x, grid_y, '[', silver, window_style.body_fill);
    for (int i = 0; i < bar_w; ++i)
    {
        kcolor fg = i < filled ? green_yellow : dim_gray;
        kcolor bg = i < filled ? KCOLOR_RGB(32, 62, 42) : KCOLOR_RGB(25, 29, 36);
        VisualPut(grid_x + 1 + i, grid_y, i < filled ? fill_ch : '.', fg, bg);
    }
    VisualPut(grid_x + 1 + bar_w, grid_y, ']', silver, window_style.body_fill);
    terminal_i32_to_dec((int)percent, pct, sizeof(pct));
    VisualText(grid_x + 3 + bar_w, grid_y, pct, white, window_style.body_fill);
    VisualPut(grid_x + 3 + bar_w + (int32_t)strlen(pct), grid_y, '%', white, window_style.body_fill);
}

void Terminal::VisualSpinner(uint32_t id, int32_t grid_x, int32_t grid_y, uint32_t frame)
{
    static const char frames[] = "|/-\\";
    char ch = frames[(frame + id) & 3u];
    VisualPut(grid_x, grid_y, ch, cyan, window_style.body_fill);
}

void Terminal::VisualPresent()
{
    if (!visual_active)
        return;
    if (visual_fullscreen)
    {
        VisualHideNormalObjects();
        VisualRenderToImage();
    }
    else
    {
        VisualPresentInline();
    }
}

int Terminal::VisualCols() const
{
    return visual_cols;
}

int Terminal::VisualRows() const
{
    return visual_rows;
}

void Terminal::ToggleQuiet()
{
    terminal_quiet = terminal_quiet ? 0 : 1;
}

void Terminal::SetQuiet() { terminal_quiet = 1; }

void Terminal::SetLoud() { terminal_quiet = 0; }

void Terminal::SetTitle(const char *title)
{
    if (window.idx < 0)
        return;
    kwindow_set_title(window, (title && title[0]) ? title : "Terminal");
}

void Terminal::Activate()
{
    if (window.idx < 0)
        return;

    kwindow_set_visible(window, 1);
    (void)kwindow_raise(window);
    if (ProgramActive())
        program_window_expected_visible = 1u;

    if (input_box.idx >= 0)
        ktextbox_set_focus(input_box, 1);

    (void)SyncLayoutFromWindow();
    RefreshVisibleLines();
}

void Terminal::SetWindowVisible(uint32_t visible)
{
    if (window.idx < 0)
        return;

    kwindow_set_visible(window, visible ? 1u : 0u);
    if (ProgramActive())
        program_window_expected_visible = visible ? 1u : 0u;
    if (input_box.idx >= 0)
        ktextbox_set_focus(input_box, visible ? 1u : 0u);
    if (visible)
        RefreshVisibleLines();
}

int Terminal::Visible() const
{
    if (window.idx < 0)
        return 0;
    return kwindow_visible(window);
}

int Terminal::Initialized() const
{
    return initialized;
}

int Terminal::ProgramActive() const
{
    return (script_active || sacx_active || (sac && sac->editing) || picker || pager || tool_mode.kind != DIHOS_MODE_NONE) ? 1 : 0;
}

int Terminal::ScriptActive() const
{
    return script_active ? 1 : 0;
}

int Terminal::CancelProgramIfClosed()
{
    if (kwindow_minimized(window)) return 0;
    if (!script_active && !sacx_active)
    {
        if (!Visible())
        {
            dihos_shell_mode_close(&tool_mode);
            if (picker) ClosePicker();
            if (pager) ClosePage();
            program_window_expected_visible = 0u;
        }
        return 0;
    }

    if (!program_window_expected_visible || Visible())
        return 0;

    if (script_active)
    {
        script_active = 0u;
        script_done_reported = 1u;
        dihos_script_cancel(&script);
        memset(&script, 0, sizeof(script));
        interactive_script_result = 0u;
        prompt_script = false;
    }

    if (sacx_active)
    {
        EndAppTerminal();
        if (sacx_task_id)
        {
            (void)sacx_runtime_task_cancel(sacx_task_id, -1, "closed");
            (void)sacx_runtime_task_release(sacx_task_id);
        }
        sacx_active = 0u;
        sacx_done_reported = 1u;
        sacx_task_id = 0u;
    }

    program_window_expected_visible = 0u;
    if (input_box.idx >= 0)
    {
        ktextbox_clear(input_box);
        ktextbox_set_focus(input_box, 0u);
        ktextbox_set_enabled(input_box, 1u);
    }
    if (window.idx >= 0 && !foreground_app)
        kwindow_set_title(window, "Terminal");
    foreground_app = false;
    return 1;
}

int Terminal::StartProgram(const char *raw_path, const char *friendly_path, uint32_t launch_flags)
{
    return StartProgramWithArg(raw_path, friendly_path, 0, 0, launch_flags);
}

int Terminal::StartProgramWithArg(const char *raw_path, const char *friendly_path,
                                  const char *arg_raw_path, const char *arg_friendly_path,
                                  uint32_t launch_flags)
{
    uint32_t task_id = 0u;
    sacx_runtime_io io = {0};
    char title[96];
    ksb builder;
    uint8_t no_window = (launch_flags & TERMINAL_OPEN_FLAG_NO_WINDOW) ? 1u : 0u;
    const bool here = (launch_flags & TERMINAL_OPEN_FLAG_FOREGROUND) != 0u;

    if (!raw_path || !raw_path[0])
        return -1;

    if (has_extension(raw_path, ".sac"))
        return StartScript(raw_path, friendly_path, launch_flags);

    if (!has_extension(raw_path, ".sacx"))
        return -1;

    if (!initialized || window.idx < 0)
        return -1;

    ksb_init(&builder, title, sizeof(title));
    ksb_puts(&builder, "SACX App");
    if (friendly_path && friendly_path[0])
    {
        ksb_puts(&builder, ": ");
        ksb_puts(&builder, friendly_path);
    }
    if (!here)
    {
        kwindow_set_title(window, title);
        ClearNoFlush();
        PrintInline("launching ");
        Print(friendly_path && friendly_path[0] ? friendly_path : raw_path);
    }

    io.print = terminal_session_print;
    io.set_console_visible = here ? nullptr : terminal_session_console_visible;
    io.terminal = terminal_session_app_terminal;
    io.quiet_lifecycle = here;
    io.user = this;
    if (sacx_runtime_launch_ex(raw_path, friendly_path, arg_raw_path, arg_friendly_path, &io, &task_id) != 0)
    {
        Error("unable to launch sacx program");
        sacx_active = 0u;
        sacx_done_reported = 1u;
        sacx_task_id = 0u;
        if (no_window)
            SetWindowVisible(0u);
        else
            Activate();
        return -1;
    }

    if (script_active) dihos_script_cancel(&script);
    else dihos_script_release_gui(&script);
    script_active = 0u;
    script_done_reported = 1u;
    sacx_active = 1u;
    sacx_done_reported = 0u;
    sacx_task_id = task_id;
    foreground_app = here;
    if (no_window)
        SetWindowVisible(0u);
    else
        Activate();
    return 0;
}

int Terminal::StartScript(const char *raw_path, const char *friendly_path, uint32_t launch_flags)
{
    char title[96];
    ksb builder;
    uint8_t no_window = (launch_flags & TERMINAL_OPEN_FLAG_NO_WINDOW) ? 1u : 0u;

    if (!initialized || window.idx < 0 || !raw_path || !raw_path[0])
        return -1;

    ksb_init(&builder, title, sizeof(title));
    ksb_puts(&builder, "SAC Script");
    if (friendly_path && friendly_path[0])
    {
        ksb_puts(&builder, ": ");
        ksb_puts(&builder, friendly_path);
    }
    kwindow_set_title(window, title);

    ClearNoFlush();
    PrintInline("running ");
    Print(friendly_path && friendly_path[0] ? friendly_path : raw_path);

    if (script_active) dihos_script_cancel(&script);
    else dihos_script_release_gui(&script);
    if (dihos_script_load_file(&script, &shell, raw_path, friendly_path) != 0)
    {
        script_active = 0u;
        script_done_reported = 1u;
        sacx_active = 0u;
        sacx_done_reported = 1u;
        sacx_task_id = 0u;
        if (no_window)
            SetWindowVisible(0u);
        else
            Activate();
        return 0;
    }

    if (!no_window) EnableScriptGui();
    script_active = 1u;
    script_done_reported = 0u;
    sacx_active = 0u;
    sacx_done_reported = 1u;
    sacx_task_id = 0u;
    if (no_window)
        SetWindowVisible(0u);
    else
        Activate();
    return 0;
}

void Terminal::UpdateScript()
{
    char status[16];
    if (!script_active)
        return;

    if (CancelProgramIfClosed())
        return;

    UpdateScriptGui();
    if (!script.tasks[0] && !script.tasks[1] && (dihos_script_waiting_input(&script) ||
        (script.waiting_sleep && dihos_time_ticks() < script.sleep_until_tick))) return;
    const uint32_t previous_result = current_result;
    current_result = interactive_script_result;
    BeginOutputBatch();
    const uint64_t started = dihos_time_monotonic_ms();
    const auto previous_terminal_command = shell.terminal_command;
    shell.terminal_command = prompt_script;
    // Give compute-only scripts more work per frame. Keep the short batch
    // for visible output, the time deadline and all cooperative wait points.
    for (unsigned step = 0; step < DIHOS_SCRIPT_STEP_BUDGET; ++step)
    {
        if (dihos_script_step(&script, 1u) != 0 || dihos_script_waiting_input(&script) ||
            script.waiting_sleep || script.gui_wait_handle ||
            (output_changed && step >= 23u) || dihos_time_monotonic_ms() - started >= 2u)
            break;
    }
    shell.terminal_command = previous_terminal_command;
    current_result = previous_result;
    EndOutputBatch();
    if (dihos_script_waiting_input(&script))
    {
        const char *full = dihos_script_input_prompt(&script);
        const char *tail = ScriptInputTail();
        if (tail != full)
        {
            char leading[sizeof(script.input_prompt)];
            const size_t length = (size_t)(tail - full);
            memcpy(leading, full, length);
            leading[length] = 0;
            const bool old_exclusion = replay_excluded;
            replay_excluded = true;
            line_open = 0;
            PrintInline(leading);
            replay_excluded = old_exclusion;
        }
        ScrollToBottom();
        RefreshVisibleLines();
    }
    if (!dihos_script_finished(&script))
        return;

    if (profile_running)
    {
        profile_running = false;
        script_active = program_window_expected_visible = 0;
        script_done_reported = 1;
        if (dihos_script_exit_status(&script))
        {
            dihos_shell_clear_tables(&shell);
            strcpy(shell.cwd, "/");
            shell.prompt[0] = 0;
            Warn("Profile failed. Use terminal profile off and terminal save to disable it.");
        }
        else if (sac)
        {
            sac->var_count = dihos_script_export_vars(&script, sac->vars);
            RememberProfile();
        }
        RefreshVisibleLines();
        return;
    }
    if (prompt_script && sac)
        sac->var_count = dihos_script_export_vars(&script, sac->vars);
    prompt_script = false;

    script_active = 0u;
    program_window_expected_visible = 0u;
    if (interactive_script_result)
    {
        const int exit_status = dihos_script_exit_status(&script);
        prompt_status = exit_status;
        const char *message = dihos_script_exit_text(&script);
        strncpy(shell.run_status_text, message, sizeof(shell.run_status_text) - 1u);
        shell.run_status_text[sizeof(shell.run_status_text) - 1u] = 0;
        current_result = interactive_script_result;
        if (*message) Print(message);
        current_result = previous_result;
        interactive_script_result = 0u;
        script_done_reported = 1u;
        if (exit_status)
        {
            char report[48];
            ksb error;
            terminal_i32_to_dec(exit_status, status, sizeof(status));
            ksb_init(&error, report, sizeof(report));
            ksb_puts(&error, "SAC exited with status ");
            ksb_puts(&error, status);
            Error(report);
        }
        RefreshVisibleLines();
        return;
    }
    if (script_done_reported)
        return;

    terminal_i32_to_dec(dihos_script_exit_status(&script), status, sizeof(status));
    if (dihos_script_exit_status(&script) == 0)
    {
        Print("script exited status ");
        Success(status);
    }
    else
    {
        Print("script exited status ");
        Error(status);
    }
    script_done_reported = 1u;
    RefreshVisibleLines();
}

void Terminal::UpdateSacx()
{
    sacx_task_status st;
    char status_text[16];

    if (!sacx_active || !sacx_task_id)
        return;

    if (CancelProgramIfClosed())
        return;

    if (sacx_runtime_task_status(sacx_task_id, &st) != 0)
    {
        sacx_active = 0u;
        EndAppTerminal();
        sacx_done_reported = 1u;
        program_window_expected_visible = 0u;
        sacx_task_id = 0u;
        foreground_app = false;
        RefreshVisibleLines();
        return;
    }

    if (st.state != SACX_TASK_EXITED && st.state != SACX_TASK_FAULTED)
        return;

    sacx_active = 0u;
    EndAppTerminal();
    program_window_expected_visible = 0u;
    if (sacx_done_reported)
        return;

    if (foreground_app)
    {
        if (st.state == SACX_TASK_FAULTED || st.exit_status != 0)
            Error(st.message[0] ? st.message : "Terminal app stopped unexpectedly.");
        (void)sacx_runtime_task_release(sacx_task_id);
        sacx_task_id = 0u;
        foreground_app = false;
        sacx_done_reported = 1u;
        RefreshVisibleLines();
        return;
    }
    foreground_app = false;
    terminal_i32_to_dec(st.exit_status, status_text, sizeof(status_text));
    if (st.state == SACX_TASK_FAULTED)
    {
        Print("sacx task faulted status ");
        Error(status_text);
    }
    else if (st.exit_status == 0)
    {
        Print("sacx task exited status ");
        Success(status_text);
    }
    else
    {
        Print("sacx task exited status ");
        Error(status_text);
    }

    if (st.message[0])
        Print(st.message);

    (void)sacx_runtime_task_release(sacx_task_id);
    sacx_done_reported = 1u;
    sacx_task_id = 0u;
    RefreshVisibleLines();
}

void Terminal::EndAppTerminal()
{
    if (!app_terminal)
        return;
    app_terminal = 0u;
    app_keyboard_focused = 0u;
    app_event_head = app_event_count = 0u;
    app_event_overflow = app_repeat_key = 0u;
    app_resize_pending = 0u;
    VisualEnd();
}

void Terminal::QueueAppEvent(sacx_terminal_event event)
{
    if (app_event_count == APP_EVENT_CAP)
    {
        app_event_head = app_event_count = 0u;
        app_event_overflow = 1u;
    }
    app_events[(app_event_head + app_event_count) % APP_EVENT_CAP] = event;
    ++app_event_count;
}

static int terminal_file_hash(const char *path, uint64_t *hash, uint32_t *length)
{
    KFile file;
    if (kfile_open(&file, path, KFILE_READ) != 0)
        return -1;
    const uint64_t size = kfile_size(&file);
    uint8_t bytes[4096];
    uint64_t digest = 14695981039346656037ull;
    uint32_t read = 0;
    int result = size <= SACX_TERMINAL_FILE_CAP ? 0 : -1;
    while (result == 0 && read < size)
    {
        const uint32_t want = size - read > sizeof(bytes) ? sizeof(bytes) : (uint32_t)(size - read);
        uint32_t got = 0;
        if (kfile_read(&file, bytes, want, &got) != 0 || got != want)
        {
            result = -1;
            break;
        }
        for (uint32_t i = 0; i < got; ++i)
            digest = (digest ^ bytes[i]) * 1099511628211ull;
        read += got;
    }
    kfile_close(&file);
    *hash = digest;
    *length = read;
    return result;
}

static int terminal_save_file(sacx_terminal_save *save)
{
    if (!save || !save->path || !save->data || save->length > SACX_TERMINAL_FILE_CAP)
        return -1;
    save->recovery[0] = 0;
    save->recovery[sizeof(save->recovery) - 1u] = 0;
    if (!kfile_storage_writable())
        return -1;

    char friendly[SACX_TERMINAL_PATH_CAP], target[SACX_TERMINAL_PATH_CAP];
    if (dihos_path_resolve_raw("/", save->path, friendly, sizeof(friendly), target, sizeof(target)) != 0)
        return -1;
    const char *slash = nullptr;
    for (const char *p = target; *p; ++p)
        if (*p == '/') slash = p;
    if (!slash || !slash[1] || (size_t)(slash - target) + 34u >= sizeof(target))
        return -1;

    uint64_t digest = 0;
    uint32_t size = 0;
    FILINFO info;
    const FRESULT initial = f_stat(target, &info);
    if (save->original_exists)
    {
        if (initial == FR_OK && (info.fattrib & AM_RDO))
            return -1;
        if (initial != FR_OK || (info.fattrib & AM_DIR) ||
            terminal_file_hash(target, &digest, &size) != 0 || digest != save->original_hash)
            return -2;
    }
    else if (initial != FR_NO_FILE)
        return -2;

    static uint32_t serial = 0;
    char temporary[SACX_TERMINAL_PATH_CAP], backup[SACX_TERMINAL_PATH_CAP];
    FIL file;
    bool opened = false;
    for (uint32_t attempt = 0; attempt < 32u; ++attempt)
    {
        char number[16];
        terminal_i32_to_dec((int)(++serial & 0x7fffffffu), number, sizeof(number));
        const uint32_t prefix = (uint32_t)(slash - target + 1);
        memcpy(temporary, target, prefix);
        memcpy(backup, target, prefix);
        ksb tmp, bak;
        ksb_init(&tmp, temporary + prefix, sizeof(temporary) - prefix);
        ksb_init(&bak, backup + prefix, sizeof(backup) - prefix);
        ksb_puts(&tmp, "_dite-"); ksb_puts(&tmp, number); ksb_puts(&tmp, ".tmp");
        ksb_puts(&bak, "_dite-"); ksb_puts(&bak, number); ksb_puts(&bak, ".bak");
        if (f_stat(backup, &info) != FR_NO_FILE)
            continue;
        const FRESULT result = f_open(&file, temporary, FA_WRITE | FA_CREATE_NEW);
        if (result == FR_OK) { opened = true; break; }
        if (result != FR_EXIST) return -1;
    }
    if (!opened)
        return -1;

    UINT wrote = 0;
    const bool written = f_write(&file, save->data, save->length, &wrote) == FR_OK &&
                         wrote == save->length && f_sync(&file) == FR_OK;
    const bool closed = f_close(&file) == FR_OK;
    uint64_t expected = 14695981039346656037ull;
    for (uint32_t i = 0; i < save->length; ++i)
        expected = (expected ^ (uint8_t)save->data[i]) * 1099511628211ull;
    if (!written || !closed || terminal_file_hash(temporary, &digest, &size) != 0 ||
        size != save->length || digest != expected)
    {
        (void)kfile_unlink(temporary);
        return -1;
    }

    if (save->original_exists)
    {
        if (terminal_file_hash(target, &digest, &size) != 0 || digest != save->original_hash)
        {
            (void)kfile_unlink(temporary);
            return -2;
        }
        if (kfile_rename(target, backup) != 0)
        {
            (void)kfile_unlink(temporary);
            return -1;
        }
    }
    if (kfile_rename(temporary, target) != 0)
    {
        if (save->original_exists && kfile_rename(backup, target) != 0)
            strncpy(save->recovery, backup, sizeof(save->recovery) - 1u);
        (void)kfile_unlink(temporary);
        return -1;
    }
    if (save->original_exists && kfile_unlink(backup) != 0)
        strncpy(save->recovery, backup, sizeof(save->recovery) - 1u);
    return 0;
}

static void terminal_monitor_snapshot(sacx_terminal_monitor *snapshot)
{
    pmem_stats memory;
    pmem_get_stats(&memory);
    snapshot->uptime_seconds = dihos_time_monotonic_ms() / 1000u;
    snapshot->total_bytes = memory.total_pages * memory.page_size;
    snapshot->free_bytes = memory.free_pages * memory.page_size;
    sacx_task_info tasks[SACX_TERMINAL_TASK_CAP];
    uint32_t count = sacx_runtime_task_snapshot(tasks, SACX_TERMINAL_TASK_CAP);
    for (uint32_t i = 0; i < count; ++i)
    {
        sacx_terminal_task &row = snapshot->tasks[i];
        row = {};
        row.id = tasks[i].task_id;
        row.state = tasks[i].state;
        strncpy(row.name, tasks[i].friendly_path, sizeof(row.name) - 1u);
    }
    dihos_user_task_info users[DIHOS_USER_TASKS];
    const uint32_t user_count = dihos_user_runtime_snapshot(users, DIHOS_USER_TASKS);
    for (uint32_t i = 0; i < user_count && count < SACX_TERMINAL_TASK_CAP; ++i, ++count)
    {
        sacx_terminal_task &row = snapshot->tasks[count];
        row = {};
        row.id = users[i].handle.slot;
        row.state = users[i].state;
        row.kind = SACX_TERMINAL_TASK_EL0;
        strncpy(row.name, "EL0 process", sizeof(row.name) - 1u);
    }
    dihos_job_info jobs[12];
    const uint32_t job_count = dihos_shell_jobs_snapshot(jobs, sizeof(jobs) / sizeof(jobs[0]));
    for (uint32_t i = 0; i < job_count && count < SACX_TERMINAL_TASK_CAP; ++i, ++count)
    {
        sacx_terminal_task &row = snapshot->tasks[count];
        row = {};
        row.id = jobs[i].id;
        row.state = jobs[i].state;
        row.kind = SACX_TERMINAL_TASK_JOB;
        const uint64_t total = jobs[i].total;
        const int percent = total ? (int)(jobs[i].copied * 100u / total) :
                                    jobs[i].state == DIHOS_JOB_DONE ? 100 : 0;
        char amount[16];
        terminal_i32_to_dec(percent, amount, sizeof(amount));
        ksb text;
        ksb_init(&text, row.name, sizeof(row.name));
        ksb_puts(&text, amount);
        ksb_puts(&text, "%  ");
        ksb_puts(&text, jobs[i].destination);
    }
    snapshot->task_count = count;
}

int Terminal::AppTerminal(uint32_t task_id, uint32_t operation, sacx_terminal_io *request)
{
    if (!sacx_active || sacx_task_id != task_id)
        return -1;
    if (operation == SACX_TERMINAL_ENTER)
    {
        if (app_terminal)
            return 0;
        if (visual_active || !Visible())
            return -1;
        VisualBeginEx("", TERMINAL_VISUAL_FLAG_FULLSCREEN, 0u);
        if (!VisualEnsureSurface())
        {
            VisualEnd();
            return -1;
        }
        app_terminal = 1u;
        app_columns = VisualCols();
        app_rows = VisualRows();
        return 0;
    }
    if (!app_terminal)
        return -1;

    switch (operation)
    {
    case SACX_TERMINAL_LEAVE:
        EndAppTerminal();
        return 0;
    case SACX_TERMINAL_SIZE:
        if (!request)
            return -1;
        request->columns = (uint32_t)VisualCols();
        request->rows = (uint32_t)VisualRows();
        return 0;
    case SACX_TERMINAL_CLEAR:
        VisualClear();
        return 0;
    case SACX_TERMINAL_PUT:
        if (!request || request->x < 0 || request->x >= VisualCols() ||
            request->y < 0 || request->y >= VisualRows() ||
            request->character < ' ' || request->character > '~')
            return -1;
        VisualPut(request->x, request->y, (char)request->character,
                  rgb(request->foreground.r, request->foreground.g, request->foreground.b),
                  rgb(request->background.r, request->background.g, request->background.b));
        return 0;
    case SACX_TERMINAL_PRESENT:
        VisualPresent();
        return 0;
    case SACX_TERMINAL_SAVE:
        return request ? terminal_save_file(request->save) : -1;
    case SACX_TERMINAL_COPY_TEXT:
    case SACX_TERMINAL_PASTE_TEXT:
    case SACX_TERMINAL_SAC_STYLE:
    case SACX_TERMINAL_SAC_COMPLETE:
        return request && request->edit ? terminal_edit_request(&shell, operation, *request->edit) : -1;
    case SACX_TERMINAL_MONITOR:
        if (!request || !request->monitor)
            return -1;
        terminal_monitor_snapshot(request->monitor);
        return 0;
    case SACX_TERMINAL_POLL:
        if (!request)
            return -1;
        if (app_resize_pending)
        {
            app_resize_pending = 0u;
            request->event = {SACX_TERMINAL_RESIZE, 0u, 0u, 0u};
            return 1;
        }
        if (!Visible() || !kwindow_focused(window))
            return 0;
        if (app_event_overflow)
        {
            app_event_overflow = 0u;
            request->event = {SACX_TERMINAL_OVERFLOW, 0u, 0u, 0u};
            return 1;
        }
        if (!app_event_count)
            return 0;
        request->event = app_events[app_event_head];
        app_event_head = (app_event_head + 1u) % APP_EVENT_CAP;
        --app_event_count;
        return 1;
    default:
        return -1;
    }
}

void Terminal::UpdateAppKeys()
{
    const bool focused = Visible() && kwindow_focused(window);
    if (focused != (app_keyboard_focused != 0u))
    {
        app_keyboard_focused = focused;
        app_event_head = app_event_count = 0u;
        app_event_overflow = app_repeat_key = 0u;
        memset(app_held_keys, 0, sizeof(app_held_keys));
    }
    if (!focused)
        return;

    uint8_t modifiers = 0u;
    if (kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT)) modifiers |= SACX_TERMINAL_SHIFT;
    if (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) modifiers |= SACX_TERMINAL_CTRL;
    if (kinput_key_down(KEY_LALT) || kinput_key_down(KEY_RALT)) modifiers |= SACX_TERMINAL_ALT;
    if (kinput_key_down(KEY_LGUI) || kinput_key_down(KEY_RGUI)) modifiers |= SACX_TERMINAL_GUI;
    const uint64_t now = dihos_time_monotonic_ms();

    for (uint32_t i = 1u; i < 256u; ++i)
    {
        const uint8_t key = (uint8_t)i;
        uint8_t &held = app_held_keys[i / 8u];
        const uint8_t bit = (uint8_t)(1u << (i % 8u));
        const char ascii = kinput_key_ascii(key, modifiers & SACX_TERMINAL_SHIFT);
        const uint8_t printable = (modifiers & (SACX_TERMINAL_CTRL | SACX_TERMINAL_ALT | SACX_TERMINAL_GUI))
                                      ? 0u : (uint8_t)ascii;
        if (kinput_key_pressed(key))
        {
            held |= bit;
            QueueAppEvent({SACX_TERMINAL_KEY_DOWN, key, modifiers, printable});
            if (printable || (key >= KEY_HOME && key <= KEY_UP) || key == KEY_BACKSPACE)
            {
                app_repeat_key = key;
                app_repeat_at = now + 350u;
            }
        }
        else if (kinput_key_released(key) && (held & bit))
        {
            held &= (uint8_t)~bit;
            QueueAppEvent({SACX_TERMINAL_KEY_UP, key, modifiers, 0u});
            if (app_repeat_key == key)
                app_repeat_key = 0u;
        }
        else if (app_repeat_key == key && kinput_key_down(key) && now >= app_repeat_at)
        {
            QueueAppEvent({SACX_TERMINAL_KEY_REPEAT, key, modifiers, printable});
            app_repeat_at = now + 40u;
        }
    }
}

void Terminal::UpdateInput()
{
    kmouse_state mouse = {0};
    kgfx_obj *root = 0;
    int layout_changed = 0;
    int left_now = 0;
    int left_pressed = 0;
    int left = 0;
    int top = 0;
    int right = 0;
    int bottom = 0;
    int client_bottom = 0;
    int old_top = 0;
    int accepts_pointer = 0;

    if (!font_ptr)
        return;

    if (!slot_index)
    {
        if (!session_open && Visible() && !script_active && !sacx_active) BeginSession();
        if (session_open && !Visible() && !kwindow_minimized(window)) EndSession();
        if (history_dirty && dihos_time_monotonic_ms() >= history_due)
        {
            if (!SaveHistory()) Warn("History could not be saved. Use terminal save to retry.");
            history_dirty = false;
        }
    }
    if (shell.job_owner && !Visible() && !kwindow_minimized(window))
        dihos_shell_jobs_close(&shell);
    if ((picker || pager || tool_mode.kind != DIHOS_MODE_NONE) && !Visible())
        (void)CancelProgramIfClosed();
    if (Visible() && kwindow_focused(window) && !picker && !pager && !sacx_active &&
        (script_active ? script.active_prompt != 0 : tool_mode.kind != DIHOS_MODE_NONE) &&
        !tool_mode.attached_job && !tool_mode.job_control &&
        (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) && kinput_key_pressed(KEY_D))
    {
        SubmitInput("quit");
        return;
    }
    if (tool_mode.job_control && Visible() && kwindow_focused(window) &&
        (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) && kinput_key_pressed(KEY_C))
    {
        dihos_shell_job_interrupt(&shell, &tool_mode);
        if (input_box.idx >= 0) ktextbox_clear(input_box);
        RefreshVisibleLines();
        return;
    }
    if (tool_mode.watched_job)
    {
        BeginOutputBatch();
        dihos_shell_mode_update(&shell, &tool_mode);
        EndOutputBatch();
    }
    if (script_active && Visible() && (kwindow_focused(window) || ScriptGuiFocused()) &&
        (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) && kinput_key_pressed(KEY_C))
    {
        script_active = 0u;
        script_done_reported = 1u;
        program_window_expected_visible = 0u;
        dihos_script_cancel(&script);
        prompt_status = 130;
        prompt_script = false;
        interactive_script_result = 0u;
        if (input_box.idx >= 0) ktextbox_clear(input_box);
        if (profile_running)
        {
            profile_running = false;
            dihos_shell_clear_tables(&shell);
            strcpy(shell.cwd, "/");
            shell.prompt[0] = 0;
        }
        Print("SAC run cancelled");
    }

    layout_changed = SyncLayoutFromWindow();
    if (layout_changed)
        RefreshVisibleLines();

    if (pager)
    {
        UpdatePage(layout_changed != 0);
        return;
    }

    if (picker)
    {
        UpdatePicker(layout_changed != 0);
        return;
    }

    if (sac && sac->editing)
    {
        UpdateInlineEditor();
        return;
    }

    if (visual_active && visual_fullscreen)
    {
        VisualHideNormalObjects();
        const int surface = VisualEnsureSurface();
        if (app_terminal)
        {
            UpdateAppKeys();
            if (surface && (app_columns != visual_cols || app_rows != visual_rows))
            {
                app_columns = visual_cols;
                app_rows = visual_rows;
                app_resize_pending = 1u;
            }
        }
        else if (surface && visual_dirty)
            VisualPresent();
        kmouse_get_state(&mouse);
        prev_mouse_buttons = mouse.buttons;
        return;
    }

    kmouse_get_state(&mouse);
    left_now = (mouse.buttons & 0x01u) ? 1 : 0;
    left_pressed = left_now && !(prev_mouse_buttons & 0x01u);

    root = kgfx_obj_ref(kwindow_root(window));
    if (!root || root->kind != KGFX_OBJ_RECT || !root->visible)
    {
        if (input_box.idx >= 0 && ktextbox_focused(input_box))
            ktextbox_set_focus(input_box, 0);
        prev_mouse_buttons = mouse.buttons;
        return;
    }

    left = root->u.rect.x + content_x;
    top = root->u.rect.y + content_y;
    right = root->u.rect.x + (int32_t)root->u.rect.w - padding_x;
    client_bottom = root->u.rect.y + (int32_t)root->u.rect.h - padding_y;
    accepts_pointer = kwindow_point_can_receive_input(window, mouse.x, mouse.y) || kwindow_focused(window);

    if (kwindow_focused(window) && (!script_active || script.active_prompt) && !sacx_active && !tool_mode.attached_job && !tool_mode.job_control &&
        (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) && kinput_key_pressed(KEY_R))
    {
        if (OpenPicker(true, nullptr) == 0)
            return;
    }

    if (kwindow_focused(window) && !script_active && !sacx_active &&
        !tool_mode.attached_job && !tool_mode.job_control)
    {
        if (kinput_key_pressed(KEY_F3) && !OpenPicker(false, nullptr, Browse::Rows)) return;
        if (InputMode() == DIHOS_MODE_NONE && kinput_key_pressed(KEY_F2) &&
            !OpenPicker(false, nullptr, Browse::Commands)) return;
    }

    if (kwindow_focused(window) &&
        (kinput_key_pressed(KEY_PAGEUP) || kinput_key_pressed(KEY_PAGEDOWN)))
    {
        const int step = VisibleLineCapacity() > 1 ? VisibleLineCapacity() - 1 : 1;
        view_top_line += kinput_key_pressed(KEY_PAGEUP) ? -step : step;
        follow_output = view_top_line >= MaxTopLine() || MaxTopLine() == 0;
        RefreshVisibleLines();
    }

    if (left_pressed && accepts_pointer && input_box.idx >= 0 &&
        mouse.x >= left && mouse.y >= top &&
        mouse.x < right && mouse.y < client_bottom)
    {
        ktextbox_set_focus(input_box, 1);
    }

    if (input_box.idx >= 0 && ktextbox_focused(input_box) && (!script_active || script.active_prompt) && !sacx_active && !tool_mode.attached_job && !tool_mode.job_control)
    {
        const bool up = kinput_key_pressed(KEY_UP);
        if (up || kinput_key_pressed(KEY_DOWN))
        {
            const char *current = ktextbox_text(input_box);
            if (auto *history = ActiveModeHistory())
            {
                const char *recalled = dihos_mode_history_move(history, up ? -1 : 1, current);
                if (const char *source = HistoryScript(recalled)) OpenInlineDraft(source, false);
                else if (recalled) ktextbox_set_text(input_box, recalled);
            }
            else
            {
                char recalled[DIHOS_SHELL_LINE_CAP];
                const int found = up ? dihos_shell_session_history_prev(&shell, current, recalled, sizeof(recalled)) :
                                       dihos_shell_session_history_next(&shell, current, recalled, sizeof(recalled));
                if (found) ktextbox_set_text(input_box, recalled);
            }
        }
    }

    if (mouse.wheel == 0)
    {
        prev_mouse_buttons = mouse.buttons;
        return;
    }

    bottom = client_bottom - line_height_px;

    if (right <= left || bottom <= top)
    {
        prev_mouse_buttons = mouse.buttons;
        return;
    }

    if (!accepts_pointer || mouse.x < left || mouse.y < top || mouse.x >= right || mouse.y >= bottom)
    {
        prev_mouse_buttons = mouse.buttons;
        return;
    }

    old_top = view_top_line;
    view_top_line -= mouse.wheel * SCROLL_LINES_PER_WHEEL;
    if (view_top_line < 0)
        view_top_line = 0;
    if (view_top_line > MaxTopLine())
        view_top_line = MaxTopLine();
    follow_output = view_top_line >= MaxTopLine();

    if (view_top_line != old_top)
        RefreshVisibleLines();

    prev_mouse_buttons = mouse.buttons;
}

#include "terminal_picker.inc"
#include "terminal_pager.inc"
#include "terminal_transcript.inc"
