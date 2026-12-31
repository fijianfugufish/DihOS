#pragma once

#include <stdint.h>

extern "C"
{
#include "kwrappers/kgfx.h"
#include "kwrappers/ktext.h"
#include "kwrappers/ktextbox.h"
#include "kwrappers/kwindow.h"
#include "shell/dihos_shell.h"
#include "apps/sacx_api.h"
}

class Terminal
{
public:
    Terminal();

    void Initialize(kfont *font, const char *title, int slot_index);
    void Clear();
    void ClearNoFlush();
    void FlushLog();
    bool SessionBusy() const;
    bool FlushSessionHistory(){return !session_open || !history_dirty || SaveHistory();}

    void Print(const char *text);
    void PrintInline(const char *text);
    void Warn(const char *text);
    void Error(const char *text);
    void Success(const char *text);
    void SubmitInput(const char *text);
    void UpdateInput();
    int CopyConsoleText(char *out, uint32_t cap) const;

    void ToggleQuiet();
    void SetQuiet();
    void SetLoud();
    void SetTitle(const char *title);
    void Activate();
    void SetWindowVisible(uint32_t visible);
    int Visible() const;
    int Initialized() const;
    int ProgramActive() const;
    int ScriptActive() const;
    int StartProgram(const char *raw_path, const char *friendly_path, uint32_t launch_flags = 0u);
    int StartProgramWithArg(const char *raw_path, const char *friendly_path,
                            const char *arg_raw_path, const char *arg_friendly_path,
                            uint32_t launch_flags = 0u);
    int StartScript(const char *raw_path, const char *friendly_path, uint32_t launch_flags = 0u);
    void UpdateScript();
    void UpdateSacx();
    int CancelProgramIfClosed();
    void VisualBegin(const char *title);
    void VisualBeginEx(const char *title, uint32_t flags, uint32_t rows);
    void VisualEnd();
    void VisualClear();
    void VisualPut(int32_t grid_x, int32_t grid_y, char ch, kcolor fg, kcolor bg);
    void VisualText(int32_t grid_x, int32_t grid_y, const char *text, kcolor fg, kcolor bg);
    void VisualProgress(uint32_t id, int32_t grid_x, int32_t grid_y, int32_t grid_w,
                        uint32_t percent, uint32_t style);
    void VisualSpinner(uint32_t id, int32_t grid_x, int32_t grid_y, uint32_t frame);
    void VisualPresent();
    int VisualCols() const;
    int VisualRows() const;
    int GridColumns() const;
    int LaunchForeground(const char *raw, const char *friendly, const char *arg_raw, const char *arg_friendly);
    void PrintTable(const char *text, bool header);
    void PrintColored(const char *text, uint32_t fg, uint32_t bg);
    void DecorateInput(const char *text, uint8_t *styles, char *suggestion, uint32_t cap);
    int AppTerminal(uint32_t task_id, uint32_t operation, sacx_terminal_io *request);

private:
    static const int LINE_TEXT_CAP = 512;
    static const int LINE_HISTORY_MAX = 32768;
    static const int MAX_VISIBLE_LINES = 160;
    static const int SCROLL_LINES_PER_WHEEL = 3;
    static const int VISUAL_MAX_COLS = 128;
    static const int VISUAL_MAX_ROWS = 64;
    static const int VISUAL_TITLE_CAP = 96;

    struct TableRecord;
    struct TablePage;
    struct TerminalLine
    {
        uint16_t len;
        uint16_t cells;
        uint32_t row;
        uint32_t result;
        TableRecord *table;
        TableRecord *record;
        TableRecord *echo_style;
        bool replay_excluded;
        kcolor color;
        uint8_t continued;
        uint8_t table_style;
        kcolor background;
        char text[LINE_TEXT_CAP];
    };

    struct VisualCell
    {
        char ch;
        kcolor fg;
        kcolor bg;
    };

