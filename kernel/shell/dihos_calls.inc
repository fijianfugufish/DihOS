// Function calls transfer control to the normal cooperative runner. Never run a
// function on the parser's C stack: input and GUI waits must still suspend it.
static int sac_signature(const char *cursor, dihos_script_function *fn)
{
    sac_parser p = {.source = cursor, .at = cursor};
    sac_skip(&p);
    if (!sac_name(&p, fn->name) || (!fn->shell_id && !script_var_declaration_valid(fn->name))) return -1;
    sac_skip(&p);
    if (*p.at != '(') return -1;
    ++p.at;
    sac_skip(&p);
    fn->modern = 1;
    while (*p.at != ')')
    {
        unsigned i = fn->arg_count;
        if (i >= DIHOS_SCRIPT_FUNC_MAX_ARGS || !sac_name(&p, fn->arg_names[i]) ||
            !script_var_declaration_valid(fn->arg_names[i])) return -1;
        for (unsigned j = 0; j < i; ++j)
            if (!strcmp(fn->arg_names[i], fn->arg_names[j])) return -1;
        sac_skip(&p);
        if (*p.at == ':')
        {
            ++p.at;
            fn->arg_types[i] = sac_type(&p);
            if (!fn->arg_types[i]) return -1;
            sac_skip(&p);
        }
        if (*p.at == '=')
        {
            ++p.at;
            fn->defaults[i] = (uint16_t)(p.at - cursor);
            sac_parse(&p, 1, 0);
            if (p.error) return -1;
            sac_skip(&p);
        }
        else if (i && fn->defaults[i - 1]) return -1;
        ++fn->arg_count;
        if (*p.at == ')') break;
        if (*p.at != ',') return -1;
        ++p.at;
        sac_skip(&p);
        if (*p.at == ')') return -1;
    }
    ++p.at;
    sac_skip(&p);
    if (!strncmp(p.at, "->", 2))
    {
        p.at += 2;
        fn->result_type = sac_type(&p);
        if (!fn->result_type) return -1;
        sac_skip(&p);
    }
    return *p.at ? -1 : 0;
}

static int sac_call_syntax(const char *s)
{
    if (!script_is_name_start(*s)) return 0;
    while (script_is_name_char(*s)) ++s;
    if (*s == ':')
    {
        ++s;
        while (script_is_name_char(*s)) ++s;
    }
    return *s == '(';
}

static int sac_parameter(dihos_script_call_frame *frame, const dihos_script_function *fn, sac_value v)
{
    unsigned i = frame->var_count;
    if (i >= fn->arg_count || !sac_compatible(fn->arg_types[i], v.kind)) return -1;
    dihos_script_var *slot = &frame->vars[i];
    memset(slot, 0, sizeof(*slot));
    script_copy(slot->name, sizeof(slot->name), fn->arg_names[i]);
    slot->declared = fn->arg_types[i];
    slot->kind = slot->declared ? slot->declared : v.kind;
    slot->number = v.number;
    if (sac_pack(slot->value, sizeof(slot->value), v)) return -1;
    ++frame->var_count;
    return 0;
}

static int sac_enter(dihos_script_runner *r, int index, const char *target)
{
    const dihos_script_function *fn = &r->functions[index];
    dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
    frame->return_pc = r->pc + 1;
    frame->expression_call = 0;
    frame->expression_base = r->expression_used;
    frame->function_index = index;
    frame->loop_depth_base = r->loop_depth;
    script_copy(frame->return_target, sizeof(frame->return_target), target);
    ++r->call_depth;
    if (frame->var_count < fn->arg_count)
    {
        const char *header = r->lines[fn->entry_line - 1];
        while (script_is_space(*header)) ++header;
        while (frame->var_count < fn->arg_count)
        {
            unsigned offset = fn->defaults[frame->var_count];
            if (!offset)
            {
                --r->call_depth;
                return script_error(r, "missing required argument"), -1;
            }
            sac_parser p = {.runner = r, .source = header, .at = header + (fn->shell_id ? 7 : 2) + offset};
            sac_value v = sac_parse(&p, 1, 1);
            if (p.error || sac_parameter(frame, fn, v))
            {
                --r->call_depth;
                if (p.error) return sac_report(&p);
                return script_error(r, "invalid default argument"), -1;
            }
        }
    }
    r->pc = fn->entry_line;
    script_set_status(r, 0);
    return 0;
}

