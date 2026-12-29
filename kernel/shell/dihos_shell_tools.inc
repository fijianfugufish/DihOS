/* Directory rows and cooperative shell jobs. Included by dihos_shell.c. */
#define DIHOS_ROWS_MAX 512u
#define DIHOS_JOBS_MAX 8u

struct dihos_row_set
{
    uint32_t count;
    kdirent entries[DIHOS_ROWS_MAX];
};

static dihos_row_set *dihos_rows_allocate(void)
{
    dihos_row_set *rows = (dihos_row_set *)pmem_alloc_pages((sizeof(*rows) + 4095u) / 4096u);
    if (rows) rows->count = 0u;
    return rows;
}

static void dihos_rows_free(dihos_row_set *rows)
{
    if (rows) pmem_free_pages(rows, (sizeof(*rows) + 4095u) / 4096u);
}

static int dihos_load_rows(dihos_row_set *rows, const char *path)
{
    KDir dir;
    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    if (dihos_resolve_raw_path(path, friendly, raw) || kdir_open(&dir, raw))
    {
        terminal_error("could not open the directory");
        return -1;
    }
    int result;
    kdirent extra;
    while ((result = kdir_next(&dir, rows->count < DIHOS_ROWS_MAX ?
                                   &rows->entries[rows->count] : &extra)) > 0)
    {
        if (rows->count == DIHOS_ROWS_MAX)
        {
            kdir_close(&dir);
            terminal_error("directory exceeds the 512-row limit");
            return -1;
        }
        ++rows->count;
    }
    kdir_close(&dir);
    if (result < 0) terminal_error("directory read failed");
    return result < 0 ? -1 : 0;
}

static void dihos_show_rows(const dihos_row_set *rows)
{
    static const dihos_table_column columns[] = {
        {"Type", 6u, 0u}, {"Bytes", 10u, 1u}, {"Name", 0u, 0u}
    };
    dihos_table_row(columns, 3u, 0);
    for (uint32_t i = 0u; i < rows->count; ++i)
    {
        const kdirent *entry = &rows->entries[i];
        char size[16];
        dihos_u64_to_dec(entry->size, size, sizeof(size));
        const char *values[] = {entry->is_dir ? "Dir" : "File", entry->is_dir ? "-" : size, entry->name};
        dihos_table_row(columns, 3u, values);
    }
}

static int dihos_compare_row(const kdirent *left, const kdirent *right, const char *field)
{
    if (strcmp(field, "bytes") == 0)
        return (left->size > right->size) - (left->size < right->size);
    if (strcmp(field, "kind") == 0)
        return (int)left->is_dir - (int)right->is_dir;
    return strcmp(left->name, right->name);
}

static int dihos_row_options(const dihos_shell_stage *stage, const char *const *allowed, uint32_t count)
{
    if (stage->positional_count)
        return 0;
    for (uint32_t i = 0u; i < stage->named_count; ++i)
    {
        uint32_t j = 0u;
        while (j < count && strcmp(stage->named[i].key, allowed[j])) ++j;
        if (j == count)
            return 0;
    }
    return 1;
}

static int dihos_directory_transform(dihos_shell_stage *stage);

static int dihos_cmd_rows(dihos_shell_stage *stage)
{
    dihos_row_set *rows = stage->rows;
    if (!rows)
    {
        terminal_error("this command needs directory rows from files list");
        return -1;
    }
    if (!strcmp(stage->name, "rows compute") || !strcmp(stage->name, "rows schema") ||
        !strcmp(stage->name, "rows transpose") || !strcmp(stage->name, "rows rename") || !strcmp(stage->name, "rows join") ||
        !strcmp(stage->name, "rows filter") || !strcmp(stage->name, "rows distinct") ||
        !strcmp(stage->name, "rows group") || !strcmp(stage->name, "rows aggregate") ||
        !strcmp(stage->name, "rows select") || !strcmp(stage->name, "rows csv") || !strcmp(stage->name, "rows json") ||
        !strcmp(stage->name, "rows values"))
        return dihos_directory_transform(stage);
    if (strcmp(stage->name, "rows where") == 0)
    {
        static const char *const options[] = {"name", "kind", "min", "max"};
        const char *name = dihos_stage_named(stage, "name");
        const char *kind = dihos_stage_named(stage, "kind");
        const char *min = dihos_stage_named(stage, "min");
        const char *max = dihos_stage_named(stage, "max");
        uint32_t minimum = 0u, maximum = UINT32_MAX;
        if (!dihos_row_options(stage, options, 4u) ||
            (kind && strcmp(kind, "file") && strcmp(kind, "dir")) ||
            (min && dihos_parse_u32(min, &minimum)) ||
            (max && dihos_parse_u32(max, &maximum)) || minimum > maximum)
            goto usage;

        uint32_t keep = 0u;
        for (uint32_t i = 0u; i < rows->count; ++i)
        {
            const kdirent *entry = &rows->entries[i];
            if ((name && !dihos_strstr_ci(entry->name, name)) ||
                (kind && entry->is_dir != (strcmp(kind, "dir") == 0)) ||
                ((min || max) && (entry->is_dir || entry->size < minimum || entry->size > maximum)))
                continue;
            rows->entries[keep++] = *entry;
        }
        rows->count = keep;
    }
    else if (strcmp(stage->name, "rows sort") == 0)
    {
        static const char *const options[] = {"by", "order"};
        const char *field = dihos_stage_named(stage, "by");
        const char *order = dihos_stage_named(stage, "order");
        if (!dihos_row_options(stage, options, 2u) || !field ||
            (strcmp(field, "name") && strcmp(field, "kind") && strcmp(field, "bytes")) ||
            (order && strcmp(order, "asc") && strcmp(order, "desc")))
            goto usage;

        const int descending = order && strcmp(order, "desc") == 0;
        for (uint32_t i = 1u; i < rows->count; ++i)
        {
            const kdirent value = rows->entries[i];
            uint32_t j = i;
            while (j > 0u)
            {
                const int comparison = dihos_compare_row(&rows->entries[j - 1u], &value, field);
                if (descending ? comparison >= 0 : comparison <= 0) break;
                rows->entries[j] = rows->entries[j - 1u];
                --j;
            }
            rows->entries[j] = value;
        }
    }
    else if (strcmp(stage->name, "rows take") == 0)
    {
        static const char *const options[] = {"count"};
        uint32_t count;
        if (!dihos_row_options(stage, options, 1u) || dihos_parse_u32(dihos_stage_named(stage, "count"), &count))
            goto usage;
        if (count < rows->count) rows->count = count;
    }
    else
    {
        if (!dihos_row_options(stage, 0, 0))
            goto usage;
        for (uint32_t i = 0; i < rows->count; ++i)
            terminal_print(rows->entries[i].name);
        return 0;
    }

    if (!stage->capture_only || stage->replay_out)
        dihos_show_rows(rows);
    return 0;
usage:
    dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
    return -1;
}

