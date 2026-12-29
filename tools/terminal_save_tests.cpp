#define private public
#include "../kernel/terminal/terminal.cpp"
#undef private

namespace {
struct Entry
{
    char name[SACX_TERMINAL_PATH_CAP];
    char bytes[1024];
    uint32_t length;
};
Entry files[8];
Entry *active_file;
bool read_only, fail_sync, fail_replace, fail_restore;
int missing_folders;
unsigned completion_requests;
uint64_t completion_clock;
bool backspace_held;

Entry *Find(const char *name)
{
    for (auto &file : files)
        if (file.name[0] && strcmp(file.name, name) == 0) return &file;
    return nullptr;
}

void Clear()
{
    memset(files, 0, sizeof(files));
    strcpy(files[0].name, "0:/document.txt");
    memcpy(files[0].bytes, "old", 3);
    files[0].length = 3;
    read_only = fail_sync = fail_replace = fail_restore = false;
}

bool Is(const char *name, const char *contents)
{
    Entry *file = Find(name);
    return file && file->length == strlen(contents) && memcmp(file->bytes, contents, file->length) == 0;
}
}

extern "C" {
uint64_t dihos_time_monotonic_ms(void) { return completion_clock; }
int kinput_key_down(uint8_t usage) { return usage == KEY_BACKSPACE && backspace_held; }

int dihos_shell_complete_arguments(const dihos_shell_session *, uint32_t, const char *input,
                                   char *suffix, uint32_t capacity)
{
    ++completion_requests;
    if (strcmp(input, "files go /Doc") || capacity < sizeof("uments/")) return 0;
    strcpy(suffix, "uments/");
    return 1;
}

void *pmem_alloc_pages(uint64_t pages)
{
    alignas(4096) static char page[8][4096];
    static unsigned next;
    return pages == 1u ? page[next++ % 8] : nullptr;
}

int dihos_path_resolve_raw(const char *, const char *input, char *friendly, uint32_t friendly_cap,
                           char *raw, uint32_t raw_cap)
{
    if (strlen(input) >= raw_cap || strlen(input) >= friendly_cap) return -1;
    strcpy(raw, input);
    strcpy(friendly, input);
    return 0;
}
void pmem_free_pages(void *, uint64_t) {}
int kfile_mkdir(const char *path)
{
    if ((missing_folders == 2 && !strcmp(path, "0:/Documents")) ||
        (missing_folders == 1 && !strcmp(path, "0:/Documents/Terminal")))
    {
        --missing_folders;
        return 0;
    }
    return -1;
}
int dihos_terminal_write_allowed(const char *) { return !read_only; }
int kfile_storage_writable(void) { return !read_only; }

FRESULT f_stat(const TCHAR *name, FILINFO *info)
{
    if (!strcmp(name, "0:/Documents/Terminal") && missing_folders)
        return missing_folders == 2 ? FR_NO_PATH : FR_NO_FILE;
    if (!strcmp(name, "0:/Documents/Terminal")) { info->fattrib = AM_DIR; return FR_OK; }
    if (!Find(name)) return FR_NO_FILE;
    info->fattrib = 0;
    return FR_OK;
}

FRESULT f_open(FIL *, const TCHAR *name, BYTE flags)
{
    active_file = Find(name);
    if (active_file && (flags & FA_CREATE_ALWAYS)) { active_file->length = 0; return FR_OK; }
    if (!(flags & (FA_CREATE_NEW | FA_CREATE_ALWAYS))) return active_file ? FR_OK : FR_NO_FILE;
    if (active_file) return FR_EXIST;
    for (auto &file : files)
    {
        if (!file.name[0])
        {
            strcpy(file.name, name);
            file.length = 0;
            active_file = &file;
            return FR_OK;
        }
    }
    return FR_DENIED;
}

FRESULT f_write(FIL *, const void *data, UINT n, UINT *out)
{
    if (n > sizeof(active_file->bytes)) return FR_DISK_ERR;
    memcpy(active_file->bytes, data, n);
    active_file->length = n;
    *out = n;
    return FR_OK;
}
FRESULT f_sync(FIL *) { return fail_sync ? FR_DISK_ERR : FR_OK; }
FRESULT f_close(FIL *) { active_file = nullptr; return FR_OK; }

int kfile_open(KFile *f, const char *name, uint32_t) { return f_open(&f->fil, name, FA_READ) != FR_OK; }
uint64_t kfile_size(KFile *) { return active_file->length; }
int kfile_read(KFile *, void *out, uint32_t n, uint32_t *read)
{
    if (n > active_file->length) return -1;
    memcpy(out, active_file->bytes, n);
    *read = n;
    return 0;
}
void kfile_close(KFile *f) { f_close(&f->fil); }

int kfile_rename(const char *src, const char *dst)
{
    Entry *file = Find(src);
    if (!file || Find(dst) ||
        (fail_replace && strstr(src, ".tmp") && strcmp(dst, "0:/document.txt") == 0) ||
        (fail_restore && strstr(src, ".bak"))) return -1;
    strcpy(file->name, dst);
    return 0;
}
int kfile_unlink(const char *path)
{
    Entry *file = Find(path);
    if (!file) return -1;
    file->name[0] = 0;
    return 0;
}
}

