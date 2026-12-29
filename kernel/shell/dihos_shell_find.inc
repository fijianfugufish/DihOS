// Search matches one basename at a time. A slash in the pattern anchors
// it at the requested root. A standalone ** can consume whole directories.
typedef struct
{
    const char *part[24];
    unsigned length[24], count;
    const char *needle, *kind;
    int folded, table, tree;
} dihos_search;

static int dihos_search_pattern(dihos_search *search, const char *pattern)
{
    if (!pattern) return 0;
    for (;;)
    {
        const char *end = pattern;
        while (*end && *end != '/') ++end;
        if (end == pattern || search->count == 24)
        {
            terminal_error("find pattern needs 1 to 24 nonempty relative path components");
            return -1;
        }
        search->part[search->count] = pattern;
        search->length[search->count++] = (unsigned)(end - pattern);
        if (!*end) return 0;
        pattern = end + 1;
    }
}

static int dihos_match_name(const char *pattern, unsigned len, const char *name, int folded)
{
    const char *end = pattern + len, *star = 0, *retry = 0;
    while (*name)
    {
        if (pattern < end && *pattern == '*')
        {
            star = ++pattern;
            retry = name;
        }
        else if (pattern < end && (*pattern == '?' || *pattern == *name ||
                 (folded && dihos_lower_ascii(*pattern) == dihos_lower_ascii(*name))))
        {
            int wildcard = *pattern++ == '?';
            ++name;
            if (wildcard) while (((unsigned char)*name & 0xc0) == 0x80) ++name;
        }
        else if (star)
        {
            pattern = star;
            name = ++retry;
        }
        else return 0;
    }
    while (pattern < end && *pattern == '*') ++pattern;
    return pattern == end;
}

// Each bit is a possible next path component. Keeping a set handles multiple
// ** segments without revisiting a directory or recursively backtracking.
static unsigned dihos_search_advance(const dihos_search *search, unsigned active, const char *name)
{
    unsigned next = 0;
    for (unsigned i = 0; i < search->count; ++i)
    {
        const char *part = search->part[i];
        if (search->length[i] == 2 && part[0] == '*' && part[1] == '*')
        {
            if (active & (1u << i))
            {
                active |= 1u << (i + 1);
                next |= 1u << i;
            }
            if (next & (1u << i)) next |= 1u << (i + 1);
        }
        else if ((active & (1u << i)) && dihos_match_name(part, search->length[i], name, search->folded))
            next |= 1u << (i + 1);
    }
    return next;
}

static const dihos_table_column dihos_find_columns[] = {
    {"Type", 5, 0}, {"Depth", 5, 1}, {"Name", 20, 0}, {"Path", 0, 0}
};

static void dihos_show_search_entry(const dihos_search *search, const char *path,
                                    unsigned depth, int directory, unsigned state)
{
    const char *name = dihos_path_basename(path);
    if (search->tree)
    {
        for (unsigned i = 0; i < depth; ++i) terminal_print_inline("  ");
        terminal_print_inline(name);
        if (directory && strcmp(name, "/")) terminal_print_inline("/");
        terminal_print_inline("\n");
        return;
    }
    if (search->kind && directory != !strcmp(search->kind, "dir")) return;
    if (search->needle && !(search->folded ? dihos_strstr_ci(name, search->needle) :
                                             strstr(name, search->needle) != 0)) return;
    if (search->count == 1 && !dihos_match_name(search->part[0], search->length[0], name, search->folded)) return;
    if (search->count > 1 && !(state & (1u << search->count))) return;
    if (search->table)
    {
        char level[12];
        dihos_u64_to_dec(depth, level, sizeof(level));
        const char *cells[] = {directory ? "Dir" : "File", level, name, path};
        dihos_table_row(dihos_find_columns, 4, cells);
    }
    else terminal_print(path);
}

typedef struct
{
    KDir dir;
    unsigned path_length, state;
} dihos_walk_frame;