static int dihos_cmd_tool_mode(dihos_shell_stage *stage)
{
    if (!stage->session->interactive || stage->capture_only || stage->has_stdin ||
        !stage->session->io.mode)
    {
        terminal_error("this command needs a standalone interactive terminal");
        return -1;
    }
    const uint32_t mode = !strcmp(stage->name, "files pick") ? DIHOS_MODE_PICK_FILES :
                          dihos_prompt_kind(stage->name);
    const uint32_t limit = mode == DIHOS_MODE_PICK_FILES ? 1u : 0u;
    if (stage->positional_count > limit || stage->named_count)
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    return stage->session->io.mode(mode, stage->positional_count ? stage->positional[0] : 0,
                                   stage->session->io.user);
}

typedef struct dihos_copy_job
{
    uint32_t id, state;
    uint64_t copied, total, owner;
    KFile input;
    FIL output;
    char destination[DIHOS_SHELL_PATH_CAP];
    char temporary[DIHOS_SHELL_PATH_CAP];
    uint8_t partial_left;
} dihos_copy_job;

static dihos_copy_job G_copy_jobs[DIHOS_JOBS_MAX];
static uint32_t G_copy_id, G_copy_turn;
static uint8_t G_copy_updating;

static dihos_copy_job *dihos_job_by_id(uint32_t id);
/* A zero owner denotes a detached job. Never retain a Terminal pointer. */
static uint64_t dihos_job_owner(dihos_shell_session *session)
{
    static uint64_t next;
    if (!session->job_owner) session->job_owner = ++next;
    return session->job_owner;
}

static const char *dihos_job_location(uint64_t owner)
{
    return !owner ? "detached" : owner == dihos_current_shell()->job_owner ? "here" : "other";
}

static int dihos_copy_active(uint32_t state)
{
    return state == DIHOS_JOB_COPYING || state == DIHOS_JOB_PAUSED;
}

#include "dihos_shell_script_jobs.inc"

static dihos_copy_job *dihos_job_by_id(uint32_t id)
{
    if (id)
        for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
            if (G_copy_jobs[i].id == id) return &G_copy_jobs[i];
    return 0;
}

static void dihos_finish_copy(dihos_copy_job *job, uint32_t state)
{
    kfile_close(&job->input);
    if (f_close(&job->output) != FR_OK && state == DIHOS_JOB_DONE)
        state = DIHOS_JOB_FAILED;
    if (state == DIHOS_JOB_DONE && kfile_rename(job->temporary, job->destination))
        state = DIHOS_JOB_FAILED;
    if (state != DIHOS_JOB_DONE && kfile_unlink(job->temporary))
        job->partial_left = 1u;
    job->state = state;
}

static void dihos_forget_script_job(uint32_t slot)
{
    dihos_script_job *job = G_script_jobs[slot];
    G_script_jobs[slot] = 0;
    dihos_cancel_script_job(job);
    pmem_free_pages(job, job->pages);
}

void dihos_shell_jobs_close(dihos_shell_session *session)
{
    if (!session || !session->job_owner) return;
    const uint64_t owner = session->job_owner;
    session->job_owner = 0;
    for (uint32_t i = 0; i < DIHOS_JOBS_MAX; ++i)
    {
        dihos_copy_job *job = &G_copy_jobs[i];
        if (job->owner != owner) continue;
        if (dihos_copy_active(job->state)) dihos_finish_copy(job, DIHOS_JOB_CANCELLED);
        memset(job, 0, sizeof(*job));
    }
    for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
        if (G_script_jobs[i] && G_script_jobs[i]->owner == owner) dihos_forget_script_job(i);
}

void dihos_shell_jobs_update(void)
{
    static uint8_t buffer[16u * 1024u];
    if (G_copy_updating)
        return;
    G_copy_updating = 1u;
    for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
    {
        dihos_copy_job *job = &G_copy_jobs[G_copy_turn++ % DIHOS_JOBS_MAX];
        if (job->state != DIHOS_JOB_COPYING)
            continue;
        if (job->copied == job->total)
        {
            dihos_finish_copy(job, DIHOS_JOB_DONE);
            break;
        }
        const uint64_t remaining = job->total - job->copied;
        const uint32_t count = remaining < sizeof(buffer) ? (uint32_t)remaining : sizeof(buffer);
        uint32_t read = 0;
        UINT written = 0;
        if (kfile_read(&job->input, buffer, count, &read) || read != count ||
            f_write(&job->output, buffer, count, &written) != FR_OK || written != count)
            dihos_finish_copy(job, DIHOS_JOB_FAILED);
        else
            job->copied += count;
        break;
    }
    dihos_script_jobs_step();
    G_copy_updating = 0u;
}

uint32_t dihos_shell_jobs_snapshot(dihos_job_info *out, uint32_t capacity)
{
    uint32_t count = 0u;
    if (!out) return 0u;
    for (uint32_t i = 0u; i < DIHOS_JOBS_MAX && count < capacity; ++i)
    {
        const dihos_copy_job *job = &G_copy_jobs[i];
        if (!job->id) continue;
        out[count].id = job->id;
        out[count].state = job->state;
        out[count].copied = job->copied;
        out[count].total = job->total;
        const char *name = dihos_path_basename(job->destination);
        dihos_copy_trunc(out[count].destination, sizeof(out[count].destination), name);
        ++count;
    }
    for (uint32_t i = 0u; i < DIHOS_SCRIPT_JOBS_MAX && count < capacity; ++i)
    {
        const dihos_script_job *job = G_script_jobs[i];
        if (!job) continue;
        memset(&out[count], 0, sizeof(out[count]));
        out[count].id = job->id;
        out[count].state = job->state;
        dihos_copy_trunc(out[count++].destination, sizeof(out[0].destination), job->name);
    }
    return count;
}

