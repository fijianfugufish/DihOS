#include "../build/sac_test_sources.h"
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


static unsigned selected_mode, search_opens, search_closes;
static int search_error;
static int output_open, temporary_exists, published;
static int fail_write;
static uint32_t bytes_written;
static char committed_path[64], temporary_path[96];
enum { TEST_PAGE_SLOTS = 5 };
static uint64_t row_memory[TEST_PAGE_SLOTS][512u * 512u];
static int allocated[TEST_PAGE_SLOTS], runner_allocated;
static uint64_t job_runner_memory[64u * 1024u * 1024u / sizeof(uint64_t)];
static uint64_t second_runner[sizeof(job_runner_memory) / sizeof(uint64_t)];
static int second_allocated;
static uint32_t ordinary_writes;
static int file_result;
static unsigned archive_folders;
int kfile_mkdir(const char *path)
{
    if ((!archive_folders && !strcmp(path, "0:/backup/pack")) ||
        (archive_folders == 1 && !strcmp(path, "0:/backup/pack/empty")))
    { ++archive_folders; return 0; }
    return -1;
}
static unsigned batch_creates, batch_closed, batch_existing, batch_race;
static FIL *batch_open;
static char batch_bytes[2][32];
static char append_fixture[96] = "First";
static uint32_t append_size = 5u;
static uint32_t opened_selector, paged;
static char redirect_data[8192];
static int redirect_exists, redirect_open;
static uint32_t redirect_length;

void *pmem_alloc_pages(uint64_t pages)
{
    if (pages <= 512u)
        for (unsigned i = 0; i < TEST_PAGE_SLOTS; ++i)
            if (!allocated[i]) { allocated[i] = 1; return row_memory[i]; }
    if (pages > 512u && pages <= sizeof(job_runner_memory) / 4096u && !runner_allocated)
    {
        runner_allocated = 1;
        return job_runner_memory;
    }
    if (pages > 512u && pages <= sizeof(second_runner) / 4096u && !second_allocated)
    {
        second_allocated = 1;
        return second_runner;
    }
    return 0;
}

void pmem_free_pages(void *p, uint64_t pages)
{
    (void)pages;
    if (p == job_runner_memory) runner_allocated = 0;
    if (p == second_runner) second_allocated = 0;
    for (unsigned i = 0; i < TEST_PAGE_SLOTS; ++i)
        if (p == row_memory[i]) allocated[i] = 0;
}

int kdir_open(KDir *dir, const char *path)
{
    if (!strcmp(path, "0:/pack")) { dir->dir.dptr = 50; return 0; }
    if (!strcmp(path, "0:/pack/empty")) { dir->dir.dptr = 52; return 0; }
    if (!strcmp(path, "0:/backup") || !strcmp(path, "0:/OS/backup")) { dir->dir.dptr = 3; return 0; }
    dir->dir.dptr = 0;
    if (!strcmp(path, "0:/fixture/libs")) dir->dir.dptr = 100;
    else if (!strcmp(path, "0:/walk")) dir->dir.dptr = 200;
    else if (!strcmp(path, "0:/walk/src")) dir->dir.dptr = 300;
    else if (!strcmp(path, "0:/walk/src/lib")) dir->dir.dptr = 400;
    else if (strcmp(path, "0:/fixture")) return -1;
    if (dir->dir.dptr >= 200) ++search_opens;
    return 0;
}

int kdir_next(KDir *dir, kdirent *out)
{
    unsigned index = dir->dir.dptr++;
    if (index >= 50 && index < 100)
    {
        if (index > 51) return 0;
        strcpy(out->name, index == 50 ? "empty" : "a.txt");
        out->is_dir = index == 50;
        out->size = index == 50 ? 0 : 10;
        return 1;
    }
    if (index >= 200)
    {
        if (index == 400 && search_error) return -1;
        const char *name = index == 200 ? "root.sac" : index == 201 ? "src" :
                           index == 202 ? "README.txt" : index == 300 ? "app1.SAC" :
                           index == 301 ? "lib" : index == 302 ? "app2.sac" :
                           index == 400 ? "helper.sac" : 0;
        if (!name) return 0;
        strcpy(out->name, name);
        out->is_dir = index == 201 || index == 301;
        out->size = 0;
        return 1;
    }
    if (index >= 100u)
    {
        if (index >= 102u) return 0;
        strcpy(out->name, index == 100u ? "helpers.txt" : "helpers.sac");
        out->is_dir = 0u;
        out->size = 100u;
        return 1;
    }
    static const char *const names[] = {"small report.txt", "Data", "large report.txt"};
    static const unsigned sizes[] = {7, 0, 20480};
    if (index >= 3) return 0;
    strcpy(out->name, names[index]);
    out->is_dir = index == 1;
    out->size = sizes[index];
    return 1;
}

void kdir_close(KDir *dir) { if (dir->dir.dptr >= 200) ++search_closes; }
int kfile_storage_writable(void) { return 1; }

static const char fixture_text[][96] = {
    "first\nold\n", "first\nnew\n", {0, 'a'}, {0, 'b'},
    "system echo before\ninput answer \"Reply? \"\nsystem echo after $answer\n",
    "apple 4\nbanana 2\napple 4\norange 7\nbanana 3\n"
};

static const struct { const char *path, *text; } libraries[] = {
#ifdef SAC_EXAMPLES
#include "../build/sac_examples.inc"
#endif
    {"0:/fixture/libs/pipes.sac", "fn sumRange n\nstream range 1 to n |\n    math sum -> total\nreturn total\nend\n"},
    {"0:/fixture/pipeline.sac", "stream range 1 to 3 |\r\n    math sum -> total\r\nassert total == 6\r\n"},
    {"0:/fixture/inherit.sac", "assert inherited == 12\ninherited += 1\nsystem echo $inherited\n"},
    {"0:/fixture/libs/helpers.sac", "include \"./parts/math.sac\" as math\n"
     "fn double value\nmath:increase $value -> answer\ncall finish $answer -> answer\nreturn answer\nend\n"
     "fn finish value\nadd value 1\nreturn value\nend\n"},
    {"0:/fixture/libs/stages.sac", "fn firstTwo()\nfor x in stdin\nif x == 3\nbreak\nend\nyield x\nend\nend\n"},
    {"0:/fixture/libs/parts/math.sac", "fn increase value\nadd value 6\nreturn value\nend\n"},
    {"0:/fixture/libs/cycle.sac", "include \"./cycle.sac\" as cycle\n"},
    {"0:/fixture/libs/invalid.sac", "system echo must not run\n"},
    {"0:/fixture/demo.sac", "include \"./libs/helpers.sac\" as helpers\nhelpers:double 7 -> answer\nsystem echo $answer\n"},
};

