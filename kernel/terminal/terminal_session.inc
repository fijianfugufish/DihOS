void Terminal::ClearHistory()
{
    for (auto &source : history_scripts)
    {
        if (source) pmem_free_pages(source, (strlen(source) + 4096u) / 4096u);
        source = nullptr;
    }
    memset(subshell_history, 0, sizeof(subshell_history));
    memset(shell.history, 0, sizeof(shell.history));
    shell.history_count = 0;
    shell.history_browse_index = -1;
    shell.history_draft[0] = 0;
    history_dirty = false;
}

bool Terminal::SaveHistory()
{
    if (history_blocked) return false;
    if (shell.settings.private_history) return true;
    uint32_t bytes = 0;
    TerminalRecord *record = nullptr;
    for (int pass = 0; pass < 2; ++pass)
    {
        bytes = 0;
        for (unsigned m = 0; m < DIHOS_HISTORY_GROUPS; ++m)
        {
            const auto &history = subshell_history[m];
            for (unsigned i = 0; i < history.count; ++i)
            {
                unsigned slot = (history.start + i) % DIHOS_MODE_HISTORY_CAP;
                const char *draft = m ? nullptr : history_scripts[slot];
                const char *text = draft ? draft : history.entries[slot];
                unsigned length = (unsigned)strlen(text);
                if (record)
                {
                    auto *ptr = reinterpret_cast<uint8_t *>(record + 1) + bytes;
                    ptr[0] = (uint8_t)m;
                    ptr[1] = draft ? 1 : 0;
                    ptr[2] = (uint8_t)length;
                    ptr[3] = (uint8_t)(length >> 8);
                    memcpy(ptr + 4, text, length);
                }
                bytes += length + 4;
            }
        }
        if (!pass)
        {
            if (bytes > historyMax) return false;
            record = static_cast<TerminalRecord *>(pmem_alloc_pages(recordPages(bytes)));
            if (!record) return false;
            record->magic = historyMagic;
            record->size = bytes;
        }
    }
    bool saved = storeRecord(record, history_generation);
    freeRecord(record);
    if (saved) history_dirty = false;
    return saved;
}

int Terminal::Preferences(const char *action)
{
    if (!strcmp(action, "history"))
    {
        ClearHistory();
        bool ok = true;
        for (unsigned slot = 0; slot < 2; ++slot)
        {
            FILINFO info;
            const char *path = recordPath(historyMagic, slot);
            if (!*path) { ok=false; continue; }
            FRESULT rc = f_stat(path, &info);
            if (rc == FR_NO_FILE || rc == FR_NO_PATH) continue;
            if (rc != FR_OK || (info.fattrib & AM_DIR) || !dihos_terminal_write_allowed(path + 2) ||
                !ownedRecord(path, historyMagic) || kfile_unlink(path)) ok = false;
        }
        history_blocked = !ok;
        if (!ok) { Error("Cleared memory but could not erase all history files."); return -1; }
        history_generation = 0;
        return 0;
    }
    struct { TerminalRecord header; dihos_terminal_settings prefs; } data{};
    data.header.magic = settingsMagic;
    data.header.size = sizeof(data.prefs);
    strcpy(data.prefs.prompt, shell.settings.prompt);
    strcpy(data.prefs.search, shell.settings.search);
    data.prefs.private_history = shell.settings.private_history;
    data.prefs.profile = shell.settings.profile;
    if (settings_blocked || !storeRecord(&data.header, settings_generation))
    {
        Error("Could not save settings. Check /Documents/Terminal and storage access.");
        return -1;
    }
    if (!SaveHistory()) { Warn("Saved settings. Could not save command history."); return -1; }
    return 0;
}

