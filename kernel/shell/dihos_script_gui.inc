static const char *const script_gui_members[] = {
    "window", "label", "button", "title", "close", "wait", "entry", "radio",
    "check", "rect", "circle", "image", "set", "value", "enable", "select", "paint", "remove",
    "style", "fullscreen", "screen", "show", "define-style", "set-style", "default-style"
};

void dihos_script_release_gui(dihos_script_runner *runner)
{
    if (runner->gui)
        runner->gui(runner->gui_user, DIHOS_GUI_CLEANUP, 0, 0);
    runner->gui = 0;
    runner->gui_user = 0;
    runner->gui_wait_handle = 0;
}

static int script_gui_poll(dihos_script_runner *runner)
{
    const dihos_script_gui_request request = {.handle = runner->gui_wait_handle};
    uint32_t result = 0u;
    const int rc = runner->gui(runner->gui_user, DIHOS_GUI_WAIT, &request, &result);
    if (!rc) return 0;
    if (rc > 0)
    {
        char event[32], number[16];
        ksb builder;
        ksb_init(&builder, event, sizeof(event));
        const uint32_t kind = result & ~DIHOS_GUI_EVENT_ID_MASK;
        const char *prefix = kind == DIHOS_GUI_EVENT_SUBMIT ? "submit:" :
                             kind == DIHOS_GUI_EVENT_SELECT ? "select:" :
                             kind == DIHOS_GUI_EVENT_CHANGE ? "change:" : "click:";
        if (result == DIHOS_GUI_EVENT_FULLSCREEN) ksb_puts(&builder, "fullscreen");
        else if (result == DIHOS_GUI_EVENT_RESTORE) ksb_puts(&builder, "restore");
        else ksb_puts(&builder, result ? prefix : "close");
        if (result & DIHOS_GUI_EVENT_ID_MASK)
        {
            script_u32_to_dec(result & DIHOS_GUI_EVENT_ID_MASK, number, sizeof(number));
            ksb_puts(&builder, number);
        }
        if (!script_set_user_var(runner, runner->gui_wait_target, event))
        {
            runner->gui_wait_handle = 0u;
            script_set_status(runner, 0);
            ++runner->pc;
            return 1;
        }
    }
    script_error(runner, "could not read or store the window event");
    return -1;
}

static int script_gui_parse_number(const char *value, uint32_t *out, int positive)
{
    int parsed;
    if (!value || script_parse_i32(value, &parsed) || parsed < positive) return -1;
    *out = (uint32_t)parsed;
    return 0;
}

static int script_gui_number(char **cursor, uint32_t *out, int positive)
{
    return script_gui_parse_number(script_next_token(cursor), out, positive);
}

static int script_gui_color(const char *text, uint32_t *out)
{
    if (!text) return -1;
    if (*text == '#') ++text;
    if (strlen(text) != 6u) return -1;
    *out = 0;
    for (; *text; ++text)
    {
        const char ch = script_lower_ascii(*text);
        if (ch >= '0' && ch <= '9') *out = (*out << 4u) | (uint32_t)(ch - '0');
        else if (ch >= 'a' && ch <= 'f') *out = (*out << 4u) | (uint32_t)(ch - 'a' + 10);
        else return -1;
    }
    return 0;
}

static uint32_t script_gui_style_property(const char *key)
{
    static const char *const properties[DIHOS_GUI_STYLE_COUNT] = {
        "bg", "fg", "border", "hover", "pressed", "titlebar", "focus"
    };
    uint32_t property = 0;
    while (property < DIHOS_GUI_STYLE_COUNT && strcmp(key, properties[property])) ++property;
    return property;
}

static int script_gui_define_style(char **cursor, dihos_gui_style *style)
{
    char *word;
    while ((word = script_next_token(cursor)))
    {
        char *equal = strchr(word, '=');
        if (!equal) return -1;
        *equal = 0;
        const uint32_t property = script_gui_style_property(word);
        if (property == DIHOS_GUI_STYLE_COUNT || (style->mask & (1u << property)) ||
            script_gui_color(equal + 1, &style->colors[property])) return -1;
        style->mask |= 1u << property;
    }
    return style->mask ? 0 : -1;
}

static int script_gui_return_target(char **cursor, const char **target)
{
    const char *arrow = script_next_token(cursor);
    if (!arrow || strcmp(arrow, "->")) return -1;
    *target = script_next_token(cursor);
    return !*target || !script_var_target_valid(*target);
}

