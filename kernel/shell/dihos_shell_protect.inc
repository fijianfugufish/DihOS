enum { DIHOS_PROTECTED_CAP = 32, DIHOS_PROTECTION_VERSION = 1 };

static char G_protected[DIHOS_PROTECTED_CAP][DIHOS_SHELL_PATH_CAP] = {"/OS", "/EFI"};
static char G_protection_buffer[sizeof(G_protected)];
static const char *const G_protection_files[] = {
    "0:/OS/System/Protect.a", "0:/OS/System/Protect.b"
};

typedef struct dihos_protection_header
{
    uint32_t version, checksum;
    uint64_t generation;
} dihos_protection_header;

static uint64_t G_protection_generation;
static int G_protection_active_slot = -1, G_protection_loaded;

static void dihos_protection_reset(void)
{
    memset(G_protected, 0, sizeof(G_protected));
    memcpy(G_protected[0], "/OS", sizeof("/OS"));
    memcpy(G_protected[1], "/EFI", sizeof("/EFI"));
    G_protection_generation = 0u;
    G_protection_active_slot = -1;
    G_protection_loaded = 0;
}

static uint32_t dihos_protection_checksum(uint64_t generation, const void *rules)
{
    uint32_t hash = 2166136261u;
    for (uint32_t i = 0; i < sizeof(generation); ++i)
        hash = (hash ^ (uint8_t)(generation >> (i * 8u))) * 16777619u;
    const uint8_t *bytes = (const uint8_t *)rules;
    for (uint32_t i = 0; i < sizeof(G_protected); ++i)
        hash = (hash ^ bytes[i]) * 16777619u;
    return hash;
}

static int dihos_protection_load(void)
{
    if (G_protection_loaded) return 0;
    int unavailable = 0, found_saved_file = 0;
    for (int slot = 0; slot < 2; ++slot)
    {
        FIL file;
        const FRESULT opened = f_open(&file, G_protection_files[slot], FA_READ);
        if (opened == FR_NO_FILE || opened == FR_NO_PATH) continue;
        if (opened != FR_OK)
        {
            unavailable = 1;
            continue;
        }
        found_saved_file = 1;
        dihos_protection_header header;
        UINT stored = 0;
        int valid = f_size(&file) == sizeof(header) + sizeof(G_protected);
        if (valid)
        {
            const FRESULT read = f_read(&file, &header, sizeof(header), &stored);
            unavailable |= read != FR_OK;
            valid = read == FR_OK && stored == sizeof(header) &&
                    header.version == DIHOS_PROTECTION_VERSION && header.generation > G_protection_generation;
        }
        if (valid)
        {
            const FRESULT read = f_read(&file, G_protection_buffer, sizeof(G_protection_buffer), &stored);
            unavailable |= read != FR_OK;
            valid = read == FR_OK && stored == sizeof(G_protection_buffer) &&
                    header.checksum == dihos_protection_checksum(header.generation, G_protection_buffer);
        }
        if (f_close(&file) != FR_OK) { unavailable = 1; valid = 0; }
        if (!valid) continue;

        char canonical[DIHOS_SHELL_PATH_CAP];
        for (uint32_t j = 0; valid && j < DIHOS_PROTECTED_CAP; ++j)
        {
            const char *path = G_protection_buffer + j * DIHOS_SHELL_PATH_CAP;
            if (!*path) continue;
            uint32_t size = 0;
            while (size < DIHOS_SHELL_PATH_CAP && path[size]) ++size;
            valid = size < DIHOS_SHELL_PATH_CAP && size > 1u &&
                    !dihos_path_canonicalize_friendly(path, canonical, sizeof(canonical)) &&
                    !strcmp(path, canonical);
        }
        if (valid)
        {
            memcpy(G_protected, G_protection_buffer, sizeof(G_protected));
            G_protection_generation = header.generation;
            G_protection_active_slot = slot;
        }
    }
    if (unavailable) return -1;
    G_protection_loaded = 1;
    if (found_saved_file && !G_protection_generation)
        terminal_warn("Saved protection rules are invalid. Using default protections.");
    return 0;
}