void Terminal::BeginSession()
{
    bool damaged;
    auto *settings = loadRecord(settingsMagic, settings_generation, damaged);
    settings_blocked = damaged && !settings;
    if (settings) memcpy(&shell.settings, settings + 1, sizeof(shell.settings));
    freeRecord(settings);
    shell.prompt[0] = 0;
    if (damaged) Warn(settings_blocked ? "Settings unreadable. Using defaults." : "Recovered saved settings.");
    if (!shell.settings.private_history)
    {
        auto *record = loadRecord(historyMagic, history_generation, damaged);
        history_blocked = damaged && !record;
        if (damaged) Warn(history_blocked ? "History unreadable. Use terminal history clear to reset." :
                                          "Recovered saved command history.");
        if (record)
        {
            auto *data = reinterpret_cast<const uint8_t *>(record + 1);
            char *line = static_cast<char *>(pmem_alloc_pages(4));
            if (!line) { history_blocked = true; Warn("Not enough memory to restore history."); }
            for (unsigned at = 0; line && at < record->size;)
            {
                const uint8_t *item = data + at;
                unsigned length = item[2] + 256u * item[3];
                memcpy(line, item + 4, length);
                line[length] = 0;
                if (!item[0])
                {
                    RememberModeLine(line, item[1] != 0);
                    auto &h = subshell_history[0];
                    if (h.count) dihos_shell_remember(&shell, dihos_mode_history_at(&h, h.count - 1));
                }
                else dihos_mode_history_push(&subshell_history[item[0]], line);
                at += length + 4;
            }
            if (line) pmem_free_pages(line, 4);
            freeRecord(record);
        }
    }
    session_open = true;
    if (shell.settings.profile)
    {
        const char *path=desktop_profile_path("0:/Documents/Terminal/profile.sac");
        if (!*path || !EnsurePromptScript() ||
            dihos_script_load_file(&script, &shell, path, path+2))
        {
            Warn("Cannot load Terminal startup script");
            Warn(path);
        }
        else
        {
            profile_running = true;
            prompt_script = false;
            script_active = program_window_expected_visible = 1;
            script_done_reported = 0;
            interactive_script_result = 0;
        }
    }
    RefreshVisibleLines();
}

void Terminal::EndSession()
{
    if (history_dirty && !SaveHistory()) Warn("Could not save command history on close.");
    if (picker) ClosePicker();
    if (pager) ClosePage();
    session_open = profile_running = history_dirty = history_blocked = settings_blocked = false;
    dihos_shell_jobs_close(&shell);
    dihos_shell_mode_close(&tool_mode);
    ClearHistory();
    ReleasePromptScript();
    dihos_shell_clear_tables(&shell);
    const auto io = shell.io;
    dihos_shell_session_init(&shell, &io);
    prompt_status = 0;
    argument_completion.valid = false;
    if (input_box.idx >= 0) ktextbox_clear(input_box);
}

// Keep declarations only. Never repeat startup commands when executing a draft.
void Terminal::RememberProfile()
{
    ksb definitions;
    ksb_init(&definitions, sac->definitions, sizeof(sac->definitions));
    for (unsigned i = 0; i < script.import_count; ++i)
    {
        const auto &item = script.imports[i];
        if (item.source) continue;
        if (item.target == UINT8_MAX) ksb_puts(&definitions, "include gui\n");
        else
        {
            ksb_puts(&definitions, "include \"");
            ksb_puts(&definitions, script.modules[item.target].path);
            ksb_puts(&definitions, "\" as ");
            ksb_puts(&definitions, item.alias);
            ksb_putc(&definitions, '\n');
        }
    }
    for (unsigned i = 0; i < script.function_count; ++i)
    {
        const auto &fn = script.functions[i];
        if (fn.shell_id || fn.end_line >= script.modules[0].end) continue;
        for (unsigned line = fn.entry_line - 1; line <= fn.end_line; ++line)
        {
            ksb_puts(&definitions, script.lines[line]);
            ksb_putc(&definitions, '\n');
        }
    }
    if (definitions.overflow)
    {
        sac->definitions[0] = 0;
        Warn("Profile definitions exceed 64 KiB. Only variables are available.");
    }
}

bool Terminal::ProfileCall(const char *line) const
{
    if (!sac || !*sac->definitions) return false;
    while (*line == ' ' || *line == '\t') ++line;
    size_t n = 0;
    while (line[n] && line[n] != ' ' && line[n] != '\t' && line[n] != '(') ++n;
    if (!n) return false;
    // A startup function must never prevent the user from disabling the profile.
    if (line[n] != '(' && n == 8 && !strncmp(line, "terminal", n)) return false;
    const char *p = sac->definitions;
    while (*p)
    {
        while (*p == ' ' || *p == '\t') ++p;
        if (!strncmp(p, "fn", 2) && (p[2] == ' ' || p[2] == '\t'))
        {
            p += 2;
            while (*p == ' ' || *p == '\t') ++p;
            if (!strncmp(p, line, n) && (p[n] == '(' || p[n] == ' ' || p[n] == '\t' || p[n] == '\n'))
                return true;
        }
        const char *next = strchr(p, '\n');
        if (!next) break;
        p = next + 1;
    }
    return false;
}