static int sac_bind_shell_args(dihos_script_runner *r, int index, char **args, unsigned count)
{
    if (r->call_depth >= DIHOS_SCRIPT_MAX_CALL_DEPTH)
        return script_error(r, "function call depth limit reached"), -1;
    dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
    const dihos_script_function *fn = &r->functions[index];
    frame->var_count = 0;
    if (count > fn->arg_count) return script_error(r, "too many arguments"), -1;
    for (unsigned i = 0; i < count; ++i)
    {
        sac_value v = {SAC_STRING, 0, args[i]};
        double number;
        if (fn->arg_types[i] != SAC_STRING && !script_parse_double(args[i], &number))
        {
            if (number < -1e12 || number > 1e12) return script_error(r, "argument out of range"), -1;
            v.kind = (int64_t)number == number ? SAC_INT : SAC_FLOAT;
            if (!strcmp(args[i], "true") || !strcmp(args[i], "false")) v.kind = SAC_BOOL;
            v.number = number;
        }
        if (sac_parameter(frame, fn, v)) return script_error(r, "argument type mismatch"), -1;
    }
    return 0;
}

static int sac_shell_call(dihos_script_runner *r, int index, char **args, unsigned count, const char *target)
{
    if (sac_bind_shell_args(r, index, args, count)) return -1;
    return sac_enter(r, index, target);
}

// Parse arguments before touching the callee frame. A nested argument can
// suspend first and needs that same frame. Only the step loop enters a call.
static sac_value sac_user_expression(sac_parser *p, const char *name, int run)
{
    dihos_script_runner *r = p->runner;
    if (run && (!r || !p->calls)) return sac_fail(p, "user call requires a script expression");
    uint8_t module = run ? script_module_at(r, r->pc) : 0;
    char member[DIHOS_SCRIPT_FUNC_NAME_CAP];
    if (*p->at == ':')
    {
        int import = run ? script_import_index(r, module, name) : 0;
        ++p->at;
        if (import < 0 || !sac_name(p, member)) return sac_fail(p, "invalid library call");
        if (run) module = r->imports[import].target;
        name = member;
    }
    if (*p->at != '(') return sac_fail(p, "expected ( after function name");
    int index = run ? script_find_function_by_name(r, name, module) : 0;
    if (index < 0) return sac_fail(p, "unknown function");
    ++p->at;
    sac_skip(p);
    unsigned base = p->argument_count;
    while (*p->at != ')')
    {
        sac_value arg = sac_parse(p, 1, run);
        if (p->error) return arg;
        if (p->argument_count >= DIHOS_SCRIPT_FUNC_MAX_ARGS)
            return sac_fail(p, "too many pending arguments");
        p->arguments[p->argument_count++] = arg;
        if (*p->at == ')') break;
        if (*p->at != ',') return sac_fail(p, "expected comma or )");
        ++p->at;
        sac_skip(p);
        if (*p->at == ')') return sac_fail(p, "missing argument");
    }
    ++p->at;
    unsigned end = p->argument_count;
    p->argument_count = base;
    if (!run) return (sac_value){0};
    if (r->expression_cursor < r->expression_used)
        return sac_restore_operand(p, index + 1);
    if (r->call_depth >= DIHOS_SCRIPT_MAX_CALL_DEPTH)
        return sac_fail(p, "function call depth limit reached");
    dihos_script_call_frame *frame = &r->call_frames[r->call_depth];
    frame->var_count = 0;
    for (unsigned i = base; i < end; ++i)
        if (sac_parameter(frame, &r->functions[index], p->arguments[i]))
            return sac_fail(p, "argument type or count mismatch");
    r->pending_function = index + 1;
    return sac_fail(p, "function suspended");
}

