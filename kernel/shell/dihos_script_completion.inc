typedef struct script_completion
{
    const char *prefix;
    size_t typed, shared;
    char best[2u * DIHOS_SCRIPT_FUNC_NAME_CAP + 1u];
    uint32_t matches;
} script_completion;

static void script_complete_candidate(script_completion *match, const char *alias, const char *member)
{
    char candidate[sizeof(match->best)];
    ksb text;
    ksb_init(&text, candidate, sizeof(candidate));
    ksb_puts(&text, alias);
    ksb_putc(&text, ':');
    if (member) ksb_puts(&text, member);
    if (text.overflow || strncmp(candidate, match->prefix, match->typed)) return;
    if (!match->matches)
    {
        script_copy(match->best, sizeof(match->best), candidate);
        match->shared = text.len;
    }
    else
    {
        size_t i = match->typed;
        while (i < match->shared && candidate[i] == match->best[i]) ++i;
        match->shared = i;
    }
    ++match->matches;
}

static void script_complete_file_members(const char *cwd, const char *path, const char *alias,
                                         script_completion *match)
{
    char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (dihos_path_resolve_raw(cwd, path, friendly, sizeof(friendly), raw, sizeof(raw))) return;
    KFile file;
    if (kfile_open(&file, raw, KFILE_READ)) return;

    char chunk[512], line[DIHOS_SCRIPT_LINE_CAP];
    uint32_t used = 0u, got, lines = 0u, depth = 0u;
    uint64_t remaining = kfile_size(&file);
    while (remaining && lines < DIHOS_SCRIPT_MAX_LINES)
    {
        const uint32_t want = remaining < sizeof(chunk) ? (uint32_t)remaining : sizeof(chunk);
        if (kfile_read(&file, chunk, want, &got) || !got) break;
        remaining -= got;
        for (uint32_t i = 0; i < got; ++i)
        {
            const char ch = chunk[i];
            if (ch != '\n' && used + 1u < sizeof(line)) line[used++] = ch;
            if (ch != '\n' && (remaining || i + 1u < got)) continue;
            line[used] = 0;
            char *body = script_trim(line);
            const int kind = script_line_kind(body);
            if (kind == SCRIPT_BLOCK_FN && !depth)
            {
                char *cursor = body + 2;
                const char *name = script_next_token(&cursor);
                if (script_var_declaration_valid(name) && strlen(name) < DIHOS_SCRIPT_FUNC_NAME_CAP)
                    script_complete_candidate(match, alias, name);
            }
            if (kind == SCRIPT_BLOCK_FN || kind == SCRIPT_BLOCK_IF ||
                kind == SCRIPT_BLOCK_WHILE || kind == SCRIPT_BLOCK_FOR) ++depth;
            if (kind == SCRIPT_BLOCK_END && depth) --depth;
            used = 0u;
            if (++lines >= DIHOS_SCRIPT_MAX_LINES) break;
        }
    }
    kfile_close(&file);
}

int dihos_script_complete_imports(const char *cwd, const char *draft, const char *prefix,
                                  char *suffix, uint32_t capacity)
{
    while (script_is_space(*prefix)) ++prefix;
    if (script_keyword(prefix, "call"))
    {
        prefix += 4u;
        while (script_is_space(*prefix)) ++prefix;
    }
    if (!*prefix || strchr(prefix, ' ') || strchr(prefix, '\t') || strchr(prefix, '\n') || strchr(prefix, '\r')) return 0;
    script_completion match = {.prefix = prefix, .typed = strlen(prefix)};
    const char *colon = strchr(prefix, ':');
    char seen[DIHOS_SCRIPT_MAX_IMPORTS][DIHOS_SCRIPT_FUNC_NAME_CAP];
    uint32_t count = 0u;
    while (*draft && count < DIHOS_SCRIPT_MAX_IMPORTS)
    {
        char line[DIHOS_SCRIPT_LINE_CAP];
        const char *end = strchr(draft, '\n');
        if (!end) end = draft + strlen(draft);
        const size_t length = (size_t)(end - draft);
        if (length < sizeof(line))
        {
            memcpy(line, draft, length);
            line[length] = 0;
            char *body = script_trim(line), *path, *alias;
            const int type = script_keyword(body, "include") ? script_parse_include(body, &path, &alias) : -1;
            if (type >= 0)
            {
                uint32_t i = 0u;
                while (i < count && strcmp(seen[i], alias)) ++i;
                if (i == count)
                {
                    script_copy(seen[count++], sizeof(*seen), alias);
                    if (!colon) script_complete_candidate(&match, alias, 0);
                    else if ((size_t)(colon - prefix) == strlen(alias) && !strncmp(prefix, alias, colon - prefix))
                    {
                        if (type)
                            for (uint32_t j = 0; j < sizeof(script_gui_members) / sizeof(*script_gui_members); ++j)
                                script_complete_candidate(&match, alias, script_gui_members[j]);
                        else script_complete_file_members(cwd, path, alias, &match);
                    }
                }
            }
        }
        draft = *end ? end + 1u : end;
    }
    if (!match.matches) return 0;
    const size_t bytes = match.shared - match.typed;
    const int space = colon && match.matches == 1u;
    if ((!bytes && !space) || bytes + space >= capacity) return 0;
    memcpy(suffix, match.best + match.typed, bytes);
    if (space) suffix[bytes] = ' ';
    suffix[bytes + space] = 0;
    return 1;
}