static int dihos_start_copy(const char *source, const char *destination, int override)
{
    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    dihos_copy_job *job = 0;
    for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
        if (!G_copy_jobs[i].state) { job = &G_copy_jobs[i]; break; }
    if (!job)
    {
        terminal_error("job list is full; use clear to remove finished jobs");
        return -1;
    }

    FILINFO info;
    if (!kfile_storage_writable() || dihos_resolve_raw_path(destination, friendly, job->destination) ||
        f_stat(job->destination, &info) != FR_NO_FILE)
    {
        terminal_error("copy needs a new destination file on writable storage");
        return -1;
    }
    if (dihos_check_write_path(friendly, override, 0)) return -1;
    for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
    {
        const dihos_copy_job *other = &G_copy_jobs[i];
        if (dihos_copy_active(other->state) &&
            strlen(other->destination) == strlen(job->destination) &&
            dihos_strstr_ci(other->destination, job->destination))
        {
            terminal_error("an active copy already uses that destination");
            return -1;
        }
    }
    if (dihos_resolve_raw_path(source, friendly, raw) || kfile_open(&job->input, raw, KFILE_READ))
    {
        terminal_error("could not open the source file");
        return -1;
    }

    uint32_t prefix = 0u;
    for (uint32_t i = 0u; job->destination[i]; ++i)
        if (job->destination[i] == '/') prefix = i + 1u;
    memcpy(job->temporary, job->destination, prefix);
    for (uint32_t i = 0u; i < 16u; ++i)
    {
        char number[16];
        do { ++G_copy_id; } while (!G_copy_id || dihos_job_by_id(G_copy_id) || dihos_script_job_by_id(G_copy_id));
        dihos_u64_to_dec(G_copy_id, number, sizeof(number));
        ksb path;
        ksb_init(&path, job->temporary + prefix, sizeof(job->temporary) - prefix);
        ksb_puts(&path, "_dihos-copy-");
        ksb_puts(&path, number);
        ksb_puts(&path, ".tmp");
        if (path.overflow) break;
        const FRESULT result = f_open(&job->output, job->temporary, FA_WRITE | FA_CREATE_NEW);
        if (result == FR_EXIST) continue;
        if (result != FR_OK) break;
        job->owner = dihos_job_owner(dihos_current_shell());
        job->id = G_copy_id;
        job->state = DIHOS_JOB_COPYING;
        job->total = kfile_size(&job->input);
        terminal_print_inline("Started copy job ");
        terminal_print(number);
        return 0;
    }

    kfile_close(&job->input);
    terminal_error("could not create a temporary copy beside the destination");
    return -1;
}

static const char *dihos_job_state(uint32_t state)
{
    switch (state)
    {
    case DIHOS_JOB_COPYING: return "copying";
    case DIHOS_JOB_PAUSED: return "paused";
    case DIHOS_JOB_DONE: return "done";
    case DIHOS_JOB_FAILED: return "failed";
    default: return "cancelled";
    }
}

static void dihos_show_job(const dihos_copy_job *job, int header)
{
    static const dihos_table_column columns[] = {
        {"ID", 5u, 1u}, {"Owner", 8u, 0u}, {"State", 9u, 0u}, {"Copied", 10u, 1u},
        {"Total", 10u, 1u}, {"Destination", 0u, 0u}
    };
    if (header) dihos_table_row(columns, 6u, 0);
    char id[16], copied[24], total[24];
    dihos_u64_to_dec(job->id, id, sizeof(id));
    dihos_u64_to_dec(job->copied, copied, sizeof(copied));
    dihos_u64_to_dec(job->total, total, sizeof(total));
    const char *values[] = {id, dihos_job_location(job->owner), dihos_job_state(job->state), copied, total, job->destination};
    dihos_table_row(columns, 6u, values);
    if (job->partial_left)
        dihos_print_label_value("Partial file: ", job->temporary);
}

static void dihos_end_job_control(dihos_shell_mode *mode)
{
    mode->job_control = DIHOS_JOB_OBSERVE;
    mode->watched_job = mode->attached_job = 0;
    mode->next_report_ms = 0;
}