    void ResetState();
    void ScrollToBottom();
    void RefreshVisibleLines();
    int SyncLayoutFromWindow();
    int VisibleLineCapacity() const;
    int HistoryVisibleCapacity() const;
    const char *InputPrompt();
    const char *ScriptInputTail() const;
    uint32_t InputMode() const;
    dihos_mode_history *ActiveModeHistory();
    void CompleteSubshell(const char *text, char *suffix, uint32_t cap) const;
    bool CompleteArguments(const dihos_shell_session &session, const char *text,
                           char *suffix, uint32_t cap) const;
    mutable struct
    {
        bool valid;
        uint32_t mode;
        uint64_t ready_at;
        char cwd[DIHOS_SHELL_PATH_CAP];
        char text[DIHOS_SHELL_LINE_CAP];
        char suffix[DIHOS_SHELL_LINE_CAP];
    } argument_completion;
    const char *HistoryEntry(uint32_t index);
    const char *HistoryScript(const char *entry) const;
    void RememberModeLine(const char *line, bool script = false);
    void OpenInlineDraft(const char *text, bool wait_for_enter);
    void ReplaceDraft(uint32_t first, uint32_t last, const char *text, uint32_t length);
    void PasteDraft(uint32_t first, uint32_t last);
    uint32_t PasteIntoSacPrompt(const char *text, uint32_t first, uint32_t last);
    void IndentDraft(uint32_t first, uint32_t last, bool unindent);
    void InsertDraftNewline(uint32_t first, uint32_t last);
    void LayoutInputBox(int prompt_y, const char *prompt);
    const char *GridPrompt(const char *prompt);
    void ReflowRows(int first);
    int LineAtRow(int row) const;
    void UpdateAppKeys();
    void QueueAppEvent(sacx_terminal_event event);
    void EndAppTerminal();
    int EnvironmentCommand(bool clear);
    bool EnsurePromptScript();
    void ReleasePromptScript();
    int StartPromptScript(const char *text);
    void CompleteMainInput(const char *text, const char *prefix, char *suffix, uint32_t cap) const;
    int StartInteractiveScript(const char *raw, const char *friendly,
                               const char *const *args, uint32_t count);
    int InlineRows() const;
    void DrawInlineEditor(int slot, int rows);
    void CompleteDraftLine(uint32_t start, uint32_t end, char *suffix, uint32_t capacity) const;
    void UpdateInlineEditor();
    struct SacSession;
    SacSession *sac;
    dihos_shell_mode tool_mode;
    dihos_mode_history subshell_history[DIHOS_HISTORY_GROUPS];
    char *history_scripts[DIHOS_MODE_HISTORY_CAP];
    bool session_open, profile_running, history_dirty, history_blocked, settings_blocked;
    uint64_t history_due, settings_generation, history_generation;
    void RememberProfile();
    bool ProfileCall(const char *line) const;
    void BeginSession();
    void EndSession();
    void ClearHistory();
    bool SaveHistory();
    int Preferences(const char *action);
    kgfx_obj_handle draft_cursor;
    struct Picker;
    Picker *picker;
    struct Pager;
    Pager *pager;
    int OpenPage(const char *path, const char *text, uint32_t length);
    void ClosePage();
    void DrawPage();
    void UpdatePage(bool resized);
    int OpenToolMode(uint32_t kind, const char *path);
    enum class Browse { Normal, Commands, Rows };
    int OpenPicker(bool history, const char *path, Browse browse = Browse::Normal);
    void CollectRows(Picker &state) const;
    const char *PickerItem(uint32_t index) const;
    void ClosePicker();
    void UpdatePicker(bool resized);
    const char *PickerChoice(uint32_t position);
    uint32_t PickerCount();
    void DrawPicker();
    void PresentTable(const char *text, const dihos_table_column *columns, uint32_t count,
                      const char *const *values);
    uint32_t ReplayResult(uint32_t selector) const;
    uint32_t ReplayColumns(uint32_t selector, char *labels, uint32_t capacity) const;
    int ReplayOutput(uint32_t selector, dihos_replay_buffer *out) const;
    TableRecord *AllocateRecord();
    void ReleaseRecord(TableRecord *record);
    void ClearRecords();
    const TableRecord *StickyHeader(int line_index) const;
    void FormatHeader(const TableRecord *table, char *text, uint32_t capacity) const;
    TablePage *table_pages;
    TableRecord *active_table, *pending_record;
    uint32_t last_result, current_result, oldest_line;
    bool replay_excluded, presenting_table;
    bool foreground_app;
    uint8_t table_style;
    kcolor output_background;
    kgfx_obj_handle row_backgrounds[MAX_VISIBLE_LINES];
    int MaxTopLine() const;
    int IsAtBottom() const;
    int EnsureEditableLine(kcolor color);
    int EnsureVisibleHandle(int slot_idx);
    void DropOldestLine();
    void WriteStyledText(const char *text, kcolor color, int force_new_line,
                         const uint8_t *styles = nullptr, uint32_t prompt_bytes = 0, bool numbered = false);
    void PrintInputEcho(const char *prompt, const char *text, bool numbered = false);
    void BeginOutputBatch();
    void EndOutputBatch();
    bool output_batch, output_changed;
    int batch_columns;
    TerminalLine &Line(int position);
    const TerminalLine &Line(int position) const;
    uint32_t LineRow(int position) const;
    uint32_t row_origin;
    void VisualResetState();
    void VisualHideNormalObjects();
    void VisualRestoreNormalObjects();
    int VisualEnsureSurface();
    int VisualEnsureInlineSurface();
    int VisualEnsureFullscreenSurface();
    void VisualRenderToImage();
    void VisualPresentInline();
    void VisualFillRect(uint32_t x0, uint32_t y0, uint32_t w, uint32_t h, kcolor color);
    uint32_t VisualPackArgb(kcolor color) const;

private:
    int initialized;
    int slot_index;
    int x;
    int y;
    int z;
    int width;
    int height;
    uint32_t scale;
    int active;

