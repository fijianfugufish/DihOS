// Keep shell token handling separate from SAC's typed value representation.
static int dihos_cmd_value(dihos_shell_stage *stage)
{
    const char *command = stage->name, *action = strchr(command, ' ') + 1;
    int string = !strncmp(command, "string ", 7);
    const char *source = stage->positional[0], *arg = 0, *option = 0;
    uint32_t index = 0, count = UINT32_MAX, expected = 0;
    char input[DIHOS_SCRIPT_VAR_VALUE_CAP];
    if (string && stage->has_stdin)
    {
        if (stage->positional_count) goto usage;
        unsigned n = stage->stdin_len;
        if (n && stage->stdin_text[n - 1] == '\n')
        {
            --n;
            if (n && stage->stdin_text[n - 1] == '\r') --n;
        }
        if (n >= sizeof(input)) { terminal_error("String input exceeds the SAC value limit."); return -1; }
        memcpy(input, stage->stdin_text, n);
        input[n] = 0;
        source = input;
    }
    else if (!source) goto usage;
    unsigned positional = string && stage->has_stdin ? 0 : 1;
    if (!strcmp(action, "slice"))
    {
        const char *n = dihos_stage_named(stage, "count");
        if (dihos_parse_u32(dihos_stage_named(stage, "start"), &index) || !index ||
            (n && dihos_parse_u32(n, &count))) goto usage;
        expected = 1 + !!n;
    }
    else if (string)
    {
        if (!strcmp(action, "split") || !strcmp(action, "join"))
        {
            arg = dihos_stage_named(stage, "delim");
            if (!arg || (!*arg && !strcmp(action, "split"))) goto usage;
            if (stage->has_stdin) option = "lines";
            expected = 1;
        }
        else if (!strcmp(action, "replace"))
        {
            arg = dihos_stage_named(stage, "from");
            option = dihos_stage_named(stage, "to");
            if (!arg || !*arg || !option) goto usage;
            expected = 2;
        }
        else if (!strcmp(action, "contains") || !strcmp(action, "starts") || !strcmp(action, "ends") ||
                 !strcmp(action, "format"))
        {
            arg = dihos_stage_named(stage, !strcmp(action, "format") ? "pattern" : "value");
            if (!arg) goto usage;
            expected = 1;
        }
        else if (!strcmp(action, "pad"))
        {
            arg = dihos_stage_named(stage, "fill");
            option = dihos_stage_named(stage, "side");
            if (dihos_parse_u32(dihos_stage_named(stage, "width"), &count) ||
                count >= DIHOS_SCRIPT_VAR_VALUE_CAP || (arg && strlen(arg) != 1) ||
                (option && strcmp(option, "left") && strcmp(option, "right"))) goto usage;
            expected = 1 + !!arg + !!option;
        }
    }
    else if (!strncmp(command, "dict ", 5))
    {
        if (strcmp(action, "keys") && strcmp(action, "values")) arg = stage->positional[positional++];
    }
    else
    {
        if (!strcmp(action, "insert") || !strcmp(action, "remove"))
        {
            if (dihos_parse_u32(dihos_stage_named(stage, "index"), &index) || !index) goto usage;
            ++expected;
        }
        if (!strcmp(action, "insert") || !strcmp(action, "append"))
        {
            option = dihos_stage_named(stage, "expr");
            if (option) ++expected;
            else arg = stage->positional[positional++];
        }
        if (!strcmp(action, "sort"))
        {
            option = dihos_stage_named(stage, "order");
            if (option && strcmp(option, "asc") && strcmp(option, "desc")) goto usage;
            expected = !!option;
        }
    }
    if (stage->positional_count != positional || stage->named_count != expected) goto usage;
    return dihos_script_value_command(stage->session, command, source, arg, option, index, count, stage->typed_result);
usage:
    dihos_error3("usage: ", dihos_find_command(command)->usage, 0);
    return -1;
}