static int dihos_jobs_command(dihos_shell_mode *mode, const char **words, int count)
{
    const char *command = words[0];
    if (count == 1 && strcmp(command, "help") == 0)
    {
        static const char *const entries[][2] = {
            {"copy <source> <target> [unsafe=yes]", "Start a background copy to a new file."},
            {"list / status <id>", "Show jobs or inspect one job."},
            {"info <id>", "Show progress and SAC execution details."},
            {"restart <id>", "Rerun a finished script or pipeline with its original inputs."},
            {"watch <id> / unwatch", "Start or stop progress reports."},
            {"foreground <id>", "Resume and follow a job, including script questions."},
            {"background <id>", "Resume a paused job without taking the prompt."},
            {"wait <id>", "Wait quietly until finished, paused or awaiting input."},
            {"background / :background", "Leave foreground or wait. Use :background at input."},
            {"Ctrl+C", "Cancel foreground work or leave a quiet wait."},
            {"cancel <id>", "Cancel a copy or SAC script."},
            {"output <id>", "Show recent SAC job output."},
            {"reply <id> [text]", "Resume a SAC job waiting for input."},
            {"pause <id> / resume <id>", "Suspend or continue a running job."},
            {"detach <id>", "Keep a job after this terminal closes."},
            {"attach <id>", "Claim a detached job or answer a waiting script."},
            {"clear", "Remove finished entries."},
            {"tables list / show / schema / drop", "Manage saved tables in this terminal."},
            {"lists show / drop NAME", "Read or remove a SAC list."},
            {"quit", "Return to the main shell."}
        };
        dihos_help_table("Command", entries, sizeof(entries) / sizeof(entries[0]));
        return 0;
    }
    if ((count == 3 || (count == 4 && !strncmp(words[3], "unsafe=", 7u))) && !strcmp(command, "copy"))
        return dihos_start_copy(words[1], words[2], count == 4 && dihos_is_yes(words[3] + 7u));
    if (count == 1 && strcmp(command, "list") == 0)
    {
        int seen = 0;
        for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
            if (G_copy_jobs[i].id) dihos_show_job(&G_copy_jobs[i], !seen++);
        int scripts = 0;
        for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
            if (G_script_jobs[i]) dihos_show_script_job(G_script_jobs[i], !scripts++);
        if (!seen && !scripts) terminal_print("No jobs yet.");
        return 0;
    }
    if (count == 1 && strcmp(command, "clear") == 0)
    {
        for (uint32_t i = 0u; i < DIHOS_JOBS_MAX; ++i)
            if (!dihos_copy_active(G_copy_jobs[i].state) &&
                (!G_copy_jobs[i].owner || G_copy_jobs[i].owner == dihos_current_shell()->job_owner))
                memset(&G_copy_jobs[i], 0, sizeof(G_copy_jobs[i]));
        for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
        {
            dihos_script_job *job = G_script_jobs[i];
            if (job && !job->runtime && (!job->owner || job->owner == dihos_current_shell()->job_owner))
                dihos_forget_script_job(i);
        }
        return 0;
    }
    if (count == 1 && strcmp(command, "unwatch") == 0)
    {
        mode->watched_job = 0u;
        return 0;
    }

    uint32_t id;
    if (count >= 2 && !dihos_parse_u32(words[1], &id))
    {
        dihos_script_job *script = dihos_script_job_by_id(id);
        dihos_copy_job *copy = dihos_job_by_id(id);
        if (!copy && !script) { terminal_error("No such job. Use list to see job IDs."); return -1; }
        uint64_t *owner = script ? &script->owner : &copy->owner;
        uint32_t *state = script ? &script->state : &copy->state;
        const uint32_t running = script ? DIHOS_JOB_RUNNING : DIHOS_JOB_COPYING;
        const int active = script ? script->runtime != 0 : dihos_copy_active(*state);
        if (*owner && *owner != dihos_current_shell()->job_owner &&
            strcmp(command, "info") && strcmp(command, "status") && strcmp(command, "watch") && strcmp(command, "output"))
        {
            terminal_error("Detach the job in its original terminal first.");
            return -1;
        }
        if (count == 2 && (!strcmp(command, "pause") || !strcmp(command, "resume") || !strcmp(command, "background") ||
                           !strcmp(command, "attach") || !strcmp(command, "detach")))
        {
            if (!active) { terminal_error("This job has finished."); return -1; }
            if (!strcmp(command, "pause"))
            {
                if (*state != running) { terminal_error("Only running jobs can pause."); return -1; }
                *state = DIHOS_JOB_PAUSED;
            }
            else if (!strcmp(command, "resume") || !strcmp(command, "background"))
            {
                if (*state != DIHOS_JOB_PAUSED) { terminal_error("This job is not paused."); return -1; }
                *state = running;
            }
            else if (!strcmp(command, "detach")) *owner = 0;
            else
            {
                *owner = dihos_job_owner(dihos_current_shell());
                if (*state == DIHOS_JOB_INPUT) return dihos_script_job_command(mode, script, words, count);
            }
            if (script) dihos_show_script_job(script, 1);
            else dihos_show_job(copy, 1);
            return 0;
        }
        if (count == 2 && (!strcmp(command, "foreground") || !strcmp(command, "wait")))
        {
            const int foreground = !strcmp(command, "foreground");
            if (foreground && active)
            {
                *owner = dihos_job_owner(dihos_current_shell());
                if (*state == DIHOS_JOB_PAUSED) *state = running;
            }
            dihos_end_job_control(mode);
            mode->job_control = foreground ? DIHOS_JOB_FOREGROUND : DIHOS_JOB_WAIT;
            mode->watched_job = id;
            mode->watched_state = 0;
            mode->watched_output = script ? script->written - script->length : 0;
            dihos_shell_mode_update(dihos_current_shell(), mode);
            return 0;
        }
        if (script) return dihos_script_job_command(mode, script, words, count);
    }
    if (count == 2 && !dihos_parse_u32(words[1], &id))
    {
        dihos_copy_job *job = dihos_job_by_id(id);
        if (!job)
        {
            terminal_error("no such job; use list to see job IDs");
            return -1;
        }
        if (strcmp(command, "cancel") == 0)
        {
            if (dihos_copy_active(job->state))
                dihos_finish_copy(job, DIHOS_JOB_CANCELLED);
            dihos_show_job(job, 1);
            return 0;
        }
        if (!strcmp(command, "info") || !strcmp(command, "watch") || !strcmp(command, "status"))
        {
            dihos_show_job(job, 1);
            if (strcmp(command, "watch") == 0)
            {
                mode->watched_job = dihos_copy_active(job->state) ? id : 0u;
                mode->next_report_ms = dihos_time_monotonic_ms() + 1000u;
            }
            return 0;
        }
    }
    terminal_error("unknown jobs command or arguments; use help");
    return -1;
}

static int dihos_save_mode_table(dihos_shell_stage *stage);

static int dihos_mode_collection_available(uint32_t kind, const dihos_shell_command *command)
{
    if (kind != DIHOS_MODE_DATA && kind != DIHOS_MODE_JOBS) return 0;
    if (command->handler == dihos_cmd_lists) return !command->accepts_stdin;
    if (command->handler == dihos_cmd_tables)
        return !command->accepts_stdin || (kind == DIHOS_MODE_DATA && !strcmp(command->name, "tables collect"));
    return 0;
}

static int dihos_mode_collection_command(dihos_shell_mode *mode, const char **words, int count,
                                         int *result)
{
    char name[128];
    if (count < 2 || !dihos_command_name(words[0], words[1], name)) return 0;
    const dihos_shell_command *command = dihos_find_command(name);
    if (!command || !dihos_mode_collection_available(mode->kind, command)) return 0;

    dihos_shell_stage stage = {0};
    stage.session = dihos_current_shell();
    stage.name = command->name;
    if (count > 3)
    {
        dihos_error3("usage: ", command->usage, 0);
        *result = -1;
        return 1;
    }
    if (count == 3)
    {
        const char *name = words[2];
        if (!command->accepts_stdin && name[0] == '$' && name[1]) ++name;
        stage.positional[stage.positional_count++] = name;
    }
    if (command->accepts_stdin)
    {
        stage.rows = (dihos_row_set *)mode->rows;
        if (!stage.rows)
        {
            terminal_error("load a directory first");
            *result = -1;
        }
        else if (count != 3) *result = command->handler(&stage);
        else *result = dihos_save_mode_table(&stage);
    }
    else *result = command->handler(&stage);
    return 1;
}