    int padding_x;
    int padding_y;
    int line_spacing;
    int line_height_px;
    int content_x;
    int content_y;
    int content_width;
    int content_height;
    int view_top_line;
    bool follow_output;
    int line_open;

    int line_count;
    int transcript_rows;
    int visible_handle_count;
    int last_root_w;
    int last_root_h;
    int prev_mouse_buttons;

    kfont *font_ptr;
    kfont grid_font;
    char grid_prompt[DIHOS_SHELL_PROMPT_CAP];
    kwindow_style window_style;

    kwindow_handle window;
    ktextbox_handle input_box;

    TerminalLine lines[LINE_HISTORY_MAX];
    char visible_text[MAX_VISIBLE_LINES][LINE_TEXT_CAP * 7];
    kgfx_obj_handle visible_handles[MAX_VISIBLE_LINES];
    uint8_t visual_active;
    uint8_t visual_dirty;
    uint8_t visual_fullscreen;
    char visual_title[VISUAL_TITLE_CAP];
    int visual_cols;
    int visual_rows;
    int visual_requested_rows;
    int visual_start_line;
    int visual_reserved_rows;
    int visual_cell_w;
    int visual_cell_h;
    uint32_t visual_argb_w;
    uint32_t visual_argb_h;
    uint64_t visual_argb_pages;
    uint32_t *visual_argb;
    kgfx_obj_handle visual_image;
    VisualCell visual_cells[VISUAL_MAX_COLS * VISUAL_MAX_ROWS];
    dihos_shell_session shell;
    struct ScriptGui;
    ScriptGui *script_gui;
    uint32_t script_gui_next_id;
    void EnableScriptGui();
    bool ScriptGuiFocused() const;
    void UpdateScriptGui();
    int ScriptGuiOperation(uint32_t op, const dihos_script_gui_request *request, uint32_t *result);

    dihos_script_runner script;
    uint32_t interactive_script_result;
    int prompt_status;
    bool prompt_script;
    uint8_t script_active;
    uint8_t script_done_reported;
    uint8_t sacx_active;
    uint8_t sacx_done_reported;
    uint8_t program_window_expected_visible;
    uint32_t sacx_task_id;
    static const uint32_t APP_EVENT_CAP = 64u;
    sacx_terminal_event app_events[APP_EVENT_CAP];
    uint32_t app_event_head, app_event_count;
    uint8_t app_terminal, app_event_overflow, app_keyboard_focused, app_repeat_key;
    uint8_t app_resize_pending;
    uint8_t app_held_keys[32];
    int app_columns, app_rows;
    uint64_t app_repeat_at;
};
