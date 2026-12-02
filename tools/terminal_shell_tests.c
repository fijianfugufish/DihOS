#include "shell/dihos_shell.h"
#include "kwrappers/string.h"
#include "kwrappers/kfile.h"

const void *k_bootinfo_ptr;
static dihos_shell_session shell;
static dihos_script_runner scratch;
static dihos_script_var vars[DIHOS_SCRIPT_MAX_VARS];
static char output[16384];
static unsigned size, launches, colors, tables, errors;
static uint32_t prompt_var_count;

static dihos_script_var *prompt_vars(uint32_t **count, void *user)
{
    (void)user;
    *count = &prompt_var_count;
    return vars;
}
static uint32_t fg_seen, bg_seen;
static char program[128], argument[128];


static unsigned rows_read, selected_mode;
static int output_open, temporary_exists, published;
static int fail_write;
static uint32_t bytes_written;
static char committed_path[64], temporary_path[96];
static uint64_t row_memory[3][512u * 512u];
static int allocated[3], runner_allocated;
static uint64_t job_runner_memory[64u * 1024u * 1024u / sizeof(uint64_t)];
static uint32_t ordinary_writes;
static int file_result;
static char append_fixture[96] = "First";
static uint32_t append_size = 5u;
static uint32_t opened_selector, paged;
static char redirect_data[128];
static int redirect_exists, redirect_open;
static uint32_t redirect_length;

void *pmem_alloc_pages(uint64_t pages)
{
    if (pages <= 512u)
        for (unsigned i = 0; i < 3; ++i)
            if (!allocated[i]) { allocated[i] = 1; return row_memory[i]; }
    if (pages > 512u && pages <= sizeof(job_runner_memory) / 4096u && !runner_allocated)
    {
        runner_allocated = 1;
        return job_runner_memory;
    }
    return 0;
}

void pmem_free_pages(void *p, uint64_t pages)
{
    (void)pages;
    if (p == job_runner_memory) runner_allocated = 0;
    for (unsigned i = 0; i < 3; ++i)
        if (p == row_memory[i]) allocated[i] = 0;
}

int kdir_open(KDir *dir, const char *path)
{
    (void)dir;
    rows_read = 0;
    if (!strcmp(path, "0:/fixture/libs"))
    {
        rows_read = 100u;
        return 0;
    }
    return strcmp(path, "0:/fixture");
}

int kdir_next(KDir *dir, kdirent *out)
{
    (void)dir;
    if (rows_read >= 100u)
    {
        if (rows_read == 102u) return 0;
        strcpy(out->name, rows_read++ == 100u ? "helpers.txt" : "helpers.sac");
        out->is_dir = 0u;
        out->size = 100u;
        return 1;
    }
    static const char *const names[] = {"small report.txt", "Data", "large report.txt"};
    static const unsigned sizes[] = {7, 0, 20480};
    if (rows_read == 3) return 0;
    strcpy(out->name, names[rows_read]);
    out->is_dir = rows_read == 1;
    out->size = sizes[rows_read++];
    return 1;
}

void kdir_close(KDir *dir) { (void)dir; }
int kfile_storage_writable(void) { return 1; }

static const char fixture_text[][96] = {
    "first\nold\n", "first\nnew\n", {0, 'a'}, {0, 'b'},
    "system echo before\ninput answer \"Reply? \"\nsystem echo after $answer\n",
    "apple 4\nbanana 2\napple 4\norange 7\nbanana 3\n"
};

static const struct { const char *path, *text; } libraries[] = {
    {"0:/fixture/libs/helpers.sac", "include \"./parts/math.sac\" as math\n"
     "fn double value\nmath:increase $value -> answer\ncall finish $answer -> answer\nreturn $answer\nend\n"
     "fn finish value\nadd value 1\nreturn $value\nend\n"},
    {"0:/fixture/libs/parts/math.sac", "fn increase value\nadd value 6\nreturn $value\nend\n"},
    {"0:/fixture/libs/cycle.sac", "include \"./cycle.sac\" as cycle\n"},
    {"0:/fixture/libs/invalid.sac", "system echo must not run\n"},
    {"0:/fixture/demo.sac", "include \"./libs/helpers.sac\" as helpers\nhelpers:double 7 -> answer\nsystem echo $answer\n"},
};

int kfile_open(KFile *file, const char *path, uint32_t flags)
{
    file_result = FR_OK;
    if (!strcmp(path, "0:/append.txt"))
    {
        file->fil.obj.sclust = 90u;
        file->fil.obj.objsize = append_size;
        file->fil.fptr = flags & KFILE_APPEND ? append_size : 0u;
        return 0;
    }
    if (flags & KFILE_WRITE)
    {
        if (!strcmp(path, "0:/Documents/note.txt") || !strcmp(path, "0:/os/note.txt") ||
            !strcmp(path, "0:/fixture/note.txt"))
        {
            ++ordinary_writes;
            file->fil.fptr = 0;
            file->fil.obj.objsize = 0;
            file->fil.obj.sclust = 90u;
            return 0;
        }
        file_result = FR_NO_PATH;
        return -1;
    }
    for (uint32_t i = 0; i < sizeof(libraries) / sizeof(*libraries); ++i)
    {
        if (strcmp(libraries[i].path, path)) continue;
        file->fil.fptr = 0;
        file->fil.obj.sclust = 100u + i;
        file->fil.obj.objsize = strlen(libraries[i].text);
        return 0;
    }
    static const char *paths[] = {"0:/source.bin", "0:/a.txt", "0:/b.txt", "0:/a.bin", "0:/b.bin", "0:/background.sac", "0:/big.txt", "0:/projects/data.txt"};
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
    if (!strcmp(path, paths[i]))
    {
        file->fil.fptr = 0;
        file->fil.obj.sclust = i;
        file->fil.obj.objsize = !i ? 20480u : i == 6 ? 3300005u : (i == 3 || i == 4) ? 2u : strlen(fixture_text[i == 7 ? 5 : i - 1u]);
        return 0;
    }
    file_result = FR_NO_FILE;
    return -1;
}

int kfile_last_result(void) { return file_result; }
uint64_t kfile_size(KFile *file) { return file->fil.obj.objsize; }
void kfile_close(KFile *file) { (void)file; }

int kfile_read(KFile *file, void *data, uint32_t size, uint32_t *read)
{
    const uint64_t remaining = kfile_size(file) - file->fil.fptr;
    if (size > remaining) size = (uint32_t)remaining;
    const unsigned i = file->fil.obj.sclust;
    if (!i) memset(data, 'A', size);
    else if (i == 6)
    {
        static const char sample[] = "alpha beta\n";
        for (uint32_t j = 0; j < size; ++j)
            ((char *)data)[j] = sample[(file->fil.fptr + j) % (sizeof(sample) - 1u)];
    }
    else if (i == 90u) memcpy(data, append_fixture + file->fil.fptr, size);
    else if (i >= 100u) memcpy(data, libraries[i - 100u].text + file->fil.fptr, size);
    else memcpy(data, fixture_text[i == 7 ? 5 : i - 1u] + file->fil.fptr, size);
    file->fil.fptr += size;
    *read = size;
    return 0;
}

int kfile_write(KFile *file, const void *text, uint32_t length, uint32_t *written)
{
    if (file->fil.obj.sclust == 90u)
    {
        if (length >= sizeof(append_fixture) - file->fil.fptr) return -1;
        memcpy(append_fixture + file->fil.fptr, text, length);
        append_size = (uint32_t)(file->fil.fptr += length);
        append_fixture[append_size] = 0;
    }
    *written = length;
    return 0;
}

