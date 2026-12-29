// A batch consumes literal path lines, never shell syntax. Validate the
// whole plan before creating any file. Keep the plan off the kernel stack.
typedef struct
{
    char source[DIHOS_SHELL_PATH_CAP], destination[DIHOS_SHELL_PATH_CAP];
} dihos_copy_pair;

static int dihos_plan_copy(dihos_copy_pair *plan, unsigned index, const char *folder,
                           const char *path, int override)
{
    dihos_copy_pair *pair = plan + index;
    char raw[DIHOS_SHELL_PATH_CAP];
    if (dihos_resolve_raw_path(path, pair->source, raw))
    {
        dihos_error3("Invalid source path: ", path, 0);
        return -1;
    }
    KFile file;
    if (kfile_open(&file, raw, KFILE_READ))
    {
        dihos_file_error("Could not open source file", pair->source, kfile_last_result());
        return -1;
    }
    kfile_close(&file);
    const char *name = dihos_path_basename(pair->source);
    if (dihos_path_join_friendly(folder, name, pair->destination, sizeof(pair->destination)) ||
        dihos_path_friendly_to_raw(pair->destination, raw, sizeof(raw)))
    {
        dihos_error3("Destination path is too long for ", pair->source, 0);
        return -1;
    }
    if (dihos_check_write_path(pair->destination, override, 0)) return -1;
    for (unsigned i = 0; i < index; ++i)
    {
        const char *other = dihos_path_basename(plan[i].destination);
        if (strlen(other) == strlen(name) && dihos_strstr_ci(other, name))
        {
            dihos_error3("Multiple sources would create ", pair->destination, 0);
            return -1;
        }
    }
    FILINFO info;
    FRESULT status = f_stat(raw, &info);
    if (status != FR_NO_FILE)
    {
        dihos_file_error("Cannot create destination", pair->destination, status == FR_OK ? FR_EXIST : status);
        return -1;
    }
    return 0;
}

static int dihos_cmd_fs_copy_to(dihos_shell_stage *stage)
{
    const char *apply = dihos_stage_named(stage, "apply");
    const char *unsafe = dihos_stage_named(stage, "unsafe");
    if (!stage->has_stdin || !stage->stdin_text || stage->positional_count != 1 ||
        !*stage->positional[0] || stage->named_count != !!apply + !!unsafe ||
        (apply && !dihos_is_yes(apply) && !dihos_is_no(apply)) ||
        (unsafe && !dihos_is_yes(unsafe) && !dihos_is_no(unsafe)))
    {
        terminal_error("Pipe one file path per line to files copy-to FOLDER [apply=yes] [unsafe=yes].");
        return -1;
    }
    char folder[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (dihos_resolve_path_or_cwd(stage->positional[0], folder, raw)) return -1;
    KDir dir;
    if (kdir_open(&dir, raw))
    {
        dihos_error3("Cannot open destination folder ", folder, 0);
        return -1;
    }
    kdir_close(&dir);
    int execute = dihos_is_yes(apply), override = dihos_is_yes(unsafe);
    if (execute && !kfile_storage_writable()) { terminal_error("Drive is read-only."); return -1; }
    const char *line = stage->stdin_text;
    unsigned count = 0;
    for (const char *at = line; *at; ++at)
        if (*at != '\n' && *at != '\r' && (at == line || at[-1] == '\n' || at[-1] == '\r')) ++count;
    if (count > 256) { terminal_error("files copy-to accepts up to 256 files per batch"); return -1; }
    static const dihos_table_column columns[] = {{"Source", 32, 0}, {"Destination", 0, 0}};
    if (!count)
    {
        if (!execute) dihos_table_row(columns, 2, 0);
        return 0;
    }
    unsigned pages = (count * sizeof(dihos_copy_pair) + 4095) / 4096;
    dihos_copy_pair *plan = pmem_alloc_pages(pages);
    if (!plan) { terminal_error("Could not allocate the batch copy plan."); return -1; }
    int rc = -1;
    unsigned planned = 0;
    while (*line)
    {
        if (*line == '\r' || *line == '\n') { ++line; continue; }
        const char *end = line;
        while (*end && *end != '\r' && *end != '\n') ++end;
        unsigned length = (unsigned)(end - line);
        if (length >= sizeof(raw)) { terminal_error("Source path too long."); goto done; }
        memcpy(raw, line, length);
        raw[length] = 0;
        if (dihos_plan_copy(plan, planned, folder, raw, override)) goto done;
        ++planned;
        line = end;
    }
    if (!execute)
    {
        dihos_table_row(columns, 2, 0);
        for (unsigned i = 0; i < planned; ++i)
        {
            const char *cells[] = {plan[i].source, plan[i].destination};
            dihos_table_row(columns, 2, cells);
        }
    }
    else
    {
        char destination[DIHOS_SHELL_PATH_CAP];
        for (unsigned i = 0; i < planned; ++i)
        {
            const dihos_copy_pair *pair = plan + i;
            if (dihos_path_friendly_to_raw(pair->source, raw, sizeof(raw)) ||
                dihos_path_friendly_to_raw(pair->destination, destination, sizeof(destination)) ||
                dihos_copy_file_raw(raw, destination, pair->source, pair->destination, 1))
            {
                char completed[16];
                dihos_u64_to_dec(i, completed, sizeof(completed));
                dihos_error3("Batch stopped after ", completed, " completed copies.");
                goto done;
            }
            dihos_file_success("Copied file to", pair->destination);
        }
    }
    rc = 0;
done:
    pmem_free_pages(plan, pages);
    return rc;
}
