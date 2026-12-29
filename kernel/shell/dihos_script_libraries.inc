static void script_source_error(dihos_script_runner *runner, uint8_t module, uint32_t line,
                                const char *message)
{
    char text[DIHOS_SHELL_PATH_CAP + 128u], number[16];
    ksb out;
    ksb_init(&out, text, sizeof(text));
    const dihos_script_module *source = &runner->modules[module];
    script_u32_to_dec(line - source->start + 1u, number, sizeof(number));
    ksb_puts(&out, source->path[0] ? source->path : "<draft>");
    ksb_putc(&out, ':');
    ksb_puts(&out, number);
    ksb_puts(&out, ": ");
    ksb_puts(&out, message);
    dihos_shell_session_error(runner->session, text);
}

static int script_read_module(dihos_script_runner *runner, const char *raw_path, uint8_t module)
{
    KFile file;
    char read_buf[512];
    char line_buf[DIHOS_SCRIPT_LINE_CAP];
    uint64_t file_size = 0u;
    uint64_t file_pos = 0u;
    uint32_t line_len = 0u;
    uint32_t got = 0u;
    if (kfile_open(&file, raw_path, KFILE_READ) != 0)
    {
        script_source_error(runner, module, runner->line_count, "unable to open script");
        return -1;
    }

    file_size = kfile_size(&file);
    line_buf[0] = 0;
    while (file_pos < file_size)
    {
        uint32_t want = (uint32_t)sizeof(read_buf);
        uint64_t remaining = file_size - file_pos;

        if (remaining < (uint64_t)want)
            want = (uint32_t)remaining;

        if (want == 0u)
            break;

        if (kfile_read(&file, read_buf, want, &got) != 0 || got == 0u)
        {
            kfile_close(&file);
            script_source_error(runner, module, runner->line_count, "script read failed");
            return -1;
        }

        file_pos += got;

        for (uint32_t i = 0u; i < got; ++i)
        {
            char ch = read_buf[i];

            if (ch == '\r')
                continue;
            if (ch == '\n')
            {
                if (script_finalize_line(runner, line_buf, &line_len) != 0)
                {
                    kfile_close(&file);
                    script_source_error(runner, module, runner->line_count, "script has too many lines");
                    return -1;
                }
                continue;
            }
            if (line_len + 1u >= sizeof(line_buf))
            {
                kfile_close(&file);
                script_source_error(runner, module, runner->line_count, "script line is too long");
                return -1;
            }
            line_buf[line_len++] = ch;
            line_buf[line_len] = 0;
        }
    }

    kfile_close(&file);

    if (line_len > 0u && script_finalize_line(runner, line_buf, &line_len) != 0)
    {
        script_source_error(runner, module, runner->line_count, "script has too many lines");
        return -1;
    }

    return 0;
}

#define SCRIPT_BUILTIN_GUI UINT8_MAX

static int script_parse_include(char *line, char **path, char **alias)
{
    char *cursor = script_trim(line + 7u);
    const int quoted = *cursor == '"';
    *path = script_next_token(&cursor);
    if (!*path || !**path) return -1;
    if (!quoted && !strcmp(*path, "gui") && !*script_trim(cursor))
    {
        *alias = *path;
        return 1;
    }
    char *as = script_next_token(&cursor);
    *alias = script_next_token(&cursor);
    const size_t len = strlen(*path);
    if (!quoted || len < 5u || strcmp(*path + len - 4u, ".sac") ||
        !as || strcmp(as, "as") || !*alias || !script_name_valid(*alias) ||
        strlen(*alias) >= DIHOS_SCRIPT_FUNC_NAME_CAP || script_next_token(&cursor))
        return -1;
    return 0;
}

static int script_import_index(const dihos_script_runner *runner, uint8_t source, const char *alias)
{
    for (uint8_t i = 0; i < runner->import_count; ++i)
        if (runner->imports[i].source == source && !strcmp(runner->imports[i].alias, alias))
            return i;
    return -1;
}

typedef struct script_import_workspace
{
    char work[DIHOS_SCRIPT_LINE_CAP];
    char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP], directory[DIHOS_SHELL_PATH_CAP];
} script_import_workspace;

static int script_equal_path(const char *a, const char *b)
{
    while (*a && *b && script_lower_ascii(*a) == script_lower_ascii(*b)) { ++a; ++b; }
    return *a == *b;
}