extern "C" int terminal_save_checks()
{
    Clear();
    uint64_t digest;
    uint32_t size;
    sacx_terminal_save save{};
    save.path = "0:/document.txt";
    save.data = "new\r\n";
    save.length = 5;
    save.original_exists = 1;
    if (terminal_file_hash(save.path, &digest, &size) != 0) return 1;
    save.original_hash = digest;
    if (terminal_save_file(&save) || !Is(save.path, "new\r\n") || save.recovery[0]) return 2;
    if (terminal_save_file(&save) != -2 || !Is(save.path, "new\r\n")) return 3;

    Clear();
    read_only = true;
    if (terminal_save_file(&save) != -1 || !Is(save.path, "old")) return 4;
    read_only = false;
    fail_sync = true;
    if (terminal_save_file(&save) != -1 || !Is(save.path, "old")) return 5;
    fail_sync = false;
    fail_replace = true;
    if (terminal_save_file(&save) != -1 || !Is(save.path, "old") || save.recovery[0]) return 6;
    fail_restore = true;
    if (terminal_save_file(&save) != -1 || !save.recovery[0] || !Is(save.recovery, "old")) return 7;
    const char source[] = "print text\ninput reply \"say $name\"\nsystem echo input\n# print";
    uint8_t styles[sizeof(source)] = {};
    style_sac_input(source, styles);
    if (styles[0] || styles[11] != 1u || styles[17] != 4u || styles[23] != 2u ||
        styles[28] != 4u || styles[47] || styles[53] != 5u) return 8;

    const char words[] = "one two\n  three";
    if (draft_word_left(words, 7) != 4u || draft_word_right(words, 4) != 10u ||
        draft_start(words, 13) != 8u || draft_end(words, 4) != 7u ||
        draft_next("\xC3\xA9!", 0) != 2u || draft_previous("\xC3\xA9!", 2) != 0u) return 9;
    char clipboard[64] = "one\r\n\t\ttwo\rthree";
    const uint32_t length = normalize_draft_paste(clipboard, (uint32_t)strlen(clipboard), sizeof(clipboard));
    const char expected[] = "one\n        two\nthree";
    if (length != sizeof(expected) - 1u || memcmp(clipboard, expected, length)) return 10;
    char too_large[] = "\t\t";
    if (normalize_draft_paste(too_large, 2, sizeof(too_large))) return 11;
    const char assignments[] = "rand number 10\npick color red blue\nadd counter 1";
    uint8_t colors[sizeof(assignments)] = {};
    style_sac_input(assignments, colors);
    if (colors[5] != 4u || colors[20] != 4u || colors[39] != 4u) return 12;

    static Terminal terminal;
    static Terminal::SacSession edit{};
    terminal.sac = &edit;
    terminal.ReplaceDraft(0, 0, "while true", 10);
    edit.journal.Reset();
    terminal.InsertDraftNewline(10, 10);
    edit.journal.ReplayEdit(edit.Buffer(), false);
    if (strcmp(edit.draft, "while true") || edit.draft_caret != 10) return 39;
    edit.journal.ReplayEdit(edit.Buffer(), true);
    if (strcmp(edit.draft, "while true\n    \nend") || edit.draft_caret != 15) return 40;
    edit.draft_anchor = edit.draft_length;
    edit.draft_caret = 0;
    terminal.ReplaceDraft(0, edit.draft_length, "system echo a |", 15);
    edit.journal.ReplayEdit(edit.Buffer(), false);
    if (edit.draft_anchor != edit.draft_length || edit.draft_caret) return 41;
    terminal.ReplaceDraft(0, edit.draft_length, "system echo b |", 15);
    edit.journal.ReplayEdit(edit.Buffer(), true);
    if (strcmp(edit.draft, "system echo b |")) return 42;
    terminal.InsertDraftNewline(15, 15);
    if (strcmp(edit.draft, "system echo b |\n    ")) return 43;
    terminal.sac = nullptr;
    static kfont font;
    terminal.font_ptr = &font;
    terminal.output_batch = true;
    terminal.batch_columns = 4;
    terminal.follow_output = false;
    for (int i = 0; i < Terminal::LINE_HISTORY_MAX + 2; ++i)
        terminal.WriteStyledText(i < 2 ? "first" : "line", white, 1);
    if (terminal.line_count != Terminal::LINE_HISTORY_MAX || terminal.transcript_rows != terminal.line_count ||
        terminal.row_origin != 4u || terminal.LineRow(0) != 0u ||
        terminal.LineAtRow(0) != 0 || strcmp(terminal.Line(0).text, "line")) return 13;
    terminal.WriteStyledText("wraps here", white, 0);
    if (terminal.LineRow(terminal.line_count - 1) != (uint32_t)terminal.line_count - 1u ||
        terminal.transcript_rows != terminal.line_count + 2 || !terminal.output_changed) return 14;
    terminal.batch_columns = 8;
    terminal.ReflowRows(0);
    if (terminal.LineRow(0) || terminal.transcript_rows != terminal.line_count + 1) return 15;
    terminal.line_open = 0;
    terminal.replay_excluded = true;
    terminal.WriteStyledText("sac> ", white, 0, nullptr, 5u);
    terminal.WriteStyledText(assignments, white, 1, colors, 5u, true);
    const auto &first = terminal.Line(terminal.line_count - 3);
    const auto &second = terminal.Line(terminal.line_count - 2);
    if (!first.echo_style || first.echo_style->first_line != 1u ||
        first.echo_style->header.widths[0] != 5u || first.echo_style->payload[10] != 4 ||
        first.cells != first.len + 7u || strcmp(first.text, "sac> rand number 10") ||
        !second.echo_style || second.echo_style->first_line != 2u ||
        second.cells != second.len + 12u || !second.replay_excluded) return 16;

    static Terminal::Picker rows{};
    static Terminal::TableRecord head{}, record{};
    memcpy(head.payload, "name\0qty", 9);
    head.header.columns = record.header.columns = 2;
    head.header.bytes = 9;
    memcpy(record.payload, "apple", 6);
    record.payload[5] = 0;
    record.payload[6] = '4';
    record.header.bytes = 8;
    auto &row = terminal.Line(terminal.line_count-2);
    auto &more = terminal.Line(terminal.line_count-1);
    row.table = more.table = &head;
    row.record = &record;
    row.table_style = more.table_style = 1;
    terminal.CollectRows(rows);
    row.table = more.table = row.record = nullptr;
    row.table_style = more.table_style = 0;
    if (rows.widths[0] != 7 || rows.widths[1] != 5 || rows.count != 1 || strcmp(rows.header, "name\tqty") || strcmp(rows.rows[0], "apple\t4")) return 44;
    rows.browse = Terminal::Browse::Rows;
    terminal.picker = &rows;
    strcpy(rows.query, "ap4");
    if (terminal.PickerCount() != 1 || strcmp(terminal.PickerChoice(0), "apple\t4")) return 45;
    terminal.picker = nullptr;

    const char shell_command[] = "files read \"A B\" | text match match=hello";
    uint8_t shell_colors[sizeof(shell_command)] = {};
    style_shell_input(shell_command, shell_colors, true);
    if (shell_colors[0] != 1u || shell_colors[6] != 1u || shell_colors[11] != 2u ||
        shell_colors[17] != 3u || shell_colors[30] != 4u) return 17;

    char suffix[32];
    backspace_held = true;
    for (unsigned repeat = 0; repeat < 8u; ++repeat)
    {
        completion_clock += 80u;
        if (terminal.CompleteArguments(terminal.shell, "files go /Doc", suffix, sizeof(suffix)) ||
            terminal.CompleteArguments(terminal.shell, "files go /Do", suffix, sizeof(suffix))) return 18;
    }
    backspace_held = false;
    if (terminal.CompleteArguments(terminal.shell, "files go /Doc", suffix, sizeof(suffix)) ||
        completion_requests) return 19;
    completion_clock += 120u;
    for (unsigned repaint = 0; repaint < 32u; ++repaint)
        if (!terminal.CompleteArguments(terminal.shell, "files go /Doc", suffix, sizeof(suffix)) ||
            strcmp(suffix, "uments/")) return 20;
    if (completion_requests != 1u) return 21;
    strcpy(terminal.shell.cwd, "/Documents");
    if (terminal.CompleteArguments(terminal.shell, "files go /Doc", suffix, sizeof(suffix))) return 22;
    completion_clock += 120u;
    if (!terminal.CompleteArguments(terminal.shell, "files go /Doc", suffix, sizeof(suffix)) ||
        completion_requests != 2u) return 23;
    if (terminal.CompleteArguments(terminal.shell, "files go /missing", suffix, sizeof(suffix))) return 24;
    completion_clock += 120u;
    for (unsigned repaint = 0; repaint < 32u; ++repaint)
        if (terminal.CompleteArguments(terminal.shell, "files go /missing", suffix, sizeof(suffix))) return 25;
    if (completion_requests != 3u ||
        terminal.CompleteArguments(terminal.shell, "files go /skip", suffix, 0u) ||
        completion_requests != 3u) return 26;
    log_pending_clear();
    terminal_debug_log("renderer timing");
    if (strcmp(g_log_pending, "[DEBUG] renderer timing\r\n")) return 27;
    Clear();
    uint64_t generation = 0;
    bool damaged = false;
    struct { TerminalRecord header; dihos_terminal_settings value; } settings{};
    settings.header.magic = settingsMagic;
    settings.header.size = sizeof(settings.value);
    strcpy(settings.value.prompt, "One");
    missing_folders = 2;
    if (!storeRecord(&settings.header, generation) || generation != 1 || missing_folders) return 28;
    strcpy(settings.value.prompt, "Two");
    if (!storeRecord(&settings.header, generation) || generation != 2) return 29;
    auto *loaded = loadRecord(settingsMagic, generation, damaged);
    if (!loaded || damaged || generation != 2 || strcmp(reinterpret_cast<char *>(loaded+1), "Two")) return 30;
    freeRecord(loaded);
    Find(recordPath(settingsMagic,0))->bytes[sizeof(TerminalRecord)] ^= 1;
    loaded = loadRecord(settingsMagic, generation, damaged);
    if (!loaded || !damaged || generation != 1 || strcmp(reinterpret_cast<char *>(loaded+1), "One")) return 31;
    freeRecord(loaded);
    fail_sync = true;
    if (storeRecord(&settings.header, generation) || generation != 1) return 32;
    fail_sync = false;
    loaded = loadRecord(settingsMagic, generation, damaged);
    if (!loaded || generation != 1 || damaged) return 33;
    freeRecord(loaded);
    read_only = true;
    if (storeRecord(&settings.header, generation)) return 34;
    read_only = false;
    auto &main = terminal.subshell_history[0];
    main.count = 1;
    static char draft[] = "let x = 3\nsystem echo $x";
    terminal.history_scripts[0] = draft;
    terminal.subshell_history[2].count = 1;
    strcpy(terminal.subshell_history[2].entries[0], "list");
    if (!terminal.SaveHistory()) return 35;
    loaded = loadRecord(historyMagic, generation, damaged);
    if (!loaded || damaged || generation != 1) return 36;
    const uint8_t *data = reinterpret_cast<const uint8_t *>(loaded + 1);
    if (!data[1] || data[2] != strlen(draft) || memcmp(data + 4, draft, strlen(draft)) ||
        data[4+strlen(draft)] != 2 || validHistory(data, loaded->size - 1)) return 37;
    freeRecord(loaded);
    terminal.history_scripts[0] = nullptr;
    generation = 0;
    auto *collision = Find(recordPath(settingsMagic, 1));
    strcpy(collision->bytes, "my document");
    collision->length = 11;
    if (storeRecord(&settings.header, generation) || !Is(recordPath(settingsMagic, 1), "my document")) return 38;
    return 0;
}