static int dihos_data_command(dihos_shell_mode *mode, const char **words, int count)
{
    dihos_row_set *rows = (dihos_row_set *)mode->rows;
    const char *command = words[0];
    if (count == 1 && strcmp(command, "help") == 0)
    {
        static const char *const entries[][2] = {
            {"load [path]", "Load directory rows."},
            {"show", "Display the current rows."},
            {"where name=TEXT", "Filter rows by name, kind, or size."},
            {"sort by=bytes", "Sort by name, kind, or size."},
            {"take count=N", "Keep the first N rows."},
            {"group by=kind", "Count rows for each kind."},
            {"compute name=length expr=\"row.name.length\"", "Append a calculated value for each file."},
            {"schema / transpose", "Inspect columns or turn rows into columns."},
            {"rename from=bytes to=size", "Show a renamed column."},
            {"join table=tags on=name", "Match names against a saved table."},
            {"filter column=bytes op=ge value=1024", "Show rows with at least 1024 bytes."},
            {"distinct by=kind", "Show the first entry of each kind."},
            {"aggregate column=bytes by=kind", "Summarise numeric sizes for each kind."},
            {"select columns=name,bytes", "Display selected columns."},
            {"values column=NAME|row=N", "Display a column or row as text lines."},
            {"names / csv / json", "Display row names, CSV or a JSON array."},
            {"tables collect NAME", "Save the current working table."},
            {"tables list / show / schema / drop", "Manage saved tables in this terminal."},
            {"lists show / drop NAME", "Read or remove a SAC list."},
            {"quit", "Return to the main shell."}
        };
        dihos_help_table("Command", entries, sizeof(entries) / sizeof(entries[0]));
        return 0;
    }
    if (count <= 2 && strcmp(command, "load") == 0)
    {
        dihos_row_set *fresh = dihos_rows_allocate();
        if (!fresh)
        {
            terminal_error("could not allocate directory rows");
            return -1;
        }
        if (dihos_load_rows(fresh, count == 2 ? words[1] : G_shell.cwd))
        {
            dihos_rows_free(fresh);
            return -1;
        }
        dihos_rows_free(rows);
        mode->rows = fresh;
        dihos_show_rows(fresh);
        return 0;
    }
    if (!rows)
    {
        terminal_error("load a directory first; use help for commands");
        return -1;
    }
    if (count == 1 && strcmp(command, "show") == 0)
    {
        dihos_show_rows(rows);
        return 0;
    }

    char name[128];
    dihos_shell_stage stage = {0};
    if (!dihos_command_name("rows", command, name) || !dihos_find_command(name))
    {
        terminal_error("unknown data command or arguments; use help");
        return -1;
    }
    stage.session = dihos_current_shell();
    stage.name = name;
    stage.rows = rows;
    for (int i = 1; i < count; ++i)
    {
        char *equal = strchr(words[i], '=');
        if (!equal || equal == words[i]) return -1;
        *equal = 0;
        const char *value = equal + 1;
        if (!strcmp(command, "join") && !strcmp(words[i], "table") && *value == '$') ++value;
        if (dihos_stage_add_named(&stage, words[i], value)) return -1;
    }
    return dihos_cmd_rows(&stage);
}

static int dihos_complete_choices(const char *input, char *out, uint32_t cap,
                                  const char *const *choices, uint32_t count, char ending)
{
    const uint32_t length = (uint32_t)strlen(input);
    const char *first = 0;
    uint32_t shared = 0, matches = 0;
    if (!length) return 0;
    for (uint32_t i = 0; i < count; ++i)
    {
        const char *word = choices[i];
        if (strncmp(word, input, length)) continue;
        if (!matches)
        {
            first = word;
            shared = (uint32_t)strlen(first);
        }
        else
        {
            uint32_t j = length;
            while (j < shared && first[j] == word[j]) ++j;
            shared = j;
        }
        ++matches;
    }
    const int add_ending = matches == 1u && ending && first[shared - 1u] != '=';
    if (!matches || (shared == length && !add_ending) || shared + add_ending >= cap)
        return 0;
    memcpy(out, first, shared);
    if (add_ending) out[shared++] = ending;
    out[shared] = 0;
    return 1;
}

static int dihos_group_member(const char *group, const dihos_shell_command *cmd)
{
    unsigned n = (unsigned)strlen(group);
    return !strncmp(group, cmd->name, n) && cmd->name[n] == ' ' && !dihos_developer_command(cmd->name);
}