static int dihos_walk_entries(const dihos_search *search, const char *root, unsigned limit)
{
    char path[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (dihos_resolve_path_or_cwd(root, path, raw)) return -1;
    unsigned pages = (sizeof(dihos_walk_frame) * (limit ? limit : 1) + 4095) / 4096;
    dihos_walk_frame *stack = pmem_alloc_pages(pages);
    if (!stack) { terminal_error("could not allocate directory traversal"); return -1; }
    unsigned open = 0;
    int rc = -1;
    int directory = !kdir_open(&stack[0].dir, raw);
    if (!directory)
    {
        KFile file;
        if (kfile_open(&file, raw, KFILE_READ))
        {
            dihos_error3("cannot open search path ", path, 0);
            goto done;
        }
        kfile_close(&file);
    }
    else
    {
        open = 1;
        stack[0].path_length = (unsigned)strlen(path);
        stack[0].state = 1;
    }
    if (search->table) dihos_table_row(dihos_find_columns, 4, 0);
    dihos_show_search_entry(search, path, 0, directory, 0);
    while (limit && open)
    {
        dihos_walk_frame *frame = &stack[open - 1];
        unsigned len = frame->path_length;
        path[len] = 0;
        kdirent ent;
        int read = kdir_next(&frame->dir, &ent);
        if (read < 0) { dihos_error3("cannot read directory ", path, 0); goto done; }
        if (!read) { kdir_close(&frame->dir); --open; continue; }
        if (!strcmp(ent.name, ".") || !strcmp(ent.name, "..")) continue;
        unsigned state = search->count > 1 ? dihos_search_advance(search, frame->state, ent.name) : 1;
        if (!state) continue;
        unsigned size = (unsigned)strlen(ent.name);
        if (!size || strchr(ent.name, '/') || strchr(ent.name, '\\') || len + size + 2 > sizeof(path))
        {
            dihos_error3("invalid or oversized entry under ", path, 0);
            goto done;
        }
        if (len > 1) path[len++] = '/';
        memcpy(path + len, ent.name, size + 1);
        dihos_show_search_entry(search, path, open, !!ent.is_dir, state);
        if (!ent.is_dir || open >= limit ||
            (search->count > 1 && !(state & ((1u << search->count) - 1)))) continue;
        if (dihos_path_friendly_to_raw(path, raw, sizeof(raw)) || kdir_open(&stack[open].dir, raw))
        {
            dihos_error3("cannot open directory ", path, 0);
            goto done;
        }
        stack[open].path_length = len + size;
        stack[open++].state = state;
    }
    rc = 0;
done:
    while (open) kdir_close(&stack[--open].dir);
    pmem_free_pages(stack, pages);
    return rc;
}

static int dihos_cmd_fs_find(dihos_shell_stage *stage)
{
    const char *pattern = dihos_stage_named(stage, "pattern");
    const char *fold = dihos_stage_named(stage, "ignore_case");
    const char *max = dihos_stage_named(stage, "max");
    const char *view = dihos_stage_named(stage, "view");
    unsigned limit = 6;
    dihos_search search = {.needle = dihos_stage_named(stage, "name"), .kind = dihos_stage_named(stage, "kind"),
                           .folded = dihos_is_yes(fold), .table = view && !strcmp(view, "table")};
    unsigned options = !!pattern + !!fold + !!max + !!view + !!search.needle + !!search.kind;
    if (stage->positional_count > 2 || (stage->positional_count == 2 && search.needle) ||
        stage->named_count != options || (fold && !search.folded && !dihos_is_no(fold)) ||
        (view && !search.table && strcmp(view, "plain")) ||
        (search.kind && strcmp(search.kind, "file") && strcmp(search.kind, "dir")))
    {
        dihos_error3("usage: ", dihos_find_command(stage->name)->usage, 0);
        return -1;
    }
    if (max && (dihos_parse_u32(max, &limit) || limit > 16))
    {
        terminal_error("find max depth must be 0 to 16");
        return -1;
    }
    if (stage->positional_count == 2) search.needle = stage->positional[1];
    if (dihos_search_pattern(&search, pattern)) return -1;
    return dihos_walk_entries(&search, stage->positional_count ? stage->positional[0] : 0, limit);
}

static int dihos_cmd_fs_tree(dihos_shell_stage *stage)
{
    const char *max = dihos_stage_named(stage, "max");
    unsigned limit = 4;
    if (stage->positional_count > 1 || stage->named_count != !!max ||
        (max && (dihos_parse_u32(max, &limit) || limit > 12)))
    {
        terminal_error("use files tree [path] [max=0..12]");
        return -1;
    }
    const dihos_search search = {.tree = 1};
    return dihos_walk_entries(&search, stage->positional_count ? stage->positional[0] : 0, limit);
}