static int sac_call_statement(dihos_script_runner *r, char *line)
{
    sac_parser p = {.runner = r, .at = line, .source = line};
    if (sac_call_syntax(line))
    {
        p.calls = 1;
        sac_expression(&p);
        if (p.error) return sac_report(&p);
        ++r->pc;
        script_set_status(r, 0);
        return 1;
    }
    char name[DIHOS_SCRIPT_FUNC_NAME_CAP];
    if (!sac_name(&p, name) || (*p.at && !script_is_space(*p.at))) return 0;
    int index = script_find_function_by_name(r, name, script_module_at(r, r->pc));
    if (index < 0) return 0;
    char *cursor = line + (p.at - line);
    char *args[DIHOS_SCRIPT_FUNC_MAX_ARGS], *token, *target = "";
    unsigned count = 0;
    while ((token = script_next_token(&cursor)) != 0)
    {
        if (!strcmp(token, "->"))
        {
            target = script_next_token(&cursor);
            if (!target || !script_var_target_valid(target) || script_next_token(&cursor))
                return script_error(r, "invalid return target"), -1;
            break;
        }
        if (count >= DIHOS_SCRIPT_FUNC_MAX_ARGS) return script_error(r, "too many arguments"), -1;
        args[count++] = token;
    }
    return sac_shell_call(r, index, args, count, target) ? -1 : 1;
}

// Arguments are already expanded when defer registers a command. Execute
// in the original directory, even if the script has navigated elsewhere.
static int sac_defer(dihos_script_runner *r, const char *command)
{
    if (!*command) return script_error(r, "defer needs a shell command"), -1;
    if (r->deferred_count >= sizeof(r->deferred) / sizeof(r->deferred[0]))
        return script_error(r, "too many deferred commands"), -1;
    dihos_deferred_command *task = &r->deferred[r->deferred_count++];
    task->depth = r->call_depth;
    task->line = r->pc;
    script_copy(task->command, sizeof(task->command), command);
    script_copy(task->cwd, sizeof(task->cwd), r->session->cwd);
    ++r->pc;
    return 0;
}

static int sac_run_deferred(dihos_script_runner *r, unsigned minimum_depth,
                            dihos_deferred_command *tasks, uint32_t *count)
{
    if (!*count || tasks[*count - 1].depth < minimum_depth) return 0;
    dihos_shell_session *session = r->session;
    char cwd[DIHOS_SHELL_PATH_CAP];
    script_copy(cwd, sizeof(cwd), session->cwd);
    uint8_t interactive = session->interactive, terminal = session->terminal_command;
    dihos_script_runner *previous = session->script_runner;
    session->interactive = session->terminal_command = 0;
    session->script_runner = r;
    int failed = 0;
    while (*count && tasks[*count - 1].depth >= minimum_depth)
    {
        dihos_deferred_command *task = &tasks[--*count];
        script_copy(session->cwd, sizeof(session->cwd), task->cwd);
        if (dihos_shell_execute_script_line(session, task->command))
        {
            failed = 1;
            script_source_error(r, script_module_at(r, task->line), task->line, "deferred command failed");
        }
    }
    script_copy(session->cwd, sizeof(session->cwd), cwd);
    session->prompt[0] = 0;
    session->interactive = interactive;
    session->terminal_command = terminal;
    session->script_runner = previous;
    return failed ? -1 : 0;
}

static int sac_drain_deferred(dihos_script_runner *r, unsigned minimum_depth)
{
    return sac_run_deferred(r, minimum_depth, r->deferred, &r->deferred_count);
}

static void sac_tasks_close(dihos_script_runner *r);

void dihos_script_cancel(dihos_script_runner *r)
{
    if (!r) return;
    r->finished = 1;
    r->waiting_input = r->waiting_sleep = 0;
    vs_unwind(r, 0);
    sac_tasks_close(r);
    r->exit_status = 130;
    sac_drain_deferred(r, 0);
    dihos_script_release_gui(r);
}