int kfile_seek(KFile *file, uint64_t offset)
{
    if (offset > kfile_size(file)) return -1;
    file->fil.fptr = (FSIZE_t)offset;
    return 0;
}

FRESULT f_stat(const TCHAR *path, FILINFO *info)
{
    (void)info;
    return (published && strcmp(path, committed_path) == 0) ? FR_OK : FR_NO_FILE;
}

static uint8_t protect_slot[2][32u * DIHOS_SHELL_PATH_CAP + 16u];
static uint32_t protect_size[2];
static int protect_open = -1, protect_fail;

static int protection_slot(const char *path)
{
    if (!strcmp(path, "0:/OS/System/Protect.a")) return 0;
    if (!strcmp(path, "0:/OS/System/Protect.b")) return 1;
    return -1;
}

FRESULT f_read(FIL *file, void *destination, UINT size, UINT *read)
{
    if (protect_open < 0 || size > protect_size[protect_open] - file->fptr) return FR_DISK_ERR;
    memcpy(destination, protect_slot[protect_open] + file->fptr, size);
    file->fptr += size;
    *read = size;
    return FR_OK;
}

FRESULT f_open(FIL *file, const TCHAR *path, BYTE mode)
{
    const int slot = protection_slot(path);
    if (slot >= 0)
    {
        if (mode == FA_READ && !protect_size[slot]) return FR_NO_FILE;
        if (mode & FA_CREATE_ALWAYS) protect_size[slot] = 0;
        file->obj.objsize = protect_size[slot];
        file->fptr = 0;
        protect_open = slot;
        return FR_OK;
    }
    if (!strcmp(path, "0:/report out.txt") || !strcmp(path, "0:/projects/sorted.txt") ||
        !strcmp(path, "0:/projects/folders.csv"))
    {
        if ((mode & FA_CREATE_NEW) && redirect_exists) return FR_EXIST;
        redirect_open = redirect_exists = 1;
        file->obj.objsize = redirect_length;
        file->fptr = redirect_length;
        return FR_OK;
    }
    (void)file;
    if (temporary_exists || !(mode & FA_CREATE_NEW)) return FR_EXIST;
    strcpy(temporary_path, path);
    temporary_exists = output_open = 1;
    bytes_written = 0;
    return FR_OK;
}

FRESULT f_write(FIL *file, const void *data, UINT size, UINT *written)
{
    if (protect_open >= 0)
    {
        if (protect_fail || size > sizeof(protect_slot[0]) - file->fptr) return FR_DISK_ERR;
        memcpy(protect_slot[protect_open] + file->fptr, data, size);
        file->fptr += size;
        protect_size[protect_open] = (uint32_t)file->fptr;
        *written = size;
        return FR_OK;
    }
    if (redirect_open)
    {
        if (size >= sizeof(redirect_data) - file->fptr) return FR_DISK_ERR;
        memcpy(redirect_data + file->fptr, data, size);
        redirect_length = (uint32_t)(file->fptr += size);
        redirect_data[redirect_length] = 0;
        *written = size;
        return FR_OK;
    }
    if (!output_open || fail_write || ((const char *)data)[0] != 'A') return FR_DISK_ERR;
    bytes_written += size;
    *written = size;
    return FR_OK;
}

FRESULT f_close(FIL *file)
{
    (void)file;
    if (protect_open >= 0) { protect_open = -1; return FR_OK; }
    if (redirect_open) { redirect_open = 0; return FR_OK; }
    if (file->obj.sclust == 90u) return FR_OK;
    if (!output_open) return FR_INVALID_OBJECT;
    output_open = 0;
    return FR_OK;
}

FRESULT f_sync(FIL *file) { (void)file; return FR_OK; }
FRESULT f_lseek(FIL *file, FSIZE_t offset) { file->fptr = offset; return FR_OK; }
FRESULT f_truncate(FIL *file)
{
    redirect_length = (uint32_t)file->fptr;
    redirect_data[redirect_length] = 0;
    return FR_OK;
}

int kfile_rename(const char *src, const char *dst)
{
    if (!temporary_exists || output_open || bytes_written != 20480u || strcmp(src, temporary_path))
        return -1;
    strcpy(committed_path, dst);
    published = 1;
    temporary_exists = 0;
    return 0;
}

int kfile_unlink(const char *path)
{
    const int slot = protection_slot(path);
    if (slot >= 0) { protect_size[slot] = 0u; return 0; }
    if (!temporary_exists || output_open || strcmp(path, temporary_path))
        return -1;
    temporary_exists = 0;
    return 0;
}

static int select_mode(uint32_t kind, const char *path, void *user)
{
    (void)user;
    if (kind == DIHOS_MODE_PICK_FILES && (!path || strcmp(path, "/fixture"))) return -1;
    selected_mode = kind;
    return 0;
}

static void append(const char *text, void *user)
{
    (void)user;
    while (*text && size + 1u < sizeof(output))
        output[size++] = *text++;
    output[size] = 0;
}

static void print_line(const char *text, void *user)
{
    append(text, user);
    append("\n", user);
}

static void error(const char *text, void *user)
{
    ++errors;
    print_line(text, user);
}

static int foreground(const char *raw, const char *friendly, const char *arg_raw,
                      const char *arg_friendly, void *user)
{
    (void)friendly;
    (void)arg_friendly;
    (void)user;
    ++launches;
    strncpy(program, raw ? raw : "", sizeof(program) - 1u);
    strncpy(argument, arg_raw ? arg_raw : "", sizeof(argument) - 1u);
    return 0;
}

static void styled(const char *text, uint32_t fg, uint32_t bg, void *user)
{
    ++colors;
    fg_seen = fg;
    bg_seen = bg;
    print_line(text, user);
}

static void table(const char *text, uint8_t header, void *user)
{
    tables += header ? 1 : 0;
    append(text, user);
}

static int replay(uint32_t selector, dihos_replay_buffer *out, void *user)
{
    (void)user;
    opened_selector = selector;
    const char labels[] = "Bytes\0Name";
    const char text[] = "another report";
    const char first[] = "7\0small report.txt";
    const char second[] = "20480\0large, \"quoted\".txt";
    dihos_replay_header record = {0u, DIHOS_REPLAY_TEXT, 0u, {0}, 0u, 0u};
    if (selector == DIHOS_REPLAY_ALL)
    {
        record.bytes = sizeof(text) - 1u;
        if (dihos_replay_append(out, &record, text)) return -1;
    }
    record = (dihos_replay_header){sizeof(labels), DIHOS_REPLAY_HEADER, 2u, {7u, 0u}, 1u, 0u};
    if (dihos_replay_append(out, &record, labels)) return -1;
    record.kind = DIHOS_REPLAY_ROW;
    record.bytes = sizeof(first);
    if (dihos_replay_append(out, &record, first)) return -1;
    record.bytes = sizeof(second);
    return dihos_replay_append(out, &record, second);
}

static int page(const char *path, const char *text, uint32_t length, void *user)
{
    (void)user;
    if (path)
    {
        paged = 1u;
        return strcmp(path, "0:/report out.txt");
    }
    paged = 2u;
    return length == 4u && memcmp(text, "one\n", 4u) == 0 ? 0 : -1;
}

static int environment(int clear, void *user)
{
    (void)user;
    print_line(clear ? "clear environment" : "show environment", 0);
    return 0;
}

