// A shell suspends its original runner. Command bodies use ordinary SAC frames.
static void script_prompt_open(dihos_script_runner *r, unsigned id)
{
    const dihos_script_prompt *prompt = &r->prompts[id - 1];
    r->active_prompt = id;
    r->pc = prompt->header;
    r->waiting_input = 1;
    r->input_var[0] = 0;
    ksb b;
    ksb_init(&b, r->input_prompt, sizeof(r->input_prompt));
    ksb_puts(&b, prompt->name);
    ksb_puts(&b, "> ");
}

static void script_prompt_help(dihos_script_runner *r, const char *name)
{
    int found = 0;
    for (unsigned i = 0; i < r->function_count; ++i)
    {
        const dihos_script_function *fn = &r->functions[i];
        if (fn->shell_id != r->active_prompt || (name && strcmp(name, fn->name))) continue;
        const char *signature = r->lines[fn->entry_line - 1];
        while (script_is_space(*signature)) ++signature;
        signature += 7;
        while (script_is_space(*signature)) ++signature;
        dihos_shell_session_print(r->session, signature);
        if (fn->entry_line < fn->end_line)
        {
            const char *note = r->lines[fn->entry_line];
            while (script_is_space(*note)) ++note;
            if (*note == '#')
            {
                dihos_shell_session_print_inline(r->session, "  ");
                dihos_shell_session_print(r->session, note + 1);
            }
        }
        found = 1;
    }
    for (unsigned i = 0; i < r->prompt_count; ++i)
    {
        const dihos_script_prompt *child = &r->prompts[i];
        if (child->parent != r->active_prompt || (name && strcmp(name, child->name))) continue;
        dihos_shell_session_print_inline(r->session, child->name);
        dihos_shell_session_print(r->session, "  Open nested shell");
        found = 1;
    }
    if (!name || !strcmp(name, "help")) dihos_shell_session_print(r->session, "help [command]  Show command signatures");
    else if (!found && strcmp(name, "quit")) dihos_shell_session_error(r->session, "No such command in this shell.");
    if (!name || !strcmp(name, "quit")) dihos_shell_session_print(r->session, "quit  Return to the caller");
}

int dihos_script_prompt_complete(const dihos_script_runner *r, const char *line, char *suffix, uint32_t cap)
{
    if (!r || !r->active_prompt || !line || !suffix || !cap) return 0;
    while (script_is_space(*line)) ++line;
    if (!strncmp(line, "help ", 5))
    {
        line += 5;
        while (script_is_space(*line)) ++line;
    }
    size_t prefix = strlen(line), shared = 0;
    if (!prefix) return 0;
    const char *match = 0;
    unsigned matches = 0;
    for (unsigned i = 0; i < 2u + r->function_count + r->prompt_count; ++i)
    {
        const char *candidate;
        if (i < 2) candidate = i ? "quit" : "help";
        else if (i < 2 + r->function_count)
        {
            const dihos_script_function *fn = &r->functions[i - 2];
            if (fn->shell_id != r->active_prompt) continue;
            candidate = fn->name;
        }
        else
        {
            const dihos_script_prompt *prompt = &r->prompts[i - 2 - r->function_count];
            if (prompt->parent != r->active_prompt) continue;
            candidate = prompt->name;
        }
        if (strncmp(candidate, line, prefix)) continue;
        if (!matches++) { match = candidate; shared = strlen(match); }
        else
        {
            size_t n = prefix;
            while (n < shared && candidate[n] == match[n]) ++n;
            shared = n;
        }
    }
    if (!matches || shared - prefix + 1u + (matches == 1) > cap) return 0;
    size_t n = shared - prefix;
    memcpy(suffix, match + prefix, n);
    if (matches == 1) suffix[n++] = ' ';
    suffix[n] = 0;
    return n != 0;
}

static int script_prompt_submit(dihos_script_runner *r, const char *text)
{
    char buffer[DIHOS_SCRIPT_LINE_CAP];
    const char *words[DIHOS_SCRIPT_FUNC_MAX_ARGS + 1];
    dihos_script_prompt *current = &r->prompts[r->active_prompt - 1];
    if (strlen(text) >= sizeof(buffer))
    {
        dihos_shell_session_error(r->session, "Command line too long.");
        return 0;
    }
    script_copy(buffer, sizeof(buffer), text);
    int count = dihos_shell_parse_words(buffer, words, DIHOS_SCRIPT_FUNC_MAX_ARGS + 1);
    if (!count) return 0;
    if (count < 0)
    {
        dihos_shell_session_error(r->session, "Enter one command. Quote arguments containing spaces or operators.");
        return 0;
    }
    if (!strcmp(words[0], "quit") && count == 1)
    {
        if (current->parent) script_prompt_open(r, current->parent);
        else
        {
            r->pc = r->scope_end[current->header] + 1;
            r->active_prompt = r->waiting_input = 0;
            r->input_prompt[0] = 0;
        }
        return 0;
    }
    if (!r->session->settings.private_history && !dihos_history_sensitive(text))
        dihos_mode_history_push(&current->history, text);
    if (!strcmp(words[0], "help") && count <= 2)
    {
        script_prompt_help(r, count == 2 ? words[1] : 0);
        return 0;
    }
    for (unsigned i = 0; i < r->prompt_count; ++i)
        if (r->prompts[i].parent == r->active_prompt && !strcmp(words[0], r->prompts[i].name) && count == 1)
        {
            script_prompt_open(r, i + 1);
            return 0;
        }
    for (unsigned i = 0; i < r->function_count; ++i)
    {
        const dihos_script_function *fn = &r->functions[i];
        if (fn->shell_id != r->active_prompt || strcmp(words[0], fn->name)) continue;
        char *args[DIHOS_SCRIPT_FUNC_MAX_ARGS];
        for (int a = 1; a < count; ++a) args[a - 1] = (char *)words[a];
        unsigned id = r->active_prompt;
        r->active_prompt = r->waiting_input = 0;
        r->input_prompt[0] = 0;
        if (sac_shell_call(r, i, args, count - 1, ""))
        {
            dihos_shell_session_error(r->session, r->exit_text);
            r->finished = 0;
            r->exit_status = 0;
            r->exit_text[0] = 0;
            script_prompt_open(r, id);
            script_prompt_help(r, fn->name);
        }
        return 0;
    }
    dihos_shell_session_error(r->session, "Unknown command or arguments. Use help for this shell.");
    return 0;
}
