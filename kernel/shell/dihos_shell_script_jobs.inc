enum { DIHOS_SCRIPT_JOBS_MAX = 4, DIHOS_JOB_OUTPUT_CAP = 16384 };

typedef struct dihos_job_runtime
{
    dihos_shell_session session;
    dihos_script_runner runner;
} dihos_job_runtime;

typedef struct dihos_script_job
{
    uint32_t id, state, start, length;
    uint64_t written;
    int status;
    char name[88];
    char output[DIHOS_JOB_OUTPUT_CAP];
    dihos_job_runtime *runtime;
} dihos_script_job;

static dihos_script_job *G_script_jobs[DIHOS_SCRIPT_JOBS_MAX];
static uint32_t G_script_turn;

static void dihos_script_job_release_runner(dihos_script_job *job)
{
    if (!job->runtime) return;
    dihos_shell_clear_tables(&job->runtime->session);
    pmem_free_pages(job->runtime, (sizeof(*job->runtime) + 4095u) / 4096u);
    job->runtime = 0;
}

static dihos_script_job *dihos_script_job_by_id(uint32_t id)
{
    for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
        if (G_script_jobs[i] && G_script_jobs[i]->id == id) return G_script_jobs[i];
    return 0;
}

static void dihos_script_job_inline(const char *text, void *user)
{
    dihos_script_job *job = (dihos_script_job *)user;
    for (; *text; ++text)
    {
        job->output[(job->start + job->length) % DIHOS_JOB_OUTPUT_CAP] = *text;
        if (job->length < DIHOS_JOB_OUTPUT_CAP) ++job->length;
        else job->start = (job->start + 1u) % DIHOS_JOB_OUTPUT_CAP;
        ++job->written;
    }
}

static void dihos_script_job_line(const char *text, void *user)
{
    dihos_script_job_inline(text, user);
    dihos_script_job_inline("\n", user);
}

int dihos_shell_start_script_job(dihos_shell_session *session, const char *path,
                                 const char *const *args, uint32_t count)
{
    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    if (!session || !path || count > DIHOS_SCRIPT_MAX_ARGS || !dihos_has_sac_extension(path) ||
        dihos_path_resolve_raw(session->cwd, path, friendly, sizeof(friendly), raw, sizeof(raw)))
    {
        dihos_shell_session_error(session, "A background job needs a .sac file.");
        return -1;
    }
    const uint64_t pages = (sizeof(dihos_script_job) + 4095u) / 4096u;
    uint32_t i = 0;
    while (i < DIHOS_SCRIPT_JOBS_MAX && G_script_jobs[i]) ++i;
    if (i == DIHOS_SCRIPT_JOBS_MAX)
    {
        dihos_shell_session_error(session, "SAC job slots are full. Use jobs clear to release finished jobs.");
        return -1;
    }
    dihos_script_job *job = (dihos_script_job *)pmem_alloc_pages(pages);
    if (!job)
    {
        dihos_shell_session_error(session, "Could not allocate a SAC job.");
        return -1;
    }
    memset(job, 0, sizeof(*job));
    job->runtime = (dihos_job_runtime *)pmem_alloc_pages((sizeof(*job->runtime) + 4095u) / 4096u);
    if (!job->runtime)
    {
        pmem_free_pages(job, pages);
        dihos_shell_session_error(session, "Could not allocate the SAC runner.");
        return -1;
    }
    dihos_shell_io io = {0};
    io.user = job;
    io.print = io.warn = io.error = io.success = dihos_script_job_line;
    io.print_inline = dihos_script_job_inline;
    dihos_shell_session_init(&job->runtime->session, &io);
    dihos_copy_trunc(job->runtime->session.cwd, sizeof(job->runtime->session.cwd), session->cwd);
    if (dihos_script_load_file_with_args(&job->runtime->runner, &job->runtime->session, raw, friendly, "", args, count))
    {
        if (job->length)
        {
            job->output[job->length < sizeof(job->output) ? job->length : sizeof(job->output) - 1u] = 0;
            dihos_shell_session_error(session, job->output);
        }
        else dihos_shell_session_error(session, "Could not load the SAC job.");
        dihos_script_job_release_runner(job);
        pmem_free_pages(job, pages);
        return -1;
    }
    do { ++G_copy_id; } while (!G_copy_id || dihos_job_by_id(G_copy_id) || dihos_script_job_by_id(G_copy_id));
    job->id = G_copy_id;
    job->state = DIHOS_JOB_RUNNING;
    dihos_copy_trunc(job->name, sizeof(job->name), dihos_path_basename(friendly));
    G_script_jobs[i] = job;
    char message[48], number[12];
    ksb started;
    dihos_u64_to_dec(job->id, number, sizeof(number));
    ksb_init(&started, message, sizeof(message));
    ksb_puts(&started, "Started SAC job ");
    ksb_puts(&started, number);
    dihos_shell_session_print(session, message);
    return 0;
}