int dihos_shell_mode_complete(uint32_t kind, const char *input, char *out, uint32_t cap)
{
    static const char *const data[] = {"help", "load", "show", "where", "sort", "take", "select", "values",
                                       "names", "csv", "json", "group", "aggregate", "filter", "distinct", "rename", "join", "compute", "schema", "transpose", "quit", "lists", "tables"};
    static const char *const jobs[] = {"help", "copy", "list", "info", "restart", "status", "watch", "unwatch", "cancel",
                                       "foreground", "background", "wait", "pause", "resume", "detach", "clear", "output", "reply", "attach", "quit", "lists", "tables"};
    static const char *const sac[] = {
        "include", "async", "await", "export", "unexport", "switch", "case", "default", "try", "catch", "assert", "throw", "let", "const", "unset", "input", "if", "else", "end", "while", "for", "break",
        "continue", "fn", "shell", "command", "call", "return", "exit", "goto", "wait", "title",
        "list", "pick", "add", "sub", "mul", "div", "mod", "pow", "abs",
        "cmp", "eq", "neq", "lt", "lte", "gt", "gte", "and", "nand", "or",
        "nor", "xor", "not", "band", "bnand", "bor", "bnor", "bxor", "bnot",
        "shl", "shr", "rol", "ror", "rand", "seed"
    };
    if (!input || !out || !cap) return 0;
    const char *group = dihos_prompt_group(kind);
    if (group && !strncmp(input, "enter ", 6))
    {
        const char *choices[DIHOS_PROMPT_GROUP_COUNT];
        for (unsigned i = 0; i < DIHOS_PROMPT_GROUP_COUNT; ++i) choices[i] = G_prompt_groups[i].name;
        if (cap <= 6 || !dihos_complete_choices(input + 6, out + 6, cap - 6, choices, DIHOS_PROMPT_GROUP_COUNT, ' ')) return 0;
        memcpy(out, "enter ", 6);
        return 1;
    }
    if (group && !strncmp(input, "ent", 3) && strlen(input) <= 5 && !strncmp("enter", input, strlen(input)))
    {
        if (cap < 7) return 0;
        strcpy(out, "enter ");
        return 1;
    }
    if (kind == DIHOS_MODE_NETWORK || kind == DIHOS_MODE_PROCESS)
    {
        const char *choices[sizeof(G_commands) / sizeof(*G_commands) + 2] = {"help", "quit"};
        unsigned n = 2;
        for (unsigned i = 0; i < sizeof(G_commands) / sizeof(*G_commands); ++i)
            if (dihos_group_member(group, &G_commands[i])) choices[n++] = G_commands[i].name + strlen(group) + 1;
        if (!strncmp(input, "help ", 5))
        {
            if (cap <= 5 || !dihos_complete_choices(input + 5, out + 5, cap - 5, choices + 2, n - 2, ' ')) return 0;
            memcpy(out, "help ", 5);
            return 1;
        }
        return dihos_complete_choices(input, out, cap, choices, n, ' ');
    }
    if (kind == DIHOS_MODE_ARCHIVE)
    {
        static const char *const verbs[] = {"open", "create", "inspect", "list", "extract", "close", "help", "quit"};
        return dihos_complete_choices(input, out, cap, verbs, sizeof(verbs) / sizeof(*verbs), ' ');
    }
    if (kind == DIHOS_MODE_MATH)
    {
        static const char *const controls[] = {"help", "quit"};
        if (dihos_complete_choices(input, out, cap, controls, 2, ' ')) return 1;
        char prefix[96], match[96];
        ksb b;
        ksb_init(&b, prefix, sizeof(prefix));
        ksb_puts(&b, "math ");
        ksb_puts(&b, input);
        if (b.overflow || !dihos_shell_complete(prefix, match, sizeof(match)) ||
            strlen(match + 5) >= cap) return 0;
        dihos_copy_trunc(out, cap, match + 5);
        return 1;
    }
    if (kind == DIHOS_MODE_SAC)
    {
        if (!strchr(input, ' ') && !strchr(input, '\t') &&
            dihos_complete_choices(input, out, cap, sac, sizeof(sac) / sizeof(*sac), ' '))
            return 1;
        return dihos_shell_complete(input, out, cap);
    }
    if (kind != DIHOS_MODE_DATA && kind != DIHOS_MODE_JOBS) return 0;
    const char *space = input;
    while (*space && !dihos_is_space(*space)) ++space;
    if (!*space)
        return kind == DIHOS_MODE_DATA
            ? dihos_complete_choices(input, out, cap, data, sizeof(data) / sizeof(*data), ' ')
            : dihos_complete_choices(input, out, cap, jobs, sizeof(jobs) / sizeof(*jobs), ' ');

    const size_t group_length = (size_t)(space - input);
    if ((group_length == 5u && !strncmp(input, "lists", group_length)) ||
        (group_length == 6u && !strncmp(input, "tables", group_length)))
    {
        const char *action = space;
        while (dihos_is_space(*action)) ++action;
        const uint32_t prefix = (uint32_t)(action - input);
        if (prefix >= cap) return 0;
        const char *choices[sizeof(G_commands) / sizeof(*G_commands)];
        uint32_t count = 0;
        for (uint32_t i = 0; i < sizeof(G_commands) / sizeof(*G_commands); ++i)
        {
            const dihos_shell_command *command = &G_commands[i];
            if (dihos_mode_collection_available(kind, command) &&
                !strncmp(input, command->name, group_length) && command->name[group_length] == ' ')
                choices[count++] = command->name + group_length + 1u;
        }
        if (!dihos_complete_choices(action, out + prefix, cap - prefix, choices, count, ' ')) return 0;
        memcpy(out, input, prefix);
        return 1;
    }
    if (kind == DIHOS_MODE_JOBS) return 0;
    if (strchr(space, '"') || strchr(space, '\\')) return 0;
    const char *word = space;
    for (const char *p = space; *p; ++p)
        if (dihos_is_space(*p)) word = p + 1;
    const uint32_t prefix = (uint32_t)(word - input);
    if (prefix >= cap) return 0;
    static const char *const where[] = {"name=", "kind=", "kind=file", "kind=dir", "min=", "max="};
    static const char *const sort[] = {"by=", "by=name", "by=kind", "by=bytes", "order=", "order=asc", "order=desc"};
    static const char *const filter[] = {"column=", "value=", "op=eq", "op=ne", "op=contains",
                                         "op=lt", "op=le", "op=gt", "op=ge"};
    static const char *const keys[] = {"by=", "by=name", "by=kind", "by=bytes", "column="};
    static const char *const compute[] = {"name=", "expr="};
    static const char *const join[] = {"table=", "on=", "right=", "kind=inner", "kind=left"};
    static const char *const rename[] = {"from=", "to="};
    static const char *const take[] = {"count="};
    static const char *const select[] = {"columns="};
    static const char *const values[] = {"column=", "row="};
    const uint32_t command_length = (uint32_t)(space - input);
    int completed = 0;
    if (command_length == 5u && !strncmp(input, "where", 5u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, where, sizeof(where) / sizeof(*where), ' ');
    else if (command_length == 7u && !strncmp(input, "compute", 7u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, compute, 2, 0);
    else if (command_length == 4u && !strncmp(input, "join", 4u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, join, sizeof(join) / sizeof(*join), ' ');
    else if (command_length == 6u && !strncmp(input, "rename", 6u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, rename, sizeof(rename) / sizeof(*rename), 0);
    else if (command_length == 6u && !strncmp(input, "filter", 6u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, filter, sizeof(filter) / sizeof(*filter), ' ');
    else if ((command_length == 8u && !strncmp(input, "distinct", 8u)) ||
             (command_length == 5u && !strncmp(input, "group", 5u)) ||
             (command_length == 9u && !strncmp(input, "aggregate", 9u)))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, keys, command_length == 9u ? 5 : 4, ' ');
    else if (command_length == 4u && !strncmp(input, "sort", 4u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, sort, sizeof(sort) / sizeof(*sort), ' ');
    else if (command_length == 4u && !strncmp(input, "take", 4u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, take, sizeof(take) / sizeof(*take), 0);
    else if (command_length == 6u && !strncmp(input, "select", 6u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, select, sizeof(select) / sizeof(*select), 0);
    else if (command_length == 6u && !strncmp(input, "values", 6u))
        completed = dihos_complete_choices(word, out + prefix, cap - prefix, values, 2u, 0);
    if (completed) memcpy(out, input, prefix);
    return completed;
}

const char *dihos_mode_history_at(const dihos_mode_history *history, uint32_t index)
{
    return index < history->count ? history->entries[(history->start + index) % DIHOS_MODE_HISTORY_CAP] : 0;
}

int dihos_mode_history_append(dihos_mode_history *history, const char *line, int deduplicate)
{
    history->back = 0u;
    if (!line || strlen(line) >= DIHOS_MODE_HISTORY_LINE_CAP) return -1;
    const char *content = line;
    while (dihos_is_space(*content)) ++content;
    if (!*content) return -1;
    if (deduplicate && history->count && !strcmp(dihos_mode_history_at(history, history->count - 1u), line))
        return -1;
    if (history->count == DIHOS_MODE_HISTORY_CAP)
    {
        history->start = (history->start + 1u) % DIHOS_MODE_HISTORY_CAP;
        --history->count;
    }
    const uint32_t index = (history->start + history->count++) % DIHOS_MODE_HISTORY_CAP;
    dihos_copy_trunc(history->entries[index], DIHOS_MODE_HISTORY_LINE_CAP, line);
    return (int)index;
}

int dihos_mode_history_push(dihos_mode_history *history, const char *line)
{
    return dihos_mode_history_append(history, line, 1);
}

const char *dihos_mode_history_move(dihos_mode_history *history, int direction, const char *current)
{
    if (direction < 0)
    {
        if (!history->count) return 0;
        if (!history->back) dihos_copy_trunc(history->draft, sizeof(history->draft), current ? current : "");
        if (history->back < history->count) ++history->back;
    }
    else
    {
        if (!history->back) return 0;
        if (!--history->back) return history->draft;
    }
    return dihos_mode_history_at(history, history->count - history->back);
}

static int dihos_math_prompt(const char *line, const char **words, int count)
{
    if (count <= 0) return -1;
    dihos_shell_stage stage = {0};
    stage.session = dihos_current_shell();
    if (!strcmp(words[0], "help"))
    {
        if (count > 2) return -1;
        stage.positional[0] = "math";
        stage.positional_count = count;
        if (count == 2) stage.positional[1] = words[1];
        return dihos_cmd_sys_help(&stage);
    }
    char name[128];
    const dihos_shell_command *cmd = dihos_command_name("math", words[0], name) ? dihos_find_command(name) : 0;
    if (cmd && cmd->handler != dihos_cmd_tool_mode)
    {
        stage.name = cmd->name;
        for (int i = 1; i < count; ++i)
            if (dihos_stage_add_positional(&stage, words[i])) return -1;
        return cmd->handler(&stage);
    }
    stage.name = "math eval";
    stage.positional[0] = line;
    stage.positional_count = 1;
    return dihos_cmd_calculate(&stage);
}

static int dihos_archive_prompt(dihos_shell_mode *mode, const char **words, int count)
{
    static const char *const entries[][2] = {
        {"open PATH", "Inspect and select a .tar, .tar.gz or .tgz file."},
        {"list [PATH]", "Display entries in the selected archive or PATH."},
        {"inspect [PATH]", "Check the archive and display totals."},
        {"extract [PATH] FOLDER", "Preview destinations. Add apply=yes to extract."},
        {"create PATH SOURCE...", "Pack files or folders. Use .tar.gz for gzip."},
        {"close", "Forget the selected archive."},
        {"quit", "Return to the main prompt."}
    };
    if (!strcmp(words[0], "help") && count == 1)
    {
        dihos_help_table("Command", entries, sizeof(entries) / sizeof(*entries));
        return 0;
    }
    if (!strcmp(words[0], "close") && count == 1) { mode->archive_path[0] = 0; return 0; }
    int open = !strcmp(words[0], "open"), extract = !strcmp(words[0], "extract");
    char name[128], path[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (!dihos_command_name("archive", open ? "inspect" : words[0], name) || !dihos_find_command(name))
    { terminal_error("Unknown archive action. Use help."); return -1; }
    dihos_shell_stage stage = {.session = dihos_current_shell(), .name = name};
    for (int i = 1; i < count; ++i)
    {
        const char *arg = words[i];
        if (!strncmp(arg, "apply=", 6) || !strncmp(arg, "unsafe=", 7))
        {
            int apply = *arg == 'a';
            if (dihos_stage_add_named(&stage, apply ? "apply" : "unsafe", arg + (apply ? 6 : 7))) return -1;
        }
        else if (dihos_stage_add_positional(&stage, arg)) return -1;
    }
    if (open)
    {
        if (count != 2 || stage.positional_count != 1 || dihos_resolve_raw_path(words[1], path, raw))
        { terminal_error("usage: open PATH"); return -1; }
    }
    else if (strcmp(words[0], "create") && stage.positional_count == (unsigned)extract)
    {
        if (!*mode->archive_path) { terminal_error("Use open PATH first or supply an archive path."); return -1; }
        if (extract) stage.positional[1] = stage.positional[0];
        stage.positional[0] = mode->archive_path;
        ++stage.positional_count;
    }
    int rc = dihos_cmd_archive(&stage);
    if (!rc && open) strcpy(mode->archive_path, path);
    return rc;
}

static int dihos_group_prompt(uint32_t kind, const char *line, const char **words, int count)
{
    const char *group = dihos_prompt_group(kind);
    int help = !strcmp(words[0], "help");
    if (help && count == 1)
    {
        const dihos_table_column columns[] = {{"Command", 16, 0}, {"Description", 0, 0}};
        dihos_table_row(columns, 2, 0);
        for (unsigned i = 0; i < sizeof(G_commands) / sizeof(*G_commands); ++i)
        {
            const dihos_shell_command *cmd = &G_commands[i];
            if (!dihos_group_member(group, cmd)) continue;
            const char *values[] = {cmd->name + strlen(group) + 1, cmd->summary};
            dihos_table_row(columns, 2, values);
        }
        return 0;
    }
    char name[128];
    const dihos_shell_command *cmd = (!help || count == 2) && dihos_command_name(group, words[help], name)
        ? dihos_find_command(name) : 0;
    if (!cmd || !dihos_group_member(group, cmd))
    {
        terminal_error("Unknown command. Use help to see available actions.");
        return -1;
    }
    if (help)
    {
        dihos_shell_stage stage = {.session = dihos_current_shell(), .positional = {group, words[1]}, .positional_count = 2};
        return dihos_cmd_sys_help(&stage);
    }
    char buffer[DIHOS_SHELL_LINE_CAP];
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t n = 0;
    ksb b;
    ksb_init(&b, buffer, sizeof(buffer));
    ksb_puts(&b, group);
    ksb_putc(&b, ' ');
    ksb_puts(&b, line);
    if (b.overflow || dihos_tokenize(buffer, tokens, &n)) return -1;
    return dihos_execute_stage(tokens, 0, n, 0, 0, 0, 0, 0, 0, 0, 0, 0);
}

static int dihos_mode_enter(dihos_shell_mode *mode, const char *name)
{
    uint32_t kind = dihos_prompt_kind(name);
    if (!kind) { terminal_error("Use enter math, data, jobs, archive, network or process."); return -1; }
    for (const dihos_shell_mode *p = mode; p; p = p->parent)
        if (p->kind == kind) { terminal_error("That prompt is already open. Use quit to go back."); return -1; }
    dihos_shell_mode *saved = pmem_alloc_pages((sizeof(*saved) + 4095u) / 4096u);
    if (!saved) { terminal_error("Not enough memory for a nested prompt."); return -1; }
    *saved = *mode;
    memset(mode, 0, sizeof(*mode));
    mode->parent = saved;
    mode->kind = kind;
    return 0;
}

int dihos_shell_mode_execute(dihos_shell_session *session, dihos_shell_mode *mode, const char *line)
{
    if (mode->job_control)
    {
        if (line && (!strcmp(line, ":background") || (!mode->attached_job && !strcmp(line, "background")) ||
                     (mode->attached_job && !strcmp(line, ":detach"))))
        {
            dihos_end_job_control(mode);
            return 0;
        }
        if (!mode->attached_job)
        {
            dihos_shell_session_error(session, "Enter background to return to jobs.");
            return -1;
        }
    }
    if (mode->attached_job)
    {
        dihos_script_job *job = dihos_script_job_by_id(mode->attached_job);
        mode->attached_job = 0u;
        if (line && !strcmp(line, ":detach")) return 0;
        if (!job || job->state != DIHOS_JOB_INPUT)
        {
            dihos_shell_session_error(session, "This job is no longer waiting for input.");
            return -1;
        }
        if (dihos_script_submit_input(&job->runtime->runner, line))
        {
            mode->attached_job = job->id;
            dihos_shell_session_error(session, "Could not submit the reply.");
            return -1;
        }
        job->state = DIHOS_JOB_RUNNING;
        if (mode->job_control) mode->watched_state = job->state;
        return 0;
    }
    char buffer[DIHOS_SHELL_LINE_CAP];
    const char *words[DIHOS_SHELL_TOKEN_MAX];
    dihos_copy_trunc(buffer, sizeof(buffer), line);
    const int count = dihos_shell_parse_words(buffer, words, DIHOS_SHELL_TOKEN_MAX);
    if (count == 1 && strcmp(words[0], "quit") == 0)
    {
        if (!mode->parent) return 1;
        dihos_shell_mode *saved = mode->parent;
        dihos_rows_free((dihos_row_set *)mode->rows);
        *mode = *saved;
        pmem_free_pages(saved, (sizeof(*saved) + 4095u) / 4096u);
        return 0;
    }
    if (count == 0)
        return 0;

    dihos_shell_session *previous = dihos_shell_enter(session);
    int result = -1;
    if (count < 0)
        terminal_error("enter a single command; use help for commands in this mode");
    else if (count == 2 && !strcmp(words[0], "enter"))
        result = dihos_mode_enter(mode, words[1]);
    else if (mode->kind == DIHOS_MODE_NETWORK || mode->kind == DIHOS_MODE_PROCESS)
        result = dihos_group_prompt(mode->kind, line, words, count);
    else if (mode->kind == DIHOS_MODE_ARCHIVE)
        result = dihos_archive_prompt(mode, words, count);
    else if (mode->kind == DIHOS_MODE_MATH)
        result = dihos_math_prompt(line, words, count);
    else if (!dihos_mode_collection_command(mode, words, count, &result))
    {
        if (mode->kind == DIHOS_MODE_DATA)
            result = dihos_data_command(mode, words, count);
        else if (mode->kind == DIHOS_MODE_JOBS)
            result = dihos_jobs_command(mode, words, count);
    }
    if (count == 1 && !strcmp(words[0], "help"))
        terminal_print("enter <math|data|archive|jobs|network|process>   quit / Ctrl+D");
    dihos_shell_leave(previous);
    return result;
}

void dihos_shell_job_interrupt(dihos_shell_session *session, dihos_shell_mode *mode)
{
    if (!mode->job_control) return;
    const uint32_t id = mode->watched_job;
    const int foreground = mode->job_control == DIHOS_JOB_FOREGROUND;
    dihos_end_job_control(mode);
    if (!foreground) return;
    char number[12];
    dihos_u64_to_dec(id, number, sizeof(number));
    const char *words[] = {"cancel", number};
    dihos_shell_session *previous = dihos_shell_enter(session);
    dihos_jobs_command(mode, words, 2);
    dihos_shell_leave(previous);
}

void dihos_shell_mode_close(dihos_shell_mode *mode)
{
    while (mode->parent)
    {
        dihos_shell_mode *saved = mode->parent;
        dihos_rows_free((dihos_row_set *)mode->rows);
        *mode = *saved;
        pmem_free_pages(saved, (sizeof(*saved) + 4095u) / 4096u);
    }
    dihos_rows_free((dihos_row_set *)mode->rows);
    memset(mode, 0, sizeof(*mode));
}

void dihos_shell_mode_update(dihos_shell_session *session, dihos_shell_mode *mode)
{
    if (!mode->watched_job)
        return;
    const uint64_t now = dihos_time_monotonic_ms();
    if (mode->job_control)
    {
        dihos_script_job *script = dihos_script_job_by_id(mode->watched_job);
        dihos_copy_job *copy = dihos_job_by_id(mode->watched_job);
        if (!script && !copy) { dihos_end_job_control(mode); return; }
        const uint32_t state = script ? script->state : copy->state;
        const int foreground = mode->job_control == DIHOS_JOB_FOREGROUND;
        const int taking_input = foreground && state == DIHOS_JOB_INPUT;
        const int finished = !taking_input && state != DIHOS_JOB_RUNNING && state != DIHOS_JOB_COPYING;
        dihos_shell_session *previous = dihos_shell_enter(session);
        if (foreground && script && mode->watched_output != script->written)
        {
            dihos_script_job_output(script, mode->watched_output);
            mode->watched_output = script->written;
        }
        if (script && state == DIHOS_JOB_INPUT && mode->watched_state != state)
        {
            dihos_print_label_value("Input: ", dihos_script_input_prompt(&script->runtime->runner));
            if (taking_input) mode->attached_job = script->id;
        }
        if (finished && script) dihos_show_script_job(script, 1);
        if (copy && (finished || (foreground && now >= mode->next_report_ms)))
        {
            dihos_show_job(copy, !mode->watched_state);
            mode->next_report_ms = now + 1000u;
        }
        mode->watched_state = state;
        if (finished) dihos_end_job_control(mode);
        dihos_shell_leave(previous);
        return;
    }
    if (now < mode->next_report_ms)
        return;
    dihos_script_job *script = dihos_script_job_by_id(mode->watched_job);
    if (script)
    {
        dihos_shell_session *previous = dihos_shell_enter(session);
        dihos_script_job_output(script, mode->watched_output);
        mode->watched_output = script->written;
        if (script->state != mode->watched_state)
        {
            dihos_show_script_job(script, 1);
            if (script->state == DIHOS_JOB_INPUT)
                dihos_print_label_value("Input: ", dihos_script_input_prompt(&script->runtime->runner));
        }
        mode->watched_state = script->state;
        if (!script->runtime) mode->watched_job = 0;
        mode->next_report_ms = now + 1000u;
        dihos_shell_leave(previous);
        return;
    }
    const dihos_copy_job *job = dihos_job_by_id(mode->watched_job);
    if (job)
    {
        dihos_shell_session *previous = dihos_shell_enter(session);
        dihos_show_job(job, 0);
        dihos_shell_leave(previous);
    }
    if (!job || !dihos_copy_active(job->state))
        mode->watched_job = 0u;
    mode->next_report_ms = now + 1000u;
}