int kfile_open(KFile *file, const char *path, uint32_t flags)
{
    file_result = FR_OK;
    if (!strcmp(path, "0:/pack/a.txt")) path = "0:/a.txt";
    if ((!strcmp(path, "0:/bundle.tar") || !strcmp(path, "0:/bundle.tar.gz")) && redirect_exists)
    {
        file->fil.obj.sclust = 91;
        file->fil.obj.objsize = redirect_length;
        file->fil.fptr = 0;
        return 0;
    }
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
static unsigned stream_reads, stream_closes;
void kfile_close(KFile *file) { if (file->fil.obj.sclust == 6) ++stream_closes; }

int kfile_read(KFile *file, void *data, uint32_t size, uint32_t *read)
{
    const uint64_t remaining = kfile_size(file) - file->fil.fptr;
    if (size > remaining) size = (uint32_t)remaining;
    const unsigned i = file->fil.obj.sclust;
    if (!i) memset(data, 'A', size);
    else if (i == 6)
    {
        ++stream_reads;
        static const char sample[] = "alpha beta\n";
        for (uint32_t j = 0; j < size; ++j)
            ((char *)data)[j] = sample[(file->fil.fptr + j) % (sizeof(sample) - 1u)];
    }
    else if (i == 91u) memcpy(data, redirect_data + file->fil.fptr, size);
    else if (i == 90u) memcpy(data, append_fixture + file->fil.fptr, size);
    else if (i >= 100u) memcpy(data, libraries[i - 100u].text + file->fil.fptr, size);
    else memcpy(data, fixture_text[i == 7 ? 5 : i - 1u] + file->fil.fptr, size);
    file->fil.fptr += size;
    *read = size;
    return 0;
}

int kfile_write(KFile *file, const void *text, uint32_t length, uint32_t *written)
{
    if (&file->fil == batch_open)
    {
        char *dst = batch_bytes[file->fil.obj.sclust - 200];
        if (length >= sizeof(batch_bytes[0]) - file->fil.fptr) return -1;
        memcpy(dst + file->fil.fptr, text, length);
        dst[file->fil.fptr += length] = 0;
    }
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
    if (batch_existing && !strcmp(path, "0:/backup/b.txt")) return FR_OK;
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
    if (!strcmp(path, "0:/backup/pack/a.txt") && archive_folders == 2) path = "0:/backup/a.txt";
    if (!strcmp(path, "0:/backup/a.txt") || !strcmp(path, "0:/backup/b.txt"))
    {
        if (mode != (FA_WRITE | FA_CREATE_NEW)) return FR_DENIED;
        unsigned id = !strcmp(path, "0:/backup/b.txt");
        if (batch_race && id) return FR_EXIST;
        file->fptr = 0;
        file->obj.sclust = 200 + id;
        batch_open = file;
        ++batch_creates;
        return FR_OK;
    }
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
        !strcmp(path, "0:/projects/folders.csv") || !strcmp(path, "0:/bundle.tar") || !strcmp(path, "0:/bundle.tar.gz"))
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
    if (file == batch_open)
    {
        char *bytes = batch_bytes[file->obj.sclust - 200];
        if (size >= sizeof(batch_bytes[0]) - file->fptr) return FR_DISK_ERR;
        memcpy(bytes + file->fptr, data, size);
        bytes[file->fptr += size] = 0;
        *written = size;
        return FR_OK;
    }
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
    if (file == batch_open) { batch_open = 0; ++batch_closed; return FR_OK; }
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
    if (!strcmp(path, "0:/report out.txt") && redirect_exists && !redirect_open)
    {
        redirect_exists = redirect_length = 0;
        redirect_data[0] = 0;
        return 0;
    }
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
    if (selector == 29 || selector == 30)
    {
        const char names[] = "id\0value";
        const char duplicate[] = "id\0id";
        const char data[] = "007\0path\\file\n\t\"done\"";
        record = (dihos_replay_header){selector == 29 ? sizeof(names) : sizeof(duplicate),
                                      DIHOS_REPLAY_HEADER, 2u, {0}, 1u, 0u};
        if (dihos_replay_append(out, &record, selector == 29 ? names : duplicate)) return -1;
        record.kind = DIHOS_REPLAY_ROW;
        record.bytes = sizeof(data);
        return dihos_replay_append(out, &record, data);
    }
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

    if (command("terminal prompt \"DihOS {cwd}>\"", 1) ||
        strcmp(dihos_shell_session_prompt(&shell), "DihOS /> ") ||
        command("terminal prompt default", 1) || strcmp(dihos_shell_session_prompt(&shell), "/> ")) return 446;
    if (command("terminal profile on", 1) || !shell.settings.profile ||
        !command("terminal profile invalid", 1) || command("terminal profile off", 1) ||
        shell.settings.profile || !command("terminal save", 0)) return 447;
    if (command("terminal path /fixture", 1) || command("system resolve libs helpers", 1) ||
        !strstr(output, "/fixture/libs/helpers.sac") || command("terminal path default", 1) ||
        !command("system resolve libs helpers", 1)) return 448;
    char suffix[128];
    if (!dihos_history_sensitive("wifi connect ssid=Home PASSWORD=example") ||
        !dihos_history_sensitive("system echo x\\ntoken=example") ||
        dihos_history_sensitive("system echo ordinary") ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_NONE, "terminal history cl", suffix, sizeof(suffix)) ||
        strcmp(suffix, "ear ")) return 451;
    if (command("terminal history off", 1)) return 449;
    unsigned before_private = shell.history_count;
    if (command("system echo private", 1) || shell.history_count != before_private ||
        command("terminal history on", 1) || command("system help terminal", 1) ||
        !strstr(output, "terminal save") || !strstr(output, "terminal prompt")) return 450;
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
            "input entered Number:\nif entered == 2\nadd value 2\nend\nsystem echo $value\nexit 7 finished\n",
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
            "let n = 0\nwhile true\nif n == 45\nexit 0\nend\nsystem echo running\nadd n 1\nend\n",
            0, 0)) return 45;
    for (uint32_t slice = 0; slice < 5; ++slice)
    {
        for (uint32_t step = 0; step < 24u; ++step)
            if (dihos_script_step(&scratch, 1u) != 0) return 46;
        if (dihos_script_finished(&scratch) || !strstr(output, "running\n")) return 47;
    }
    if (run_until_blocked() != 1 || size != 45u * 8u) return 48;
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
    static dihos_shell_session peer;
    dihos_shell_session_init(&peer, &io);
    dihos_shell_mode peer_mode = {.kind = DIHOS_MODE_JOBS};
    if (command("system run /background.sac background=yes", 1) ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_JOBS, "pause 5", suffix, sizeof(suffix)) ||
        dihos_shell_mode_execute(&shell, &mode, "pause 5") ||
        !dihos_shell_mode_execute(&peer, &peer_mode, "resume 5") ||
        !dihos_shell_mode_execute(&peer, &peer_mode, "attach 5") ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 401;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_PAUSED ||
        dihos_shell_mode_execute(&shell, &mode, "detach 5")) return 402;
    dihos_shell_jobs_close(&shell);
    if (dihos_shell_mode_execute(&peer, &peer_mode, "resume 5")) return 403;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_INPUT ||
        dihos_shell_mode_execute(&peer, &peer_mode, "attach 5") || peer_mode.attached_job != 5 ||
        dihos_shell_mode_execute(&peer, &peer_mode, ":detach") || peer_mode.attached_job ||
        !dihos_shell_mode_execute(&shell, &mode, "cancel 5")) return 404;
    dihos_shell_jobs_close(&peer);
    if (runner_allocated || dihos_shell_jobs_snapshot(job, 2)) return 405;
    if (dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /cancel.bin") ||
        dihos_shell_mode_execute(&shell, &mode, "pause 6") ||
        dihos_shell_mode_execute(&shell, &mode, "clear") ||
        dihos_shell_mode_execute(&shell, &mode, "detach 6")) return 406;
    dihos_shell_jobs_close(&shell);
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_PAUSED ||
        job[0].copied || !temporary_exists || dihos_shell_mode_execute(&peer, &peer_mode, "attach 6") ||
        dihos_shell_mode_execute(&peer, &peer_mode, "resume 6")) return 407;
    dihos_shell_jobs_close(&peer);
    if (temporary_exists || output_open || dihos_shell_jobs_snapshot(job, 2)) return 408;
    if (command("system run /background.sac background=yes", 1) ||
        dihos_shell_mode_execute(&shell, &mode, "pause 7") ||
        dihos_shell_mode_execute(&shell, &mode, "cancel 7") || runner_allocated ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 409;
    if (!dihos_shell_mode_complete(DIHOS_MODE_JOBS, "fore", completion, sizeof(completion)) ||
        strcmp(completion, "foreground ") ||
        command("system run /background.sac background=yes", 1) ||
        !dihos_shell_complete_arguments(&shell, DIHOS_MODE_JOBS, "wait 8", suffix, sizeof(suffix)) ||
        dihos_shell_mode_execute(&shell, &mode, "pause 8") ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 8") ||
        mode.job_control != DIHOS_JOB_FOREGROUND || mode.watched_job != 8) return 410;
    size = 0; output[0] = 0;
    dihos_shell_jobs_update();
    dihos_shell_mode_update(&shell, &mode);
    if (mode.attached_job != 8 || !strstr(output, "before") || !strstr(output, "Reply?") ||
        dihos_shell_mode_execute(&shell, &mode, "ready") || mode.attached_job) return 411;
    dihos_shell_jobs_update();
    dihos_shell_mode_update(&shell, &mode);
    if (mode.job_control || mode.watched_job || !strstr(output, "after ready") ||
        dihos_shell_mode_execute(&shell, &mode, "wait 8") || mode.job_control ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 412;
    if (command("system run /background.sac background=yes", 1) ||
        dihos_shell_mode_execute(&shell, &mode, "pause 9") ||
        dihos_shell_mode_execute(&shell, &mode, "background 9") ||
        dihos_shell_mode_execute(&shell, &mode, "wait 9") || mode.job_control != DIHOS_JOB_WAIT)
        return 413;
    dihos_shell_job_interrupt(&shell, &mode);
    if (mode.job_control || dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_RUNNING ||
        dihos_shell_mode_execute(&shell, &mode, "wait 9")) return 414;
    size = 0; output[0] = 0;
    dihos_shell_jobs_update();
    dihos_shell_mode_update(&shell, &mode);
    if (mode.job_control || mode.attached_job || strstr(output, "before") || !strstr(output, "Reply?") ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 9") || mode.attached_job != 9 ||
        dihos_shell_mode_execute(&shell, &mode, ":background") || mode.attached_job || mode.job_control ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 9")) return 415;
    dihos_shell_job_interrupt(&shell, &mode);
    if (runner_allocated || mode.job_control || mode.attached_job || dihos_shell_jobs_snapshot(job, 2) != 1 ||
        job[0].state != DIHOS_JOB_CANCELLED || dihos_shell_mode_execute(&shell, &mode, "clear")) return 416;
    if (dihos_shell_mode_execute(&shell, &mode, "copy /source.bin /cancel.bin") ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 10") ||
        dihos_shell_mode_execute(&shell, &mode, "background") || mode.job_control ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 10")) return 417;
    dihos_shell_job_interrupt(&shell, &mode);
    if (temporary_exists || output_open || mode.job_control ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 418;
    if (command("system echo \"A & B\"", 1) || dihos_shell_jobs_snapshot(job, 2) ||
        command("stream range 1 to 12 | math sum &  ", 1) ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 11")) return 419;
    for (unsigned k = 0; k < 8 && mode.job_control; ++k)
    {
        dihos_shell_jobs_update();
        dihos_shell_mode_update(&shell, &mode);
    }
    if (mode.job_control || !strstr(output, "78") || runner_allocated ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 420;
    if (command("stream range 1 to 1000000000 | math sum &", 1)) return 421;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_RUNNING ||
        dihos_shell_mode_execute(&shell, &mode, "pause 12") ||
        dihos_shell_mode_execute(&shell, &mode, "foreground 12")) return 422;
    dihos_shell_job_interrupt(&shell, &mode);
    if (runner_allocated || dihos_shell_mode_execute(&shell, &mode, "clear") ||
        command("system run /background.sac &", 1)) return 423;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_INPUT ||
        dihos_shell_mode_execute(&shell, &mode, "cancel 13") ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 424;
    if (command("system run /background.sac &", 1) ||
        !dihos_shell_mode_execute(&shell, &mode, "restart 14") ||
        dihos_shell_mode_execute(&shell, &mode, "cancel 14") ||
        dihos_shell_mode_execute(&shell, &mode, "restart 14") ||
        dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].id != 15) return 425;
    dihos_shell_jobs_update();
    if (dihos_shell_mode_execute(&shell, &mode, "reply 15 done") ||
        dihos_shell_mode_execute(&shell, &mode, "info 15") || !strstr(output, "Steps:")) return 426;
    dihos_shell_jobs_update();
    if (dihos_shell_mode_execute(&shell, &mode, "clear") || command("system echo again &", 1)) return 427;
    dihos_shell_jobs_update();
    if (dihos_shell_mode_execute(&shell, &mode, "restart 16")) return 428;
    dihos_shell_jobs_update();
    if (dihos_shell_mode_execute(&shell, &mode, "output 17") || !strstr(output, "again") ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 429;
    if (dihos_script_load_text(&scratch, &shell, "let n = 2\nassert n == 2\n", 0, 0)) return 430;
    scratch.instruction_count = DIHOS_SCRIPT_BUFFERED_LIMIT;
    if (run_until_blocked() != 1 || scratch.instruction_count <= DIHOS_SCRIPT_BUFFERED_LIMIT) return 431;
    if (dihos_script_load_text(&scratch, &shell, "try\nwhile true\nend\ncatch\nend\n", 0, 0)) return 432;
    scratch.instruction_limit = 5;
    if (run_until_blocked() != -1 || !strstr(scratch.exit_text, "Buffered")) return 433;
    if (dihos_script_load_text(&scratch, &shell,
        "fn scale(x: int, k: int = 2) -> int\nreturn x*k\nend\n"
        "let n = 3\nasync scale(n) -> first\nasync scale(5, 4) -> second\n"
        "await all(second, first) -> results\nassert results[1] == 20\nassert results[2] == 6\n"
        "async scale(9) -> last\nawait last -> result\nassert result == 18\n", 0, 0)) return 434;
    for (int k = 0; k < 64 && !scratch.finished; ++k) dihos_script_step(&scratch, 1);
    if (!scratch.finished || scratch.exit_status || runner_allocated || second_allocated) return 435;
    if (dihos_script_load_text(&scratch, &shell,
        "fn bad()\nthrow \"child error\"\nend\nasync bad() -> badTask\n"
        "try\nawait badTask\nthrow \"unreachable\"\ncatch err\nassert err.message == \"child error\"\nend\n",
        0, 0) || run_until_blocked() != 1 || runner_allocated) return 436;
    if (dihos_script_load_text(&scratch, &shell,
        "fn spin()\nwhile true\nend\nend\nasync spin() -> busy\nawait busy\n", 0, 0) ||
        dihos_script_step(&scratch, 12) || !runner_allocated) return 437;
    dihos_script_cancel(&scratch);
    if (runner_allocated || second_allocated) return 438;
    if (!dihos_shell_mode_complete(DIHOS_MODE_SAC, "awa", completion, sizeof(completion)) ||
        strcmp(completion, "await ") || !dihos_shell_mode_complete(DIHOS_MODE_JOBS, "rest", completion, sizeof(completion)) ||
        strcmp(completion, "restart ")) return 439;
    if (dihos_script_load_text(&scratch, &shell, "while true\nend\n", 0, 0)) return 440;
    for (unsigned i = 0; i < 420; ++i)
        if (dihos_script_step(&scratch, DIHOS_SCRIPT_STEP_BUDGET)) return 441;
    if (scratch.instruction_count <= DIHOS_SCRIPT_BUFFERED_LIMIT) return 442;
    dihos_script_cancel(&scratch);
    if (dihos_script_load_text(&scratch, &shell,
        "fn ask()\ninput answer \"Name?\"\nend\nasync ask() -> question\nawait question\n", 0, 0) ||
        run_until_blocked() != -1 || runner_allocated || !strstr(scratch.exit_text, "terminal input")) return 443;
    if (dihos_script_load_text(&scratch, &shell,
        "fn spin()\nwhile true\nend\nend\nasync spin() -> pending\nthrow \"parent failed\"\n", 0, 0) ||
        run_until_blocked() != -1 || runner_allocated || !strstr(scratch.exit_text, "parent failed")) return 444;
    if (dihos_script_load_text(&scratch, &shell,
        "fn snapshot()\nreturn value\nend\nlet value = 6\nasync snapshot() -> saved\n"
        "value = 7\nawait saved -> original\nassert original == 6\nassert value == 7\n", 0, 0) ||
        run_until_blocked() != 1 || runner_allocated) return 445;
    // Load into nonzero storage and reuse it across a failed validation.
    memset(&scratch, 0xa5, sizeof(scratch));
    if (dihos_script_load_text(&scratch, &shell,
        "fn prior(a: int) -> int\nreturn a\nend\nlet oldName = prior(3)\n", 0, 0) ||
        run_until_blocked() != 1) return 479;
    if (!dihos_script_load_text(&scratch, &shell, "if true\nlet stale = 1", 0, 0)) return 480;
    if (dihos_script_load_text(&scratch, &shell,
        "let n = 0\nwhile n < 3\nn += 1\nif n == 1\nif false\nthrow \"nested\"\nend\n"
        "else if n == 2\nassert n == 2\nelse\nassert n == 3\nend\nend\nassert n == 3", 0, 0) ||
        scratch.function_count || scratch.call_depth || run_until_blocked() != 1) return 481;
    if (dihos_script_load_text(&scratch, &shell, "system echo $oldName", 0, 0) ||
        run_until_blocked() != -1) return 482;
    if (dihos_script_load_text(&scratch, &shell, GUESSING_GAME, 0, 0) ||
        run_until_blocked() || !scratch.waiting_input) return 483;
    size = 0;
    if (dihos_script_submit_input(&scratch, "oops") || run_until_blocked() ||
        !scratch.waiting_input || !strstr(output, "Enter a number.")) return 484;
    char answer[32] = {0};
    for (unsigned i = 0; i < scratch.var_count; ++i)
        if (!strcmp(scratch.vars[i].name, "number"))
            strcpy(answer, scratch.vars[i].value);
    if (!*answer || dihos_script_submit_input(&scratch, answer) || run_until_blocked() != 1 ||
        !strstr(output, "Correct! Guesses: 1")) return 485;
    if (dihos_script_load_file(&scratch, &shell, "0:/fixture/pipeline.sac", "/fixture/pipeline.sac") ||
        run_until_blocked() != 1) return 472;
    if (dihos_script_load_text(&scratch, &shell,
        "# ignored |\nsystem echo apple |  \n    text sort |\n    text count -> n\nassert n == 1", 0, 0) ||
        scratch.lines[2][0] || scratch.lines[3][0] || strcmp(scratch.lines[4], "assert n == 1") ||
        run_until_blocked() != 1) return 473;
    if (!dihos_script_load_text(&scratch, &shell, "# note\nsystem echo apple |", 0, 0) ||
        !strstr(output, "<draft>:2: expected a pipeline stage")) return 474;
    if (dihos_script_load_text(&scratch, &shell,
        "system echo \"|\"\nsystem echo \\|\nsystem echo x ||\nsystem echo y", 0, 0) ||
        !scratch.lines[1][0] || !scratch.lines[2][0] || !scratch.lines[3][0]) return 475;
    if (dihos_script_load_text(&scratch, &shell,
        "math eval sqrt(-1) |&\n    text count || system echo Handled", 0, 0) ||
        run_until_blocked() != 1 || !strstr(output, "Handled")) return 476;
    static char too_long[DIHOS_SCRIPT_LINE_CAP + 32u];
    memset(too_long, 'a', DIHOS_SCRIPT_LINE_CAP - 4u);
    strcpy(too_long + DIHOS_SCRIPT_LINE_CAP - 4u, " |\ntext count");
    if (!dihos_script_load_text(&scratch, &shell, too_long, 0, 0) ||
        !strstr(output, "<draft>:2: continued pipeline exceeds")) return 477;
    if (dihos_script_load_text(&scratch, &shell,
        "include \"/fixture/libs/pipes.sac\" as pipes\npipes:sumRange 4 -> result\nassert result == 10", 0, 0) ||
        run_until_blocked() != 1) return 478;

    if (dihos_script_load_text(&scratch, &shell, "let inherited = 12\nlet hidden = 2\nexport inherited\n", 0, 0) ||
        run_until_blocked() != 1) return 452;
    prompt_var_count = dihos_script_export_vars(&scratch, vars);
    if (dihos_script_load_file(&scratch, &shell, "0:/fixture/inherit.sac", "/fixture/inherit.sac") ||
        run_until_blocked() != 1) return 453;
    for (unsigned i=0; i<scratch.var_count; ++i)
        if (!strcmp(scratch.vars[i].name, "hidden")) return 454;
    if (command("system run /fixture/inherit.sac args &", 1)) return 455;
    dihos_shell_jobs_update();
    if (dihos_shell_mode_execute(&shell, &mode, "output 18") || !strstr(output,"13") ||
        dihos_script_load_text(&scratch, &shell, "assert inherited == 12\nunexport inherited\n", vars, prompt_var_count) ||
        run_until_blocked() != 1) return 456;
    prompt_var_count = dihos_script_export_vars(&scratch, vars);
    if (dihos_script_load_file(&scratch, &shell, "0:/fixture/inherit.sac", "/fixture/inherit.sac") ||
        run_until_blocked() != -1 || dihos_shell_mode_execute(&shell, &mode, "restart 18")) return 457;
    dihos_shell_jobs_update();
    if (dihos_shell_jobs_snapshot(job, 2) != 1 || job[0].state != DIHOS_JOB_DONE ||
        dihos_shell_mode_execute(&shell, &mode, "clear")) return 458;
    prompt_var_count = 0;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let total = 0\nshell inventory\n"
        "  command add(name: string, quantity: int = 1)\n"
        "    # Receive stock\n    total += quantity\n    system echo $name $total\n  end\n"
        "  shell reports\n    command show()\n      system echo Total $total\n    end\n  end\n"
        "end\nassert total == 5\nsystem echo Back\n", 0, 0) ||
        run_until_blocked() || strcmp(dihos_script_input_prompt(&scratch), "inventory> ") || size) return 459;
    if (!dihos_script_prompt_complete(&scratch,"ad",suffix,sizeof(suffix)) || strcmp(suffix,"d ") ||
        dihos_script_prompt_complete(&scratch,"sh",suffix,sizeof(suffix)) ||
        !dihos_script_prompt_complete(&scratch,"help rep",suffix,sizeof(suffix)) || strcmp(suffix,"orts ") ||
        dihos_script_submit_input(&scratch, "help") || !strstr(output,"quantity: int = 1") ||
        !strstr(output,"Receive stock") || strstr(output,"show()")) return 460;
    unsigned before_errors = errors;
    if (dihos_script_submit_input(&scratch, "system echo nope") ||
        dihos_script_submit_input(&scratch, "add apple bad") ||
        dihos_script_submit_input(&scratch, "add") || errors != before_errors + 3 ||
        !scratch.waiting_input || scratch.finished || scratch.call_depth) return 461;
    if (dihos_script_submit_input(&scratch, "add \"red apple\" 4") || run_until_blocked() ||
        !strstr(output,"red apple 4") || dihos_script_submit_input(&scratch, "add pear") ||
        run_until_blocked() || !strstr(output,"pear 5")) return 462;
    if (dihos_script_submit_input(&scratch, "reports") ||
        strcmp(dihos_script_input_prompt(&scratch),"reports> ") ||
        dihos_script_prompt_complete(&scratch, "ad", suffix, sizeof(suffix)) ||
        !dihos_script_prompt_complete(&scratch, "sh", suffix, sizeof(suffix)) ||
        dihos_script_submit_input(&scratch, "show") || run_until_blocked() ||
        !strstr(output,"Total 5") || strcmp(dihos_mode_history_at(&scratch.prompts[1].history, 0), "show") ||
        dihos_script_submit_input(&scratch, "quit") || strcmp(dihos_script_input_prompt(&scratch),"inventory> ") ||
        strcmp(dihos_mode_history_move(&scratch.prompts[0].history, -1, ""), "reports")) return 463;
    if (dihos_script_submit_input(&scratch, "quit") || run_until_blocked()!=1 ||
        !strstr(output,"Back") || scratch.active_prompt) return 464;
    if (!dihos_script_load_text(&scratch,&shell,"shell a\ncommand quit()\nend\nend\n",0,0) ||
        !dihos_script_load_text(&scratch,&shell,"shell a\ncommand x()\nend\nshell x\nend\nend\n",0,0) ||
        !dihos_script_load_text(&scratch,&shell,"command orphan()\nend\n",0,0) ||
        !dihos_script_load_text(&scratch,&shell,"shell a\nsystem echo wrong\nend\n",0,0)) return 465;
    if (dihos_script_load_text(&scratch,&shell,
        "shell receive\ncommand ask()\ninput answer \"Question?\"\nsystem echo $answer\nend\nend\n",0,0) ||
        run_until_blocked() || dihos_script_submit_input(&scratch,"ask") || run_until_blocked() ||
        scratch.active_prompt || dihos_script_submit_input(&scratch,"answer") || run_until_blocked() ||
        !scratch.active_prompt || scratch.prompts[0].history.count != 1) return 466;
    dihos_script_cancel(&scratch);
    if (command("network",1) || selected_mode != DIHOS_MODE_NETWORK ||
        command("process",1) || selected_mode != DIHOS_MODE_PROCESS ||
        !dihos_shell_mode_complete(DIHOS_MODE_PROCESS,"help sta",completion,sizeof(completion)) ||
        strcmp(completion, "help status ") ||
        dihos_shell_mode_complete(DIHOS_MODE_PROCESS,"tes",completion,sizeof(completion)) ||
        !dihos_shell_mode_complete(DIHOS_MODE_DATA,"enter net",completion,sizeof(completion)) ||
        strcmp(completion,"enter network ")) return 467;
    dihos_shell_mode nested_mode = {.kind = DIHOS_MODE_DATA};
    if (dihos_shell_mode_execute(&shell, &nested_mode, "load /fixture") || !nested_mode.rows) return 468;
    void *original_rows = nested_mode.rows;
    size = 0; output[0] = 0;
    if (dihos_shell_mode_execute(&shell, &nested_mode, "enter network") || size ||
        nested_mode.kind != DIHOS_MODE_NETWORK || nested_mode.rows ||
        dihos_shell_mode_execute(&shell, &nested_mode, "help") || !strstr(output, "dhcp") ||
        !dihos_shell_mode_execute(&shell, &nested_mode, "enter data") ||
        dihos_shell_mode_execute(&shell, &nested_mode, "enter process") ||
        !dihos_shell_mode_execute(&shell, &nested_mode, "test") ||
        !dihos_shell_mode_execute(&shell, &nested_mode, "help stop") ||
        dihos_shell_mode_execute(&shell, &nested_mode, "help status") ||
        dihos_shell_mode_execute(&shell, &nested_mode, "quit") || nested_mode.kind != DIHOS_MODE_NETWORK ||
        dihos_shell_mode_execute(&shell, &nested_mode, "quit") || nested_mode.rows != original_rows ||
        dihos_shell_mode_execute(&shell, &nested_mode, "show")) return 469;
    if (dihos_shell_mode_execute(&shell, &nested_mode, "enter jobs") ||
        dihos_shell_mode_execute(&shell, &nested_mode, "enter math")) return 470;
    dihos_shell_mode_close(&nested_mode);
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 471;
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
    if (command("files read /projects/data.txt | text field field=2 delim=space | math sum", 1) ||
        strcmp(output, "20\n") ||
        command("files read /projects/data.txt | text field field=2 delim=space | math average", 1) ||
        strcmp(output, "4\n") ||
        command("system echo \"-1\\n-2\" | math average", 1) || strcmp(output, "-1.5\n") ||
        command("system echo \"3\\nwrong\" | math sum", 1) == 0 ||
        !strstr(output, "number on line 2")) return 74;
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
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn scale(x: int, factor: int = 2) -> int\nreturn x * factor\nend\n"
        "let x = 5\nlet a = scale(x + 2)\nscale 7 3 -> b\n"
        "if true\nlet x = 8\nlet temp = 2\nsystem echo $x\nend\n"
        "system echo $a $b $x\n", 0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "8\n14 21 5\n") || dihos_script_export_vars(&scratch, vars) != 3) return 170;
    if (dihos_script_load_text(&scratch, &shell,
        "fn bad() -> int\nreturn \"no\"\nend\nlet n = bad()\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "return type mismatch")) return 171;
    if (dihos_script_load_text(&scratch, &shell,
        "fn inc(x: int)\nreturn x+1\nend\nlet n = inc(\"1\")\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "argument type")) return 172;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn reject()\nthrow \"caught failure\"\nend\n"
        "let sum = 0\nlet limit = 3\nfor i from 1 to limit + 2 step 1 + 1\nsum += i\nend\n"
        "assert sum == 9\ntry\nreject()\nsystem echo skipped\ncatch reason\nassert reason.function == \"reject\"\nassert reason.line == 2\nsystem echo \"$reason.message\"\nend\n"
        "try\nassert true\ncatch reason\nsystem echo skipped\nend\nsystem echo done\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "caught failure\ndone\n")) return 173;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "test fail expected ; system echo should-not-run\nsystem echo should-not-run\n", 0, 0) ||
        run_until_blocked() >= 0 || strstr(output, "should-not-run")) return 174;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "test fail expected || system echo recovered\nsystem echo next\n", 0, 0) ||
        run_until_blocked() != 1 || !strstr(output, "recovered\nnext\n")) return 175;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn nested()\nassert false\nend\nnested()\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "<draft>:2: assertion failed") ||
        !strstr(output, "<draft>:4: nested")) return 176;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let data = \"hello; system echo second\"\nsystem echo $data\n"
        "system echo \"${data}\"\n", 0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "hello; system echo second\nhello; system echo second\n")) return 177;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn first(items: list) -> dict\nreturn items[1]\nend\n"
        "let fruit: list = [{name: \"apple\", units: 4}, {name: \"banana\", units: 2}]\n"
        "let row = first(fruit)\nassert row.name == \"apple\"\n"
        "assert fruit[2].units == 2 and fruit.length == 2\n"
        "let prices = [4, 2, 4, 7, 3]\nlet total = 0\nfor price in prices\ntotal += price\nend\n"
        "system echo ${row.name} $total\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "apple 20\n")) return 178;
    count = dihos_script_export_vars(&scratch, vars);
    if (dihos_script_load_text(&scratch, &shell, "assert fruit[1][\"units\"] == 4\n", vars, count) ||
        run_until_blocked() != 1) return 179;
    if (command("math average 2 3 | math sum", 1) || strcmp(output, "2.5\n") ||
        command("math sum 1.25 -0.125 2", 1) || strcmp(output, "3.125\n") ||
        command("math median -1.5 2.2", 1) || strcmp(output, "0.35\n") ||
        command("math variance 1.5 2.5", 1) || strcmp(output, "0.25\n")) return 180;
    size = 0; output[0] = 0;
    if (!dihos_script_is_statement("files here -> where") ||
        dihos_script_load_text(&scratch, &shell,
        "files read /projects/data.txt | text field field=2 delim=space | math sum -> total\n"
        "files read /projects/data.txt | text match match=apple -> matches\n"
        "assert matches.length == 2 and total == 20\n"
        "let items = [{units: 1}, {units: 2}]\nlet subtotal = 0\nfor f in items\nsubtotal += f.units\nend\nassert subtotal == 3\n"
        "system echo $total\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "20\n")) return 181;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "files read /big.txt | text match match=alpha | text count -> big\nassert big == 300001\n"
        "files list /fixture -> listing\nassert listing.length == 3\n"
        "assert listing[1].name == \"small report.txt\" and listing[1].bytes == 7\n"
        "let amount = 0\nfor entry in listing\nif entry.type == \"File\"\namount += entry.bytes\nend\nend\n"
        "assert amount == 20487\nfiles list /fixture | rows where name=missing -> empty\n"
        "assert empty.length == 0\ntables drop empty\ntables drop listing\n"
        "files read /projects/data.txt | text match match=orange -> one\nassert one.length == 1\n"
        "files read /projects/data.txt | text match match=plum -> zero\nassert zero.length == 0\n"
        "let original = 9\ntry\nmath sum bad -> original\ncatch\nassert original == 9\nend\n",
        0, 0) || run_until_blocked() != 1) return 182;
    if (command("math eval \"sqrt(144) + 2^3\"", 1) || strcmp(output, "20\n") ||
        command("math sin 90 unit=degrees", 1) || strcmp(output, "1\n") ||
        command("math eval cos(pi)", 1) || strcmp(output, "-1\n") ||
        command("math gcd 54 24", 1) || strcmp(output, "6\n") ||
        command("math ln 0", 1) == 0 || command("math sqrt -1", 1) == 0 ||
        command("math eval exp(ln(7))", 1) || strcmp(output, "7\n") ||
        command("math factorial 6 | math sqrt", 1) || strcmp(output, "26.832816\n")) return 183;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let area = sqrt(9) * 4\nlet m = mean([2, 3, 4])\nmath eval area + m -> answer\n"
        "assert answer == 15\nsystem echo $answer\n", 0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "15\n")) return 184;
    if (command("math", 1) || selected_mode != DIHOS_MODE_MATH || size) return 185;
    mode.kind = DIHOS_MODE_MATH;
    if (dihos_shell_mode_execute(&shell, &mode, "sqrt(9) + 4^2") ||
        dihos_shell_mode_execute(&shell, &mode, "average 1 2") ||
        strcmp(output, "19\n1.5\n") || !dihos_shell_mode_complete(mode.kind, "sqr", completion, sizeof(completion)) ||
        strcmp(completion, "sqrt ") || dihos_shell_mode_execute(&shell, &mode, "help") ||
        !strstr(output, "math eval") || dihos_shell_mode_execute(&shell, &mode, "quit") != 1) return 186;
    dihos_shell_mode_close(&mode);
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let id = 3\nlet event = \"click:$id\"\nswitch event\ncase \"close\"\nthrow \"wrong\"\n"
        "case \"click:$id\"\nswitch id\ncase 0\nthrow \"wrong\"\ndefault\nsystem echo selected\nend\n"
        "case unknown\nthrow \"wrong\"\ndefault\nthrow \"wrong\"\nend\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "selected\n")) return 187;
    if (!dihos_script_load_text(&scratch, &shell, "switch 1\ndefault\ncase 2\nend\n", 0, 0)) return 188;
    if (command("text field field=2 delim=space < /projects/data.txt | math sum", 1) ||
        strcmp(output, "20\n") || command("text field field=1 delim=space < /big.txt | text head lines=2", 1) ||
        strcmp(output, "alpha\nalpha\n")) return 189;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let scores = [2, 3, 7]\nlet row = {name: \"fruit\", values: scores}\n"
        "let msg = \"$row.name $scores[1]\"\nsystem echo $msg $row.values[2]\n"
        "math sum $scores\nmath average $row.values\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "fruit 2 3\n12\n4\n")) return 190;
    if (dihos_script_load_text(&scratch, &shell,
        "fn needs(x)\nreturn x\nend\ntry\nneeds()\ncatch e\n"
        "assert e.message == \"missing required argument\"\nassert e.line == 5\n"
        "assert e.function == \"\"\nassert e.command == \"needs()\"\nend\n"
        "try\nthrow \"handled\"\ncatch\nend\n", 0, 0) ||
        run_until_blocked() != 1 || scratch.exit_status || scratch.call_depth) return 191;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "if true\n    if $bad\n    end\nend\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "<draft>:2: column 8: remove $")) return 192;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn bounds(xs: list) -> list\nreturn min(xs), max(xs)\nend\n"
        "let x = 10\nlet data = [1,2,3,4]\nlet squares = map(filter(data, {x => x > 2}), {x => x^2})\n"
        "let pair = bounds(squares)\nassert x == 10\nassert pair[1] == 9 and pair[2] == 16\n"
        "assert map([], {x => 1/0}).length == 0\n"
        "let nested = map([1,2], {a => map([3,4], {b => a+b})})\nassert nested[2][2] == 6\n"
        "let labels = map(pair, {n => \"value=$n\"})\nsystem echo $labels\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "value=9 value=16\n")) return 193;
    if (dihos_script_load_text(&scratch, &shell, "let x = map([], {a => 1+})\n", 0, 0) ||
        run_until_blocked() >= 0) return 194;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let values = [\"unsafe=yes\", \"-f\", \"one | two\"]\nsystem echo $values\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "unsafe=yes -f one | two\n")) return 195;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn twice(n: int) -> int\nsystem echo $n\nreturn n * 2\nend\n"
        "fn plus(a: int, b: int) -> int\nreturn a + b\nend\n"
        "fn factorial(n: int) -> int\nif n < 2\nreturn 1\nend\nreturn n * factorial(n-1)\nend\n"
        "let result = plus(twice(2), twice(3)) + factorial(5)\nassert result == 130\n"
        "if false and twice(42)\nthrow \"short circuit\"\nelse if twice(5) == 10\n"
        "system echo \"answer=${twice(6)}\"\nend\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "2\n3\n5\n6\nanswer=12\n") ||
        scratch.call_depth || scratch.expression_used) return 196;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn ask()\ninput reply \"Value? \"\nreturn reply\nend\n"
        "fn once()\nsystem echo once\nreturn 4\nend\n"
        "let pair = [once(), ask()]\nassert pair[1] == 4 and pair[2] == \"done\"\n", 0, 0) ||
        run_until_blocked() || !dihos_script_waiting_input(&scratch) ||
        dihos_script_submit_input(&scratch, "done") || run_until_blocked() != 1 ||
        strcmp(output, "once\n")) return 197;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let n = 1\nfn bump()\nn += 1\nreturn n\nend\nfn fail()\nthrow \"bad\"\nend\n"
        "let total = n + bump() + n\nassert total == 5\ntry\nlet ignored = bump() + fail()\n"
        "catch err\nassert err.function == \"fail\"\nassert err.depth == 1 and err.stack[1] == \"fail\"\nend\nassert n == 3\n"
        "let items = map([1,2], {x => x + bump()})\nassert items[2] == 7\n", 0, 0) ||
        run_until_blocked() != 1 || scratch.expression_used) return 198;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let scores = [4,2,4,7,3]\nfn twice(v)\nreturn v*2\nend\n"
        "let total = twice($(math sum $scores)) + $(math average 2 3)\nassert total == 42.5\n"
        "let names = $(files read /projects/data.txt | text field field=1 delim=space)\n"
        "assert names.length == 5 and names[2] == \"banana\"\n"
        "assert $(text field field=2 delim=space < /projects/data.txt | math sum) == 20\n"
        "assert $(system echo \"(literal) | text\") == \"(literal) | text\"\n"
        "assert true or $(test fail never)\nsystem echo $total\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "42.5\n") || scratch.expression_used) return 199;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let saved = 4\ntry\nsaved = $(system echo wrong ; system echo forbidden)\n"
        "catch err\nassert saved == 4\nend\nassert saved == 4\n"
        "try\nsaved = $(math sqrt -1)\ncatch err\nassert err.status != 0\nend\n"
        "assert saved == 4\nassert $(math sum 2 3) == 5\n", 0, 0) ||
        run_until_blocked() != 1 || strstr(output, "forbidden")) return 200;
    if (dihos_script_load_text(&scratch, &shell,
        "files list /fixture | text match match=report -> reports\n"
        "assert reports.length == 2 and reports[2].bytes == 20480\n"
        "assert reports[1].bytes == 7 and reports[2].name == \"large report.txt\"\ntables drop reports\n"
        "files list /fixture | text match match=missing -> missing\nassert missing.length == 0\ntables drop missing\n"
        "let plain = $(files list /fixture view=plain)\nassert plain[1] == \"small report.txt\"\n"
        "assert $(files list /fixture | text match match=report | text count) == 2\n",
        0, 0) || run_until_blocked() != 1) return 202;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "defer system echo last\nfn work(n)\ndefer system echo $n\nn += 2\n"
        "defer system echo first\nreturn n\nend\nlet result = work(3)+1\nsystem echo $result\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "first\n3\n6\nlast\n")) return 203;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "defer system echo last\nfn fail()\ndefer system echo unwound\nthrow \"broken\"\nend\n"
        "try\nfail()\ncatch err\nsystem echo $err.message\nend\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "unwound\nbroken\nlast\n")) return 204;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "defer system echo cancelled\ninput answer\n", 0, 0) ||
        run_until_blocked() || !scratch.waiting_input) return 205;
    dihos_script_cancel(&scratch);
    dihos_script_cancel(&scratch);
    if (strcmp(output, "cancelled\n") || scratch.exit_status != 130 || !scratch.finished) return 206;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "defer system echo still-ran\ndefer test fail expected\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "still-ran") || !strstr(output, "deferred command failed")) return 207;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn inner()\nthrow \"oops\"\nend\nfn outer()\nreturn 1 + inner()\nend\n"
        "try\nouter()\ncatch err\nassert err.stack[1] == \"inner\" and err.stack[2] == \"outer\"\nend\n",
        0, 0) || run_until_blocked() != 1) return 208;
    size = 0; output[0] = 0;
    if (!dihos_script_is_statement("$scores | math sum") || dihos_script_load_text(&scratch, &shell,
        "let scores = [4,2,4,7,3]\n$scores | stream filter {x => x >= 4} | stream map {x => x^2} | math sum -> result\n"
        "assert result == 81\nstream from scores | stream skip 2 | stream take 1 -> one\nassert one.length == 1 and one[1] == 4\n"
        "stream from [] | stream map {x => 1/0} -> empty\nassert empty.length == 0\n"
        "stream range 1 to 1000000000 | stream take 3 | math sum\n"
        "let v = $(stream range 5 to 1 step -2 | math average) * 4\nassert v == 12\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "6\n")) return 209;
    if (dihos_script_load_text(&scratch, &shell,
        "let saved = 7\ntry\nstream from [1,0] | stream map {n => 1/n} -> saved\ncatch\nend\n"
        "assert saved == 7\ntry\nstream range 1 to 5000 -> saved\ncatch\nend\nassert saved == 7\n"
        "stream from [{n:2},{n:5}] | stream map {x => {k: x.n * 2}} -> data\nassert data[2].k == 10\n"
        "files list /fixture -> listing\nstream from listing | stream filter {row => row.type == \"File\"} | stream map {row => row.bytes} | math sum -> bytes\n"
        "assert bytes == 20487\ntables drop listing\n", 0, 0) || run_until_blocked() != 1) return 210;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn produce(start: int)\ndefer system echo done\nwhile true\nyield start\nstart += 1\nend\nend\n"
        "stream generate produce(3) | stream take 3 | math sum -> total\nsystem echo $total\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "done\n12\n") || scratch.call_depth || scratch.loop_depth) return 211;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn produce()\nyield 1\ninput item\nyield item\nend\n"
        "let result = $(stream generate produce() | stream collect)\nsystem echo $result\n",
        0, 0) || run_until_blocked() || !scratch.waiting_input || dihos_script_submit_input(&scratch, "hello") ||
        run_until_blocked() != 1 || strcmp(output, "1 hello\n")) return 212;
    if (dihos_script_load_text(&scratch, &shell,
        "let big = 3\nstream range 1 to 1000000 | math sum -> big\n", 0, 0) ||
        dihos_script_step(&scratch, 3) || !scratch.stream.active || !scratch.stream.index) return 213;
    dihos_script_cancel(&scratch);
    if (scratch.stream.active || !scratch.finished || scratch.exit_status != 130) return 214;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let path = \"/projects/data.txt\"\nstream lines path | text field field=2 delim=space | math sum -> total\n"
        "assert total == 20\nstream lines path | text field field=1 delim=space | stream filter {s=>s==\"apple\"} | stream count\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "2\n")) return 215;
    stream_reads = stream_closes = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let line = $(stream lines \"/big.txt\" | stream skip 372 | stream take 1)\n"
        "assert line[1] == \"alpha beta\"\n", 0, 0) || run_until_blocked() != 1 ||
        stream_reads != 2 || stream_closes != 1 || allocated[0]) return 216;
    if (dihos_script_load_text(&scratch, &shell, "stream lines \"/big.txt\" | stream count -> n\n", 0, 0) ||
        dihos_script_step(&scratch, 3) || !scratch.stream.reader) return 217;
    dihos_script_cancel(&scratch);
    if (stream_closes != 2 || allocated[0] || scratch.stream.reader) return 218;
    if (dihos_script_load_text(&scratch, &shell,
        "let n = 7\ntry\nstream lines \"/big.txt\" | math sum -> n\ncatch err\nassert n == 7\nend\n"
        "stream range 1 to 3 | math sum -> n\nassert n == 6\n", 0, 0) ||
        run_until_blocked() != 1 || stream_closes != 3 || allocated[0]) return 219;
    if (dihos_script_load_text(&scratch, &shell,
        "let product = $(stream range 1 to 5 | stream reduce 1 {a,x => a*x})\nassert product == 120\n"
        "stream from [] | stream reduce 42 {a,x => a+x} -> emptyResult\nassert emptyResult == 42\n"
        "stream from [\"a\",\"b\"] | stream reduce \"\" {a, x => a + x} -> titleText\nassert titleText == \"ab\"\n"
        "stream range 1 to 3 | stream reduce {n:0} {a,x => {n:a.n+x}} -> result\nassert result.n == 6\n",
        0, 0) || run_until_blocked() != 1) return 220;
    if (command("system help stream", 1) || !strstr(output, "stream map") ||
        command("system help stream reduce", 1) || !strstr(output, "SEED") ||
        !dihos_shell_complete("stream fi", completion, sizeof(completion)) ||
        strcmp(completion, "stream filter ")) return 221;
    size = 0; output[0] = 0;
    if (dihos_script_is_statement("files read \"a | stream take 2\"") ||
        !dihos_script_is_statement("files read a.txt | stream take 2") ||
        dihos_script_load_text(&scratch, &shell,
        "let file = \"/projects/data.txt\"\n"
        "files read $file | text field field=2 delim=space | stream take 3 | math sum\n"
        "let fruits = $(files read \"/projects/data.txt\" | stream skip 2 | text field field=1 delim=space)\n"
        "assert fruits[2] == \"orange\"\n", 0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "10\n")) return 222;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn broken()\ndefer system echo closed\ntry\nyield 0\ncatch\nsystem echo wrong\nend\nend\n"
        "let saved = 9\ntry\nstream generate broken() | stream map {x => 1/x} -> saved\n"
        "catch err\nsystem echo caught\nend\nassert saved == 9\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "closed\ncaught\n") || scratch.stream.active) return 223;
    redirect_exists = redirect_length = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let dest = \"/report out.txt\"\nstream range 1 to 5 | stream filter {n => n > 2} > $dest\n"
        "stream from [\"a>b\", \"two\"] >> $dest\nstream range 1 to 4 | math sum >> $dest\n",
        0, 0) || run_until_blocked() != 1 || strcmp(redirect_data, "3\n4\n5\na>b\ntwo\n10\n") ||
        redirect_open || allocated[0]) return 224;
    if (dihos_script_load_text(&scratch, &shell,
        "stream range 1 to 2000 | stream map {n => 1 / (1800-n)} >> \"/report out.txt\"\n",
        0, 0) || run_until_blocked() >= 0 || strcmp(redirect_data, "3\n4\n5\na>b\ntwo\n10\n") ||
        redirect_open || allocated[0]) return 225;
    if (dihos_script_load_text(&scratch, &shell,
        "stream lines \"/big.txt\" | stream take 5000 >> \"/report out.txt\"\n", 0, 0) ||
        dihos_script_step(&scratch, 30) || !redirect_open || redirect_length < 4096) return 226;
    dihos_script_cancel(&scratch);
    if (redirect_open || strcmp(redirect_data, "3\n4\n5\na>b\ntwo\n10\n") || allocated[0] || allocated[1]) return 227;
    if (dihos_script_load_text(&scratch, &shell, "stream range 1 to 4 > /EFI/report.txt\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "unsafe=yes") || allocated[0]) return 228;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell, "stream lines \"/big.txt\" >> /BIG.TXT\n", 0, 0) ||
        run_until_blocked() >= 0 || !strstr(output, "different file") || allocated[0] || allocated[1]) return 229;
    redirect_exists = redirect_length = 0;
    if (dihos_script_load_text(&scratch, &shell, "stream range 1 to 5 | stream map {n => 1/(3-n)} > \"/report out.txt\"\n", 0, 0) ||
        run_until_blocked() >= 0 || redirect_exists || redirect_open || allocated[0]) return 230;
    shell.terminal_command = 1;
    if (dihos_script_load_text(&scratch, &shell,
        "^ stream map {row => row.bytes} | math sum -> amount\nassert amount == 20487\n"
        "^2 | stream take 1 -> earlier\nassert earlier[1].name == \"small report.txt\"\n"
        "^^ stream collect -> historyData\nassert historyData.length == 3\n"
        "assert historyData[1] == \"another report\" and historyData[3].bytes == 20480\n",
        0, 0) || run_until_blocked() != 1 || allocated[0] || opened_selector != DIHOS_REPLAY_ALL) return 231;
    shell.terminal_command = 0;
    if (dihos_script_load_text(&scratch, &shell, "^ stream count\n", 0, 0) ||
        run_until_blocked() >= 0 || allocated[0]) return 232;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn totals()\ndefer system echo released\nfor n from 1 to 10\n"
        "yield $(stream range 1 to n | math sum)\nend\nend\n"
        "stream generate totals() | stream take 3 | math sum -> amount\nsystem echo $amount\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "released\n10\n") ||
        scratch.stream.active || scratch.nested_stream || allocated[0]) return 233;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn inner()\ndefer system echo inner\ninput name\nyield name\nend\n"
        "fn outer()\ndefer system echo outer\nstream generate inner() -> messages\nyield messages[1]\nend\n"
        "stream generate outer() | stream take 1 -> values\nsystem echo $values\n",
        0, 0) || run_until_blocked() || !scratch.nested_stream || !scratch.waiting_input ||
        dihos_script_submit_input(&scratch, "hi") || run_until_blocked() != 1 ||
        strcmp(output, "inner\nouter\nhi\n") || allocated[0]) return 234;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn recover()\ntry\nstream from [0] | stream map {n => 1/n} -> invalid\n"
        "catch err\nyield 7\nend\ntry\nstream lines \"/missing\" -> bad\ncatch\nyield 3\nend\nend\n"
        "stream generate recover() | math sum\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "10\n") || allocated[0] || allocated[1]) return 235;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn inner()\ndefer system echo inner\nstream lines \"/big.txt\" | stream count -> n\nyield n\nend\n"
        "fn outer()\ndefer system echo outer\nyield $(stream generate inner() | math sum)\nend\n"
        "stream generate outer() | math sum\n", 0, 0) || dihos_script_step(&scratch, 12) ||
        !scratch.nested_stream || !scratch.nested_stream->reader) return 236;
    dihos_script_cancel(&scratch);
    if (allocated[0] || allocated[1] || allocated[2] || scratch.nested_stream || scratch.stream.active ||
        strcmp(output,"inner\nouter\n")) return 237;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn scale(factor: int = 2)\nfor item in stdin\nyield item * factor\nend\nend\n"
        "stream range 1 to 100000 | stream skip 20 | scale 3 | stream take 2 | math sum -> n\n"
        "stream from [1,2,3] | scale | math sum -> m\nsystem echo $n $m\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "129 12\n") || allocated[0]) return 238;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn largeFiles(minimum: int = 1024)\nfor file in stdin\nif file.bytes >= minimum\n"
        "yield file\nend\nend\nend\nfiles list /fixture | largeFiles 4096 | stream map {f => f.bytes} | math sum -> n\n"
        "system echo $n\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "20480\n") ||
        allocated[0] || allocated[1]) return 239;

    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "include \"/fixture/libs/stages.sac\" as stages\n"
        "fn totals()\nfor item in stdin\nif item == 1\ncontinue\nend\n"
        "stream range 1 to item | stages:firstTwo | math sum -> subtotal\nyield subtotal\nend\nend\n"
        "stream range 1 to 4 | totals | math sum -> n\nsystem echo $n\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "9\n") || allocated[0] || allocated[1] || allocated[2]) return 240;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn hold()\ndefer system echo released\nfor item in stdin\ninput name\nyield item\nend\nend\n"
        "files read /projects/data.txt | hold | stream count\n", 0, 0) ||
        run_until_blocked() != 0 || !scratch.stream.upstream || !scratch.stream.upstream->reader) return 241;
    dihos_script_cancel(&scratch);
    if (allocated[0] || allocated[1] || scratch.stream.active || scratch.stream.upstream ||
        !strstr(output,"released\n")) return 242;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn echoItems()\nfor item in stdin\nyield item\nend\nend\n"
        "files read /projects/data.txt | text field field=2 delim=space | echoItems | math sum -> n\n"
        "system echo $n\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "20\n") ||
        allocated[0] || allocated[1]) return 243;

    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn scale(n: int)\nfor item in stdin\nyield item*n\nend\nend\n"
        "stream range 1 to 4 | scale 2 | scale 3 | scale 4 | math sum -> total\n"
        "system echo $total\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "240\n") ||
        allocated[0] || allocated[1] || allocated[2]) return 244;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn counter(n: int)\ndefer system echo closed\nwhile true\nyield n\nn += 1\nend\nend\n"
        "fn twice()\nfor x in stdin\nyield x\nyield x\nend\nend\n"
        "stream generate counter(3) | stream filter {x => x%2 == 0} | twice | stream take 3 | math sum -> total\n"
        "system echo $total\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "closed\n14\n") ||
        allocated[0] || allocated[1]) return 245;

    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn passLines()\ndefer system echo producer\nfor line in stdin\nyield line\nend\nend\n"
        "fn confirm()\ndefer system echo consumer\nfor item in stdin\ninput reply\nyield item\nend\nend\n"
        "files read /projects/data.txt | passLines | confirm | stream count\n", 0, 0) ||
        run_until_blocked() || !scratch.waiting_input || dihos_script_submit_input(&scratch, "ok") ||
        run_until_blocked() || !scratch.waiting_input || size) return 246;
    dihos_script_cancel(&scratch);
    if (strcmp(output, "producer\nconsumer\n") || scratch.stream.active ||
        allocated[0] || allocated[1] || allocated[2]) return 247;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn broken()\ndefer system echo released\nyield 3\nthrow \"failed\"\nend\n"
        "fn safe()\ntry\nfor x in stdin\nyield x\nend\ncatch err\nyield 7\nend\nend\n"
        "stream generate broken() | safe | math sum -> n\nsystem echo $n\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "released\n10\n") || allocated[0]) return 248;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn more()\nfor x in stdin\nyield x+1\nend\nend\n"
        "fn readTwice()\nfor x in stdin\nyield x\nbreak\nend\nfor y in stdin\nyield y\nend\nend\n"
        "let n = $(stream range 1 to 5 | more | readTwice | math sum)\nsystem echo $n\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "20\n") || scratch.loop_depth ||
        allocated[0] || allocated[1]) return 249;

    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "fn wide()\nlet a = 1\nlet b = 2\nlet c = 3\nlet d = 4\nlet e = 5\nlet f = 6\nlet g = 7\n"
        "defer system echo saved\nyield a+b+c\nyield d+e+f+g\nend\n"
        "fn passValues()\nfor x in stdin\nyield x\nend\nend\n"
        "stream generate wide() | passValues | math sum -> n\nsystem echo $n\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "saved\n28\n") || allocated[0] || allocated[1]) return 250;

    redirect_exists = redirect_length = 0;
    redirect_data[0] = 0;
    if (command("system echo \"2> literal\" | text count 2> \"/report out.txt\"", 1) ||
        strcmp(output, "count: 1\n") || !redirect_exists || redirect_open || redirect_length ||
        shell.diagnostics || allocated[0]) return 251;
    if (command("files read /missing.txt | text count 2>> \"/report out.txt\" || system echo recovered", 1) ||
        strcmp(output, "recovered\n") || !strstr(redirect_data, "[ERROR] ") || redirect_open ||
        shell.diagnostics || allocated[0]) return 252;
    unsigned log_size = redirect_length;
    if (!command("math eval sqrt(-1) 2>>\"/report out.txt\"", 1) || size ||
        redirect_length <= log_size || !strstr(redirect_data + log_size, "[ERROR] ")) return 253;
    if (!command("system echo hidden 2> \"/report out.txt\"", 1) || !strstr(output, "already exists") ||
        strstr(output, "hidden") || shell.diagnostics || allocated[0]) return 254;
    if (!command("system echo hidden 2> /OS/log.txt", 1) || !strstr(output, "unsafe=yes") ||
        !command("files read /projects/data.txt 2>> /projects/DATA.TXT", 1) || !strstr(output, "separate file") ||
        !command("system echo skip > /test.txt 2>> /TEST.TXT", 1) || !strstr(output, "separate file")) return 255;
    redirect_exists = redirect_length = 0;
    if (command("system echo ok || files read /missing 2> \"/report out.txt\"", 1) ||
        redirect_exists || strcmp(output, "ok\n") || command("system echo \"2>\" 2", 1) ||
        strcmp(output, "2> 2\n")) return 256;

    if (command("math eval sqrt(-1) |& text count || system echo failed", 1) ||
        strcmp(output, "count: 1\nfailed\n") || shell.merge_diagnostics || shell.capture_sink) return 257;
    if (command("system echo \"|&\" |& text count", 1) || strcmp(output, "count: 1\n") ||
        !command("files read /missing |& text count > \"/report out.txt\"", 1) || redirect_exists) return 258;
    if (command("text field field=2 delim=space < /projects/data.txt |& math sum", 1) ||
        strcmp(output, "20\n")) return 259;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let n = 91\ntry\nstream range 1 to 3 | stream map {x => 1/(x-2)} -> n 2> \"/report out.txt\"\n"
        "catch err\nsystem echo $n\nend\n", 0, 0) || run_until_blocked() != 1 ||
        strcmp(output, "91\n") || !strstr(redirect_data, "[ERROR] <draft>:3:") ||
        redirect_open || allocated[0] || shell.diagnostics || scratch.stream.active) return 260;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "stream lines \"/missing\" | stream count 2>> \"/report out.txt\"\n", 0, 0) ||
        run_until_blocked() >= 0 || size || !strstr(redirect_data, "could not open stream file") ||
        redirect_open || allocated[0] || shell.diagnostics || scratch.stream.active) return 261;
    if (dihos_script_load_text(&scratch, &shell,
        "fn waitForInput()\ninput name\nyield name\nend\n"
        "stream generate waitForInput() 2>> \"/report out.txt\" -> names\n", 0, 0) ||
        run_until_blocked() || !scratch.waiting_input || !redirect_open || shell.diagnostics) return 262;
    dihos_script_cancel(&scratch);
    if (redirect_open || allocated[0] || shell.diagnostics || scratch.stream.active) return 263;
    redirect_exists = redirect_length = 0;

    if (command("math asin 0.5 unit=degrees", 1) || strcmp(output, "30\n") ||
        command("math acos -1 unit=degrees", 1) || strcmp(output, "180\n") ||
        command("math atan2 1 -1 unit=degrees", 1) || strcmp(output, "135\n") ||
        command("math atan2 -1 -1 unit=degrees", 1) || strcmp(output, "-135\n") ||
        command("math eval degrees(atan(1))", 1) || strcmp(output, "45\n") ||
        command("math eval 90 | math sin unit=degrees", 1) || strcmp(output, "1\n")) return 264;
    if (command("math root -27 3", 1) || strcmp(output, "-3\n") ||
        command("math pow 81 0.25", 1) || strcmp(output, "3\n") ||
        command("math eval 9^0.5", 1) || strcmp(output, "3\n") ||
        command("math log2 256", 1) || strcmp(output, "8\n") ||
        command("math logbase 81 3", 1) || strcmp(output, "4\n") ||
        command("math hypot 3 4", 1) || strcmp(output, "5\n")) return 265;
    if (command("math sinh -1", 1) || strcmp(output, "-1.175201\n") ||
        command("math cosh 1", 1) || strcmp(output, "1.543081\n") ||
        command("math tanh 1", 1) || strcmp(output, "0.761594\n") ||
        command("math tanh -100", 1) || strcmp(output, "-1\n")) return 266;
    if (command("math convert 32 from=F to=C", 1) || strcmp(output, "0\n") ||
        command("math convert 1 from=mi to=km", 1) || strcmp(output, "1.609344\n") ||
        command("math eval 72 | math convert to=m/s from=km/h", 1) || strcmp(output, "20\n") ||
        command("math convert 2 from=GiB to=MiB", 1) || strcmp(output, "2048\n") ||
        command("math convert 1 from=turn to=deg", 1) || strcmp(output, "360\n")) return 267;
    if (!command("math asin 1.1", 1) || !command("math atan2 0 0", 1) ||
        !command("math root -4 2", 1) || !command("math root 2 0", 1) ||
        !command("math logbase 4 1", 1) || !command("math sin 1 unit=wrong", 1) ||
        !command("math convert 1 from=kg to=s", 1) || !command("math convert -1 from=K to=C", 1) ||
        !command("math convert 3 from=km", 1) || !command("math convert 1 from=foo to=m", 1)) return 268;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "let speed = convert(36, \"km/h\", \"m/s\")\nlet angle = degrees(atan2(1, -1))\n"
        "math root -8 3 -> cube\nsystem echo $speed $angle $cube\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "10 135 -2\n")) return 269;
    size = 0; output[0] = 0;
    mode.kind = DIHOS_MODE_MATH;
    if (dihos_shell_mode_execute(&shell, &mode, "convert 5 from=km to=m") ||
        dihos_shell_mode_execute(&shell, &mode, "degrees(acos(0))") || strcmp(output, "5000\n90\n") ||
        !dihos_shell_mode_complete(mode.kind, "hypo", completion, sizeof(completion)) ||
        strcmp(completion, "hypot ") || dihos_shell_mode_execute(&shell, &mode, "help convert") ||
        !strstr(output, "from=UNIT")) return 270;
    dihos_shell_mode_close(&mode);

    if (command("math eval 2.5e-8", 1) || strcmp(output, "2.5e-8\n") ||
        command("math eval 2.5e-8 | math mul 1E+9", 1) || strcmp(output, "25\n") ||
        command("math eval sin(pi)", 1) || strcmp(output, "0\n") ||
        command("math eval cos(pi/2)", 1) || strcmp(output, "0\n") ||
        !command("math eval 1e+", 1) || !command("math eval 1e-9999999", 1) ||
        !command("math eval 1e13", 1)) return 271;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "math eval 1e-9 -> tiny\nlet scaled = tiny * 1e9\nsystem echo $tiny $scaled\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output, "1e-9 1\n")) return 272;

    if (command("math convert 255 from=decimal to=hex", 1) || strcmp(output, "FF\n") ||
        command("math convert -0xff from=hex to=octal", 1) || strcmp(output, "-377\n") ||
        command("math convert 0o17 from=8 to=2", 1) || strcmp(output, "1111\n") ||
        command("math convert 0b1010 from=2 to=10 | math add 5", 1) || strcmp(output, "15\n") ||
        command("math convert 1000000000000 from=10 to=16 | math convert from=hex to=decimal", 1) ||
        strcmp(output, "1000000000000\n") || command("math convert -0 from=8 to=16", 1) ||
        strcmp(output, "0\n")) return 273;
    if (!command("math convert 2 from=binary to=hex", 1) ||
        !command("math convert 0x from=hex to=decimal", 1) ||
        !command("math convert 1.5 from=decimal to=octal", 1) ||
        !command("math convert FFFFFFFFFFFF from=hex to=decimal", 1) ||
        !command("math convert 1 from=decimal to=m", 1) ||
        !command("math convert 1+1 from=hex to=decimal", 1)) return 274;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "math convert 10 from=decimal to=binary -> bits\nassert bits == \"1010\"\n"
        "let hex = convert(255, \"decimal\", \"hex\")\nassert hex == \"FF\"\n"
        "math convert $hex from=hex to=decimal -> n\nassert n + 1 == 256\n"
        "let a = $(math convert 16 from=10 to=16)\nassert a == \"10\"\n"
        "let b = convert(bits, \"binary\", \"decimal\")\nassert b == 10\nsystem echo $bits $hex $n\n",
        0, 0) || run_until_blocked() != 1 || strcmp(output, "1010 FF 255\n")) return 275;
    size = 0; output[0] = 0;
    mode.kind = DIHOS_MODE_MATH;
    if (dihos_shell_mode_execute(&shell, &mode, "convert ff from=hex to=decimal") ||
        dihos_shell_mode_execute(&shell, &mode, "convert(42, \"decimal\", \"hex\")") ||
        strcmp(output, "255\n2A\n")) return 276;
    dihos_shell_mode_close(&mode);

    if (command("system echo \"fruit,qty\\napple,4\\nbanana,2\\napple,4\\norange,7\\nbanana,3\" | tables import fruitData numbers=qty", 1) ||
        command("tables show fruitData | rows values column=qty | math sum", 1) ||
        strcmp(output, "20\n")) return 281;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "stream from fruitData | stream map {row => row.qty} | math sum -> total\n"
        "system echo $total\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "20\n")) return 282;
    if (!command("system echo \"key,Key\\na,b\" | tables import fruitData", 1) ||
        !strstr(output, "duplicate") || !command("system echo \"a,b\\n1\" | tables import fruitData", 1) ||
        !strstr(output, "record 2") || !command("system echo \"a,b\\nx,y\" | tables import fruitData numbers=b", 1) ||
        !command("system echo \"a,b\\n1,\\\"oops\" | tables import fruitData", 1) ||
        !strstr(output, "unterminated") || command("tables show fruitData | rows values column=qty | math sum", 1) ||
        strcmp(output, "20\n") || command("tables drop fruitData", 1)) return 283;
    if (command("system echo \"id,note\\n007,\\\"a,\\\"\\\"b\\\"\\\"\\nc\\\"\\n008,\" | tables import notes", 1) ||
        command("tables show notes | rows json", 1) ||
        strcmp(output, "[{\"id\":\"007\",\"note\":\"a,\\\"b\\\"\\u000ac\"},{\"id\":\"008\",\"note\":\"\"}]\n") ||
        command("tables drop notes", 1)) return 284;
    if (command("files list /fixture | rows csv | tables import imported numbers=bytes", 1) ||
        command("tables show imported | rows json", 1) || !strstr(output, "\"bytes\":20480") ||
        command("tables drop imported", 1) || command("system echo \"a,b\" | tables import emptyCSV", 1) ||
        command("tables show emptyCSV | rows json", 1) || strcmp(output,"[]\n") ||
        command("tables drop emptyCSV", 1) || allocated[0] || allocated[1] || allocated[2]) return 285;

    // JSON round trips retain scalar types, even within a mixed column.
    if (command("system echo \"[{\\\"id\\\":\\\"007\\\",\\\"qty\\\":7,\\\"ok\\\":true,\\\"extra\\\":null},{\\\"extra\\\":\\\"null\\\",\\\"ok\\\":false,\\\"qty\\\":\\\"7\\\",\\\"id\\\":\\\"002\\\"}]\" | tables import sample format=json", 1) ||
        command("tables show sample | rows json", 1) ||
        strcmp(output, "[{\"id\":\"007\",\"qty\":7,\"ok\":true,\"extra\":null},"
                       "{\"id\":\"002\",\"qty\":\"7\",\"ok\":false,\"extra\":\"null\"}]\n")) return 286;
    if (command("tables show sample | rows select columns=ok,qty | rows json", 1) ||
        strcmp(output, "[{\"ok\":true,\"qty\":7},{\"ok\":false,\"qty\":\"7\"}]\n") ||
        command("tables show sample | text match match=002 | rows json", 1) ||
        !strstr(output, "\"qty\":\"7\",\"ok\":false")) return 287;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "assert sample[1].id == \"007\"\nassert sample[1].ok == true\nassert sample[2].ok == false\n"
        "assert sample[1].extra == null\nassert sample[2].extra == \"null\"\n"
        "assert sample[2].qty == \"7\"\nassert sample[1].qty + 1 == 8\n"
        "stream from sample | stream filter {row => row.ok} | stream map {row => row.qty} | math sum -> n\n"
        "system echo $n\n", 0, 0) || run_until_blocked() != 1 || strcmp(output, "7\n")) return 288;
    const char *invalid_json[] = {
        "system echo \"[]\" | tables import sample format=json",
        "system echo \"{}\" | tables import sample format=json",
        "system echo \"[{}]\" | tables import sample format=json",
        "system echo \"[{\\\"a\\\":1,\\\"a\\\":2}]\" | tables import sample format=json",
        "system echo \"[{\\\"a\\\":true,\\\"A\\\":false}]\" | tables import sample format=json",
        "system echo \"[{\\\"a\\\":1},{\\\"b\\\":2}]\" | tables import sample format=json",
        "system echo \"[{\\\"a\\\":1,\\\"b\\\":2},{\\\"a\\\":3}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":{}}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":[]}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":01}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":1e}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":true},]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":1}] extra\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":\\\"\\\\u0000\\\"}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":\\\"\\\\ud800\\\"}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":\\\"\\\\uDC00\\\"}]\" | tables import sample format=json",
        "system echo \"[{\\\"x\\\":\\\"\\\\q\\\"}]\" | tables import sample format=json",
        "system echo \"[{\\\"a\\\":null\" | tables import sample format=json",
    };
    for (unsigned j = 0; j < sizeof(invalid_json) / sizeof(*invalid_json); ++j)
        if (!command(invalid_json[j], 1) || !strstr(output, "JSON byte ")) return 289;
    if (command("tables show sample | rows json | tables import copyTable format=json", 1) ||
        command("tables show copyTable | rows json", 1) || !strstr(output, "\"id\":\"007\",\"qty\":7") ||
        command("tables drop copyTable", 1)) return 290;
    if (command("system echo \"[{\\\"name\\\":\\\"caf\\\\u00e9 \\\\n\\\\ud83c\\\\udf4e\\\",\\\"n\\\":-1.25e+2}]\" | tables import sample format=json", 1) || command("tables show sample | rows json", 1) ||
        strcmp(output, "[{\"name\":\"caf\xc3\xa9 \\u000a\xf0\x9f\x8d\x8e\",\"n\":-1.25e+2}]\n")) return 291;
    if (command("system echo [] | tables import sample format=json columns=id,name", 1) ||
        command("tables show sample | rows csv", 1) || strcmp(output, "\"id\",\"name\"\n") ||
        command("tables show sample | rows json", 1) || strcmp(output, "[]\n") ||
        command("tables drop sample", 1)) return 292;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 293;

    search_opens = search_closes = 0;
    if (command("files find /walk pattern=**/*.sac kind=file ignore_case=yes", 1) ||
        strcmp(output, "/walk/root.sac\n/walk/src/app1.SAC\n/walk/src/lib/helper.sac\n/walk/src/app2.sac\n") ||
        search_opens != 3 || search_closes != 3 || allocated[0]) return 294;
    if (command("files find /walk pattern=src/app?.sac", 1) || strcmp(output, "/walk/src/app2.sac\n") ||
        search_opens != 5 || search_closes != 5 ||
        command("files find /walk pattern=src/**/helper.* max=2", 1) || size ||
        command("files find /walk pattern=src/**/helper.*", 1) || strcmp(output, "/walk/src/lib/helper.sac\n") ||
        command("files find /walk name=read ignore_case=yes", 1) || strcmp(output, "/walk/README.txt\n")) return 295;
    if (command("files find /walk pattern=**/lib kind=dir view=table | rows json", 1) ||
        strcmp(output, "[{\"Type\":\"Dir\",\"Depth\":2,\"Name\":\"lib\",\"Path\":\"/walk/src/lib\"}]\n") ||
        command("files find /walk pattern=*.missing view=table | rows json", 1) || strcmp(output, "[]\n")) return 296;
    if (command("files tree /walk max=1", 1) || strcmp(output,"walk/\n  root.sac\n  src/\n  README.txt\n") ||
        !command("files find /walk pattern=src//*.sac", 1) || !command("files find /walk max=20", 1) ||
        !command("files find /walk kind=thing", 1) || !command("files tree /walk max=13", 1)) return 297;
    search_error = 1;
    if (!command("files find /walk", 1) || !strstr(output, "cannot read directory /walk/src/lib") ||
        search_opens != search_closes || allocated[0]) return 298;
    search_error = 0;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "files find /walk kind=file pattern=*.sac -> found\nassert found.length == 3\n"
        "files find /walk pattern=src/**/helper.* view=table -> matches\n"
        "assert matches[1].depth == 3\nsystem echo $found\n", 0, 0) ||
        run_until_blocked() != 1 || command("tables drop matches", 1) || allocated[0]) return 299;

    if (command("system echo \"fruit,qty\\napple,4\\nbanana,2\\napple,4\\norange,7\\nbanana,3\" | tables import sales numbers=qty", 1) ||
        command("tables show sales | rows group by=fruit | rows json", 1) ||
        strcmp(output, "[{\"fruit\":\"apple\",\"count\":2},{\"fruit\":\"banana\",\"count\":2},{\"fruit\":\"orange\",\"count\":1}]\n")) return 300;
    if (command("tables show sales | rows aggregate column=qty | rows json", 1) ||
        strcmp(output, "[{\"count\":5,\"sum\":20,\"average\":4,\"min\":2,\"max\":7}]\n") ||
        command("tables show sales | rows aggregate column=qty by=fruit | rows select columns=fruit,average | rows csv", 1) ||
        strcmp(output,"\"fruit\",\"average\"\n\"apple\",\"4\"\n\"banana\",\"2.5\"\n\"orange\",\"7\"\n")) return 301;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "tables show sales | rows aggregate column=qty by=fruit -> totals\n"
        "assert totals[2].average == 2.5\nassert totals[3].count == 1\n"
        "stream from totals | stream map {r => r.sum} | math sum -> n\nsystem echo $n\n", 0, 0) ||
        run_until_blocked() != 1 || strcmp(output,"20\n") || command("tables drop totals", 1)) return 302;
    if (!command("tables show sales | rows aggregate column=fruit", 1) || !strstr(output, "row 1") ||
        !command("tables show sales | rows group by=missing", 1) ||
        !command("tables show sales | rows group by=fruit,fruit", 1) ||
        !command("tables show sales | rows aggregate column=missing", 1) ||
        command("tables show sales | text match match=absent | rows aggregate column=qty | rows json", 1) ||
        strcmp(output, "[{\"count\":0,\"sum\":0,\"average\":null,\"min\":null,\"max\":null}]\n") ||
        command("tables drop sales", 1)) return 303;
    if (command("files list /fixture | rows group by=kind | rows json", 1) ||
        strcmp(output, "[{\"kind\":\"File\",\"count\":2},{\"kind\":\"Dir\",\"count\":1}]\n") ||
        command("files list /fixture | rows aggregate column=bytes | rows json", 1) ||
        !strstr(output, "\"count\":2,\"sum\":20487,\"average\":10243.5")) return 304;
    if (command("system echo \"[{\\\"k\\\":1,\\\"x\\\":null},{\\\"k\\\":\\\"1\\\",\\\"x\\\":-1.5},{\\\"k\\\":1,\\\"x\\\":3.5}]\" | tables import mixed format=json", 1) ||
        command("tables show mixed | rows aggregate by=k column=x | rows select columns=k,sum | rows json", 1) ||
        strcmp(output, "[{\"k\":1,\"sum\":3.5},{\"k\":\"1\",\"sum\":-1.5}]\n") ||
        command("tables drop mixed", 1)) return 305;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 306;

    const char *copy_pair = "system echo \"/a.txt\n/b.txt\" | files copy-to /backup apply=yes";
    if (command("system echo \"/a.txt\n/b.txt\" | files copy-to /backup | rows json", 1) ||
        !strstr(output, "\"Source\":\"/a.txt\"") || !strstr(output, "\"Destination\":\"/backup/b.txt\"") ||
        batch_creates) return 307;
    if (!command("system echo \"/a.txt\n/missing\" | files copy-to /backup apply=yes", 1) ||
        !command("system echo \"/a.txt\n/a.txt\" | files copy-to /backup apply=yes", 1) ||
        !strstr(output, "Multiple sources") || batch_creates) return 308;
    batch_existing = 1;
    if (!command(copy_pair, 1) || !strstr(output, "/backup/b.txt") || batch_creates) return 309;
    batch_existing = 0;
    if (!command("system echo /a.txt | files copy-to /OS/backup apply=yes", 1) ||
        !strstr(output, "unsafe=yes") ||
        command("system echo /a.txt | files copy-to /OS/backup unsafe=yes", 1) ||
        !command("files copy-to /backup", 1) ||
        !command("system echo /a.txt | files copy-to /backup apply=maybe", 1) || batch_creates) return 310;
    if (command(copy_pair, 1) || batch_creates != 2 || batch_closed != 2 ||
        strcmp(batch_bytes[0], "first\nold\n") || strcmp(batch_bytes[1], "first\nnew\n")) return 311;
    batch_race = 1;
    if (!command(copy_pair, 1) || batch_creates != 3 || batch_closed != 3 ||
        !strstr(output, "Batch stopped after 1") || batch_open) return 312;
    batch_race = 0;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 313;

    if (command("files find /walk pattern=*.absent kind=file | files copy-to /backup | rows json", 1) ||
        strcmp(output, "[]\n") || batch_creates != 3) return 314;
    if (dihos_script_load_text(&scratch, &shell,
        "system echo /a.txt | files copy-to /backup -> preview\n"
        "assert preview[1].destination == \"/backup/a.txt\"\n", 0, 0) ||
        run_until_blocked() != 1 || command("tables drop preview", 1) || batch_creates != 3) return 315;

    if (command("system echo \"fruit,qty\\napple,4\\nbanana,2\\napple,4\\norange,17\\nbanana,3\" | tables import sales numbers=qty", 1) ||
        command("tables show sales | rows sort by=qty order=desc | rows take count=2 | rows json", 1) ||
        strcmp(output, "[{\"fruit\":\"orange\",\"qty\":17},{\"fruit\":\"apple\",\"qty\":4}]\n")) return 316;
    if (command("tables show sales | rows distinct | rows values column=fruit", 1) ||
        strcmp(output, "apple\nbanana\norange\nbanana\n") ||
        command("tables show sales | rows distinct by=fruit | rows values column=qty", 1) ||
        strcmp(output, "4\n2\n17\n")) return 317;
    if (command("tables show sales | rows filter column=qty op=ge value=4 | rows group by=fruit | rows sort by=count order=desc | rows take count=1 | rows json", 1) ||
        strcmp(output,"[{\"fruit\":\"apple\",\"count\":2}]\n") ||
        command("tables show sales | rows filter column=fruit op=contains value=an | rows sort by=fruit | rows values column=qty", 1) ||
        strcmp(output, "2\n3\n17\n")) return 318;
    if (command("tables show sales | rows filter column=fruit value=pear | rows distinct | rows sort by=qty | rows json", 1) ||
        strcmp(output, "[]\n") || command("tables show sales | rows take count=0 | rows json", 1) ||
        strcmp(output, "[]\n")) return 319;
    if (!command("tables show sales | rows filter column=fruit op=lt value=2", 1) || !strstr(output, "row 1") ||
        !command("tables show sales | rows filter column=fruit op=nope value=a", 1) ||
        !command("tables show sales | rows distinct by=bad", 1) ||
        !command("tables show sales | rows take size=3", 1) ||
        !command("tables show sales | rows sort by=qty order=wrong", 1)) return 320;
    if (dihos_script_load_text(&scratch, &shell,
        "tables show sales | rows aggregate column=qty by=fruit | rows sort by=sum order=desc | rows take count=2 -> ranked\n"
        "assert ranked[1].sum == 17\nassert ranked[2].fruit == \"apple\"\n", 0, 0) ||
        run_until_blocked() != 1 || command("tables drop ranked", 1) || command("tables drop sales", 1)) return 321;
    if (command("files list /fixture | rows distinct by=kind | rows sort by=kind | rows values column=kind", 1) ||
        strcmp(output,"Dir\nFile\n") ||
        command("files list /fixture | rows filter column=bytes op=gt value=7 | rows names", 1) ||
        strcmp(output,"large report.txt\n")) return 322;
    if (command("system echo \"[{\\\"k\\\":1},{\\\"k\\\":\\\"1\\\"},{\\\"k\\\":null},{\\\"k\\\":true},{\\\"k\\\":1}]\" | tables import mixed format=json", 1) ||
        command("tables show mixed | rows distinct | rows sort by=k | rows json", 1) ||
        strcmp(output,"[{\"k\":1},{\"k\":true},{\"k\":\"1\"},{\"k\":null}]\n") ||
        command("tables drop mixed", 1)) return 323;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 324;

    if (!dihos_shell_mode_complete(DIHOS_MODE_DATA, "filter op=c", completion, sizeof(completion)) ||
        strcmp(completion, "filter op=contains ") ||
        !dihos_shell_mode_complete(DIHOS_MODE_DATA, "aggregate col", completion, sizeof(completion)) ||
        strcmp(completion, "aggregate column=")) return 325;

    if (command("system echo \"fruit,qty\\napple,4\\nbanana,2\\napple,3\" | tables import sales numbers=qty", 1) ||
        command("system echo \"price,item\\n10,apple\\n11,apple\\n5,pear\" | tables import prices numbers=price", 1) ||
        command("tables show sales | rows join table=prices on=fruit right=item | rows values column=price", 1) ||
        strcmp(output, "10\n11\n10\n11\n")) return 326;
    if (command("tables show sales | rows rename from=fruit to=item | rows join table=prices on=item kind=left | rows json", 1) ||
        !strstr(output, "{\"item\":\"banana\",\"qty\":2,\"price\":null}") ||
        command("tables show sales | rows values column=fruit", 1) || strcmp(output,"apple\nbanana\napple\n")) return 327;
    if (dihos_script_load_text(&scratch, &shell,
        "tables show sales | rows join table=prices on=fruit right=item kind=left | rows rename from=price to=cost -> joined\n"
        "assert joined[1].cost == 10\nassert joined[2].cost == 11\nassert joined[3].cost == null\n"
        "assert joined[5].qty == 3\n", 0, 0) || run_until_blocked() != 1 || command("tables drop joined",1)) return 328;
    if (!command("tables show sales | rows join table=sales on=fruit",1) || !strstr(output,"Duplicate column") ||
        !command("tables show sales | rows rename from=fruit to=Qty",1) ||
        !command("tables show sales | rows rename from=bad to=f",1) ||
        !command("tables show sales | rows join table=absent on=fruit",1) ||
        !command("tables show sales | rows join table=prices on=fruit",1) ||
        !command("tables show sales | rows join table=prices on=fruit kind=wrong",1) ||
        command("tables drop prices",1)) return 329;
    if (command("system echo \"fruit,price\" | tables import prices",1) ||
        command("tables show sales | rows join table=prices on=fruit | rows csv",1) ||
        strcmp(output,"\"fruit\",\"qty\",\"price\"\n") ||
        command("tables show sales | rows join table=prices on=fruit kind=left | rows json",1) ||
        !strstr(output,"\"price\":null") || command("tables drop prices",1) || command("tables drop sales",1)) return 330;
    if (command("system echo \"[{\\\"k\\\":1},{\\\"k\\\":\\\"1\\\"},{\\\"k\\\":null}]\" | tables import keys format=json",1) ||
        command("system echo \"[{\\\"k\\\":\\\"1\\\",\\\"v\\\":true},{\\\"k\\\":null,\\\"v\\\":false}]\" | tables import flags format=json",1) ||
        command("tables show keys | rows join table=flags on=k | rows json",1) ||
        strcmp(output,"[{\"k\":\"1\",\"v\":true}]\n") ||
        command("tables drop keys",1) || command("tables drop flags",1)) return 331;
    if (command("system echo \"kind,category\\nFile,doc\" | tables import tags",1) ||
        command("files list /fixture | rows join table=tags on=kind | rows values column=category",1) ||
        strcmp(output,"doc\ndoc\n") || command("tables drop tags",1)) return 332;
    if (!dihos_shell_mode_complete(DIHOS_MODE_DATA, "join kind=l", completion, sizeof(completion)) ||
        strcmp(completion, "join kind=left ") ||
        !dihos_shell_mode_complete(DIHOS_MODE_DATA, "rename fr", completion, sizeof(completion)) ||
        strcmp(completion, "rename from=")) return 333;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 334;

    if (command("system echo \"id,a,b,c,d,e,f,g\\n1,2,3,4,5,6,7,8\" | tables import wide",1) ||
        command("system echo \"id,v\\n1,ok\" | tables import narrow",1) ||
        !command("tables show wide | rows join table=narrow on=id",1) || !strstr(output, "eight columns") ||
        command("tables show wide | rows select columns=id,a | rows join table=narrow on=id",1) ||
        !strstr(output,"ok") || command("tables drop wide",1) || command("tables drop narrow",1)) return 335;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 336;

    if (command("system echo \"fruit,qty,price\\napple,4,2.5\\nbanana,0,3\" | tables import sales numbers=qty,price",1) ||
        command("tables show sales | rows compute name=total expr=\"row.qty * row.price\" | rows select columns=fruit,total | rows json",1) ||
        strcmp(output,"[{\"fruit\":\"apple\",\"total\":10},{\"fruit\":\"banana\",\"total\":0}]\n")) return 337;
    if (command("tables show sales | rows compute name=stock expr=\"row.qty > 0\" | rows select columns=stock | rows json",1) ||
        strcmp(output,"[{\"stock\":true},{\"stock\":false}]\n") ||
        command("tables schema sales | rows filter column=type value=number | rows values column=name",1) ||
        strcmp(output,"qty\nprice\n")) return 338;
    if (command("tables show sales | rows transpose | rows json",1) ||
        strcmp(output,"[{\"column\":\"fruit\",\"row1\":\"apple\",\"row2\":\"banana\"},{\"column\":\"qty\",\"row1\":4,\"row2\":0},{\"column\":\"price\",\"row1\":2.5,\"row2\":3}]\n")) return 339;
    if (dihos_script_load_text(&scratch, &shell,
        "let rate = 2\ntables show sales | rows compute name=cost expr=\"sqrt(row.qty) * rate\" -> costs\n"
        "assert costs[1].cost == 4\ntables schema costs -> info\nassert info[4].type == \"number\"\n"
        "tables show costs | rows transpose -> flipped\nassert flipped[4].row1 == 4\n", 0, 0) ||
        run_until_blocked() != 1 || command("tables drop flipped",1) || command("tables drop info",1) ||
        command("tables drop costs",1)) return 340;
    if (!command("tables show sales | rows compute name=bad expr=\"1 / row.qty\"",1) ||
        !strstr(output,"row 2") || !strstr(output,"division by zero") || strstr(output,"apple") ||
        !command("tables show sales | rows compute name=Qty expr=3",1) ||
        !command("tables show sales | rows compute name=bad expr=row",1) ||
        !command("tables show sales | rows compute name=bad expr=row.unknown",1) ||
        command("tables show sales | rows values column=fruit",1) || strcmp(output,"apple\nbanana\n")) return 341;
    if (command("tables show sales | rows take count=0 | rows compute name=cost expr=row.qty | rows csv",1) ||
        strcmp(output,"\"fruit\",\"qty\",\"price\",\"cost\"\n") ||
        !command("tables show sales | rows take count=0 | rows compute name=bad expr=\"3 +\"",1) ||
        command("tables show sales | rows take count=0 | rows transpose | rows values column=column",1) ||
        strcmp(output, "fruit\nqty\nprice\n") || command("tables drop sales",1)) return 342;
    if (command("system echo \"[{\\\"x\\\":1},{\\\"x\\\":null},{\\\"x\\\":true}]\" | tables import mixed format=json",1) ||
        command("tables show mixed | rows schema | rows json",1) ||
        strcmp(output,"[{\"name\":\"x\",\"type\":\"mixed\",\"values\":2,\"nulls\":1}]\n") ||
        command("tables show mixed | rows transpose | rows json",1) ||
        strcmp(output,"[{\"column\":\"x\",\"row1\":1,\"row2\":null,\"row3\":true}]\n") ||
        command("tables drop mixed",1)) return 343;
    if (command("system echo \"n\\n1\\n2\\n3\\n4\\n5\\n6\\n7\\n8\" | tables import eight numbers=n",1) ||
        !command("tables show eight | rows transpose",1) || !strstr(output,"seven rows") ||
        command("tables show eight | rows take count=7 | rows transpose | rows values column=row7",1) ||
        strcmp(output,"7\n") || command("tables drop eight",1)) return 344;
    if (command("files list /fixture | rows schema | rows filter column=name value=bytes | rows json",1) ||
        strcmp(output,"[{\"name\":\"bytes\",\"type\":\"number\",\"values\":2,\"nulls\":1}]\n") ||
        !dihos_shell_mode_complete(DIHOS_MODE_DATA,"compute ex",completion,sizeof(completion)) ||
        strcmp(completion,"compute expr=")) return 345;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 346;

    dihos_shell_mode column_mode = {.kind = DIHOS_MODE_DATA};
    if (dihos_shell_mode_execute(&shell, &column_mode, "load /fixture") ||
        dihos_shell_mode_execute(&shell, &column_mode, "compute name=length expr=\"row.name.length\"") ||
        dihos_shell_mode_execute(&shell, &column_mode, "schema") ||
        dihos_shell_mode_execute(&shell, &column_mode, "transpose")) return 347;
    dihos_shell_mode_close(&column_mode);
    if (command("files list /fixture | rows where kind=file | rows compute name=label expr=\"row.name + \\\"!\\\"\" | rows values column=label",1) ||
        !strstr(output, "small report.txt!") ||
        command("files list /fixture | rows compute name=missing expr=null | rows select columns=missing | rows schema | rows json",1) ||
        strcmp(output,"[{\"name\":\"missing\",\"type\":\"null\",\"values\":0,\"nulls\":3}]\n")) return 348;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 349;

    if (command("system echo \"  BanAna  \" | string trim | string lower | string replace from=na to=NA",1) ||
        strcmp(output,"baNANA\n") || command("string slice abcdef start=2 count=3 | string upper",1) ||
        strcmp(output,"BCD\n") || command("string pad 7 width=4 fill=0 side=left | string format pattern=\"ID {}\"",1) ||
        strcmp(output,"ID 0007\n")) return 350;
    if (command("string split \"a::b::::d\" delim=:: | string join delim=,",1) ||
        strcmp(output,"a,b,,d\n") || !command("string split abc delim=\"\"",1) ||
        !command("string slice hello start=0",1) || !command("string pad abc width=20 fill=xx",1)) return 351;
    if (dihos_script_load_text(&scratch,&shell,
        "string split \"::blue::::green::\" delim=:: -> parts\n"
        "assert parts.length == 5\nassert parts[1] == \"\"\nassert parts[3] == \"\"\nassert parts[5] == \"\"\n"
        "string join parts delim=, -> joinedText\nassert joinedText == \",blue,,green,\"\n"
        "string contains $joinedText value=blue -> foundBlue\nassert foundBlue == true\n"
        "string starts alpha value=ph -> notStart\nassert notStart == false\n"
        "string ends alpha value=ha -> ending\nassert ending == true\n"
        "string length $joinedText -> bytes\nassert bytes == 13\n",0,0) || run_until_blocked() != 1) return 352;
    if (dihos_script_load_text(&scratch,&shell,
        "let values = [10, 1, 2]\nlists sort values -> sorted\nassert sorted[1] == 1\nassert values[1] == 10\n"
        "lists insert sorted index=2 expr=\"2 + 1\" -> inserted\nassert inserted[2] == 3\n"
        "lists remove inserted index=1 -> shorter\nlists reverse shorter -> reversed\nassert reversed[1] == 10\n"
        "lists slice reversed start=2 count=1 -> one\nassert one.length == 1\nassert one[1] == 2\n"
        "lists append one pear -> two\nassert two[2] == \"pear\"\nlists show two -> copyItems\nassert copyItems[1] == 2\n"
        "lists drop two\nlists append one expr=\"[4, 5]\" -> nested\nassert nested[2][1] == 4\n",0,0) ||
        run_until_blocked() != 1) return 353;
    if (dihos_script_load_text(&scratch,&shell,
        "let base = {price: 3, names: [1, 2], active: false}\nlet updates = {price: 5, extra: null}\n"
        "dict merge base updates -> combined\nassert combined.price == 5\nassert base.price == 3\n"
        "dict keys combined -> fields\nassert fields[4] == \"extra\"\n"
        "dict values combined -> contents\nassert contents[2][2] == 2\nassert contents[3] == false\n"
        "dict lookup combined names -> names\nassert names[1] == 1\n"
        "dict remove combined price -> reduced\nassert reduced.length == 3\n"
        "dict lookup combined extra -> nothing\nassert nothing == null\n",0,0) || run_until_blocked() != 1) return 354;
    if (dihos_script_load_text(&scratch,&shell,
        "system echo \"z\\na\" | lists collect batch\nlists sort batch -> ordered\nassert ordered[1] == \"a\"\n"
        "string join batch delim=, -> letters\nassert letters == \"z,a\"\n"
        "let unchanged = 9\nlists remove ordered index=0 -> unchanged || system echo handled\n"
        "assert unchanged == 9\n",0,0) || run_until_blocked() != 1) return 355;
    if (dihos_script_load_text(&scratch,&shell,
        "let fixed = [2, \"text\"]\nlists sort fixed\n",0,0) || run_until_blocked() >= 0) return 356;

    if (command("system help string split",1) || !strstr(output, "delim=::") ||
        command("system help dict",1) || !strstr(output, "dict merge") ||
        !dihos_shell_complete_arguments(&shell, 0, "string split abc de", completion, sizeof(completion)) ||
        strcmp(completion, "lim=") ||
        !dihos_shell_complete_arguments(&shell, 0, "lists sort scores order=d", completion, sizeof(completion)) ||
        strcmp(completion, "esc ")) return 357;
    if (dihos_script_load_text(&scratch,&shell,
        "let empty = []\nlists reverse empty -> stillEmpty\nassert stillEmpty.length == 0\n"
        "let data = {a: 2, b: 3}\nlet sum = $(dict lookup data a) + 1\nassert sum == 3\n"
        "string split abc delim=xyz -> singleton\nassert singleton.length == 1\n"
        "lists show singleton | string upper -> loud\nassert loud == \"ABC\"\n",0,0) ||
        run_until_blocked() != 1) return 358;

    if (dihos_script_load_text(&scratch,&shell,
        "let nums = [11, 2, 3]\nlists sort $nums -> ordered\nassert ordered[1] == 2\n"
        "lists reverse $ordered -> backwards\nassert backwards[1] == 11\n"
        "lists insert index=2 $nums $ordered -> nested\nassert nested[2][1] == 2\n"
        "let amount = 7\nlists append $nums $amount -> more\nassert more[4] == 7\n"
        "lists append $nums \"$amount\" -> quoted\nassert quoted[4] == \"7\"\n"
        "lists slice $more start=3 -> tail\nstring join $tail delim=, -> csv\nassert csv == \"3,7\"\n"
        "math sum $nums -> total\nassert total == 16\nstream from $nums | math sum -> check\nassert check == 16\n"
        "let result = $(lists sort $nums)\nassert result[3] == 11\n",0,0) ||
        run_until_blocked() != 1) return 359;
    if (dihos_script_load_text(&scratch,&shell,
        "let options = {mode: \"fast\", price: 5}\nlet update = {price: 7, active: true}\n"
        "dict merge $options $update -> final\nlet key = \"price\"\ndict lookup $final $key -> price\n"
        "assert price == 7\ndict keys $final -> keys\nassert keys.length == 3\n"
        "dict remove $final mode -> fewer\nassert fewer.active == true\n"
        "let empty = []\nlists append $empty $final -> rowsList\nassert rowsList[1].price == 7\n"
        "let label = \"expr=5 | system echo bad\"\nlists append $empty $label -> safe\nassert safe[1] == label\n"
        "lists show $empty -> copyEmpty\nassert copyEmpty.length == 0\nlists drop $empty\n",0,0) ||
        run_until_blocked() != 1) return 360;
    if (dihos_script_load_text(&scratch,&shell,
        "system echo \"key,price\\na,7\" | tables import prices numbers=price\n"
        "system echo \"key,qty\\na,2\" | tables import sales numbers=qty\n"
        "tables show $sales | rows join table=$prices on=key -> invoice\nassert invoice[1].price == 7\n"
        "tables schema $invoice -> schemaInfo\nassert schemaInfo[3].name == \"price\"\n"
        "tables drop $prices\ntables drop $sales\ntables drop $invoice\ntables drop $schemaInfo\n",0,0) ||
        run_until_blocked() != 1) return 361;
    if (dihos_script_load_text(&scratch,&shell,
        "system echo \"pear\\napple\" | lists collect batch\nlists sort $batch -> ordered\n"
        "assert ordered[1] == \"apple\"\nstring join $batch delim=, -> names\nassert names == \"pear,apple\"\n"
        "lists drop $batch\n",0,0) || run_until_blocked() != 1) return 362;
    if (dihos_script_load_text(&scratch,&shell,
        "let items = [1]\nlet indirect = \"items\"\nlists drop $indirect\n",0,0) ||
        run_until_blocked() >= 0 || !strstr(output,"expected a list")) return 363;
    if (dihos_script_load_text(&scratch,&shell,
        "let words = [\"z | a\", \"a b\"]\nlists sort $words -> sorted\n"
        "assert sorted[1] == \"a b\"\nsystem echo $words[1]\n",0,0) ||
        run_until_blocked() != 1) return 364;

    if (dihos_script_load_text(&scratch,&shell,
        "let fruitSet = [\"pear\", \"apple\"]\nlet fruitInfo = {qty: 3}\nlet fruitName = \"pear\"\n",
        0,0) || run_until_blocked() != 1) return 365;
    prompt_var_count = dihos_script_export_vars(&scratch, vars);
    char typed_line[256];
    if (!dihos_shell_complete_reference(&shell,vars,prompt_var_count,"lists sort $fr",completion,sizeof(completion)) ||
        strcmp(completion, "uitSet") ||
        !dihos_shell_complete_reference(&shell,vars,prompt_var_count,"dict keys $fruit",completion,sizeof(completion)) ||
        strcmp(completion, "Info") ||
        dihos_shell_complete_reference(&shell,vars,prompt_var_count,"system echo $fr",completion,sizeof(completion)) ||
        dihos_script_expand_prompt(&scratch,&shell,vars,prompt_var_count,0,
            "lists sort $fruitSet | string join delim=,",typed_line,sizeof(typed_line)) ||
        command(typed_line,1) || strcmp(output,"apple,pear\n")) return 366;
    if (dihos_script_expand_prompt(&scratch,&shell,vars,prompt_var_count,0,
            "dict lookup $fruitInfo qty",typed_line,sizeof(typed_line)) ||
        command(typed_line,1) || strcmp(output,"3\n") ||
        dihos_script_expand_prompt(&scratch,&shell,vars,prompt_var_count,0,
            "system echo $fruitSet",typed_line,sizeof(typed_line)) ||
        strcmp(typed_line,"system echo pear apple")) return 367;
    prompt_var_count = 0;
    if (command("system echo \"label\\na\" | tables import exampleData",1) ||
        !dihos_shell_complete_reference(&shell,0,0,"tables show $ex",completion,sizeof(completion)) ||
        strcmp(completion, "ampleData") ||
        !dihos_shell_complete_reference(&shell,0,0,"tables show other | rows join table=$ex",completion,sizeof(completion)) ||
        strcmp(completion, "ampleData") || command("tables drop exampleData",1)) return 368;

    dihos_shell_mode ref_mode = {.kind = DIHOS_MODE_DATA};
    if (command("system echo \"kind,tag\\nFile,doc\" | tables import tags",1) ||
        dihos_shell_mode_execute(&shell,&ref_mode,"tables show $tags") ||
        dihos_shell_mode_execute(&shell,&ref_mode,"load /fixture") ||
        dihos_shell_mode_execute(&shell,&ref_mode,"join table=$tags on=kind") ||
        !dihos_shell_complete_arguments(&shell,DIHOS_MODE_DATA,"tables show $ta",completion,sizeof(completion)) ||
        strcmp(completion,"gs") || dihos_shell_mode_execute(&shell,&ref_mode,"tables drop $tags")) return 369;
    dihos_shell_mode_close(&ref_mode);
    if (dihos_shell_argument_kind("^ rows join table=",18) != DIHOS_ARG_TABLE ||
        command("system help lists sort",1) || !strstr(output,"lists sort $scores")) return 370;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 371;

    if (dihos_script_load_text(&scratch,&shell,
        "stream from [2,1,2,\"2\",true,null,null,1.0] | stream distinct -> found\n"
        "assert found.length == 5\nassert found[1] == 2\nassert found[3] == \"2\"\n"
        "stream from $found | stream inspect -> report\nassert report.count == 5\nassert report.strings == 1\n"
        "assert report.booleans == 1\nassert report.nulls == 1\nassert report.numbers == 2\n",0,0) ||
        run_until_blocked() != 1) return 372;
    if (dihos_script_load_text(&scratch,&shell,
        "stream range 1 to 7 | stream batch 3 -> chunks\nassert chunks.length == 3\n"
        "assert chunks[3].length == 1\nassert chunks[2][2] == 5\n"
        "stream from chunks | stream flatten | stream batch 2 | stream flatten | math sum -> total\nassert total == 28\n"
        "stream from [[],[1,2],[],[3]] | stream flatten | stream take 2 | stream batch 4 -> short\n"
        "assert short[1].length == 2\nstream from [] | stream batch 2 | stream inspect -> emptyInfo\n"
        "assert emptyInfo.count == 0\n",0,0) || run_until_blocked() != 1) return 373;
    if (dihos_script_load_text(&scratch,&shell,
        "fn gen\nyield [1,2,3]\nyield [4,5]\nend\nfn relay\nfor v in stdin\nyield v\nend\nend\n"
        "stream generate gen() | stream flatten | stream batch 2 | relay | stream flatten | math sum -> n\n"
        "assert n == 15\nstream generate gen() | stream flatten | stream take 4 | math sum -> m\nassert m == 10\n",
        0,0) || run_until_blocked() != 1) return 374;
    if (dihos_script_load_text(&scratch,&shell,
        "stream lines \"/projects/data.txt\" | text field field=1 delim=space | stream distinct -> fruit\n"
        "assert fruit.length == 3\nstream range 1 to 100000 | stream batch 4 | stream take 2 | stream flatten | math sum -> n\n"
        "assert n == 36\n",0,0) || run_until_blocked() != 1) return 375;
    if (dihos_script_load_text(&scratch,&shell,"stream from [1] | stream flatten\n",0,0) ||
        run_until_blocked() >= 0 || dihos_script_load_text(&scratch,&shell,"stream range 1 to 3 | stream batch 0\n",0,0) ||
        run_until_blocked() >= 0) return 376;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 377;

    redirect_length = redirect_exists = 0;
    batch_creates = batch_closed = 0;
    if (!command("archive create /bundle.tar /a.txt /a.txt",1) || redirect_exists ||
        !command("archive create /OS/bundle.tar /a.txt",1) || !strstr(output, "unsafe=yes") ||
        command("archive create /bundle.tar /a.txt /b.txt",1) || redirect_open || redirect_length != 3072 ||
        memcmp(redirect_data + 257,"ustar",5) || memcmp(redirect_data + 512, "first\nold\n",10) ||
        !command("archive create /bundle.tar /b.txt",1)) return 378;
    if (command("archive list /bundle.tar | rows json",1) ||
        strcmp(output,"[{\"name\":\"a.txt\",\"bytes\":10},{\"name\":\"b.txt\",\"bytes\":10}]\n") ||
        command("archive inspect /bundle.tar | rows json",1) ||
        strcmp(output,"[{\"format\":\"ustar\",\"files\":2,\"bytes\":20}]\n")) return 379;
    if (command("archive extract /bundle.tar /backup | rows values column=destination",1) ||
        strcmp(output,"/backup/a.txt\n/backup/b.txt\n") || batch_creates ||
        !command("archive extract /bundle.tar /OS/backup apply=yes",1) || !strstr(output,"unsafe=yes")) return 380;
    batch_existing = 1;
    if (!command("archive extract /bundle.tar /backup apply=yes",1) || batch_creates) return 381;
    batch_existing = 0;
    redirect_data[1024] ^= 1;
    if (!command("archive extract /bundle.tar /backup apply=yes",1) || !strstr(output,"checksum") || batch_creates) return 382;
    redirect_data[1024] ^= 1;
    redirect_length -= 512;
    if (!command("archive extract /bundle.tar /backup apply=yes",1) || batch_creates) return 383;
    redirect_length += 512;
    static char valid_tar[3072];
    memcpy(valid_tar, redirect_data, sizeof(valid_tar));
    memcpy(redirect_data + 1024, "../x", 5);
    memset(redirect_data + 1024 + 148, ' ', 8);
    unsigned checksum = 0;
    for (unsigned i = 1024; i < 1536; ++i) checksum += (unsigned char)redirect_data[i];
    redirect_data[1024 + 154] = 0;
    for (int i = 153; i >= 148; --i) { redirect_data[1024 + i] = '0' + (checksum & 7); checksum >>= 3; }
    if (!command("archive extract /bundle.tar /backup apply=yes",1) || !strstr(output,"unsafe") || batch_creates) return 386;
    memcpy(redirect_data, valid_tar, sizeof(valid_tar));
    redirect_data[3072] = 'x';
    redirect_length = 3584;
    if (!command("archive inspect /bundle.tar",1)) return 387;
    redirect_length = 3072;
    redirect_data[3072] = 0;
    memset(batch_bytes,0,sizeof(batch_bytes));
    if (command("archive extract /bundle.tar /backup apply=yes",1) || batch_creates != 2 || batch_closed != 2 ||
        strcmp(batch_bytes[0],"first\nold\n") || strcmp(batch_bytes[1],"first\nnew\n")) return 384;
    redirect_exists = redirect_length = 0;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 385;

    if (dihos_script_load_text(&scratch,&shell,
        "stream range 1 to 100000 | stream distinct | stream batch 5 | stream flatten | stream count -> many\n",
        0,0) || dihos_script_step(&scratch,3) || !scratch.stream.active || !allocated[0]) return 388;
    dihos_script_cancel(&scratch);
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 389;
    if (dihos_script_load_text(&scratch,&shell,
        "stream range 1 to 4097 | stream distinct | stream count -> tooMany\n",0,0) ||
        run_until_blocked() >= 0 || !strstr(output,"4096")) return 390;
    if (dihos_script_load_text(&scratch,&shell,
        "stream range 1 to 5 | stream batch 2 | stream batch 2 | stream flatten | stream flatten | math sum -> result\n"
        "assert result == 15\nstream from [[1,2],[1,2],[2,3]] | stream distinct | stream inspect -> nested\n"
        "assert nested.lists == 2\n",0,0) || run_until_blocked() != 1) return 391;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 392;

    if (command("archive",1) || selected_mode != DIHOS_MODE_ARCHIVE || output[0] ||
        !dihos_shell_mode_complete(DIHOS_MODE_ARCHIVE,"ins",completion,sizeof(completion)) ||
        strcmp(completion,"inspect ")) return 393;
    dihos_shell_mode archive_mode = {.kind = DIHOS_MODE_ARCHIVE};
    if (dihos_shell_mode_execute(&shell,&archive_mode,"help") || !strstr(output,"open PATH") ||
        !dihos_shell_mode_execute(&shell,&archive_mode,"list") ||
        dihos_shell_mode_execute(&shell,&archive_mode,"create /bundle.tar.gz /pack") ||
        redirect_length >= 1024 || (unsigned char)redirect_data[0] != 31 ||
        (unsigned char)redirect_data[1] != 139) return 394;
    if (dihos_shell_mode_execute(&shell,&archive_mode,"open /bundle.tar.gz") ||
        strcmp(archive_mode.archive_path,"/bundle.tar.gz") ||
        dihos_shell_mode_execute(&shell,&archive_mode,"inspect") ||
        dihos_shell_mode_execute(&shell,&archive_mode,"list") ||
        command("archive list /bundle.tar.gz | rows values column=name",1) ||
        strcmp(output,"pack/\npack/empty/\npack/a.txt\n")) return 395;
    if (dihos_shell_mode_execute(&shell,&archive_mode,"extract /backup") || archive_folders) return 396;
    redirect_data[redirect_length - 8] ^= 1;
    if (!dihos_shell_mode_execute(&shell,&archive_mode,"extract /backup apply=yes") || archive_folders) return 397;
    redirect_data[redirect_length - 8] ^= 1;
    memset(batch_bytes,0,sizeof(batch_bytes));
    if (dihos_shell_mode_execute(&shell,&archive_mode,"extract /backup apply=yes") ||
        archive_folders != 2 || strcmp(batch_bytes[0],"first\nold\n") ||
        dihos_shell_mode_execute(&shell,&archive_mode,"close") || archive_mode.archive_path[0] ||
        dihos_shell_mode_execute(&shell,&archive_mode,"quit") != 1) return 398;
    dihos_shell_mode_close(&archive_mode);
    static char gzip_copy[1024];
    memcpy(gzip_copy,redirect_data,redirect_length);
    redirect_exists = redirect_length = 0;
    if (command("archive create /bundle.tar.gz /source.bin",1) ||
        command("archive inspect /bundle.tar.gz | rows values column=bytes",1) ||
        strcmp(output,"20480\n") || gzip_copy[0] != 31) return 399;
    redirect_exists = redirect_length = 0;
    for (unsigned j = 0; j < TEST_PAGE_SLOTS; ++j) if (allocated[j]) return 400;

    // SAC 2 expressions must be parsed before shell variable expansion.
    size = 0;
    output[0] = 0;
    if (!dihos_script_is_statement("const rate = 2") || !dihos_script_is_statement("total += 1") ||
        dihos_script_is_statement("files list kind=file") ||
        dihos_script_load_text(&scratch, &shell,
            "const rate: int = 2\nlet total = (5 + 3) * rate\nlet label: string = \"Total: ${total}\"\n"
            "let enabled: bool = true or missing\nif enabled and not (false and 1/0)\n"
            "system echo \"$label\" ${-2^2} ${2^3^2} ${17%5}\nend\n"
            "while total < 20\ntotal += rate\nend\n"
            "if false\nexit 12\nelse if total == 20\nsystem echo ${total/8}\nend\n", 0, 0) ||
        run_until_blocked() != 1 || !strstr(output, "Total: 16 -4 512 2\n2.5\n")) return 140;
    count = dihos_script_export_vars(&scratch, vars);
    char preview[128];
    if (dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "system echo ${total + rate}", preview, sizeof(preview)) ||
        strcmp(preview, "system echo 22")) return 141;
    if (dihos_script_load_text(&scratch, &shell, "rate = 3\n", vars, count) ||
        run_until_blocked() >= 0 || !strstr(output, "constant")) return 142;
    static const char *const invalid[][2] = {
        {"let x = apple", "undefined variable"}, {"let x = $x", "remove $"},
        {"if $x\nend", "remove $"}, {"let x: int = \"42\"", "type mismatch"},
        {"let x = 1 / 0", "division by zero"}, {"let x = (2 + 3", "expected )"},
        {"let x = 1 trailing", "unexpected text"}, {"let x = \"abc", "unterminated"},
        {"let x = ------------------------------------1", "nesting limit"},
        {"let x: int = 1\nx = 2.5", "type mismatch"}, {"let x = true or (1 + )", "expected expression"}
    };
    for (unsigned i = 0; i < sizeof(invalid) / sizeof(*invalid); ++i)
    {
        size = 0;
        output[0] = 0;
        if (dihos_script_load_text(&scratch, &shell, invalid[i][0], 0, 0) ||
            run_until_blocked() >= 0 || !strstr(output, invalid[i][1])) return 150 + i;
    }
    if (!dihos_script_is_statement("  let fruit = \"apple\"") ||
        !dihos_script_is_statement("for i from 1 to 3") ||
        !dihos_script_is_statement("fn say") || dihos_script_is_statement("files go /") ||
        dihos_script_is_statement("input-file check")) return 80;
    size = 0;
    output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
            "files go /fixture\nlet fruit = \"apple\"\nlet count = 1\nadd count 1\nsystem echo $fruit $count\n",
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
    if (command("math sum 2 5 -1", 1) || strcmp(output, "6\n") ||
        command("math average 2 3", 1) || strcmp(output, "2.5\n") ||
        command("math min 4 -2 7", 1) || strcmp(output, "-2\n") ||
        command("math max -8 -4 -7", 1) || strcmp(output, "-4\n")) return 87;
    if (command("files read /projects/data.txt | text field field=2 delim=space | math sum", 1) ||
        strcmp(output, "20\n") || command("system help math", 1) || !strstr(output, "math average"))
        return 88;
    if (dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "math sum $count 4", expanded, sizeof(expanded)) ||
        command(expanded, 1) || strcmp(output, "6\n") ||
        dihos_script_expand_prompt(&scratch, &shell, vars, count, 0,
            "files read /projects/data.txt | text match match=\"$fruit\"", expanded, sizeof(expanded)) ||
        command(expanded, 1) || strcmp(output, "apple 4\napple 4\n")) return 89;
    if (command("math count 4 2 4 7 3", 1) || strcmp(output, "5\n") ||
        command("math range -9223372036854775808 9223372036854775807", 1) ||
        strcmp(output, "18446744073709551615\n") ||
        command("math median 7 4 2 3 4", 1) || strcmp(output, "4\n") ||
        command("math median -3 2", 1) || strcmp(output, "-0.5\n") ||
        command("math median -1 2", 1) || strcmp(output, "0.5\n") ||
        command("math median 9223372036854775806 9223372036854775807", 1) ||
        strcmp(output, "9223372036854775806.5\n")) return 90;
    if (command("math variance 4 2 4 7 3", 1) || strcmp(output, "2.8\n") ||
        command("math stddev 4 2 4 7 3", 1) || strcmp(output, "1.673\n") ||
        command("math variance 9223372036854775806 9223372036854775807", 1) ||
        strcmp(output, "0.25\n") ||
        command("files read /projects/data.txt | text field field=2 delim=space | math summary", 1) ||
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
    if (command("tables show inventory | rows select columns=name,bytes | rows json", 1) ||
        strcmp(output, "[{\"Name\":\"small report.txt\",\"Bytes\":7},{\"Name\":\"Data\",\"Bytes\":\"-\"},"
                       "{\"Name\":\"large report.txt\",\"Bytes\":20480}]\n")) return 277;
    if (command("files list /fixture | rows where name=missing | rows json", 1) || strcmp(output, "[]\n") ||
        command("^ rows json", 1) || !strstr(output, "\"Name\":\"large, \\\"quoted\\\".txt\"") ||
        command("^29 rows json", 1) ||
        strcmp(output, "[{\"id\":\"007\",\"value\":\"path\\\\file\\u000a\\u0009\\\"done\\\"\"}]\n") ||
        !command("^30 rows json", 1) || output[0] == '[' || !command("^^ rows json", 1)) return 278;
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "tables show inventory | rows json -> data\nsystem echo $data\n", 0, 0) ||
        run_until_blocked() != 1 || strncmp(output, "[{\"Type\"", 8)) return 279;
    if (!dihos_shell_mode_complete(DIHOS_MODE_DATA, "js", completion, sizeof(completion)) ||
        strcmp(completion, "json ") || command("system help rows json", 1) || !strstr(output,"JSON")) return 280;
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

    if (dihos_script_load_text(&scratch, &shell,
        "include \"./libs/helpers.sac\" as helpers\nassert helpers:double(7) + 1 == 15\n", 0, 0) ||
        run_until_blocked() != 1) return 201;
    const char *import = "include \"./libs/helpers.sac\" as helpers\n";
    size = 0; output[0] = 0;
    if (dihos_script_load_text(&scratch, &shell,
        "include \"./libs/helpers.sac\" as helpers\ninclude \"./libs/helpers.sac\" as helpers\n"
        "fn finish value\nreturn \"wrong\"\nend\nhelpers:double 7 -> answer\nsystem echo $answer\n",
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

#ifdef SAC_BENCH
unsigned sac_runner_bytes(void) { return sizeof(scratch); }
int sac_bench(unsigned workload)
{
    static const char *const cases[] = {
        "assert 2 + 2 == 4",
        "let i = 0\nlet t = 0\nwhile i < 3000\ni += 1\nif i <= 1500\nt += 1\nelse\nt += 2\nend\nend\nassert t == 4500",
        "fn twiceBench(x: int) -> int\nreturn x * 2\nend\nlet i = 0\nlet t = 0\nwhile i < 500\ni += 1\nt += twiceBench(i)\nend\nassert t == 250500",
        "stream range 1 to 10000 | math sum -> n\nassert n == 50005000",
        DEVICE_BENCH, SAC_EXAMPLE
    };
    if (workload >= sizeof(cases)/sizeof(*cases)) return -1;
    dihos_shell_io io = {.print = print_line, .print_inline = append, .error = error, .warn = print_line};
    size = 0;
    output[0] = 0;
    dihos_shell_session_init(&shell, &io);
    if (dihos_script_load_text(&scratch, &shell, cases[workload], 0, 0)) return -2;
    for (unsigned i = 0; i < 4096; ++i)
    {
        int rc = dihos_script_step(&scratch, DIHOS_SCRIPT_STEP_BUDGET);
        if (!rc) continue;
        if (rc != 1 || scratch.exit_status) return (int)scratch.pc + 1;
        if (workload == 4 && !strstr(output, "SAC Bench v1 PASS")) return -3;
        return 0;
    }
    return -4;
}
#endif

#ifdef SAC_EXAMPLES
const char *example_output(void) { return output; }

static int example_gui(void *user, uint32_t op, const dihos_script_gui_request *req, uint32_t *result)
{
    unsigned *state = user;
    if (op == DIHOS_GUI_WAIT)
    {
        unsigned i = state[1]++;
        if (i > 3) return -1;
        *result = i < 2 ? state[2] : i == 2 ? state[3] : 0;
    }
    else if (op == DIHOS_GUI_SET) print_line(req->text, 0);
    else if (op == DIHOS_GUI_BUTTON)
    {
        *result = ++state[0];
        state[!strcmp(req->text, "Reset") ? 3 : 2] = *result;
    }
    else if (op == DIHOS_GUI_WINDOW || op == DIHOS_GUI_LABEL ||
             op == DIHOS_GUI_CIRCLE || op == DIHOS_GUI_DEFINE_STYLE) *result = ++state[0];
    return 1;
}

int sac_examples(unsigned index)
{
    const char *const expected[] = {"Units: 20", "Sample total: 480", "95 F",
        "Total ascent: 210 m", "Blue leads by 2", "Signal 3 of 3"};
    if (index >= sizeof(expected)/sizeof(*expected)) return -1;
    size = 0;
    output[0] = 0;
    dihos_shell_io io = {.print = print_line, .print_inline = append, .error = error,
        .warn = print_line, .table = table, .mode = select_mode};
    dihos_shell_session_init(&shell, &io);
    const char *path = libraries[index].path;
    if (dihos_script_load_file(&scratch, &shell, path, path+2)) return -2;
    unsigned state[4] = {0};
    scratch.gui = example_gui;
    scratch.gui_user = state;
    const char *const commands[] = {"blue 3", "gold", "show", "reset", "quit"};
    unsigned next = 0;
    for (unsigned i = 0; i < 4096; ++i)
    {
        int rc = dihos_script_step(&scratch, 64);
        if (scratch.waiting_input)
        {
            if (index != 4 || next >= 5 || dihos_script_submit_input(&scratch, commands[next++])) return -3;
        }
        if (rc < 0 || scratch.exit_status) return (int)scratch.pc + 1;
        if (rc > 0) return strstr(output, expected[index]) ? 0 : -4;
    }
    return -5;
}
#endif
