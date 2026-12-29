// A task owns its execution state. Only output callbacks are borrowed from the parent.
struct sac_task
{
    char name[DIHOS_SCRIPT_VAR_NAME_CAP];
    dihos_script_var result;
    dihos_shell_session session;
    dihos_script_runner runner;
};

static void sac_task_drop(dihos_script_runner *r, unsigned i)
{
    struct sac_task *task = r->tasks[i];
    if (!task) return;
    r->tasks[i] = 0;
    if (!task->runner.finished) dihos_script_cancel(&task->runner);
    dihos_shell_clear_tables(&task->session);
    pmem_free_pages(task, (sizeof(*task) + 4095u) / 4096u);
}

static void sac_tasks_close(dihos_script_runner *r)
{
    sac_task_drop(r, 0);
    sac_task_drop(r, 1);
}

static int sac_task_index(dihos_script_runner *r, const char *name)
{
    for (int i = 0; i < 2; ++i)
        if (r->tasks[i] && !strcmp(r->tasks[i]->name, name)) return i;
    return -1;
}

static int sac_task_target(sac_parser *p, char *name)
{
    sac_skip(p);
    if (strncmp(p->at, "->", 2)) return -1;
    p->at += 2;
    sac_skip(p);
    if (!sac_name(p, name) || !script_var_declaration_valid(name)) return -1;
    sac_skip(p);
    return *p->at ? -1 : 0;
}

static int sac_task_start(dihos_script_runner *r, const char *source)
{
    if (r->task_result || r->instruction_limit)
        return script_error(r, "async requires a scheduled parent script"), -1;
    unsigned slot = r->tasks[0] ? 1 : 0;
    if (r->tasks[slot]) return script_error(r, "await a task before starting another"), -1;
    sac_parser p = {.runner = r, .source = source, .at = source + 5};
    char name[DIHOS_SCRIPT_VAR_NAME_CAP], target[DIHOS_SCRIPT_VAR_NAME_CAP];
    sac_skip(&p);
    if (!sac_name(&p, name) || *p.at != '(')
        return script_error(r, "expected async function(args) -> task"), -1;
    int index = script_find_function_by_name(r, name, script_module_at(r, r->pc));
    if (index < 0) return script_error(r, "unknown async function"), -1;
    ++p.at;
    sac_skip(&p);
    while (*p.at != ')')
    {
        if (p.argument_count == DIHOS_SCRIPT_FUNC_MAX_ARGS)
            return script_error(r, "too many task arguments"), -1;
        sac_value value = sac_parse(&p, 1, 1);
        if (p.error) return sac_report(&p);
        p.arguments[p.argument_count++] = value;
        if (*p.at == ')') break;
        if (*p.at != ',') return script_error(r, "expected comma or )"), -1;
        ++p.at;
        sac_skip(&p);
        if (*p.at == ')') return script_error(r, "missing task argument"), -1;
    }
    ++p.at;
    if (sac_task_target(&p, target) || sac_task_index(r, target) >= 0)
        return script_error(r, "expected -> followed by an unused task name"), -1;
    struct sac_task *t = pmem_alloc_pages((sizeof(*t) + 4095u) / 4096u);
    if (!t) return script_error(r, "not enough memory for task"), -1;
    memset(t, 0, __builtin_offsetof(struct sac_task, runner));
    script_reset_runner(&t->runner);
    r->tasks[slot] = t;
    script_copy(t->name, sizeof(t->name), target);
    dihos_shell_io *out = &r->session->io;
    dihos_shell_io io = {.print = out->print, .print_inline = out->print_inline,
        .warn = out->warn, .error = out->error, .success = out->success, .user = out->user};
    dihos_shell_session_init(&t->session, &io);
    t->session.settings = r->session->settings;
    script_copy(t->session.cwd, sizeof(t->session.cwd), r->session->cwd);
    dihos_script_runner *c = &t->runner;
    c->session = &t->session;
    c->task_result = &t->result;
    c->loaded = 1;
    c->pc = r->pc;
    c->rng_state = r->rng_state;
    c->rng_seeded = r->rng_seeded;
    // Copy the prepared program and global bindings, never live stack frames or handles.
#define TASK_COPY(field, count) memcpy(c->field, r->field, (count) * sizeof(c->field[0]))
    TASK_COPY(lines, r->line_count);
    TASK_COPY(line_kind, r->line_count);
    TASK_COPY(scope_at, r->line_count);
    TASK_COPY(scope_end, r->line_count);
    TASK_COPY(functions, r->function_count);
    TASK_COPY(labels, r->label_count);
    TASK_COPY(modules, r->module_count);
    TASK_COPY(imports, r->import_count);
    TASK_COPY(vars, r->var_count);
    TASK_COPY(args, r->arg_count);
#undef TASK_COPY
    c->line_count = r->line_count;
    c->function_count = r->function_count;
    c->label_count = r->label_count;
    c->module_count = r->module_count;
    c->import_count = r->import_count;
    c->var_count = r->var_count;
    c->arg_count = r->arg_count;
    script_copy(c->friendly_path, sizeof(c->friendly_path), r->friendly_path);
    script_copy(c->raw_path, sizeof(c->raw_path), r->raw_path);
    script_copy(c->script_dir, sizeof(c->script_dir), r->script_dir);
    for (unsigned i = 0; i < p.argument_count; ++i)
        if (sac_parameter(&c->call_frames[0], &c->functions[index], p.arguments[i]))
        {
            sac_task_drop(r, slot);
            return script_error(r, "task argument type or count mismatch"), -1;
        }
    if (sac_enter(c, index, ""))
    {
        sac_task_drop(r, slot);
        return script_error(r, "invalid task arguments"), -1;
    }
    ++r->pc;
    script_set_status(r, 0);
    return 0;
}

