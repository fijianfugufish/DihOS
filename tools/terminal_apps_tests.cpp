#include "../sdk/sacx/apps/terminal_tools/main.cpp"

namespace {
char persisted[64] = "hello\r\nworld";
uint32_t persisted_size = 12;
uint32_t directory_index;
bool fail_save, pending, exited, left_grid, color_seen, style_seen, selection_seen;
char clipboard_mock[64];
uint32_t clipboard_size;
uint32_t save_calls, sample_calls;
uint64_t seconds;
sacx_terminal_event event;
sacx_update_fn update;

bool Equal(const char *a, const char *b)
{
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}

int Open(const char *name, uint32_t, uint32_t *handle)
{
    if (!Equal(name, "0:/note.txt")) return -1;
    *handle = 1;
    return 0;
}

int Read(uint32_t, void *out, uint32_t size, uint32_t *got)
{
    if (size > persisted_size) return -1;
    memcpy(out, persisted, size);
    *got = size;
    return 0;
}

int Directory(const char *name, uint32_t *handle)
{
    if (!Equal(name, "0:/")) return -1;
    *handle = 1;
    directory_index = 0;
    return 0;
}

int DirectoryNext(uint32_t, sacx_dirent *out)
{
    if (directory_index == 2) return 0;
    *out = {};
    Copy(out->name, sizeof(out->name), directory_index++ ? "note.txt" : "other");
    return 1;
}

int TerminalIO(uint32_t operation, sacx_terminal_io *io)
{
    switch (operation)
    {
    case SACX_TERMINAL_ENTER: return 0;
    case SACX_TERMINAL_LEAVE: left_grid = true; return 0;
    case SACX_TERMINAL_SIZE: io->columns = 50; io->rows = 9; return 0;
    case SACX_TERMINAL_CLEAR:
    case SACX_TERMINAL_PRESENT: return 0;
    case SACX_TERMINAL_PUT:
        if (io->background.r == band.r && io->background.g == band.g) color_seen = true;
        if (io->y && io->character == 'i' && io->foreground.r == accent.r) style_seen = true;
        if (io->y && io->character == 'f' && io->background.r == selected.r) selection_seen = true;
        return 0;
    case SACX_TERMINAL_POLL:
        if (!pending) return 0;
        io->event = event;
        pending = false;
        return 1;
    case SACX_TERMINAL_SAVE:
        ++save_calls;
        if (fail_save || !io->save->original_exists ||
            io->save->original_hash != Hash(persisted, persisted_size) ||
            io->save->length >= sizeof(persisted)) return -1;
        persisted_size = io->save->length;
        memcpy(persisted, io->save->data, persisted_size);
        persisted[persisted_size] = 0;
        return 0;
    case SACX_TERMINAL_COPY_TEXT:
        if (io->edit->length >= sizeof(clipboard_mock)) return -1;
        clipboard_size = io->edit->length;
        memcpy(clipboard_mock, io->edit->text, clipboard_size);
        return 0;
    case SACX_TERMINAL_PASTE_TEXT:
        if (clipboard_size >= io->edit->capacity) return -1;
        memcpy(io->edit->output, clipboard_mock, clipboard_size);
        return clipboard_size;
    case SACX_TERMINAL_SAC_STYLE:
        memset(io->edit->output, 1, io->edit->length);
        return 0;
    case SACX_TERMINAL_SAC_COMPLETE:
        if (!Equal(io->edit->prefix, "gui:ent") || !Equal(io->edit->path, "0:/demo.SAC")) return 0;
        Copy(io->edit->output, io->edit->capacity, "ry ");
        return 3;
    case SACX_TERMINAL_MONITOR:
        ++sample_calls;
        io->monitor->task_count = 3;
        io->monitor->uptime_seconds = seconds;
        return 0;
    default: return -1;
    }
}

void Key(uint8_t usage, uint8_t text = 0, uint8_t modifiers = 0)
{
    event = {SACX_TERMINAL_KEY_DOWN, usage, modifiers, text};
    pending = true;
    update(api);
}
}

