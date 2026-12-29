// A direct capture stores the packed SAC value. Ordinary pipes and display
// receive text, with one line per list item.
static sac_value sac_split_text(sac_parser *p, const char *text, const char *delimiter)
{
    unsigned count = 0, width = (unsigned)strlen(delimiter);
    for (;;)
    {
        const char *end = strstr(text, delimiter);
        unsigned n = end ? (unsigned)(end - text) : (unsigned)strlen(text);
        if (n >= sizeof(p->display)) return sac_fail(p, "split item too large");
        memcpy(p->display, text, n);
        p->display[n] = 0;
        if (sac_append_record(p, "", (sac_value){SAC_STRING, 0, p->display}))
            return sac_fail(p, "split result exceeds the SAC value limit");
        ++count;
        if (!end) return sac_finish_collection(p, 0, count, 0);
        text = end + width;
    }
}

static sac_value sac_string_action(sac_parser *p, const char *action, const char *text,
                                   const char *arg, const char *option, unsigned index, unsigned count)
{
    unsigned len = (unsigned)strlen(text);
    if (!strcmp(action, "length")) return (sac_value){SAC_INT, len, 0};
    if (!strcmp(action, "split")) return sac_split_text(p, text, arg);
    if (!strcmp(action, "contains")) return (sac_value){SAC_BOOL, strstr(text, arg) != 0, 0};
    if (!strcmp(action, "starts")) return (sac_value){SAC_BOOL, !strncmp(text, arg, strlen(arg)), 0};
    if (!strcmp(action, "ends"))
    {
        unsigned n = (unsigned)strlen(arg);
        return (sac_value){SAC_BOOL, n <= len && !strcmp(text + len - n, arg), 0};
    }
    ksb b;
    ksb_init(&b, p->display, sizeof(p->display));
    if (!strcmp(action, "slice") || !strcmp(action, "trim"))
    {
        if (index)
        {
            if (index - 1 > len) return sac_fail(p, "start exceeds the string length plus one");
            text += index - 1;
            len -= index - 1;
            if (len > count) len = count;
        }
        else
        {
            while (len && (unsigned char)*text <= ' ') { ++text; --len; }
            while (len && (unsigned char)text[len - 1] <= ' ') --len;
        }
        for (unsigned i = 0; i < len; ++i) ksb_putc(&b, text[i]);
    }
    else if (!strcmp(action, "pad"))
    {
        int left = option && !strcmp(option, "left");
        if (!left) ksb_puts(&b, text);
        for (unsigned i = len; i < count; ++i) ksb_putc(&b, arg ? *arg : ' ');
        if (left) ksb_puts(&b, text);
    }
    else if (!strcmp(action, "upper") || !strcmp(action, "lower"))
    {
        for (; *text; ++text)
        {
            char c = *text;
            if (*action == 'l') c = script_lower_ascii(c);
            else if (c >= 'a' && c <= 'z') c -= 'a' - 'A';
            ksb_putc(&b, c);
        }
    }
    else
    {
        const char *pattern = arg, *replacement = option;
        if (!strcmp(action, "format")) { replacement = text; text = arg; pattern = "{}"; }
        if (!strcmp(action, "join")) { pattern = "\n"; replacement = arg; }
        unsigned n = (unsigned)strlen(pattern);
        while (*text && !b.overflow)
        {
            if (!strncmp(text, pattern, n)) { ksb_puts(&b, replacement); text += n; }
            else ksb_putc(&b, *text++);
        }
    }
    if (b.overflow) return sac_fail(p, "string exceeds the SAC value limit");
    return (sac_value){SAC_STRING, 0, p->display};
}