static int sac_return(dihos_script_runner *r, const char *source, const char *expression)
{
    dihos_script_call_frame *frame = script_current_frame(r);
    const dihos_script_function *fn = &r->functions[frame->function_index];
    sac_parser p = {.runner = r, .calls = 1, .source = source, .at = expression};
    sac_value v = {SAC_NULL, 0, 0};
    if (*expression)
    {
        v = sac_parse(&p, 1, 1);
        if (!p.error && *p.at == ',')
        {
            unsigned count = 0, mark = 0;
            for (;;)
            {
                if (p.error) return sac_report(&p);
                p.used = mark;
                if (sac_append_record(&p, "", v)) return script_error(r, "return list too large"), -1;
                ++count;
                if (*p.at != ',') break;
                ++p.at;
                mark = p.used;
                v = sac_parse(&p, 1, 1);
            }
            v = sac_finish_collection(&p, 0, count, 0);
        }
        if (*p.at) sac_fail(&p, "unexpected text after return");
    }
    if (p.error) return sac_report(&p);
    if (!sac_compatible(fn->result_type, v.kind)) return script_error(r, "return type mismatch"), -1;
    if (fn->result_type) v.kind = fn->result_type;
    if (sac_drain_deferred(r, r->call_depth)) return script_error(r, "deferred command failed"), -1;
    if (r->task_result && r->call_depth == 1)
    {
        if (v.kind == SAC_TABLE || sac_pack(r->task_result->value, sizeof(r->task_result->value), v))
            return script_error(r, "invalid task result"), -1;
        r->task_result->number = v.number;
        r->task_result->kind = v.kind;
        r->call_depth = 0;
        r->finished = 1;
        r->exit_status = 0;
        return 0;
    }
    --r->call_depth;
    r->loop_depth = frame->loop_depth_base;
    r->pc = frame->return_pc - 1;
    r->expression_used = frame->expression_base;
    if (fn->shell_id)
    {
        script_set_status(r, 0);
        script_prompt_open(r, fn->shell_id);
        return 0;
    }
    if (frame->expression_call)
    {
        if (sac_save_operand(r, frame->function_index + 1, v))
            return script_error(r, "expression storage limit"), -1;
        r->pc = frame->resume_pc;
        script_set_status(r, 0);
        return 0;
    }
    const char *target = frame->return_target;
    if (*target && !script_is_void_name(target))
    {
        unsigned scope = r->scope_at[r->pc];
        dihos_script_var *slot = sac_binding(r, target, 0);
        if (slot && slot->immutable) return script_error(r, "cannot change a constant"), -1;
        int type = slot ? slot->declared : 0;
        if (sac_store(r, target, slot, scope, type, 0, v)) return -1;
    }
    ++r->pc;
    script_set_status(r, 0);
    return 0;
}

static int sac_assert_or_throw(dihos_script_runner *r, const char *line)
{
    int test = script_keyword(line, "assert");
    sac_parser p = {.runner = r, .calls = 1, .source = line, .at = line + (test ? 6 : 5)};
    sac_value v = sac_expression(&p);
    if (p.error) return sac_report(&p);
    if (!test || !sac_truth(v))
    {
        script_error(r, test ? "assertion failed" : v.kind == SAC_STRING ? v.text : "expected a string to throw");
        return -1;
    }
    script_set_status(r, 0);
    ++r->pc;
    return 0;
}