extern "C" int terminal_apps_checks()
{
    static sacx_api context{};
    context.struct_size = sizeof(context);
    context.terminal = TerminalIO;
    context.app_arg_raw_path = []() { return "0:/"; };
    context.file_open = Open;
    context.file_size = [](uint32_t) -> uint64_t { return persisted_size; };
    context.file_read = Read;
    context.file_close = [](uint32_t) { return 0; };
    context.dir_open = Directory;
    context.dir_next = DirectoryNext;
    context.dir_close = [](uint32_t) { return 0; };
    context.app_exit = [](int rc, const char *) { exited = true; return rc; };
    context.app_set_update = [](sacx_update_fn fn) { update = fn; return 0; };
    context.time_seconds = []() { return seconds; };

    view = View::Browser;
    if (sacx_main(&context) || !update || !color_seen || count != 2) return 1;
    Key(SACX_KEY_DOWN);
    Key(SACX_KEY_ENTER);
    if (view != View::Preview || selection != 1 || bytes != persisted_size) return 2;
    Key(SACX_KEY_ENTER);
    Key(SACX_KEY_END);
    Key(SACX_KEY_A, '!');
    if (view != View::Editor || !dirty || caret != 6 || data[6] != '\r') return 3;
    fail_save = true;
    Key(SACX_KEY_S, 0, SACX_TERMINAL_CTRL);
    if (!dirty || persisted_size != 12 || save_calls != 1) return 4;
    fail_save = false;
    Key(SACX_KEY_S, 0, SACX_TERMINAL_CTRL);
    if (dirty || save_calls != 2 || !Equal(persisted, "hello!\r\nworld")) return 5;
    Key(SACX_KEY_Q, 0, SACX_TERMINAL_CTRL);
    if (view != View::Browser || selection != 1 || exited) return 6;
    Key(SACX_KEY_E);
    Key(SACX_KEY_B, 'b');
    Key(SACX_KEY_Q, 0, SACX_TERMINAL_CTRL);
    if (prompt != Prompt::Quit) return 7;
    Key(SACX_KEY_ESCAPE);
    if (prompt != Prompt::None || !dirty) return 8;
    Key(SACX_KEY_Q, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_D, 'd');
    if (view != View::Browser || !Equal(persisted, "hello!\r\nworld")) return 9;

    if (!Load("0:/note.txt", false)) return 13;
    caret = anchor = 2;
    EditorKey({SACX_TERMINAL_KEY_DOWN, SACX_KEY_DELETE, SACX_TERMINAL_SHIFT, 0});
    if (caret || bytes != 7) return 14;
    for (uint32_t i = 0; i < bytes; ++i)
        if (data[i] != "\r\nworld"[i]) return 14;
    EditorKey({SACX_TERMINAL_KEY_DOWN, SACX_KEY_DELETE, SACX_TERMINAL_SHIFT, 0});
    if (caret != 2 || bytes != 2 || data[0] != '\r' || data[1] != '\n') return 15;

    view = View::Editor;
    if (!Load("0:/demo.SAC", true) || !SacFile()) return 16;
    Key(SACX_KEY_I, 'i');
    Key(SACX_KEY_F, 'f');
    Key(SACX_KEY_SPACE, ' ');
    Insert("true", 4);
    Key(SACX_KEY_ENTER);
    if (!Equal(data, "if true\n    \nend") || caret != 12) return 17;
    Key(SACX_KEY_TAB);
    if (caret != 16 || !Equal(data, "if true\n        \nend")) return 18;
    Key(SACX_KEY_TAB, 0, SACX_TERMINAL_SHIFT);
    if (caret != 12) return 19;
    Key(0, '(');
    if (!Equal(data, "if true\n    ()\nend") || caret != 13) return 20;
    Key(0, ')');
    if (caret != 14 || !Equal(data, "if true\n    ()\nend")) return 21;
    Key(SACX_KEY_HOME, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_RIGHT, 0, SACX_TERMINAL_CTRL | SACX_TERMINAL_SHIFT);
    if (!style_seen || !selection_seen || SelectionStart() != 0 || SelectionEnd() != 3) return 22;
    Key(SACX_KEY_A, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_X, 0, SACX_TERMINAL_CTRL);
    if (bytes || clipboard_size != 18) return 23;
    crlf = true;
    Key(SACX_KEY_V, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "if true\r\n    ()\r\nend")) return 24;
    Key(SACX_KEY_A, 0, SACX_TERMINAL_CTRL);
    Insert("gui:ent", 7);
    Key(SACX_KEY_SPACE, 0, SACX_TERMINAL_CTRL);
    if (!Equal(suggestion, "ry ")) return 25;
    Key(SACX_KEY_TAB);
    if (!Equal(data, "gui:entry ") || suggestion[0]) return 26;

    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "gui:ent")) return 27;
    Key(SACX_KEY_Y, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "gui:entry ")) return 28;
    Key(SACX_KEY_A, 0, SACX_TERMINAL_CTRL);
    Key(0, '[');
    if (!Equal(data, "[gui:entry ]") || SelectionStart() != 1 || SelectionEnd() != 11) return 29;
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "gui:entry ") || SelectionStart() != 0 || SelectionEnd() != 10) return 30;
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL | SACX_TERMINAL_SHIFT);
    if (!Equal(data, "[gui:entry ]") || caret != 11 || anchor != 1) return 31;

    if (!Load("0:/note.txt", false)) return 32;
    Key(SACX_KEY_END, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_A, 'a');
    if (!Save(path) || dirty) return 33;
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    if (!dirty || !Equal(data, "hello!\r\nworld")) return 34;
    Key(SACX_KEY_Y, 0, SACX_TERMINAL_CTRL);
    if (dirty || !Equal(data, "hello!\r\nworlda")) return 35;
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_B, 'b');
    Key(SACX_KEY_Y, 0, SACX_TERMINAL_CTRL);
    if (!dirty || !Equal(data, "hello!\r\nworldb")) return 36;
    if (!Load("0:/empty.sac", true)) return 37;
    Insert("while true", 10);
    Key(SACX_KEY_ENTER);
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "while true")) return 38;
    Key(SACX_KEY_Y, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "while true\n    \nend") || caret != 15) return 39;
    Key(SACX_KEY_V, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_Z, 0, SACX_TERMINAL_CTRL);
    if (!Equal(data, "while true\n    \nend") || caret != 15) return 40;
    for (uint32_t i = 0; i < journal.history_limit + 1u; ++i) Insert("a", 1);
    ReplayEdit(false);
    if (data[caret] != '\n' || journal.history_count > journal.history_limit) return 41;

    if (!Load("0:/empty.sac", true)) return 42;
    Insert("system echo a |", 15);
    Key(SACX_KEY_ENTER);
    Insert("text sort |", 11);
    Key(SACX_KEY_ENTER);
    if (!Equal(data, "system echo a |\n    text sort |\n    ")) return 43;

    if (!Load("0:/empty.sac", true)) return 44;
    const char *block = "fn twice n\r\nif true\r\nreturn n * 2\r\nend\r\nend\r\ntwice 5";
    Insert(block, Length(block));
    Key(SACX_KEY_HOME, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_F6);
    if (fold.hidden != 4 || !Equal(data, block)) return 45;
    Key(SACX_KEY_DOWN);
    if (LineNumber(caret) != 5) return 46;
    Key(SACX_KEY_UP);
    if (caret) return 47;
    Key(SACX_KEY_F6);
    if (fold.hidden) return 48;
    Key(SACX_KEY_END, 0, SACX_TERMINAL_CTRL);
    Key(SACX_KEY_F2);
    if (!Equal(status, "fn twice n")) return 49;
    if (!sac_line_issue("let a = (1]", 11) || sac_line_issue("let a = \"[\"", 11) ||
        !sac_line_issue("system echo \"", 13) || sac_line_issue("# \"", 3)) return 50;

    view = View::Monitor;
    update(api);
    update(api);
    if (sample_calls != 1) return 10;
    seconds = 1;
    Key(SACX_KEY_DOWN);
    if (sample_calls != 2 || monitor_top != 1) return 11;
    Key(SACX_KEY_ESCAPE);
    if (!left_grid || !exited) return 12;
    return 0;
}