static int sac_task_await(dihos_script_runner *r, const char *source)
{
    sac_parser p = {.runner = r, .source = source, .at = source + 5};
    sac_skip(&p);
    int all = !strncmp(p.at, "all(", 4);
    if (all) p.at += 4;
    unsigned count = 0, indices[2];
    char name[DIHOS_SCRIPT_VAR_NAME_CAP];
    for (;;)
    {
        sac_skip(&p);
        if (count == 2 || !sac_name(&p, name)) return script_error(r, "expected task name"), -1;
        int index = sac_task_index(r, name);
        if (index < 0 || (count && indices[0] == (unsigned)index))
            return script_error(r, "unknown or repeated task"), -1;
        indices[count++] = (unsigned)index;
        sac_skip(&p);
        if (!all || *p.at != ',') break;
        ++p.at;
    }
    if (all && *p.at++ != ')') return script_error(r, "expected ) after task names"), -1;
    sac_skip(&p);
    int capture = *p.at != 0;
    if (capture && sac_task_target(&p, name)) return script_error(r, "expected -> result"), -1;
    int pending = 0;
    for (unsigned i = 0; i < count; ++i)
    {
        dihos_script_runner *c = &r->tasks[indices[i]]->runner;
        if (!c->finished) pending = 1;
        else if (c->exit_status)
        {
            script_error(r, *c->exit_text ? c->exit_text : "task failed");
            for (unsigned j = 0; j < count; ++j) sac_task_drop(r, indices[j]);
            return -1;
        }
    }
    if (pending) return 0;
    if (capture)
    {
        sac_value v = sac_read(&r->tasks[indices[0]]->result);
        if (all)
        {
            for (unsigned i = 0; i < count; ++i)
                if (sac_append_record(&p, "", sac_read(&r->tasks[indices[i]]->result)))
                    return script_error(r, "task results exceed collection limit"), -1;
            v = sac_finish_collection(&p, 0, count, 0);
        }
        if (p.error || sac_capture_value(r, name, v))
            return script_error(r, "cannot capture task result"), -1;
    }
    for (unsigned i = 0; i < count; ++i) sac_task_drop(r, indices[i]);
    ++r->pc;
    script_set_status(r, 0);
    return 0;
}