// Join before resolving declarations. Keep the consumed rows as blanks so
// block targets and diagnostics still use physical source line numbers.
static int script_join_pipelines(dihos_script_runner *runner, uint8_t source)
{
    const dihos_script_module *module = &runner->modules[source];
    for (uint32_t i = module->start; i < module->end; ++i)
    {
        char *line = runner->lines[i];
        uint32_t length = (uint32_t)strlen(line);
        while (sac_trailing_pipe(line, length))
        {
            char *next = i + 1 < module->end ? script_trim(runner->lines[i+1]) : NULL;
            if (!next || !*next || *next == '#' || script_keyword(next, "end") ||
                script_keyword(next, "else") || script_keyword(next, "fn") || script_keyword(next, "include"))
            {
                script_source_error(runner, source, i, "expected a pipeline stage on the next line");
                return -1;
            }
            while (length && script_is_space(line[length-1])) --length;
            const uint32_t extra = (uint32_t)strlen(next);
            if (length + 1u + extra >= DIHOS_SCRIPT_LINE_CAP)
            {
                script_source_error(runner, source, i+1, "continued pipeline exceeds the script line limit");
                return -1;
            }
            line[length++] = ' ';
            memcpy(line + length, next, extra + 1u);
            length += extra;
            runner->lines[++i][0] = 0;
        }
    }
    return 0;
}

static int script_load_imports(dihos_script_runner *runner, uint8_t source, script_import_workspace *scratch)
{
    dihos_script_module *module = &runner->modules[source];
    if (script_join_pipelines(runner, source)) return -1;
    module->loading = 1u;
    uint32_t depth = 0u;
    for (uint32_t i = module->start; i < module->end; ++i)
    {
        script_copy(scratch->work, sizeof(scratch->work), runner->lines[i]);
        char *line = script_trim(scratch->work);
        if (!script_keyword(line, "include"))
        {
            const int kind = script_line_kind(line);
            if (script_is_block_start(kind)) ++depth;
            if (kind == SCRIPT_BLOCK_END && depth) --depth;
            continue;
        }
        if (depth)
        {
            script_source_error(runner, source, i, "include must be at the top level");
            return -1;
        }
        char *path, *alias;
        const int builtin = script_parse_include(line, &path, &alias);
        const char *error = "invalid include (expected include gui or include \"path.sac\" as alias)";
        if (builtin < 0) goto fail;
        uint8_t target = SCRIPT_BUILTIN_GUI;
        if (!builtin)
        {
            char *directory = scratch->directory;
            script_copy(directory, sizeof(scratch->directory), module->path[0] ? module->path : runner->session->cwd);
            if (module->path[0])
            {
                size_t length = strlen(directory);
                while (length > 1u && directory[length - 1u] != '/') --length;
                directory[length > 1u ? length - 1u : length] = 0;
            }
            error = "invalid library path";
            if (dihos_path_resolve_raw(directory, path, scratch->friendly, sizeof(scratch->friendly),
                                       scratch->raw, sizeof(scratch->raw))) goto fail;
            for (target = 0; target < runner->module_count; ++target)
                if (script_equal_path(runner->modules[target].path, scratch->friendly)) break;
            error = "circular library include";
            if (target < runner->module_count && runner->modules[target].loading) goto fail;
        }
        const int previous = script_import_index(runner, source, alias);
        if (previous >= 0)
        {
            if (runner->imports[previous].target == target) continue;
            error = "conflicting library alias";
            goto fail;
        }
        error = "too many library imports";
        if (runner->import_count >= DIHOS_SCRIPT_MAX_IMPORTS) goto fail;
        const int load = target == runner->module_count;
        if (load && target >= DIHOS_SCRIPT_MAX_MODULES)
        {
            error = "too many library files";
            goto fail;
        }
        dihos_script_import *entry = &runner->imports[runner->import_count++];
        entry->source = source;
        entry->target = target;
        script_copy(entry->alias, sizeof(entry->alias), alias);
        if (load)
        {
            ++runner->module_count;
            dihos_script_module *library = &runner->modules[target];
            script_copy(library->path, sizeof(library->path), scratch->friendly);
            library->start = runner->line_count;
            if (script_read_module(runner, scratch->raw, target))
            {
                error = "could not load the included library";
                goto fail;
            }
            library->end = runner->line_count;
            if (script_load_imports(runner, target, scratch)) return -1;
        }
        continue;
fail:
        script_source_error(runner, source, i, error);
        return -1;
    }
    module->loading = 0u;
    return 0;
}

static int script_prepare(dihos_script_runner *runner)
{
    runner->module_count = 1u;
    runner->modules[0].end = runner->line_count;
    script_import_workspace scratch;
    if (script_load_imports(runner, 0, &scratch)) return -1;
    for (uint8_t module = 0; module < runner->module_count; ++module)
    {
        for (uint32_t i = runner->modules[module].start; i < runner->modules[module].end; ++i)
        {
            char work[DIHOS_SCRIPT_LINE_CAP];
            script_copy(work, sizeof(work), runner->lines[i]);
            char *line = script_trim(work);
            if (*line == ':' && script_register_label(runner, i, script_trim(line + 1u)))
            {
                script_source_error(runner, module, i, "invalid or duplicate script label");
                return -1;
            }
        }
        if (script_validate_and_index(runner, module))
        {
            script_source_error(runner, module, runner->pc, "invalid declaration or control flow");
            return -1;
        }
    }
    runner->pc = 0u;
    script_set_builtin_vars(runner);
    runner->loaded = 1u;
    return 0;
}
