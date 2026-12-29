enum { DIHOS_SCRIPT_JOBS_MAX = 4, DIHOS_JOB_OUTPUT_CAP = 16384 };

typedef struct dihos_job_runtime
{
    dihos_shell_session session;
    dihos_script_runner runner;
} dihos_job_runtime;

typedef struct dihos_script_job
{
    uint32_t id, state, start, length;
    uint64_t written, owner;
    int status;
    char name[88];
    char output[DIHOS_JOB_OUTPUT_CAP];
    dihos_job_runtime *runtime;
    uint64_t pages, steps;
    uint32_t argc, var_count;
    char cwd[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    char source[DIHOS_SHELL_LINE_CAP];
    dihos_terminal_settings settings;
    // The snapshot is followed by packed script arguments.
    dihos_script_var snapshot[];
} dihos_script_job;

static dihos_script_job *G_script_jobs[DIHOS_SCRIPT_JOBS_MAX];
static uint32_t G_script_turn;

static void dihos_script_job_release_runner(dihos_script_job *job)
{
    if (!job->runtime) return;
    job->steps = job->runtime->runner.instruction_count;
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

static dihos_script_var *dihos_job_launch_vars(uint32_t **count, void *user)
{
    dihos_script_job *job = (dihos_script_job *)user;
    *count = &job->var_count;
    return job->snapshot;
}

static int dihos_launch_job(dihos_shell_session *session, const char *raw, const char *friendly,
                            const char *const *args, uint32_t count, const char *source,
                            dihos_script_job *previous)
{
    uint32_t i = 0;
    while (i < DIHOS_SCRIPT_JOBS_MAX && G_script_jobs[i] != previous) ++i;
    if (i == DIHOS_SCRIPT_JOBS_MAX)
    {
        dihos_shell_session_error(session, "SAC job slots are full. Use jobs clear to release finished jobs.");
        return -1;
    }
    uint32_t var_count = 0;
    const dihos_script_var *vars = 0;
    if (previous)
    {
        vars = previous->snapshot;
        var_count = previous->var_count;
    }
    else if (session->io.variables)
    {
        uint32_t *size = 0;
        vars = session->io.variables(&size, session->io.user);
        if (!vars || !size || *size > DIHOS_SCRIPT_MAX_VARS)
        {
            dihos_shell_session_error(session, "Could not snapshot the SAC environment.");
            return -1;
        }
        var_count = *size;
    }
    uint32_t retained = 0;
    for (uint32_t i = 0; i < var_count; ++i)
        if (source || vars[i].exported) ++retained;
    uint64_t bytes = sizeof(dihos_script_job) + retained * sizeof(*vars);
    for (uint32_t a = 0; a < count; ++a) bytes += strlen(args[a]) + 1;
    const uint64_t pages = (bytes + 4095u) / 4096u;
    dihos_script_job *job = (dihos_script_job *)pmem_alloc_pages(pages);
    if (!job)
    {
        dihos_shell_session_error(session, "Could not allocate a SAC job.");
        return -1;
    }
    memset(job, 0, sizeof(*job));
    job->pages = pages;
    job->settings = previous ? previous->settings : session->settings;
    for (uint32_t i = 0; i < var_count; ++i)
        if (source || vars[i].exported) job->snapshot[job->var_count++] = vars[i];
    job->argc = count;
    dihos_copy_trunc(job->cwd, sizeof(job->cwd), previous ? previous->cwd : session->cwd);
    if (source)
    {
        dihos_copy_trunc(job->source, sizeof(job->source), source);
    }
    else
    {
        dihos_copy_trunc(job->raw, sizeof(job->raw), raw);
        dihos_copy_trunc(job->friendly, sizeof(job->friendly), friendly);
        char *at = (char *)(job->snapshot + job->var_count);
        for (uint32_t a = 0; a < count; ++a)
        {
            size_t length = strlen(args[a]) + 1;
            memcpy(at, args[a], length);
            at += length;
        }
    }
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
    if (!source) io.variables = dihos_job_launch_vars;
    dihos_shell_session_init(&job->runtime->session, &io);
    job->runtime->session.settings = job->settings;
    dihos_copy_trunc(job->runtime->session.cwd, sizeof(job->runtime->session.cwd), job->cwd);
    int failed;
    if (source)
    {
        failed = dihos_script_load_text(&job->runtime->runner, &job->runtime->session, source,
                                        job->snapshot, var_count);
    }
    else failed = dihos_script_load_file_with_args(&job->runtime->runner, &job->runtime->session,
                                                    raw, friendly, "", args, count);
    job->runtime->session.io.variables = 0;
    if (failed)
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
    job->owner = dihos_job_owner(session);
    job->id = G_copy_id;
    job->state = DIHOS_JOB_RUNNING;
    dihos_copy_trunc(job->name, sizeof(job->name), source ? "Pipeline" : dihos_path_basename(friendly));
    G_script_jobs[i] = job;
    if (previous) pmem_free_pages(previous, previous->pages);
    char message[48], number[12];
    ksb started;
    dihos_u64_to_dec(job->id, number, sizeof(number));
    ksb_init(&started, message, sizeof(message));
    ksb_puts(&started, "Started SAC job ");
    ksb_puts(&started, number);
    dihos_shell_session_print(session, message);
    return 0;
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
    return dihos_launch_job(session, raw, friendly, args, count, 0, 0);
}

/* Inspect the original prompt before expansion so data cannot introduce a job operator. */
int dihos_shell_background_prompt(dihos_shell_session *session, const char *line, int *status)
{
    size_t n = strlen(line);
    while (n && dihos_is_space(line[n - 1])) --n;
    if (n < 3 || line[n - 1] != '&' || !dihos_is_space(line[n - 2])) return 0;
    --n;
    while (n && dihos_is_space(line[n - 1])) --n;
    if (!n || n >= DIHOS_SHELL_LINE_CAP) return 0;
    char source[DIHOS_SHELL_LINE_CAP];
    memcpy(source, line, n);
    source[n] = 0;
    char tokens_buf[DIHOS_SHELL_LINE_CAP];
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0;
    memcpy(tokens_buf, source, n + 1);
    if (dihos_tokenize(tokens_buf, tokens, &count) || !count) return 0;
    dihos_shell_remember(session, line);
    *status = -1;
    if (count >= 2 && tokens[0].type == DIHOS_TOK_WORD && tokens[1].type == DIHOS_TOK_WORD &&
        !strcmp(tokens[0].text, "system") && !strcmp(tokens[1].text, "run"))
    {
        const char *words[DIHOS_SCRIPT_MAX_ARGS + 1];
        if (count < 3 || count > DIHOS_SCRIPT_MAX_ARGS + 3u) goto invalid;
        for (uint32_t i = 2; i < count; ++i)
        {
            if (tokens[i].type != DIHOS_TOK_WORD) goto invalid;
            words[i - 2] = tokens[i].text;
        }
        *status = dihos_shell_start_script_job(session, words[0], words + 1, count - 3);
        return 1;
    }
    *status = dihos_launch_job(session, 0, 0, 0, 0, source, 0);
    return 1;
invalid:
    dihos_shell_session_error(session, "Use system run FILE.sac [args...] &");
    return 1;
}

static void dihos_script_jobs_step(void)
{
    for (uint32_t i = 0; i < DIHOS_SCRIPT_JOBS_MAX; ++i)
    {
        dihos_script_job *job = G_script_jobs[G_script_turn++ % DIHOS_SCRIPT_JOBS_MAX];
        if (!job || job->state != DIHOS_JOB_RUNNING ||
            (!job->runtime->runner.tasks[0] && !job->runtime->runner.tasks[1] &&
             job->runtime->runner.waiting_sleep && dihos_time_ticks() < job->runtime->runner.sleep_until_tick)) continue;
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
    static const dihos_table_column cols[] = {{"ID", 5u, 1u}, {"Owner", 8u, 0u}, {"State", 13u, 0u}, {"Status", 7u, 1u}, {"Script or pipeline", 0u, 0u}};
    static const char *const states[] = {"", "copying", "done", "failed", "cancelled", "running", "waiting input", "paused"};
    char id[12], status[16];
    dihos_u64_to_dec(job->id, id, sizeof(id));
    ksb value;
    ksb_init(&value, status, sizeof(status));
    if (job->runtime) ksb_putc(&value, '-');
    else
    {
        char digits[16];
        if (job->status < 0) ksb_putc(&value, '-');
        const int64_t code = job->status;
        dihos_u64_to_dec((uint64_t)(code < 0 ? -code : code), digits, sizeof(digits));
        ksb_puts(&value, digits);
    }
    const char *values[] = {id, dihos_job_location(job->owner), states[job->state], status, job->name};
    if (header) dihos_table_row(cols, 5u, 0);
    dihos_table_row(cols, 5u, values);
}

static void dihos_cancel_script_job(dihos_script_job *job)
{
    if (!job->runtime) return;
    job->state = DIHOS_JOB_CANCELLED;
    job->status = 130;
    dihos_script_cancel(&job->runtime->runner);
    dihos_script_job_release_runner(job);
}

static int dihos_script_job_command(dihos_shell_mode *mode, dihos_script_job *job, const char **words, int count)
{
    const char *verb = words[0];
    if (count == 2 && !strcmp(verb, "restart"))
    {
        if (job->runtime) { terminal_error("Cancel the active job before restarting it."); return -1; }
        const char *args[DIHOS_SCRIPT_MAX_ARGS];
        const char *at = (const char *)(job->snapshot + job->var_count);
        for (uint32_t i = 0; i < job->argc; ++i)
        {
            args[i] = at;
            at += strlen(at) + 1;
        }
        return dihos_launch_job(dihos_current_shell(), job->raw, job->friendly, args, job->argc,
                                job->source[0] ? job->source : 0, job);
    }
    if (count == 2 && !strcmp(verb, "info"))
    {
        char value[24];
        dihos_show_script_job(job, 1);
        dihos_print_label_value("Directory: ", job->cwd);
        if (job->friendly[0]) dihos_print_label_value("File: ", job->friendly);
        dihos_u64_to_dec(job->runtime ? job->runtime->runner.instruction_count : job->steps, value, sizeof(value));
        dihos_print_label_value("Steps: ", value);
        dihos_u64_to_dec(job->written, value, sizeof(value));
        dihos_print_label_value("Output bytes: ", value);
        return 0;
    }
    if (count == 2 && !strcmp(verb, "cancel"))
    {
        dihos_cancel_script_job(job);
        dihos_show_script_job(job, 1);
    }
    else if (count == 2 && (!strcmp(verb, "watch") || !strcmp(verb, "output") || !strcmp(verb, "status")))
    {
        if (!strcmp(verb, "status")) dihos_show_script_job(job, 1);
        else dihos_script_job_output(job, job->written - job->length);
        if (job->state == DIHOS_JOB_INPUT)
            dihos_print_label_value("Input: ", dihos_script_input_prompt(&job->runtime->runner));
        if (!strcmp(verb, "watch") && job->runtime)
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
        terminal_error("Invalid SAC job command. Use reply only while waiting for input.");
        return -1;
    }
    return 0;
}