static int dihos_protection_save(void)
{
    if (!kfile_storage_writable() || G_protection_generation == UINT64_MAX) return -1;
    const int slot = G_protection_active_slot == 0 ? 1 : 0;
    const uint64_t generation = G_protection_generation + 1u;
    const dihos_protection_header header = {
        DIHOS_PROTECTION_VERSION, dihos_protection_checksum(generation, G_protected), generation
    };
    FIL file;
    if (f_open(&file, G_protection_files[slot], FA_WRITE | FA_CREATE_ALWAYS) != FR_OK) return -1;
    UINT written;
    int saved = f_write(&file, &header, sizeof(header), &written) == FR_OK && written == sizeof(header) &&
                f_write(&file, G_protected, sizeof(G_protected), &written) == FR_OK && written == sizeof(G_protected) &&
                f_sync(&file) == FR_OK;
    if (f_close(&file) != FR_OK) saved = 0;
    if (!saved)
    {
        (void)kfile_unlink(G_protection_files[slot]);
        return -1;
    }
    G_protection_active_slot = slot;
    G_protection_generation = generation;
    return 0;
}

static int dihos_path_contains(const char *parent, const char *path)
{
    if (!*parent) return 0;
    while (*parent && dihos_lower_ascii(*parent) == dihos_lower_ascii(*path))
    {
        ++parent;
        ++path;
    }
    return !*parent && (!*path || *path == '/');
}

static int dihos_check_write_path(const char *path, int override, int subtree)
{
    if (override) return 0;
    if (dihos_protection_load())
    {
        terminal_error("Could not read protected paths from storage.");
        return -1;
    }
    int protected = !strcmp(path, "/");
    for (uint32_t i = 0; i < 2; ++i)
    {
        const char *rule = G_protection_files[i] + 2u;
        protected |= dihos_path_contains(rule, path) || (subtree && dihos_path_contains(path, rule));
    }
    for (uint32_t i = 0; i < DIHOS_PROTECTED_CAP && !protected; ++i)
    {
        const char *entry = G_protected[i];
        protected = *entry && (dihos_path_contains(entry, path) ||
                               (subtree && dihos_path_contains(path, entry)));
    }
    if (!protected) return 0;
    dihos_error3("protected path ", path, " needs unsafe=yes");
    return -1;
}

static int dihos_cmd_sys_protect(dihos_shell_stage *stage)
{
    if (dihos_protection_load())
    {
        terminal_error("Could not read protected paths from storage.");
        return -1;
    }
    const char *action = stage->positional_count ? stage->positional[0] : "list";
    if (stage->positional_count <= 1u && !strcmp(action, "list"))
    {
        static const dihos_table_column col[] = {{"Protected path", 0u, 0u}};
        dihos_table_row(col, 1u, 0);
        const char *path[] = {"/"};
        dihos_table_row(col, 1u, path);
        for (uint32_t i = 0; i < DIHOS_PROTECTED_CAP; ++i)
            if (G_protected[i][0])
            {
                path[0] = G_protected[i];
                dihos_table_row(col, 1u, path);
            }
        return 0;
    }
    const int add = !strcmp(action, "add");
    if (!G_shell.interactive || stage->positional_count != 2u || stage->named_count ||
        (!add && strcmp(action, "remove")))
    {
        terminal_error("Use system protect add|remove <path> at the interactive prompt.");
        return -1;
    }
    char path[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
    if (dihos_resolve_raw_path(stage->positional[1], path, raw) || !strcmp(path, "/"))
    {
        terminal_error("Choose a file or directory other than the root.");
        return -1;
    }
    char *free_slot = 0;
    for (uint32_t i = 0; i < DIHOS_PROTECTED_CAP; ++i)
    {
        char *entry = G_protected[i];
        if (!*entry && !free_slot) free_slot = entry;
        if (dihos_path_contains(entry, path) && strlen(entry) == strlen(path))
        {
            if (add) return 0;
            free_slot = entry;
            break;
        }
    }
    if (!add && (!free_slot || !*free_slot))
    {
        terminal_error("That path has no protection rule of its own.");
        return -1;
    }
    if (!free_slot || (add && !dihos_path_kind_raw(raw)))
    {
        terminal_error(free_slot ? "Path does not exist." : "The protection list is full.");
        return -1;
    }
    char previous[DIHOS_SHELL_PATH_CAP];
    dihos_copy_trunc(previous, sizeof(previous), free_slot);
    memset(free_slot, 0, DIHOS_SHELL_PATH_CAP);
    if (add) dihos_copy_trunc(free_slot, DIHOS_SHELL_PATH_CAP, path);
    if (dihos_protection_save())
    {
        dihos_copy_trunc(free_slot, DIHOS_SHELL_PATH_CAP, previous);
        terminal_error("Could not save the protection rules.");
        return -1;
    }
    return 0;
}
