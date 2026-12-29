static int dihos_complete_suffix(const char *prefix, const char *const *values, uint32_t count,
                                 char ending, char *suffix, uint32_t cap)
{
    char complete[128];
    if (!*prefix && count == 1u)
    {
        ksb result;
        ksb_init(&result, complete, sizeof(complete));
        ksb_puts(&result, values[0]);
        if (ending && result.len && complete[result.len - 1u] != '=') ksb_putc(&result, ending);
        if (result.overflow) return 0;
    }
    else if (!dihos_complete_choices(prefix, complete, sizeof(complete), values, count, ending)) return 0;
    dihos_copy_trunc(suffix, cap, complete + strlen(prefix));
    return suffix[0] != 0;
}

// Return handled even on zero matches, so generic variable completion
// cannot suggest an incompatible scalar in a collection position.
int dihos_shell_complete_reference(const dihos_shell_session *session, const dihos_script_var *vars,
                                   uint32_t count, const char *line, char *suffix, uint32_t cap)
{
    const char *end = line + strlen(line), *name = end;
    while (name > line && ((name[-1] >= 'a' && name[-1] <= 'z') ||
           (name[-1] >= 'A' && name[-1] <= 'Z') || (name[-1] >= '0' && name[-1] <= '9') || name[-1] == '_'))
        --name;
    if (!cap || name == line || name[-1] != '$') return 0;
    enum dihos_argument_kind kind = dihos_shell_argument_kind(line, (uint32_t)(name - line - 1));
    if (kind != DIHOS_ARG_TABLE && kind != DIHOS_ARG_LIST && kind != DIHOS_ARG_DICT) return 0;
    unsigned typed = (unsigned)(end - name), shared = 0;
    const char *first = 0;
    const dihos_named_table *table = session->tables;
    for (unsigned i = 0; kind == DIHOS_ARG_TABLE ? table != 0 : i < count; ++i)
    {
        const char *candidate;
        unsigned length;
        if (kind == DIHOS_ARG_TABLE)
        {
            candidate = table->name;
            table = table->next;
            if (strchr(candidate, '-') || (*candidate >= '0' && *candidate <= '9')) continue;
            length = (unsigned)strlen(candidate);
        }
        else
        {
            candidate = vars[i].name;
            length = (unsigned)strlen(candidate);
            if (kind == DIHOS_ARG_LIST && length > 6 && !strcmp(candidate + length - 6, "_count") &&
                vars[i].kind == SAC_INT && vars[i].number >= 0) length -= 6;
            else if (vars[i].kind != (kind == DIHOS_ARG_LIST ? SAC_LIST : SAC_DICT)) continue;
        }
        if (length < typed || strncmp(candidate, name, typed)) continue;
        if (!first) { first = candidate; shared = length; }
        else
        {
            if (length < shared) shared = length;
            unsigned j = typed;
            while (j < shared && first[j] == candidate[j]) ++j;
            shared = j;
        }
    }
    suffix[0] = 0;
    if (first && shared > typed && shared - typed < cap)
    {
        memcpy(suffix, first + typed, shared - typed);
        suffix[shared - typed] = 0;
    }
    return 1;
}

