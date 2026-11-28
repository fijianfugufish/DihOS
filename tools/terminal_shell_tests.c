#include "shell/dihos_shell.h"
#include "kwrappers/string.h"
#include "kwrappers/kfile.h"

const void *k_bootinfo_ptr;
static dihos_shell_session shell;
static dihos_script_runner scratch;
static dihos_script_var vars[DIHOS_SCRIPT_MAX_VARS];
static char output[16384];
static unsigned size, launches, colors, tables, errors;
static uint32_t fg_seen, bg_seen;
static char program[128], argument[128];


static unsigned rows_read, selected_mode;
static int output_open, temporary_exists, published;
static int fail_write;
static uint32_t bytes_written;
static char committed_path[64], temporary_path[96];
static uint64_t row_memory[3][512u * 512u];
static int allocated[3];
static uint32_t opened_selector, paged;
static char redirect_data[128];
static int redirect_exists, redirect_open;
static uint32_t redirect_length;

void *pmem_alloc_pages(uint64_t pages)
{
    if (pages <= 512u)
        for (unsigned i = 0; i < 3; ++i)
            if (!allocated[i]) { allocated[i] = 1; return row_memory[i]; }
    return 0;
}

void pmem_free_pages(void *p, uint64_t pages)
{
    (void)pages;
    for (unsigned i = 0; i < 3; ++i)
        if (p == row_memory[i]) allocated[i] = 0;
}

int kdir_open(KDir *dir, const char *path)
{
    (void)dir;
    rows_read = 0;
    return strcmp(path, "0:/fixture");
}

int kdir_next(KDir *dir, kdirent *out)
{
    (void)dir;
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

static const char fixture_text[][15] = {
    "first\nold\n", "first\nnew\n", {0, 'a'}, {0, 'b'}
};

int kfile_open(KFile *file, const char *path, uint32_t flags)
{
    (void)flags;
    static const char *paths[] = {"0:/source.bin", "0:/a.txt", "0:/b.txt", "0:/a.bin", "0:/b.bin"};
    for (unsigned i = 0; i < sizeof(paths) / sizeof(paths[0]); ++i)
    if (!strcmp(path, paths[i]))
    {
        file->fil.fptr = 0;
        file->fil.obj.sclust = i;
        file->fil.obj.objsize = !i ? 20480u : i <= 2 ? strlen(fixture_text[i - 1u]) : 2u;
        return 0;
    }
    return -1;
}

uint64_t kfile_size(KFile *file) { return file->fil.obj.objsize; }
void kfile_close(KFile *file) { (void)file; }

int kfile_read(KFile *file, void *data, uint32_t size, uint32_t *read)
{
    if (size > kfile_size(file) - file->fil.fptr) return -1;
    const unsigned i = file->fil.obj.sclust;
    if (!i) memset(data, 'A', size);
    else memcpy(data, fixture_text[i - 1u] + file->fil.fptr, size);
    file->fil.fptr += size;
    *read = size;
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

FRESULT f_open(FIL *file, const TCHAR *path, BYTE mode)
{
    if (strcmp(path, "0:/report out.txt") == 0)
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
    if (redirect_open) { redirect_open = 0; return FR_OK; }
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

int terminal_shell_checks(void)
{
    dihos_shell_io io = {0};
    io.print = print_line;
    io.print_inline = append;
    io.warn = print_line;
    io.error = error;
    io.success = print_line;
    io.foreground = foreground;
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
    if (command("sac", 1) || launches != 3 || program[0]) return 6;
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
    return 0;
}