static int script_gui_call(dihos_script_runner *runner, const char *name, char *cursor)
{
    uint32_t action = 0u;
    while (action < sizeof(script_gui_members) / sizeof(*script_gui_members) &&
           strcmp(script_gui_members[action], name)) ++action;
    if (action >= sizeof(script_gui_members) / sizeof(*script_gui_members))
    {
        script_error(runner, "unknown gui function");
        return -1;
    }
    if (!runner->gui)
    {
        script_error(runner, "gui requires a foreground SAC run or inline draft");
        return -1;
    }

    dihos_script_gui_request request = {0};
    uint32_t widgets[DIHOS_GUI_WIDGET_LIMIT];
    dihos_gui_style style = {0};
    const char *target = 0;
    const int new_control = action >= DIHOS_GUI_ENTRY && action <= DIHOS_GUI_IMAGE;
    if (action == DIHOS_GUI_LABEL)
    {
        const char *first = script_next_token(&cursor);
        int handle;
        if (!first) goto usage;
        if (!script_parse_i32(first, &handle) && handle > 0) request.handle = (uint32_t)handle;
        else
        {
            if (!script_var_target_valid(first)) goto usage;
            target = first;
        }
    }
    else if (action == DIHOS_GUI_WINDOW || action == DIHOS_GUI_BUTTON ||
             action == DIHOS_GUI_SCREEN || action == DIHOS_GUI_DEFINE_STYLE || new_control)
    {
        target = script_next_token(&cursor);
        if (!target || !script_var_target_valid(target)) goto usage;
    }
    if (action != DIHOS_GUI_WINDOW && action != DIHOS_GUI_DEFINE_STYLE && !request.handle &&
        script_gui_number(&cursor, &request.handle, 1)) goto usage;
    if (action == DIHOS_GUI_DEFINE_STYLE)
    {
        if (script_gui_define_style(&cursor, &style)) goto usage;
        request.style = &style;
    }
    if (action == DIHOS_GUI_SET_STYLE || action == DIHOS_GUI_DEFAULT_STYLE)
    {
        const char *value = script_next_token(&cursor);
        if (!value && action == DIHOS_GUI_DEFAULT_STYLE)
        {
            request.style_id = request.handle;
            request.handle = 0;
        }
        else if (script_gui_parse_number(value, &request.style_id, 1)) goto usage;
    }
    if (action == DIHOS_GUI_RADIO)
    {
        request.group = script_next_token(&cursor);
        if (!script_name_valid(request.group) || strlen(request.group) >= 32u) goto usage;
    }
    if (action == DIHOS_GUI_WINDOW || action == DIHOS_GUI_LABEL || action == DIHOS_GUI_BUTTON || new_control)
    {
        if (script_gui_number(&cursor, &request.top, 0) ||
            script_gui_number(&cursor, &request.left, 0)) goto usage;
        if (action != DIHOS_GUI_LABEL && script_gui_number(&cursor, &request.width, 1)) goto usage;
        if (action != DIHOS_GUI_LABEL && action != DIHOS_GUI_CIRCLE &&
            script_gui_number(&cursor, &request.height, 1)) goto usage;
    }
    if (action <= DIHOS_GUI_TITLE || action == DIHOS_GUI_ENTRY || action == DIHOS_GUI_RADIO ||
        action == DIHOS_GUI_CHECK || action == DIHOS_GUI_IMAGE || action == DIHOS_GUI_SET)
    {
        request.text = script_next_token(&cursor);
        if (!request.text && action != DIHOS_GUI_ENTRY) goto usage;
        if (!request.text) request.text = "";
    }
    if (action == DIHOS_GUI_ENABLE || action == DIHOS_GUI_SELECT || action == DIHOS_GUI_FULLSCREEN)
    {
        if (script_gui_number(&cursor, &request.state, 0) || request.state > 1u) goto usage;
    }
    if (action == DIHOS_GUI_STYLE)
    {
        const char *property = script_next_token(&cursor);
        if (!property) goto usage;
        request.state = script_gui_style_property(property);
        if (request.state == DIHOS_GUI_STYLE_COUNT) goto usage;
    }
    if ((action == DIHOS_GUI_RECT || action == DIHOS_GUI_CIRCLE || action == DIHOS_GUI_PAINT ||
         action == DIHOS_GUI_STYLE) && script_gui_color(script_next_token(&cursor), &request.color)) goto usage;
    if (action == DIHOS_GUI_SCREEN)
    {
        request.widgets = widgets;
        while (*script_trim(cursor))
        {
            if (request.widget_count == DIHOS_GUI_WIDGET_LIMIT ||
                script_gui_number(&cursor, &widgets[request.widget_count], 1)) goto usage;
            ++request.widget_count;
        }
    }
    if ((action == DIHOS_GUI_WAIT || action == DIHOS_GUI_VALUE) &&
        script_gui_return_target(&cursor, &target)) goto usage;
    if (script_next_token(&cursor)) goto usage;
    if (action == DIHOS_GUI_WAIT)
    {
        runner->gui_wait_handle = request.handle;
        script_copy(runner->gui_wait_target, sizeof(runner->gui_wait_target), target);
        return script_gui_poll(runner) < 0 ? -1 : 0;
    }
    char output[DIHOS_SCRIPT_VAR_VALUE_CAP];
    char friendly[DIHOS_PATH_CAP], raw[DIHOS_PATH_CAP];
    if (action == DIHOS_GUI_VALUE)
    {
        output[0] = 0;
        request.output = output;
        request.output_cap = sizeof(output);
    }
    if (action == DIHOS_GUI_IMAGE)
    {
        if (dihos_path_resolve_raw(runner->session->cwd, request.text, friendly, sizeof(friendly), raw, sizeof(raw)))
        {
            script_error(runner, "invalid GUI image path");
            return -1;
        }
        request.text = raw;
    }

    uint32_t result = 0u;
    if (runner->gui(runner->gui_user, action, &request, &result) <= 0)
    {
        script_error(runner, action == DIHOS_GUI_IMAGE
            ? "could not display image (check path, format, dimensions and window handle)"
            : "GUI operation failed (check handle type, geometry and resource limits)");
        return -1;
    }
    if (target)
    {
        char handle[16];
        script_u32_to_dec(result, handle, sizeof(handle));
        if (script_set_user_var(runner, target, action == DIHOS_GUI_VALUE ? output : handle))
        {
            script_error(runner, "could not store the GUI handle");
            return -1;
        }
    }
    script_set_status(runner, 0);
    ++runner->pc;
    return 0;
usage:
    script_error(runner, "invalid gui arguments; see sac help");
    return -1;
}