// Snapshot the fault while the failing module and call frame are still current.
// Bound individual text fields so even a long command can be caught.
static sac_value sac_error_value(sac_parser *p, const char *message)
{
    dihos_script_runner *r = p->runner;
    const dihos_script_module *source = &r->modules[script_module_at(r, r->pc)];
    const dihos_script_call_frame *frame = script_current_frame(r);
    char function[81], detail[240], path[160], command[128];
    script_copy(function, sizeof(function), frame ? r->functions[frame->function_index].name : "");
    script_copy(detail, sizeof(detail), message);
    script_copy(path, sizeof(path), source->path[0] ? source->path : "<draft>");
    script_copy(command, sizeof(command), r->lines[r->pc]);
    if (sac_append_record(p, "message", (sac_value){SAC_STRING, 0, detail}) ||
        sac_append_record(p, "status", (sac_value){SAC_INT, r->exit_status, 0}) ||
        sac_append_record(p, "source", (sac_value){SAC_STRING, 0, path}) ||
        sac_append_record(p, "line", (sac_value){SAC_INT, r->pc - source->start + 1, 0}) ||
        sac_append_record(p, "command", (sac_value){SAC_STRING, 0, command}) ||
        sac_append_record(p, "function", (sac_value){SAC_STRING, 0, function}))
        return sac_fail(p, "error too large");
    // Keep a bounded prefix of the innermost frames in the error value.
    // The uncaught diagnostic still walks the complete call stack.
    unsigned start = p->used, count = 0;
    for (unsigned i = r->call_depth; i && count < 4; --i)
    {
        char name[32];
        const dihos_script_call_frame *f = &r->call_frames[i - 1];
        script_copy(name, sizeof(name), r->functions[f->function_index].name);
        if (sac_append_record(p, "", (sac_value){SAC_STRING, 0, name}))
            return sac_fail(p, "error stack too large");
        ++count;
    }
    sac_value stack = sac_finish_collection(p, start, count, 0);
    p->used = start;
    if (p->error || sac_append_record(p, "stack", stack) ||
        sac_append_record(p, "depth", (sac_value){SAC_INT, r->call_depth, 0}))
        return sac_fail(p, "error stack too large");
    return sac_finish_collection(p, 0, 8, 1);
}

// Walk lexical parents, then call sites. Unwind only once a handler has been found.
static int sac_recover(dihos_script_runner *r)
{
    unsigned pc = r->pc, loops = r->loop_depth, depth = r->call_depth;
    const char *message = r->exit_text[0] ? r->exit_text : "script operation failed";
    while (pc < r->line_count && (!r->instruction_limit || r->instruction_count <= r->instruction_limit))
    {
        unsigned scope = r->scope_at[pc];
        while (scope)
        {
            unsigned start = scope - 1;
            if (script_line_kind(r->lines[start]) == SCRIPT_BLOCK_TRY)
            {
                unsigned handler = r->scope_end[start];
                while (loops && r->loop_frames[loops - 1].start_line > start &&
                       r->loop_frames[loops - 1].end_line < handler) --loops;
                char text[DIHOS_SCRIPT_LINE_CAP];
                script_copy(text, sizeof(text), r->lines[handler]);
                const char *name = script_trim(script_trim(text) + 5);
                sac_parser parser = {.runner = r};
                sac_value fault = {0};
                if (*name)
                {
                    fault = sac_error_value(&parser, message);
                    if (parser.error) break;
                }
                vs_log_failure(r, depth, message);
                sac_drain_deferred(r, depth + 1);
                r->call_depth = depth;
                r->loop_depth = loops;
                r->pc = handler + 1;
                r->finished = 0;
                int failed_status = r->exit_status;
                r->exit_status = 0;
                r->gui_wait_handle = 0;
                sac_leave_scopes(r);
                if (*name && sac_store(r, name, 0, (uint16_t)(handler + 1), SAC_DICT, 1, fault))
                    break;
                r->exit_text[0] = 0;
                script_set_status(r, failed_status);
                return 1;
            }
            scope = r->scope_at[start];
        }
        if (!depth || (r->task_result && depth == 1)) break;
        const dihos_script_call_frame *frame = &r->call_frames[--depth];
        pc = frame->return_pc - 1;
        loops = frame->loop_depth_base;
    }
    sac_drain_deferred(r, 0);
    if (vs_log_failure(r, 0, message)) return 0;
    script_source_error(r, script_module_at(r, r->pc), r->pc, message);
    for (unsigned i = r->call_depth; i; --i)
    {
        const dihos_script_call_frame *f = &r->call_frames[i - 1];
        unsigned caller = f->return_pc - 1;
        script_source_error(r, script_module_at(r, caller), caller, r->functions[f->function_index].name);
    }
    return 0;
}
