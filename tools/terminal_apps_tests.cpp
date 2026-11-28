#include "../sdk/sacx/apps/terminal_tools/main.cpp"

namespace {
char persisted[64] = "hello\r\nworld";
uint32_t persisted_size = 12;
uint32_t directory_index;
bool fail_save, pending, exited, left_grid, color_seen;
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
    caret = 2;
    EditorKey({SACX_TERMINAL_KEY_DOWN, SACX_KEY_DELETE, SACX_TERMINAL_SHIFT, 0});
    if (caret || bytes != 7) return 14;
    for (uint32_t i = 0; i < bytes; ++i)
        if (data[i] != "\r\nworld"[i]) return 14;
    EditorKey({SACX_TERMINAL_KEY_DOWN, SACX_KEY_DELETE, SACX_TERMINAL_SHIFT, 0});
    if (caret != 2 || bytes != 2 || data[0] != '\r' || data[1] != '\n') return 15;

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