static sac_value sac_dict_action(sac_parser *p, const char *action, const char *name, const char *arg)
{
    dihos_script_var *binding = sac_resolve(p, name);
    if (!binding || binding->kind != SAC_DICT) return sac_fail(p, "expected a dictionary variable");
    sac_value source = sac_read(binding), other = {0};
    int merge = !strcmp(action, "merge"), remove = !strcmp(action, "remove");
    if (merge)
    {
        binding = sac_resolve(p, arg);
        if (!binding || binding->kind != SAC_DICT) return sac_fail(p, "expected a second dictionary variable");
        other = sac_read(binding);
    }
    else if (arg)
    {
        sac_value item = sac_lookup(source, arg, 0);
        if (!item.kind) return sac_fail(p, "dictionary key not found");
        if (!remove) return item;
    }
    unsigned count = 0;
    for (unsigned pass = 0; pass <= (unsigned)merge; ++pass)
    {
        sac_value input = pass ? other : source;
        const char *cursor = sac_records(input);
        for (unsigned i = 0; i < (unsigned)input.number; ++i)
        {
            const char *key;
            sac_value value = sac_next_record(&cursor, &key);
            if (remove && !strcmp(key, arg)) continue;
            if (merge)
            {
                sac_value duplicate = sac_lookup(pass ? source : other, key, 0);
                if (duplicate.kind && pass) continue;
                if (duplicate.kind) value = duplicate;
            }
            if (!strcmp(action, "keys")) value = (sac_value){SAC_STRING, 0, key};
            if (sac_append_record(p, merge || remove ? key : "", value))
                return sac_fail(p, "result exceeds the SAC value limit");
            ++count;
        }
    }
    return sac_finish_collection(p, 0, count, merge || remove);
}

// The record header alone uses at least twelve bytes per item.
enum { SAC_COMMAND_ITEMS = DIHOS_SCRIPT_VAR_VALUE_CAP / 12 + 1 };
static sac_value sac_list_action(sac_parser *p, const char *action, const char *name,
                                 const char *arg, const char *option, unsigned index, unsigned count)
{
    sac_value items[SAC_COMMAND_ITEMS];
    unsigned n = 0;
    dihos_script_var *binding = sac_resolve(p, name);
    if (binding)
    {
        if (binding->kind != SAC_LIST) return sac_fail(p, "expected a list variable");
        sac_value list = sac_read(binding);
        if (!strcmp(action, "show")) return list;
        const char *cursor = sac_records(list), *key;
        for (; n < (unsigned)list.number && n < SAC_COMMAND_ITEMS; ++n)
            items[n] = sac_next_record(&cursor, &key);
    }
    else
    {
        char field[DIHOS_SCRIPT_VAR_NAME_CAP];
        int length;
        if (script_build_list_suffix_name(name, "count", field, sizeof(field)) ||
            !(binding = sac_resolve(p, field)) || script_parse_i32(binding->value, &length) || length < 0)
            return sac_fail(p, "list does not exist");
        if (length >= SAC_COMMAND_ITEMS) return sac_fail(p, "list exceeds the SAC value limit");
        for (; n < (unsigned)length; ++n)
        {
            if (script_build_list_index_name(name, n + 1, field, sizeof(field)) ||
                !(binding = sac_resolve(p, field))) return sac_fail(p, "missing list item");
            items[n] = (sac_value){SAC_STRING, 0, binding->value};
        }
    }
    if (!strcmp(action, "join"))
    {
        ksb b;
        ksb_init(&b, p->display, sizeof(p->display));
        for (unsigned i = 0; i < n; ++i)
        {
            if (i) ksb_puts(&b, arg);
            sac_print(&b, items[i]);
        }
        if (b.overflow) return sac_fail(p, "joined string exceeds the SAC value limit");
        return (sac_value){SAC_STRING, 0, p->display};
    }
    unsigned start = 0;
    int reverse = !strcmp(action, "reverse");
    if (!strcmp(action, "sort"))
    {
        int descending = option && !strcmp(option, "desc");
        for (unsigned i = 0; i < n; ++i)
        {
            sac_value v = items[i];
            int text = v.kind == SAC_STRING;
            if ((!text && v.kind != SAC_INT && v.kind != SAC_FLOAT) || text != (items[0].kind == SAC_STRING))
                return sac_fail(p, "sort needs all numbers or all strings");
            unsigned j = i;
            while (j)
            {
                sac_value last = items[j - 1];
                int cmp = text ? strcmp(last.text, v.text) : (last.number > v.number) - (last.number < v.number);
                if (descending ? cmp >= 0 : cmp <= 0) break;
                items[j] = last;
                --j;
            }
            items[j] = v;
        }
    }
    else if (!strcmp(action, "slice"))
    {
        if (index > n + 1) return sac_fail(p, "start exceeds list length plus one");
        start = index - 1;
        n -= start;
        if (n > count) n = count;
    }
    else if (!strcmp(action, "remove"))
    {
        if (index > n) return sac_fail(p, "list index out of range");
        memmove(items + index - 1, items + index, (n - index) * sizeof(*items));
        --n;
    }
    else if (!strcmp(action, "insert") || !strcmp(action, "append"))
    {
        if (!index) index = n + 1;
        if (index > n + 1 || n == SAC_COMMAND_ITEMS) return sac_fail(p, "cannot insert at that position");
        sac_value item = {SAC_STRING, 0, arg};
        if (option)
        {
            p->source = p->at = option;
            item = sac_expression(p);
            if (p->error) return (sac_value){0};
            if (item.kind == SAC_TABLE) return sac_fail(p, "a table cannot be a list item");
        }
        memmove(items + index, items + index - 1, (n + 1 - index) * sizeof(*items));
        items[index - 1] = item;
        ++n;
    }
    unsigned mark = p->used;
    for (unsigned i = 0; i < n; ++i)
        if (sac_append_record(p, "", items[start + (reverse ? n - 1 - i : i)]))
            return sac_fail(p, "list exceeds the SAC value limit");
    return sac_finish_collection(p, mark, n, 0);
}