static void dihos_script_jobs_step(void)
{
    for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
    {
        dihos_script_job *job = G_script_jobs[G_script_turn++ % DIHOS_SCRIPT_JOBS_MAX];
        if (!job || job->state != DIHOS_JOB_RUNNING ||
            (job->runtime->runner.waiting_sleep && dihos_time_ticks() < job->runtime->runner.sleep_until_tick)) continue;
        const uint64_t started = dihos_time_monotonic_ms();
        for (uint32_t step = 0; step < 24u; ++step)
            if (dihos_script_step(&job->runtime->runner, 1u) || job->runtime->runner.waiting_input ||
                job->runtime->runner.waiting_sleep || dihos_time_monotonic_ms() - started >= 2u) break;
        if (job->runtime->runner.waiting_input) job->state = DIHOS_JOB_INPUT;
        else if (dihos_script_finished(&job->runtime->runner))
        {
            job->status = dihos_script_exit_status(&job->runtime->runner);
            job->state = job->status ? DIHOS_JOB_FAILED : DIHOS_JOB_DONE;
            const char *message = dihos_script_exit_text(&job->runtime->runner);
            if (*message) dihos_script_job_line(message, job);
            dihos_script_job_release_runner(job);
        }
        break;
    }
}

static void dihos_script_job_output(dihos_script_job *job, uint64_t from)
{
    if (from < job->written - job->length)
    {
        terminal_warn("Earlier job output has scrolled out of its buffer.");
        from = job->written - job->length;
    }
    char chunk[513];
    while (from < job->written)
    {
        uint32_t index = (job->start + (uint32_t)(from - (job->written - job->length))) % DIHOS_JOB_OUTPUT_CAP;
        uint32_t n = DIHOS_JOB_OUTPUT_CAP - index;
        if (n > 512u) n = 512u;
        if (n > job->written - from) n = (uint32_t)(job->written - from);
        memcpy(chunk, job->output + index, n);
        chunk[n] = 0;
        terminal_print_inline(chunk);
        from += n;
    }
}

static void dihos_show_script_job(const dihos_script_job *job, int header)
{
    static const dihos_table_column cols[] = {{"ID", 5u, 1u}, {"State", 13u, 0u}, {"Status", 7u, 1u}, {"SAC script", 0u, 0u}};
    static const char *const states[] = {"", "copying", "done", "failed", "cancelled", "running", "waiting input"};
    char id[12], status[16];
    dihos_u64_to_dec(job->id, id, sizeof(id));
    ksb value;
    ksb_init(&value, status, sizeof(status));
    if (job->state == DIHOS_JOB_RUNNING || job->state == DIHOS_JOB_INPUT) ksb_putc(&value, '-');
    else
    {
        char digits[16];
        if (job->status < 0) ksb_putc(&value, '-');
        const int64_t code = job->status;
        dihos_u64_to_dec((uint64_t)(code < 0 ? -code : code), digits, sizeof(digits));
        ksb_puts(&value, digits);
    }
    const char *values[] = {id, states[job->state], status, job->name};
    if (header) dihos_table_row(cols, 4u, 0);
    dihos_table_row(cols, 4u, values);
}

static int dihos_script_job_command(dihos_shell_mode *mode, dihos_script_job *job, const char **words, int count)
{
    const char *verb = words[0];
    if (count == 2 && !strcmp(verb, "cancel"))
    {
        if (job->state == DIHOS_JOB_RUNNING || job->state == DIHOS_JOB_INPUT)
        {
            job->state = DIHOS_JOB_CANCELLED;
            job->status = 130;
            dihos_script_job_release_runner(job);
        }
        dihos_show_script_job(job, 1);
    }
    else if (count == 2 && (!strcmp(verb, "watch") || !strcmp(verb, "output") || !strcmp(verb, "status")))
    {
        if (!strcmp(verb, "status")) dihos_show_script_job(job, 1);
        else dihos_script_job_output(job, job->written - job->length);
        if (job->state == DIHOS_JOB_INPUT)
            dihos_print_label_value("Input: ", dihos_script_input_prompt(&job->runtime->runner));
        if (!strcmp(verb, "watch") && (job->state == DIHOS_JOB_RUNNING || job->state == DIHOS_JOB_INPUT))
        {
            mode->watched_job = job->id;
            mode->watched_output = job->written;
            mode->watched_state = job->state;
        }
    }
    else if (count == 2 && !strcmp(verb, "attach") && job->state == DIHOS_JOB_INPUT)
    {
        mode->attached_job = job->id;
        dihos_print_label_value("Input: ", dihos_script_input_prompt(&job->runtime->runner));
    }
    else if (!strcmp(verb, "reply") && count >= 2 && job->state == DIHOS_JOB_INPUT)
    {
        char text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        ksb input;
        ksb_init(&input, text, sizeof(text));
        for (int i = 2; i < count; ++i)
        {
            if (i > 2) ksb_putc(&input, ' ');
            ksb_puts(&input, words[i]);
        }
        if (input.overflow || dihos_script_submit_input(&job->runtime->runner, text))
        {
            terminal_error("Could not submit the reply.");
            return -1;
        }
        job->state = DIHOS_JOB_RUNNING;
    }
    else
    {
        terminal_error("Use status, output, watch, cancel, attach, or reply for a SAC job.");
        return -1;
    }
    return 0;
}