static int foreground_script(const char *raw, const char *friendly, const char *const *args,
                             uint32_t count, void *user)
{
    (void)user;
    if (strcmp(raw, "0:/background.sac") || strcmp(friendly, "/background.sac") || count != 2u ||
        strcmp(args[0], "value=3") || strcmp(args[1], "-file")) return -1;
    print_line("foreground SAC", 0);
    return 0;
}

static int command(const char *line, int interactive)
{
    size = 0;
    output[0] = 0;
    return interactive ? dihos_shell_execute_interactive(&shell, line) :
                         dihos_shell_session_execute_line(&shell, line);
}

static int run_until_blocked(void)
{
    for (unsigned i = 0; i < 10; ++i)
    {
        const int rc = dihos_script_step(&scratch, DIHOS_SCRIPT_STEP_BUDGET);
        if (rc || dihos_script_waiting_input(&scratch)) return rc;
    }
    return -1;
}

typedef struct test_gui_state
{
    uint32_t open, event, cleanup, created;
} test_gui_state;

static int test_gui(void *user, uint32_t op, const dihos_script_gui_request *request, uint32_t *result)
{
    test_gui_state *state = user;
    if (op == DIHOS_GUI_CLEANUP)
    {
        ++state->cleanup;
        state->open = 0u;
        return 1;
    }
    if (op == DIHOS_GUI_WINDOW)
    {
        if (request->top != 120u || request->left != 160u || request->width != 360u ||
            request->height != 180u || strcmp(request->text, "SAC example")) return -1;
        state->open = 1u;
        ++state->created;
        *result = 1u;
        return 1;
    }
    if (request->handle != 1u || !state->open) return -1;
    if (op == DIHOS_GUI_BUTTON) *result = 2u;
    if (op == DIHOS_GUI_WAIT)
    {
        if (!state->event) return 0;
        if (state->event == 3u) state->open = 0u;
        *result = state->event == 3u ? 0u : state->event;
        state->event = 0u;
    }
    if (op == DIHOS_GUI_CLOSE) state->open = 0u;
    return 1;
}

static int test_widget_api(void *user, uint32_t op, const dihos_script_gui_request *req, uint32_t *result)
{
    uint32_t *step = user;
    static const uint32_t sequence[] = {
        DIHOS_GUI_WINDOW, DIHOS_GUI_LABEL, DIHOS_GUI_BUTTON, DIHOS_GUI_ENTRY, DIHOS_GUI_RADIO,
        DIHOS_GUI_CHECK, DIHOS_GUI_RECT, DIHOS_GUI_CIRCLE, DIHOS_GUI_IMAGE, DIHOS_GUI_SET,
        DIHOS_GUI_SET, DIHOS_GUI_VALUE, DIHOS_GUI_ENABLE, DIHOS_GUI_SELECT, DIHOS_GUI_PAINT,
        DIHOS_GUI_REMOVE, DIHOS_GUI_WAIT, DIHOS_GUI_WAIT, DIHOS_GUI_WAIT, DIHOS_GUI_CLEANUP
    };
    if (*step >= sizeof(sequence) / sizeof(*sequence) || op != sequence[*step]) return -1;
    const uint32_t index = (*step)++;
    if (index < 9u) *result = index + 1u;
    switch (op)
    {
    case DIHOS_GUI_LABEL: return req->handle == 1 && !strcmp(req->text, "Initial label");
    case DIHOS_GUI_ENTRY: return req->handle == 1 && !req->text[0];
    case DIHOS_GUI_RADIO: return req->handle == 1 && !strcmp(req->group, "theme");
    case DIHOS_GUI_RECT: return req->color == 0x82dcccu && req->width == 30 && req->height == 20;
    case DIHOS_GUI_CIRCLE: return req->color == 0xe6c484u && req->width == 12 && !req->height;
    case DIHOS_GUI_IMAGE: return !strcmp(req->text, "0:/fixture/icon.png") && req->width == 40 && req->height == 20;
    case DIHOS_GUI_SET: return req->handle == index - 7u && !strcmp(req->text, "New caption");
    case DIHOS_GUI_VALUE:
        if (req->handle != 4 || req->output_cap < sizeof("Ada Lovelace")) return -1;
        strcpy(req->output, "Ada Lovelace");
        return 1;
    case DIHOS_GUI_ENABLE: return req->handle == 3 && req->state == 0;
    case DIHOS_GUI_SELECT: return req->handle == 5 && req->state == 1;
    case DIHOS_GUI_PAINT: return req->handle == 7 && req->color == 0xff5500u;
    case DIHOS_GUI_REMOVE: return req->handle == 9;
    case DIHOS_GUI_WAIT:
        if (req->handle != 1) return -1;
        *result = index == 16u ? DIHOS_GUI_EVENT_SUBMIT | 4u :
                  index == 17u ? DIHOS_GUI_EVENT_SELECT | 5u : DIHOS_GUI_EVENT_CHANGE | 6u;
        return 1;
    default: return 1;
    }
}

static int test_screen_api(void *user, uint32_t op, const dihos_script_gui_request *req, uint32_t *result)
{
    uint32_t *step = user;
    const uint32_t index = (*step)++;
    switch (index)
    {
    case 0: *result = 1; return op == DIHOS_GUI_WINDOW;
    case 1: *result = 2; return op == DIHOS_GUI_LABEL;
    case 2: *result = 3; return op == DIHOS_GUI_BUTTON;
    case 3:
        return op == DIHOS_GUI_STYLE && req->handle == 2 &&
            req->state == DIHOS_GUI_STYLE_FG && req->color == 0x9fdfcbu;
    case 4:
        *result = 4;
        return op == DIHOS_GUI_SCREEN && req->handle == 1 &&
            req->widget_count == 2 && req->widgets[0] == 2 && req->widgets[1] == 3;
    case 5: return op == DIHOS_GUI_SHOW && req->handle == 4;
    case 6: return op == DIHOS_GUI_FULLSCREEN && req->handle == 1 && req->state == 1;
    case 7: case 8: case 9:
        *result = index == 7 ? DIHOS_GUI_EVENT_FULLSCREEN : index == 8 ? DIHOS_GUI_EVENT_RESTORE : 0;
        return op == DIHOS_GUI_WAIT && req->handle == 1;
    case 10: return op == DIHOS_GUI_CLOSE && req->handle == 1;
    case 11: return op == DIHOS_GUI_CLEANUP;
    default: return -1;
    }
}

static int test_named_styles(void *user, uint32_t op, const dihos_script_gui_request *req, uint32_t *result)
{
    const uint32_t index = (*(uint32_t *)user)++;
    switch (index)
    {
    case 0:
        *result = 23u;
        return op == DIHOS_GUI_DEFINE_STYLE && !req->handle &&
            req->style->mask == ((1u << DIHOS_GUI_STYLE_BG) | (1u << DIHOS_GUI_STYLE_FG)) &&
            req->style->colors[DIHOS_GUI_STYLE_BG] == 0x171e2au &&
            req->style->colors[DIHOS_GUI_STYLE_FG] == 0xe1e9f2u;
    case 1:
        return op == DIHOS_GUI_DEFAULT_STYLE && !req->handle && req->style_id == 23u;
    case 2:
        *result = 24u;
        return op == DIHOS_GUI_WINDOW;
    case 3:
        return op == DIHOS_GUI_DEFAULT_STYLE && req->handle == 24u && req->style_id == 23u;
    case 4:
        *result = 25u;
        return op == DIHOS_GUI_BUTTON && req->handle == 24u;
    case 5:
        return op == DIHOS_GUI_SET_STYLE && req->handle == 25u && req->style_id == 23u;
    case 6: return op == DIHOS_GUI_CLEANUP;
    default: return -1;
    }
}