int dihos_script_value_command(dihos_shell_session *session, const char *command,
                               const char *source, const char *arg, const char *option,
                               uint32_t index, uint32_t count, dihos_script_var *result)
{
    sac_parser p = {.session = session, .runner = session->script_runner};
    const char *action = strchr(command, ' ') + 1;
    if (!strcmp(command, "lists show") || !strcmp(command, "lists drop"))
    {
        dihos_script_var *binding = sac_resolve(&p, source);
        if (!binding && (!result || !strcmp(action, "drop"))) return 1; // numbered list
        if (binding && binding->kind != SAC_LIST)
        {
            dihos_shell_session_error(session, "expected a list variable");
            return -1;
        }
        if (!strcmp(action, "drop"))
        {
            if (binding->immutable) { dihos_shell_session_error(session, "cannot drop a constant"); return -1; }
            dihos_script_call_frame *frame = script_current_frame(p.runner);
            if (frame && script_find_var_in_list(frame->vars, frame->var_count, source) >= 0)
                script_unset_var_in_list(frame->vars, &frame->var_count, source);
            else if (p.runner) script_unset_var_in_list(p.runner->vars, &p.runner->var_count, source);
            else
            {
                uint32_t *size = 0;
                dihos_script_var *vars = session->io.variables(&size, session->io.user);
                script_unset_var_in_list(vars, size, source);
            }
            return 0;
        }
    }
    sac_value value;
    if (!strncmp(command, "dict ", 5)) value = sac_dict_action(&p, action, source, arg);
    else if (!strncmp(command, "lists ", 6) || (!strcmp(action, "join") && !option))
        value = sac_list_action(&p, action, source, arg, option, index, count);
    else value = sac_string_action(&p, action, source, arg, option, index, count);
    if (p.error)
    {
        dihos_shell_session_error(session, p.error);
        return -1;
    }
    if (result)
    {
        if (sac_pack(result->value, sizeof(result->value), value)) return -1;
        result->kind = value.kind;
        result->number = value.number;
    }
    else if (value.kind == SAC_LIST)
    {
        const char *cursor = sac_records(value), *key;
        for (unsigned i = 0; i < (unsigned)value.number; ++i)
        {
            sac_value item = sac_next_record(&cursor, &key);
            dihos_shell_session_print(session, item.text);
        }
    }
    else
    {
        char text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        if (sac_pack(text, sizeof(text), value)) return -1;
        dihos_shell_session_print(session, text);
    }
    return 0;
}