static int dihos_complete_file(const char *cwd, const char *word, int dirs_only,
                               int scripts_only, char *suffix, uint32_t cap)
{
    char path[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    uint32_t size = 0;
    int quoted = 0;
    for (; *word; ++word)
    {
        if (*word == '"') { quoted = !quoted; continue; }
        if (*word == '\\' && word[1]) ++word;
        if (size + 1u >= sizeof(path)) return 0;
        path[size++] = *word;
    }
    path[size] = 0;
    uint32_t split = size;
    while (split && path[split - 1u] != '/') --split;
    char prefix[256];
    if (size - split >= sizeof(prefix)) return 0;
    dihos_copy_trunc(prefix, sizeof(prefix), path + split);
    path[split] = 0;
    if (dihos_path_resolve_raw(cwd, split ? path : ".", friendly, sizeof(friendly), raw, sizeof(raw)))
        return 0;
    KDir dir;
    if (kdir_open(&dir, raw)) return 0;
    kdirent entry;
    char shared[256];
    const uint32_t length = (uint32_t)strlen(prefix);
    uint32_t matches = 0;
    int folder = 0;
    while (kdir_next(&dir, &entry) > 0)
    {
        if (strncmp(entry.name, prefix, length) || (dirs_only && !entry.is_dir) ||
            (scripts_only && !entry.is_dir && !dihos_has_sac_extension(entry.name))) continue;
        if (!matches)
        {
            dihos_copy_trunc(shared, sizeof(shared), entry.name);
            folder = entry.is_dir;
        }
        else
        {
            uint32_t i = length;
            while (shared[i] && shared[i] == entry.name[i]) ++i;
            shared[i] = 0;
        }
        ++matches;
        if (matches > 1u && !shared[length]) break;
    }
    kdir_close(&dir);
    if (!matches) return 0;
    ksb output;
    ksb_init(&output, suffix, cap);
    for (const char *p = shared + length; *p; ++p)
    {
        if (*p == '"' || *p == '\\' || (!quoted && (dihos_is_space(*p) || strchr("|&;>^=#", *p))))
            ksb_putc(&output, '\\');
        ksb_putc(&output, *p);
    }
    if (matches == 1u)
    {
        if (folder) ksb_putc(&output, '/');
        else
        {
            if (quoted) ksb_putc(&output, '"');
            ksb_putc(&output, ' ');
        }
    }
    if (output.overflow) suffix[0] = 0;
    return suffix[0] != 0;
}

int dihos_shell_complete_arguments(const dihos_shell_session *session, uint32_t kind,
                                   const char *input, char *suffix, uint32_t cap)
{
    return session ? dihos_shell_complete_arguments_at(session, session->cwd, kind, input, suffix, cap) : 0;
}

int dihos_shell_complete_arguments_at(const dihos_shell_session *session, const char *cwd, uint32_t kind,
                                   const char *input, char *suffix, uint32_t cap)
{
    if (!session || !input || !suffix || cap < 2u) return 0;
    suffix[0] = 0;
    if (kind == DIHOS_MODE_ARCHIVE || kind == DIHOS_MODE_NETWORK || kind == DIHOS_MODE_PROCESS)
    {
        char expanded[DIHOS_SHELL_LINE_CAP];
        ksb b;
        ksb_init(&b, expanded, sizeof(expanded));
        ksb_puts(&b, dihos_prompt_group(kind));
        ksb_putc(&b, ' ');
        ksb_puts(&b, input);
        if (b.overflow || !strchr(input, ' ') || strchr(input, '|') || strchr(input, ';')) return 0;
        return dihos_shell_complete_arguments_at(session, cwd, DIHOS_MODE_NONE, expanded, suffix, cap);
    }
    const int tool_mode = kind == DIHOS_MODE_DATA || kind == DIHOS_MODE_JOBS;
    if (kind != DIHOS_MODE_NONE && kind != DIHOS_MODE_SAC && !tool_mode) return 0;
    const char *start = input;
    const char *word = input;
    int quoted = 0, redirect = 0;
    for (const char *p = input; *p; ++p)
    {
        if (*p == '\\' && p[1]) { ++p; continue; }
        if (*p == '"') quoted = !quoted;
        else if (!quoted && strchr("|&;", *p))
        {
            if (tool_mode) return 0;
            start = word = p + 1;
            redirect = 0;
        }
        else if (!quoted && *p == '>')
        {
            if (tool_mode) return 0;
            word = p + 1;
            redirect = 1;
        }
        else if (!quoted && dihos_is_space(*p)) word = p + 1;
    }
    if (redirect) return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
    while (dihos_is_space(*start)) ++start;
    uint32_t selector = 0u;
    if (*start == '^')
    {
        if (tool_mode) return 0;
        const char *number = start + 1u;
        if (dihos_is_space(*number)) selector = 1u;
        else if (*number != '^')
        {
            while (*number >= '0' && *number <= '9' && selector < 100000u)
                selector = selector * 10u + (uint32_t)(*number++ - '0');
            if (!dihos_is_space(*number)) selector = 0u;
        }
        while (*start && !dihos_is_space(*start)) ++start;
        while (dihos_is_space(*start)) ++start;
    }
    if (word <= start) return 0;
    char before[DIHOS_SHELL_LINE_CAP];
    if ((size_t)(word - start) >= sizeof(before)) return 0;
    memcpy(before, start, (size_t)(word - start));
    before[word - start] = 0;
    const char *words[8];
    const int count = dihos_shell_parse_words(before, words, 8);
    if (count < 1) return 0;
    if (!tool_mode && count == 1 && !strcmp(words[0], "include"))
    {
        static const char *const libraries[] = {"gui"};
        return *word == '"' ? dihos_complete_file(cwd, word, 0, 1, suffix, cap) :
                             dihos_complete_suffix(word, libraries, 1u, ' ', suffix, cap);
    }
    if (!tool_mode && count == 2 && !strcmp(words[0], "include") &&
        words[1][0] && dihos_has_sac_extension(words[1]))
    {
        static const char *const as[] = {"as"};
        return dihos_complete_suffix(word, as, 1u, ' ', suffix, cap);
    }
    const char *group = words[0];
    const char *action = count > 1 ? words[1] : "";
    if (!tool_mode && count == 2 && !strcmp(group, "terminal"))
    {
        if (!strcmp(action, "path")) return dihos_complete_file(cwd, word, 1, 0, suffix, cap);
        if (!strcmp(action, "history") || !strcmp(action, "profile"))
        {
            static const char *const flags[] = {"on", "off", "clear"};
            return dihos_complete_suffix(word, flags, !strcmp(action, "profile") ? 2 : 3, ' ', suffix, cap);
        }
    }
    if (!tool_mode && count >= 2 && (!strcmp(group, "string") || !strcmp(group, "lists")))
    {
        static const struct { const char *action; const char *options[5]; } options[] = {
            {"split", {"delim="}}, {"join", {"delim="}}, {"slice", {"start=", "count="}},
            {"pad", {"width=", "fill=", "side=left", "side=right"}}, {"format", {"pattern="}},
            {"replace", {"from=", "to="}}, {"starts", {"value="}}, {"ends", {"value="}},
            {"contains", {"value="}}, {"sort", {"order=asc", "order=desc"}},
            {"append", {"expr="}}, {"insert", {"expr=", "index="}}, {"remove", {"index="}}
        };
        for (unsigned i = 0; i < sizeof(options) / sizeof(*options); ++i)
            if (!strcmp(action, options[i].action))
            {
                unsigned n = 0;
                while (options[i].options[n]) ++n;
                return dihos_complete_suffix(word, options[i].options, n, ' ', suffix, cap);
            }
    }
    if (tool_mode && count == 2 && *word == '$' && (!strcmp(group, "lists") || !strcmp(group, "tables")))
    {
        uint32_t *n = 0;
        const dihos_script_var *vars = session->io.variables ? session->io.variables(&n, session->io.user) : 0;
        return dihos_shell_complete_reference(session, vars, vars && n ? *n : 0, input, suffix, cap) && *suffix;
    }
    if (count == 2 && !strcmp(group, "tables") &&
        (!strcmp(action, "show") || !strcmp(action, "drop") || !strcmp(action, "schema")))
    {
        const char *choices[DIHOS_TABLE_STORE_MAX];
        uint32_t n = 0u;
        for (const dihos_named_table *table = session->tables; table; table = table->next)
            choices[n++] = table->name;
        return dihos_complete_suffix(word, choices, n, ' ', suffix, cap);
    }
    if ((kind == DIHOS_MODE_JOBS || (!tool_mode && !strcmp(group, "jobs"))) &&
        (kind == DIHOS_MODE_JOBS ? count == 1 : count == 2))
    {
        const char *verb = kind == DIHOS_MODE_JOBS ? group : action;
        if (!strcmp(verb, "info") || !strcmp(verb, "restart") || !strcmp(verb, "watch") || !strcmp(verb, "cancel") || !strcmp(verb, "status") ||
            !strcmp(verb, "output") || !strcmp(verb, "reply") || !strcmp(verb, "attach") ||
            !strcmp(verb, "foreground") || !strcmp(verb, "wait") || !strcmp(verb, "background") ||
            !strcmp(verb, "pause") || !strcmp(verb, "resume") || !strcmp(verb, "detach"))
        {
            dihos_job_info jobs[16];
            char ids[16][12];
            const char *values[16];
            const uint32_t n = dihos_shell_jobs_snapshot(jobs, 16u);
            for (uint32_t i = 0; i < n; ++i)
            {
                dihos_u64_to_dec(jobs[i].id, ids[i], sizeof(ids[i]));
                values[i] = ids[i];
            }
            return dihos_complete_suffix(word, values, n, ' ', suffix, cap);
        }
    }
    if ((!tool_mode && !strcmp(group, "rows") && !strcmp(action, "select")) ||
        (kind == DIHOS_MODE_DATA && !strcmp(group, "select")))
    {
        if (!strncmp(word, "columns=", 8u))
        {
            static const char *const fields[] = {"name", "bytes", "kind"};
            const char *field = word + 8u;
            for (const char *p = field; *p; ++p) if (*p == ',') field = p + 1;
            if (selector && session->io.replay_columns)
            {
                char labels[512];
                const char *choices[DIHOS_TABLE_COLS];
                const uint32_t n = session->io.replay_columns(selector, labels, sizeof(labels), session->io.user);
                char *label = labels;
                for (uint32_t i = 0; i < n && i < DIHOS_TABLE_COLS; ++i)
                {
                    choices[i] = label;
                    while (*label) { *label = dihos_lower_ascii(*label); ++label; }
                    ++label;
                }
                return n <= DIHOS_TABLE_COLS ? dihos_complete_suffix(field, choices, n, 0, suffix, cap) : 0;
            }
            return dihos_complete_suffix(field, fields, 3u, 0, suffix, cap);
        }
    }
    if (tool_mode)
    {
        if (kind == DIHOS_MODE_DATA && count == 1 && !strcmp(group, "load"))
            return dihos_complete_file(cwd, word, 1, 0, suffix, cap);
        if (kind == DIHOS_MODE_JOBS && count <= 2 && !strcmp(group, "copy"))
            return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
        return 0;
    }
    if ((!strcmp(group, "rows") && (!strcmp(action, "where") || !strcmp(action, "sort") ||
         !strcmp(action, "compute") || !strcmp(action, "join") || !strcmp(action, "rename") ||
         !strcmp(action, "filter") || !strcmp(action, "distinct") || !strcmp(action, "group") ||
         !strcmp(action, "aggregate") || !strcmp(action, "take") || !strcmp(action, "select") || !strcmp(action, "values"))) ||
        (!strcmp(group, "text") && (!strcmp(action, "count") || !strcmp(action, "head") ||
                                    !strcmp(action, "match") || !strcmp(action, "field"))))
    {
        char complete[256];
        if (!strcmp(group, "rows"))
        {
            if (dihos_shell_mode_complete(DIHOS_MODE_DATA, start + (action - before), complete, sizeof(complete)))
            {
                dihos_copy_trunc(suffix, cap, complete + strlen(start + (action - before)));
                return 1;
            }
        }
        else
        {
            static const char *const count_opts[] = {"mode=lines", "mode=words", "mode=chars"};
            static const char *const head_opts[] = {"lines="};
            static const char *const match_opts[] = {"match=", "ignore_case=yes", "invert=yes", "number=yes"};
            static const char *const field_opts[] = {"field=", "delim=", "delim=space", "delim=tab"};
            if (!strcmp(action, "count")) return dihos_complete_suffix(word, count_opts, 3u, ' ', suffix, cap);
            if (!strcmp(action, "head")) return dihos_complete_suffix(word, head_opts, 1u, ' ', suffix, cap);
            if (!strcmp(action, "field")) return dihos_complete_suffix(word, field_opts, 4u, ' ', suffix, cap);
            return dihos_complete_suffix(word, match_opts, 4u, ' ', suffix, cap);
        }
    }
    if (!strcmp(group, "system") && !strcmp(action, "run") && count >= 3 &&
        *word && !strncmp("background=yes", word, strlen(word)))
    {
        static const char *const options[] = {"background=yes"};
        return dihos_complete_suffix(word, options, 1u, ' ', suffix, cap);
    }
    if (!strcmp(group, "system") && !strcmp(action, "protect"))
    {
        if (count == 2)
        {
            static const char *const actions[] = {"add", "list", "remove"};
            return dihos_complete_suffix(word, actions, 3u, ' ', suffix, cap);
        }
        if (count == 3 && (!strcmp(words[2], "add") || !strcmp(words[2], "remove")))
            return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
    }
    if (!strcmp(group, "archive") && count >= 2)
    {
        if (count == 2 || !strcmp(action, "create")) return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
        if (!strcmp(action, "extract"))
        {
            if (count == 3) return dihos_complete_file(cwd, word, 1, 0, suffix, cap);
            static const char *const flags[] = {"apply=yes", "unsafe=yes"};
            return dihos_complete_suffix(word, flags, 2, ' ', suffix, cap);
        }
    }
    if (count == 1 && !strcmp(group, "dite"))
        return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
    if (count == 2 && (!strcmp(group, "files") || (!strcmp(group, "text") && !strcmp(action, "page")) ||
                       (!strcmp(group, "system") && !strcmp(action, "run"))))
    {
        const int directories = !strcmp(action, "copy-to") || !strcmp(action, "go") || !strcmp(action, "list") ||
                                !strcmp(action, "browse") || !strcmp(action, "pick") ||
                                !strcmp(action, "tree") || !strcmp(action, "find");
        return dihos_complete_file(cwd, word, directories, 0, suffix, cap);
    }
    if (count == 3 && !strcmp(group, "files") &&
        (!strcmp(action, "copy") || !strcmp(action, "move") || !strcmp(action, "compare")))
        return dihos_complete_file(cwd, word, 0, 0, suffix, cap);
    return 0;
}