int terminal_shell_checks(void)
{
    dihos_shell_io io = {0};
    io.print = print_line;
    io.print_inline = append;
    io.warn = print_line;
    io.error = error;
    io.success = print_line;
    io.foreground = foreground;
    io.run_script = foreground_script;
    io.environment = environment;
    io.variables = prompt_vars;
    io.colored = styled;
    io.table = table;
    io.mode = select_mode;
    io.replay = replay;
    io.page = page;
    dihos_shell_session_init(&shell, &io);

    if (command("system help", 1) || strstr(output, "demo") || !strstr(output, "dite") ||
        !strstr(output, "sac") || strstr(output, "\ngpu\n")) return 1;
    if (command("system help developer", 1) || !strstr(output, "gpu render-status") ||
        !strstr(output, "test run") || !tables) return 2;
    if (command("demo terminal", 1) == 0 || command("dite", 0) == 0 ||
        command("system echo x | sac", 1) == 0 || command("dite; system echo x", 1) || launches) return 3;
    if (command("dite \"notes with spaces.txt\"", 1) || launches != 1 ||
        strcmp(program, "0:/OS/System/Programs/dite.sacx") ||
        strcmp(argument, "0:/notes with spaces.txt")) return 4;
    if (command("system run /app.sacx terminal=here", 1) || launches != 2 ||
        strcmp(program, "0:/app.sacx")) return 5;
    if (command("sac help", 1) || launches != 2 || !strstr(output, "Ctrl+Enter")) return 6;
    if (command("system echo color fg=A1F0DC bg=203A45", 1) || colors != 1 ||
        fg_seen != 0xa1f0dcu || bg_seen != 0x203a45u || strcmp(output, "color\n")) return 7;
    if (command("system echo color bg=203A45 | text match color", 1) || colors != 1 ||
        strcmp(output, "color\n") || command("system echo color bg=wrong", 1) == 0) return 8;
    char completion[64];
    if (!dihos_shell_complete("files br", completion, sizeof(completion)) ||
        strcmp(completion, "files browse ") || dihos_shell_complete("demo", completion, sizeof(completion)) ||
        dihos_shell_complete("gpu", completion, sizeof(completion))) return 9;

    if (dihos_script_load_text(&scratch, &shell, "let value = 10\n", 0, 0) || run_until_blocked() != 1) return 10;
    unsigned count = scratch.var_count;
    memcpy(vars, scratch.vars, count * sizeof(*vars));
    if (dihos_script_load_text(&scratch, &shell,
            "input entered Number:\nif $entered == 2\nadd value 2\nend\nsystem echo $value\nexit 7 finished\n",
            vars, count) || run_until_blocked() != 0 || !dihos_script_waiting_input(&scratch)) return 11;
    size = 0;
    output[0] = 0;
    if (dihos_script_submit_input(&scratch, "2") || run_until_blocked() != 1 ||
        dihos_script_exit_status(&scratch) != 7 || strcmp(dihos_script_exit_text(&scratch), "finished") ||
        strcmp(output, "12\n")) return 12;
    if (command("data", 1) || selected_mode != DIHOS_MODE_DATA || command("jobs", 1) ||
        selected_mode != DIHOS_MODE_JOBS || command("files pick /fixture", 1) ||
        selected_mode != DIHOS_MODE_PICK_FILES || command("data", 0) == 0) return 13;
    if (command("files list /fixture | rows where kind=file | rows sort by=bytes order=desc | rows take count=1 | rows names", 1) ||
        strcmp(output, "large report.txt\n") || allocated[0] || allocated[1]) return 14;
    if (command("files list /fixture | rows where kind=file | rows names | text count", 1) ||
        strcmp(output, "count: 2\n") || command("files list /fixture | rows sort by=wrong", 1) == 0 ||
        allocated[0] || allocated[1]) return 15;

    dihos_shell_mode mode = {0};
    mode.kind = DIHOS_MODE_DATA;
    if (dihos_shell_mode_execute(&shell, &mode, "load /fixture") ||
        dihos_shell_mode_execute(&shell, &mode, "where name=\"small report\"")) return 16;
    size = 0;
    output[0] = 0;
    if (dihos_shell_mode_execute(&shell, &mode, "names") ||
        strcmp(output, "small report.txt\n") || dihos_shell_mode_execute(&shell, &mode, "quit") != 1) return 17;
    dihos_shell_mode_close(&mode);
    if (allocated[0] || allocated[1]) return 18;

    mode.kind = DIHOS_MODE_JOBS;
    if (dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /result.bin") ||
        dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /RESULT.BIN") == 0 ||
        dihos_shell_mode_execute(&shell, &mode, "quit") != 1 || published) return 19;
    dihos_shell_mode_close(&mode);
    dihos_shell_jobs_update();
    dihos_job_info job[2];
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_COPYING ||
        job[0].copied != 16384u || published) return 20;
    dihos_shell_jobs_update();
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_DONE ||
        job[0].copied != 20480u || !published || temporary_exists) return 21;
    mode.kind = DIHOS_MODE_JOBS;
    if (dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /result.bin") == 0 ||
        dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /cancel.bin") ||
        dihos_shell_mode_execute(&shell, &mode, "cancel 2") ||
        dihos_shell_jobs_snapshot(job, 2) != 2 || job[1].state != DIHOS_JOB_CANCELLED ||
        temporary_exists || strcmp(committed_path, "0:/result.bin")) return 22;
    if (dihos_shell_mode_execute(&shell, &mode, "clear") ||
        dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /failure.bin")) return 23;
    fail_write = 1;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_FAILED ||
        temporary_exists || strcmp(committed_path, "0:/result.bin")) return 24;
    dihos_shell_mode_close(&mode);
    if (command("system help syntax", 1) || !strstr(output, "^N") || !strstr(output, ">>") ||
        command("system help files compare", 1) || strstr(output, "Try")) return 25;
    if (command("^ text match match=20480", 1) || opened_selector != 1 ||
        !strstr(output, "Bytes") || !strstr(output, "quoted") || strstr(output, "small")) return 26;
    if (command("^2 text match match=small | rows select columns=name,bytes | rows csv", 1) ||
        opened_selector != 2 || strcmp(output, "\"Name\",\"Bytes\"\n\"small report.txt\",\"7\"\n"))
        return 27;
    if (command("^ rows csv", 1) || !strstr(output, "\"large, \"\"quoted\"\".txt\"") ||
        command("^^ rows csv", 1) == 0 || command("^0 rows csv", 1) == 0 ||
        command("^ rows csv", 0) == 0) return 28;
    if (command("^^ text match match=report", 1) || opened_selector != DIHOS_REPLAY_ALL ||
        !strstr(output, "another report") || !strstr(output, "small report.txt") ||
        strstr(output, "quoted")) return 29;
    if (command("files list /fixture | rows select columns=name,bytes | rows csv", 1) ||
        !strstr(output, "\"small report.txt\",\"7\"") || allocated[0] || allocated[1] || allocated[2])
        return 30;
    if (command("system echo \"quoted > ^\" >\"/report out.txt\"", 1) ||
        strcmp(redirect_data, "quoted > ^\n") || command("system echo denied > \"/report out.txt\"", 1) == 0 ||
        command("system echo second >> \"/report out.txt\"", 1) ||
        strcmp(redirect_data, "quoted > ^\nsecond\n")) return 31;
    if (command("text page \"/report out.txt\"", 1) || paged != 1 ||
        command("system echo one | text page", 1) || paged != 2) return 32;
    if (command("files hash /source.bin", 1) ||
        strcmp(output, "89912c6e26df2a8fe39ee263746cc548b12e652dcb9aaa778a796d019e88bf5e\n")) return 33;
    if (command("files compare /a.txt /a.txt", 1) || strcmp(output, "Files are identical.\n") ||
        command("files compare /a.txt /b.txt", 1) != 1 || !strstr(output, "old") || !strstr(output, "new") ||
        command("files compare /a.bin /b.bin", 1) != 1 || strcmp(output, "Binary files differ.\n")) return 34;
    if (dihos_script_load_text(&scratch, &shell, "input reply \"Question\\nAnswer? \"", 0, 0))
        return 35;
    if (run_until_blocked() || dihos_script_finished(&scratch) ||
        !dihos_script_waiting_input(&scratch) ||
        strcmp(dihos_script_input_prompt(&scratch), "Question\nAnswer? ")) return 36;
    if (dihos_script_submit_input(&scratch, "test reply") || run_until_blocked() != 1) return 37;
    count = scratch.var_count;
    memcpy(vars, scratch.vars, count * sizeof(*vars));
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "system echo $reply", vars, count) ||
        run_until_blocked() != 1 || strcmp(output, "test reply\n")) return 38;

    if (dihos_script_load_text(&scratch, &shell, "input first\ninput void\n", 0, 0) ||
        run_until_blocked() || dihos_script_submit_input(&scratch, "") || run_until_blocked() ||
        !dihos_script_waiting_input(&scratch) || dihos_script_submit_input(&scratch, "discard") ||
        run_until_blocked() != 1) return 39;
    if (!dihos_shell_mode_complete(DIHOS_MODE_SAC, "inp", completion, sizeof(completion)) ||
        strcmp(completion, "input ") ||
        !dihos_shell_mode_complete(DIHOS_MODE_SAC, "system ec", completion, sizeof(completion)) ||
        strcmp(completion, "system echo ")) return 40;
    if (!dihos_shell_mode_complete(DIHOS_MODE_DATA, "where ki", completion, sizeof(completion)) ||
        strcmp(completion, "where kind=") ||
        !dihos_shell_mode_complete(DIHOS_MODE_DATA, "where name=abc kind=f", completion, sizeof(completion)) ||
        strcmp(completion, "where name=abc kind=file ") ||
        !dihos_shell_mode_complete(DIHOS_MODE_JOBS, "unw", completion, sizeof(completion)) ||
        strcmp(completion, "unwatch ") || dihos_shell_mode_complete(DIHOS_MODE_JOBS, "sort", completion, sizeof(completion)))
        return 41;
    static dihos_mode_history mode_history;
    dihos_mode_history_push(&mode_history, "where");
    dihos_mode_history_push(&mode_history, "show");
    dihos_mode_history_push(&mode_history, "show");
    if (mode_history.count != 2 || strcmp(dihos_mode_history_move(&mode_history, -1, "draft"), "show") ||
        strcmp(dihos_mode_history_move(&mode_history, -1, ""), "where") ||
        strcmp(dihos_mode_history_move(&mode_history, 1, ""), "show") ||
        strcmp(dihos_mode_history_move(&mode_history, 1, ""), "draft")) return 42;
    for (uint32_t n = 0; n < DIHOS_MODE_HISTORY_CAP; ++n)
        dihos_mode_history_push(&mode_history, n % 2 ? "sort" : "take");
    if (mode_history.count != DIHOS_MODE_HISTORY_CAP || strcmp(dihos_mode_history_at(&mode_history, 0), "take") ||
        strcmp(dihos_mode_history_at(&mode_history, mode_history.count - 1), "sort")) return 43;
    const int first_preview = dihos_mode_history_append(&mode_history, "let n = 2 ...", 0);
    const int second_preview = dihos_mode_history_append(&mode_history, "let n = 2 ...", 0);
    if (first_preview < 0 || second_preview < 0 || first_preview == second_preview ||
        strcmp(dihos_mode_history_at(&mode_history, mode_history.count - 2u), "let n = 2 ...")) return 44;
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
            "let n = 0\nwhile true\nif $n == 45\nexit 0\nend\nsystem echo running\nadd n 1\nend\n",
            0, 0)) return 45;
    for (uint32_t slice = 0; slice < 5; ++slice)
    {
        for (uint32_t step = 0; step < 24u; ++step)
            if (dihos_script_step(&scratch, 1u) != 0) return 46;
        if (dihos_script_finished(&scratch) || !strstr(output, "running\n")) return 47;
    }
    if (run_until_blocked() != 1 || size != 45u * 8u) return 48;
    char suffix[128];
    if (!dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "files read \"/fixture/sm", suffix, sizeof(suffix)) ||
        strcmp(suffix, "all report.txt\" ") ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "files read /fixture/sm", suffix, sizeof(suffix)) ||
        strcmp(suffix, "all\\ report.txt ") ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "files go /fixture/D", suffix, sizeof(suffix)) ||
        strcmp(suffix, "ata/") ||
        dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "files go /fixture/sm", suffix, sizeof(suffix)))
        return 49;
    if (!dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "^ rows select columns=name,by", suffix, sizeof(suffix)) ||
        strcmp(suffix, "tes") || !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE,
            "files read /big.txt | text count mode=wo", suffix, sizeof(suffix)) || strcmp(suffix, "rds ")) return 50;
    if (command("files read /big.txt | text match match=alpha | text count", 1) ||
        strcmp(output, "count: 300001\n") ||
        command("files read /big.txt | text match match=beta number=yes | text head lines=2", 1) ||
        strcmp(output, "1:alpha beta\n2:alpha beta\n")) return 51;
    if (command("files read /a.txt | text match old >> \"/report out.txt\"", 1) ||
        !strstr(redirect_data, "second\nold\n") ||
        command("files read /a.txt >> /A.TXT", 1) == 0 || !strstr(output, "different file")) return 52;
    if (command("files write /Documents/note.txt hello", 1) || ordinary_writes != 1 ||
        command("files write /Documents/../os./note.txt nope", 1) == 0 || ordinary_writes != 1 ||
        !strstr(output, "protected path") ||
        command("files write \"\\\\os\\\\note.txt\" allowed unsafe=yes", 1) || ordinary_writes != 2 ||
        command("system echo hello > /EFI/report.txt", 1) == 0 || !strstr(output, "unsafe=yes")) return 53;
    if (command("system protect add /fixture", 1) ||
        command("files make-file /fixture/note.txt", 1) == 0 || ordinary_writes != 2 ||
        command("system protect remove /FIXTURE", 1) || command("files make-file /fixture/note.txt", 1) ||
        ordinary_writes != 3 || command("system protect remove /", 1) == 0) return 54;
    mode.kind = DIHOS_MODE_JOBS;
    if (dihos_shell_mode_execute(&shell, &mode, "clear") ||
        command("system run /background.sac background=yes", 1) ||
        !strstr(output, "Started SAC job 4") ||
        dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_RUNNING) return 55;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_INPUT ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_JOBS, "attach 4", suffix, sizeof(suffix)) ||
        strcmp(suffix, " ") || dihos_shell_mode_execute(&shell, &mode, "attach 4") ||
        dihos_shell_mode_execute(&shell, &mode, "ready") || mode.attached_job) return 56;
    dihos_shell_jobs_update();
    size = 0; output[0] = 0;
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_DONE ||
        runner_allocated || dihos_shell_mode_execute(&shell, &mode, "output 4") ||
        strcmp(output, "before\nafter ready\n") ||
        dihos_shell_mode_execute(&shell, &mode, "clear") || dihos_shell_jobs_snapshot(job, 2)) return 57;
    if (command("system run /background.sac value=3 -file", 1) || strcmp(output, "foreground SAC\n") ||
        command("sac run /example.sacx", 1) == 0 || command("system help system run", 1) ||
        !strstr(output, "background=yes")) return 58;
    if (command("system protect add /fixture", 1)) return 59;
    dihos_shell_init();
    if (command("files make-file /fixture/note.txt", 1) == 0 || !strstr(output, "unsafe=yes"))
        return 60;
    protect_fail = 1;
    if (command("system protect remove /fixture", 1) == 0 ||
        command("files make-file /fixture/note.txt", 1) == 0) return 61;
    protect_fail = 0;
    if (command("system protect remove /fixture", 1)) return 62;
    dihos_shell_init();
    if (command("files make-file /fixture/note.txt", 1)) return 63;
    if (!protect_size[1]) return 64;
    protect_slot[1][16] ^= 1u;
    dihos_shell_init();
    if (command("files make-file /fixture/note.txt", 1) == 0 || !strstr(output, "unsafe=yes")) return 65;
    if (command("files make-file /Documents/note.txt", 1) ||
        strcmp(output, "Created file \"/Documents/note.txt\".\n") ||
        command("files make-file /source.bin", 1) ||
        strcmp(output, "File already exists at \"/source.bin\".\n")) return 66;
    if (command("files append /Documents/note.txt hello", 1) ||
        strcmp(output, "Appended to file \"/Documents/note.txt\".\n")) return 67;
    if (command("system echo \"  apple   4\\nbanana 2\\norange 7\" | text field field=1 delim=space", 1) ||
        strcmp(output, "apple\nbanana\norange\n")) return 68;
    if (command("system echo \"apple :: 4\\nbanana :: 2\" | text field 1 delim=\" :: \"", 1) ||
        strcmp(output, "apple\nbanana\n")) return 69;
    if (command("system echo \"apple,4\" | text field 2", 1) || strcmp(output, "4\n") ||
        command("system echo \"apple|4\" | text field 1 delim=\"|\"", 1) ||
        strcmp(output, "apple\n")) return 70;
    if (command("files read /projects/data.txt | text count", 1) || strcmp(output, "count: 5\n") ||
        command("files read /projects/data.txt | text match match=apple", 1) ||
        strcmp(output, "apple 4\napple 4\n")) return 71;
    if (command("files read /projects/data.txt | text sort", 1) ||
        strcmp(output, "apple 4\napple 4\nbanana 2\nbanana 3\norange 7\n") ||
        command("files read /projects/data.txt | text sort | text unique", 1) ||
        strcmp(output, "apple 4\nbanana 2\nbanana 3\norange 7\n")) return 72;
    if (command("files read /projects/data.txt | text field field=1 delim=space", 1) ||
        strcmp(output, "apple\nbanana\napple\norange\nbanana\n") ||
        command("files read /projects/data.txt | text field field=1 delim=space | text frequency", 1) ||
        strcmp(output, "apple 2\nbanana 2\norange 1\n")) return 73;
    if (command("files read /projects/data.txt | text field field=2 delim=space | text sum", 1) ||
        strcmp(output, "20\n") ||
        command("files read /projects/data.txt | text field field=2 delim=space | text average", 1) ||
        strcmp(output, "4\n") ||
        command("system echo \"-1\\n-2\" | text average", 1) || strcmp(output, "-1.5\n") ||
        command("system echo \"3\\nwrong\" | text sum", 1) == 0 ||
        !strstr(output, "whole number on line 2")) return 74;
    redirect_exists = redirect_length = 0;
    if (command("files read /projects/data.txt | text sort > /projects/sorted.txt", 1) ||
        strcmp(redirect_data, "apple 4\napple 4\nbanana 2\nbanana 3\norange 7\n")) return 75;
    strcpy(append_fixture, "First");
    append_size = 5u;
    if (command("files append /append.txt Second newline=yes", 1) ||
        strcmp(append_fixture, "First\nSecond") ||
        command("files append /append.txt \"\\nThird\" newline=yes", 1) ||
        strcmp(append_fixture, "First\nSecond\nThird")) return 76;
    strcpy(append_fixture, "First\n");
    append_size = 6u;
    if (command("files append /append.txt Second newline=yes", 1) ||
        strcmp(append_fixture, "First\nSecond")) return 77;
    if (command("files copy /source.bin /missing/", 1) == 0 || !strstr(output, "Destination folder does not exist") ||
        command("files copy /source.bin /missing/example.txt", 1) == 0 ||
        !strstr(output, "parent folder does not exist") ||
        command("files copy /source.bin /SOURCE.BIN replace=yes", 1) == 0 ||
        !strstr(output, "same file")) return 78;
    if (command("system help text field", 1) || !strstr(output, "Example") ||
        !strstr(output, "delim=space") || !strstr(output, "Arguments")) return 79;
    if (!dihos_script_is_statement("  let fruit = apple") ||
        !dihos_script_is_statement("for i from 1 to 3") ||
        !dihos_script_is_statement("fn say") || dihos_script_is_statement("files go /") ||
        dihos_script_is_statement("input-file check")) return 80;
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
            "files go /fixture\nlet fruit = apple\nlet count = 1\nadd count 1\nsystem echo $fruit $count\n",
            0, 0) || run_until_blocked() != 1 || strcmp(shell.cwd, "/fixture") ||
        !strstr(output, "apple 2\n")) return 81;
    count = dihos_script_export_vars(&scratch, vars);
    if (count != 2) return 82;
    char expanded[256];
    if (dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "system echo $fruit $count %cwd% 100%", expanded, sizeof(expanded)) ||
        strcmp(expanded, "system echo apple 2 /fixture 100%")) return 83;
    size = 0;
    output[0] = 0;
    if (dihos_shell_execute_prompt(&shell, expanded, "system echo $fruit $count %cwd% 100%") ||
        strcmp(output, "apple 2 /fixture 100%\n") ||
        !dihos_shell_session_history_prev(&shell, "", expanded, sizeof(expanded)) ||
        strcmp(expanded, "system echo $fruit $count %cwd% 100%")) return 84;
    if (dihos_script_expand_prompt(&scratch, &shell, 0, 0, 0,
            "system echo $fruit", expanded, sizeof(expanded)) == 0 ||
        !strstr(output, "undefined variable $fruit")) return 85;
    if (command("sac clear", 1) || strcmp(output, "clear environment\n") ||
        command("sac vars", 1) || strcmp(output, "show environment\n") ||
        command("sac clear", 0) == 0 || command("system run /background.sac value=3 -file background=no", 1) ||
        strcmp(output, "foreground SAC\n")) return 86;
    if (command("numbers sum 2 5 -1", 1) || strcmp(output, "6\n") ||
        command("numbers average 2 3", 1) || strcmp(output, "2.5\n") ||
        command("numbers min 4 -2 7", 1) || strcmp(output, "-2\n") ||
        command("numbers max -8 -4 -7", 1) || strcmp(output, "-4\n")) return 87;
    if (command("files read /projects/data.txt | text field field=2 delim=space | numbers sum", 1) ||
        strcmp(output, "20\n") || command("system help numbers", 1) || !strstr(output, "numbers average"))
        return 88;
    if (dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "numbers sum $count 4", expanded, sizeof(expanded)) ||
        command(expanded, 1) || strcmp(output, "6\n") ||
        dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "files read /projects/data.txt | text match match=\"$fruit\"", expanded, sizeof(expanded)) ||
        command(expanded, 1) || strcmp(output, "apple 4\napple 4\n")) return 89;
    if (command("numbers count 4 2 4 7 3", 1) || strcmp(output, "5\n") ||
        command("numbers range -9223372036854775808 9223372036854775807", 1) ||
        strcmp(output, "18446744073709551615\n") ||
        command("numbers median 7 4 2 3 4", 1) || strcmp(output, "4\n") ||
        command("numbers median -3 2", 1) || strcmp(output, "-0.5\n") ||
        command("numbers median -1 2", 1) || strcmp(output, "0.5\n") ||
        command("numbers median 9223372036854775806 9223372036854775807", 1) ||
        strcmp(output, "9223372036854775806.5\n")) return 90;
    if (command("numbers variance 4 2 4 7 3", 1) || strcmp(output, "2.8\n") ||
        command("numbers stddev 4 2 4 7 3", 1) || strcmp(output, "1.673\n") ||
        command("numbers variance 9223372036854775806 9223372036854775807", 1) ||
        strcmp(output, "0.25\n") ||
        command("files read /projects/data.txt | text field field=2 delim=space | numbers summary", 1) ||
        strcmp(output, "Count: 5\nMin: 2\nMax: 7\nRange: 5\nAverage: 4\nVariance: 2.8\nStddev: 1.673\n")) return 91;
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
          "list fruit apple banana orange\nlet i = 2\nsystem echo $fruit_count $fruit_$i\n"
          "for item in fruit\nsystem echo $item\nend\n",
          0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "3 banana\napple\nbanana\norange\n")) return 92;

    if (command("files read /projects/data.txt | text field field=1 delim=space | lists collect fruits", 1) ||
        command("lists show fruits | text frequency", 1) ||
        strcmp(output, "apple 2\nbanana 2\norange 1\n") ||
        dihos_script_expand_prompt(&scratch, &shell, vars, prompt_var_count, 0,
            "system echo $fruits_count $fruits_2", expanded, sizeof(expanded)) ||
        strcmp(expanded, "system echo 5 banana")) return 93;
    if (command("system echo \"first item\\n\\nlast item\" | lists collect fruits", 1) ||
        command("lists show fruits", 1) || strcmp(output, "first item\n\nlast item\n") ||
        dihos_script_expand_prompt(&scratch, &shell, vars, prompt_var_count, 0,
            "system echo $fruits_4", expanded, sizeof(expanded)) == 0 ||
        command("lists collect fruits", 1) == 0 ||
        command("lists drop fruits", 1) || command("lists show fruits", 1) == 0) return 94;
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
          "system echo \"pear\\nplum\" | lists collect batch\n"
          "for entry in batch\nsystem echo $entry\nend\n",
          0, 0) || run_until_blocked() != 1 || strcmp(output, "pear\nplum\n")) return 95;

    if (command("files list /fixture | tables collect inventory", 1) ||
        command("tables list", 1) || strcmp(output, "inventory\n") ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_JOBS, "tables show inv", completion, sizeof(completion)) ||
        strcmp(completion, "entory ") ||
        command("tables show inventory | rows select columns=name,bytes | rows csv", 1) ||
        strcmp(output, "\"Name\",\"Bytes\"\n\"small report.txt\",\"7\"\n\"Data\",\"-\"\n\"large report.txt\",\"20480\"\n"))
        return 96;
    if (command("tables show inventory | rows values column=name | lists collect names", 1) ||
        command("lists show names", 1) || strcmp(output, "small report.txt\nData\nlarge report.txt\n") ||
        command("tables show inventory | rows values row=1", 1) || strcmp(output, "File\n7\nsmall report.txt\n") ||
        command("tables show inventory | rows values row=4", 1) == 0 ||
        command("system echo oops | tables collect inventory", 1) == 0 ||
        command("tables show inventory | rows values row=1", 1) || strcmp(output, "File\n7\nsmall report.txt\n"))
        return 97;
    if (command("tables drop inventory", 1) || command("^ tables collect inventory", 1) ||
        command("tables show inventory | rows csv", 1) ||
        !strstr(output, "\"large, \"\"quoted\"\".txt\"") ||
        command("^^ tables collect inventory", 1) == 0 ||
        command("tables drop inventory", 1)) return 98;
    if (command("files list /fixture | rows where name=missing | tables collect empty", 1) ||
        command("tables show empty | rows select columns=name | rows csv", 1) ||
        strcmp(output, "\"Name\"\n") || command("tables drop empty", 1)) return 99;

    mode.kind = DIHOS_MODE_DATA;
    if (!dihos_shell_mode_complete(mode.kind, "tables c", completion, sizeof(completion)) ||
        strcmp(completion, "tables collect ") ||
        dihos_shell_mode_execute(&shell, &mode, "load /fixture") ||
        dihos_shell_mode_execute(&shell, &mode, "where kind=dir") ||
        dihos_shell_mode_execute(&shell, &mode, "tables collect folders")) return 100;
    dihos_shell_mode_close(&mode);
    mode.kind = DIHOS_MODE_JOBS;
    if (!dihos_shell_mode_complete(mode.kind, "tables sh", completion, sizeof(completion)) ||
        strcmp(completion, "tables show ") ||
        dihos_shell_mode_complete(mode.kind, "tables c", completion, sizeof(completion)) ||
        dihos_shell_mode_complete(mode.kind, "files l", completion, sizeof(completion)) ||
        dihos_shell_complete_arguments(&shell, mode.kind, "files list /fix", completion, sizeof(completion)) ||
        dihos_shell_mode_execute(&shell, &mode, "tables collect folders") == 0 ||
        dihos_shell_mode_execute(&shell, &mode, "tables show folders")) return 101;
    dihos_shell_mode_close(&mode);
    if (command("tables show folders | rows names", 1) || strcmp(output, "Data\n")) return 102;
    redirect_exists = redirect_length = 0;
    if (command("tables show folders | rows csv > /projects/folders.csv", 1) ||
        strcmp(redirect_data, "\"Type\",\"Bytes\",\"Name\"\n\"Dir\",\"-\",\"Data\"\n") ||
        command("system help tables", 1) || !strstr(output, "tables collect") ||
        command("system help lists", 1) || !strstr(output, "lists collect")) return 103;
    dihos_shell_clear_tables(&shell);
    if (allocated[0] || allocated[1] || allocated[2]) return 104;

    const char *import = "include \"./libs/helpers.sac\" as helpers\n";
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "include \"./libs/helpers.sac\" as helpers\ninclude \"./libs/helpers.sac\" as helpers\n"
        "fn finish value\nreturn wrong\nend\nhelpers:double 7 -> answer\nsystem echo $answer\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "14\n")) return 105;
    size = 0; output[0] = 0;
    if (dihos_script_load_file(&scratch, &shell, "0:/fixture/demo.sac", "/fixture/demo.sac") ||
        run_until_blocked() != 1 || strcmp(output, "14\n")) return 106;
    if (!dihos_script_complete_imports(shell.cwd, import, "helpers:do", completion, sizeof(completion)) ||
        strcmp(completion, "uble ") ||
        !dihos_script_complete_imports(shell.cwd, "include gui\n", "call gui:wa", completion, sizeof(completion)) ||
        strcmp(completion, "it ") ||
        dihos_script_complete_imports(shell.cwd, "", "gui:wa", completion, sizeof(completion)) ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "include gu", completion, sizeof(completion)) ||
        strcmp(completion, "i ") ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "include \"./libs/hel",
                                        completion, sizeof(completion)) ||
        strcmp(completion, "pers.sac\" ")) return 107;
    size = 0; output[0] = 0;
    if (!dihos_script_load_text(&scratch, &shell, "include \"./libs/cycle.sac\" as c\n", 0, 0) ||
        !strstr(output, "/fixture/libs/cycle.sac:1: circular") ||
        !dihos_script_load_text(&scratch, &shell,
            "include gui\ninclude \"./libs/helpers.sac\" as gui\n", 0, 0) ||
        !strstr(output, "<draft>:2: conflicting") ||
        !dihos_script_load_text(&scratch, &shell, "include \"./missing.sac\" as missing\n", 0, 0) ||
        !strstr(output, "<draft>:1: could not load") ||
        !dihos_script_load_text(&scratch, &shell, "include \"./libs/invalid.sac\" as invalid\n", 0, 0) ||
        !strstr(output, "/fixture/libs/invalid.sac:1: invalid declaration")) return 108;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "helpers:double 7 -> answer\n", 0, 0) ||
        run_until_blocked() != -1 || !strstr(output, "namespace is not included")) return 109;

    static const char gui_sample[] =
        "include gui\ngui:window win 120 160 360 180 \"SAC example\"\n"
        "gui:label $win 16 16 \"Press the button or close the window.\"\n"
        "gui:button ok $win 52 16 120 32 \"Say hello\"\n"
        "while true\ngui:wait $win -> event\nif \"$event\" == \"close\"\nbreak\nend\n"
        "if \"$event\" == \"click:$ok\"\nsystem echo Hello from SAC\nend\nend\n";
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, gui_sample, 0, 0) ||
        run_until_blocked() != -1 || !strstr(output, "requires a foreground")) return 110;
    size = 0; output[0] = 0;
    test_gui_state gui = {0};
    if (dihos_script_load_text(&scratch, &shell, gui_sample, 0, 0)) return 111;
    scratch.gui = test_gui;
    scratch.gui_user = &gui;
    if (dihos_script_step(&scratch, 100u) || !scratch.gui_wait_handle || !gui.open ||
        dihos_script_step(&scratch, 100u) || gui.created != 1u) return 112;
    gui.event = 2u;
    if (dihos_script_step(&scratch, 100u) || !scratch.gui_wait_handle ||
        strcmp(output, "Hello from SAC\n")) return 113;
    gui.event = 3u;
    if (run_until_blocked() != 1 || gui.open || gui.cleanup != 1u || scratch.gui) return 114;

    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:window win 120 160 360 180 \"SAC example\"\ngui:close $win\ngui:title $win stale\n",
        0, 0)) return 115;
    scratch.gui = test_gui;
    scratch.gui_user = &gui;
    if (run_until_blocked() != -1 || gui.open || gui.cleanup != 2u) return 116;
    if (dihos_script_load_text(&scratch, &shell, gui_sample, 0, 0)) return 117;
    scratch.gui = test_gui;
    scratch.gui_user = &gui;
    if (dihos_script_step(&scratch, 100u) || !scratch.gui_wait_handle || !gui.open) return 118;
    dihos_script_release_gui(&scratch);
    if (gui.open || gui.cleanup != 3u || scratch.gui_wait_handle) return 119;
    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:window win 120 160 360 180 \"SAC example\"\nexit 0\n",
        0, 0)) return 120;
    scratch.gui = test_gui;
    scratch.gui_user = &gui;
    if (run_until_blocked() != 1 || gui.open || gui.cleanup != 4u) return 121;
    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:window win 120 160 360 180 \"SAC example\"\n"
        "gui:title 99 stale\n", 0, 0)) return 122;
    scratch.gui = test_gui;
    scratch.gui_user = &gui;
    if (run_until_blocked() != -1 || gui.open || gui.cleanup != 5u) return 123;

    size = 0; output[0] = 0;
    static const char controls[] =
        "include gui\ngui:window win 100 120 400 260 Form\n"
        "gui:label label $win 10 12 \"Initial label\"\n"
        "gui:button btn $win 20 12 60 20 Button\n"
        "gui:entry entry $win 40 12 80 20\n"
        "gui:radio radio $win theme 60 12 80 20 Light\n"
        "gui:check check $win 80 12 80 20 Confirm\n"
        "gui:rect rect $win 100 12 30 20 82DCCC\n"
        "gui:circle circle $win 100 52 12 E6C484\n"
        "gui:image image $win 100 90 40 20 \"./icon.png\"\n"
        "gui:set $label \"New caption\"\ngui:set $btn \"New caption\"\n"
        "gui:value $entry -> name\ngui:enable $btn 0\ngui:select $radio 1\n"
        "gui:paint $rect FF5500\ngui:remove $image\n"
        "gui:wait $win -> submit\ngui:wait $win -> selection\ngui:wait $win -> change\n"
        "system echo \"$name $submit $selection $change\"\n";
    if (dihos_script_load_text(&scratch, &shell, controls, 0, 0)) return 124;
    uint32_t step = 0;
    scratch.gui = test_widget_api;
    scratch.gui_user = &step;
    if (run_until_blocked() != 1 || step != 20 ||
        strcmp(output, "Ada Lovelace submit:4 select:5 change:6\n")) return 125;
    if (!dihos_script_complete_imports(shell.cwd, "include gui\n", "gui:ent", completion, sizeof(completion)) ||
        strcmp(completion, "ry ")) return 126;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "include gui\ngui:paint 5 ZZZZZZ\n", 0, 0)) return 127;
    step = 0;
    scratch.gui = test_widget_api;
    scratch.gui_user = &step;
    if (run_until_blocked() != -1 || step || !strstr(output, "invalid gui arguments")) return 128;

    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:window win 100 120 400 260 Form\n"
        "gui:label label $win 10 10 Header\ngui:button btn $win 40 10 80 25 Open\n"
        "gui:style $label fg 9FDFCB\ngui:screen screen $win $label $btn\n"
        "gui:show $screen\ngui:fullscreen $win 1\ngui:wait $win -> a\n"
        "gui:wait $win -> b\ngui:wait $win -> c\ngui:close $win\nsystem echo $a $b $c\n",
        0, 0)) return 129;
    step = 0;
    scratch.gui = test_screen_api;
    scratch.gui_user = &step;
    if (run_until_blocked() != 1 || step != 12 || strcmp(output, "fullscreen restore close\n")) return 130;

    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:define-style base bg=171E2A fg=E1E9F2\n"
        "gui:default-style $base\ngui:window win 100 120 400 260 Form\n"
        "gui:default-style $win $base\ngui:button btn $win 40 10 80 25 Open\n"
        "gui:set-style $btn $base\n", 0, 0)) return 131;
    step = 0;
    scratch.gui = test_named_styles;
    scratch.gui_user = &step;
    if (run_until_blocked() != 1 || step != 7u) return 132;
    if (!dihos_script_complete_imports(shell.cwd, "include gui\n", "gui:set-s", completion, sizeof(completion)) ||
        strcmp(completion, "tyle ")) return 133;
    if (dihos_script_load_text(&scratch, &shell,
        "include gui\ngui:define-style invalid bg=FFFFFF bg=000000\n", 0, 0)) return 134;
    step = 0;
    scratch.gui = test_named_styles;
    scratch.gui_user = &step;
    if (run_until_blocked() != -1 || step != 1u || !strstr(output, "invalid gui arguments")) return 135;
    return 0;
}
