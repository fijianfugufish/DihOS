#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

#define DIHOS_MULTIPLIER 8u

#define DIHOS_SHELL_LINE_CAP 256u * DIHOS_MULTIPLIER
#define DIHOS_SHELL_PATH_CAP 256u * DIHOS_MULTIPLIER
#define DIHOS_SHELL_PROMPT_CAP 320u * DIHOS_MULTIPLIER
#define DIHOS_SHELL_HISTORY_MAX 32u * DIHOS_MULTIPLIER
#define DIHOS_SHELL_HISTORY_ENTRY_CAP DIHOS_SHELL_LINE_CAP
#define DIHOS_SHELL_CAPTURE_CAP 262144u * DIHOS_MULTIPLIER

#define DIHOS_SCRIPT_MAX_LINES 256u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_LINE_CAP DIHOS_SHELL_LINE_CAP
#define DIHOS_SCRIPT_MAX_VARS 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_VAR_NAME_CAP 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_VAR_VALUE_CAP 256u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_LABELS 64u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_LABEL_CAP 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_ARGS 16u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_FUNCS 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_FUNC_NAME_CAP 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_FUNC_MAX_ARGS 8u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_CALL_DEPTH 8u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_LOCAL_VARS 32u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_MAX_LOOPS 16u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_STEP_BUDGET 24u * DIHOS_MULTIPLIER
#define DIHOS_SCRIPT_BUFFERED_LIMIT 10000u * DIHOS_MULTIPLIER

    typedef void (*dihos_shell_text_fn)(const char *text, void *user);
    typedef void (*dihos_shell_clear_fn)(void *user);
    typedef void (*dihos_shell_capture_sink_fn)(const char *text, uint32_t len, void *user);
    typedef int (*dihos_shell_console_text_fn)(char *out, uint32_t out_cap, void *user);
    typedef void (*dihos_shell_title_fn)(const char *title, void *user);
    typedef uint32_t (*dihos_shell_columns_fn)(void *user);

    enum { DIHOS_MODE_NONE, DIHOS_MODE_DATA, DIHOS_MODE_JOBS, DIHOS_MODE_PICK_FILES, DIHOS_MODE_SAC, DIHOS_MODE_MATH, DIHOS_MODE_ARCHIVE, DIHOS_MODE_CUSTOM, DIHOS_MODE_NETWORK, DIHOS_MODE_PROCESS };
    enum { DIHOS_HISTORY_GROUPS = 7 };

    enum { DIHOS_MODE_HISTORY_CAP = 64, DIHOS_MODE_HISTORY_LINE_CAP = 256 };
    typedef struct dihos_mode_history
    {
        char entries[DIHOS_MODE_HISTORY_CAP][DIHOS_MODE_HISTORY_LINE_CAP];
        char draft[DIHOS_MODE_HISTORY_LINE_CAP];
        uint32_t start, count, back;
    } dihos_mode_history;

    enum { DIHOS_JOB_OBSERVE, DIHOS_JOB_FOREGROUND, DIHOS_JOB_WAIT };

    typedef struct dihos_shell_mode
    {
        uint32_t kind, watched_job, watched_state, attached_job, job_control;
        uint64_t next_report_ms, watched_output;
        struct dihos_shell_mode *parent;
        void *rows;
        char archive_path[DIHOS_SHELL_PATH_CAP];
    } dihos_shell_mode;

    typedef struct dihos_job_info
    {
        uint32_t id, state;
        uint64_t copied, total;
        char destination[88];
    } dihos_job_info;

    enum { DIHOS_JOB_COPYING = 1, DIHOS_JOB_DONE, DIHOS_JOB_FAILED, DIHOS_JOB_CANCELLED,
           DIHOS_JOB_RUNNING, DIHOS_JOB_INPUT, DIHOS_JOB_PAUSED };

    #define DIHOS_TABLE_COLS 8u
    #define DIHOS_REPLAY_ALL UINT32_MAX
    // Older producers supply only alignment. Explicit types take precedence.
    enum { DIHOS_CELL_AUTO, DIHOS_CELL_TEXT, DIHOS_CELL_NUMBER, DIHOS_CELL_BOOL, DIHOS_CELL_NULL };
    typedef struct dihos_table_column
    {
        const char *label;
        uint16_t width;
        uint8_t right, type;
    } dihos_table_column;

    enum { DIHOS_REPLAY_TEXT = 1, DIHOS_REPLAY_HEADER, DIHOS_REPLAY_ROW };
    typedef struct dihos_replay_header
    {
        uint16_t bytes;
        uint8_t kind, columns;
        uint8_t widths[DIHOS_TABLE_COLS];
        uint8_t right;
        uint8_t continued;
        uint8_t types[DIHOS_TABLE_COLS];
    } dihos_replay_header;

    typedef struct dihos_replay_buffer
    {
        char *data;
        uint32_t capacity, length;
    } dihos_replay_buffer;

    struct dihos_script_var;
    struct dihos_script_runner;
    struct dihos_named_table;

    typedef struct dihos_shell_io
    {
        dihos_shell_text_fn print;
        dihos_shell_text_fn print_inline;
        dihos_shell_text_fn warn;
        dihos_shell_text_fn error;
        dihos_shell_text_fn success;
        dihos_shell_clear_fn clear;
        dihos_shell_console_text_fn console_text;
        dihos_shell_title_fn set_title;
        void *user;
        dihos_shell_columns_fn columns;
        int (*foreground)(const char *raw, const char *friendly, const char *arg_raw,
                          const char *arg_friendly, void *user);
        int (*environment)(int clear, void *user);
        int (*run_script)(const char *raw, const char *friendly, const char *const *args,
                          uint32_t count, void *user);
        void (*table)(const char *text, uint8_t header, void *user);
        void (*present_table)(const char *text, const dihos_table_column *columns,
                              uint32_t count, const char *const *cells, void *user);
        int (*replay)(uint32_t selector, dihos_replay_buffer *out, void *user);
        uint32_t (*replay_columns)(uint32_t selector, char *labels, uint32_t capacity, void *user);
        int (*page)(const char *path, const char *text, uint32_t length, void *user);
        int (*mode)(uint32_t kind, const char *arg, void *user);
        void (*colored)(const char *text, uint32_t fg, uint32_t bg, void *user);
        int (*preferences)(const char *action, void *user);
        struct dihos_script_var *(*variables)(uint32_t **count, void *user);
    } dihos_shell_io;

    typedef struct dihos_terminal_settings
    {
        char prompt[96];
        char search[256];
        uint8_t profile, private_history;
    } dihos_terminal_settings;

    int dihos_history_sensitive(const char *line);
    int dihos_terminal_write_allowed(const char *path);

    typedef struct dihos_shell_session
    {
        uint64_t job_owner;
        dihos_terminal_settings settings;
        char cwd[DIHOS_SHELL_PATH_CAP];
        char prompt[DIHOS_SHELL_PROMPT_CAP];
        char history[DIHOS_SHELL_HISTORY_MAX][DIHOS_SHELL_HISTORY_ENTRY_CAP];
        char history_draft[DIHOS_SHELL_HISTORY_ENTRY_CAP];
        uint16_t history_count;
        int history_browse_index;
        dihos_shell_io io;
        struct dihos_diagnostic_log *diagnostics;
        dihos_shell_capture_sink_fn capture_sink;
        void *capture_user;
        uint8_t capture_mirror, merge_diagnostics;
        uint8_t interactive, terminal_command;
        char pipe_buffers[2][DIHOS_SHELL_CAPTURE_CAP];
        char run_status_text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        struct dihos_script_runner *script_runner;
        struct dihos_named_table *tables;
    } dihos_shell_session;

    enum sac_kind { SAC_AUTO, SAC_INT, SAC_FLOAT, SAC_BOOL, SAC_STRING, SAC_NULL, SAC_LIST, SAC_DICT, SAC_TABLE };
    typedef struct dihos_script_var
    {
        char name[DIHOS_SCRIPT_VAR_NAME_CAP];
        char value[DIHOS_SCRIPT_VAR_VALUE_CAP];
        double number;
        uint16_t scope;
        uint8_t kind, declared, immutable, exported;
    } dihos_script_var;

    typedef struct dihos_script_label
    {
        char name[DIHOS_SCRIPT_LABEL_CAP];
        uint32_t line_index;
    } dihos_script_label;

    typedef struct dihos_script_function
    {
        char name[DIHOS_SCRIPT_FUNC_NAME_CAP];
        char arg_names[DIHOS_SCRIPT_FUNC_MAX_ARGS][DIHOS_SCRIPT_VAR_NAME_CAP];
        uint8_t shell_id, modern, result_type, arg_types[DIHOS_SCRIPT_FUNC_MAX_ARGS];
        uint16_t defaults[DIHOS_SCRIPT_FUNC_MAX_ARGS];
        uint32_t entry_line;
        uint32_t end_line;
        uint32_t arg_count;
    } dihos_script_function;

    typedef struct dihos_script_call_frame
    {
        dihos_script_var vars[DIHOS_SCRIPT_MAX_LOCAL_VARS];
        uint32_t var_count;
        uint32_t return_pc;
        uint32_t expression_base, resume_pc;
        uint8_t expression_call;
        uint32_t function_index;
        uint32_t loop_depth_base;
        char return_target[DIHOS_SCRIPT_VAR_NAME_CAP];
    } dihos_script_call_frame;

    typedef struct dihos_script_loop_frame
    {
        uint8_t type;
        uint32_t start_line;
        uint32_t end_line;
        char for_var[DIHOS_SCRIPT_VAR_NAME_CAP];
        char for_list_name[DIHOS_SCRIPT_VAR_NAME_CAP];
        double for_current;
        double for_end;
        double for_step;
        uint8_t for_initialized;
        uint8_t for_list_mode;
        uint32_t for_list_index;
        uint32_t for_list_count;
    } dihos_script_loop_frame;

    enum { DIHOS_SCRIPT_MAX_MODULES = 16, DIHOS_SCRIPT_MAX_IMPORTS = 64 };
    typedef struct dihos_script_module
    {
        char path[DIHOS_SHELL_PATH_CAP];
        uint32_t start, end;
        uint8_t loading;
    } dihos_script_module;
    typedef struct dihos_script_import
    {
        char alias[DIHOS_SCRIPT_FUNC_NAME_CAP];
        uint8_t source, target;
    } dihos_script_import;

    enum { DIHOS_GUI_WINDOW, DIHOS_GUI_LABEL, DIHOS_GUI_BUTTON, DIHOS_GUI_TITLE,
           DIHOS_GUI_CLOSE, DIHOS_GUI_WAIT, DIHOS_GUI_ENTRY, DIHOS_GUI_RADIO,
           DIHOS_GUI_CHECK, DIHOS_GUI_RECT, DIHOS_GUI_CIRCLE, DIHOS_GUI_IMAGE,
           DIHOS_GUI_SET, DIHOS_GUI_VALUE, DIHOS_GUI_ENABLE, DIHOS_GUI_SELECT,
           DIHOS_GUI_PAINT, DIHOS_GUI_REMOVE, DIHOS_GUI_STYLE, DIHOS_GUI_FULLSCREEN,
           DIHOS_GUI_SCREEN, DIHOS_GUI_SHOW, DIHOS_GUI_DEFINE_STYLE, DIHOS_GUI_SET_STYLE,
           DIHOS_GUI_DEFAULT_STYLE, DIHOS_GUI_CLEANUP };
    enum { DIHOS_GUI_STYLE_BG, DIHOS_GUI_STYLE_FG, DIHOS_GUI_STYLE_BORDER,
           DIHOS_GUI_STYLE_HOVER, DIHOS_GUI_STYLE_PRESSED, DIHOS_GUI_STYLE_TITLEBAR,
           DIHOS_GUI_STYLE_FOCUS, DIHOS_GUI_STYLE_COUNT };
    enum { DIHOS_GUI_WIDGET_LIMIT = 32 };
    enum { DIHOS_GUI_EVENT_ID_MASK = 0x1fffffff, DIHOS_GUI_EVENT_SUBMIT = 1u << 29,
           DIHOS_GUI_EVENT_SELECT = 2u << 29, DIHOS_GUI_EVENT_CHANGE = 3u << 29,
           DIHOS_GUI_EVENT_FULLSCREEN = 4u << 29, DIHOS_GUI_EVENT_RESTORE = 5u << 29 };
    typedef struct dihos_gui_style
    {
        uint32_t mask;
        uint32_t colors[DIHOS_GUI_STYLE_COUNT];
    } dihos_gui_style;
    typedef struct dihos_script_gui_request
    {
        const char *text;
        const char *group;
        char *output;
        uint32_t output_cap;
        uint32_t handle, top, left, width, height, color, state;
        const dihos_gui_style *style;
        uint32_t style_id;
        const uint32_t *widgets;
        uint32_t widget_count;
    } dihos_script_gui_request;
    /* Negative means failure, zero means pending, positive means completed.
       On wait, result=0 is close; other results include a widget ID and event bits. */
    typedef int (*dihos_script_gui_fn)(void *user, uint32_t operation,
                                       const dihos_script_gui_request *request, uint32_t *result);

    typedef struct dihos_deferred_command
    {
        uint32_t depth, line;
        char command[DIHOS_SCRIPT_LINE_CAP];
        char cwd[DIHOS_SHELL_PATH_CAP];
    } dihos_deferred_command;

    typedef struct dihos_stream_stage
    {
        struct dihos_stage_buffer *buffer;
        unsigned action, body;
        uint32_t remaining;
        uint8_t spaces;
        char parameter[DIHOS_SCRIPT_VAR_NAME_CAP];
    } dihos_stream_stage;

    typedef struct dihos_value_stream
    {
        struct dihos_value_stream *parent, *upstream;
        struct dihos_stream_pause *pause;
        dihos_replay_buffer replay;
        const char *labels[DIHOS_TABLE_COLS];
        uint8_t columns, right;
        struct dihos_line_reader *reader;
        struct dihos_stream_writer *writer;
        struct dihos_diagnostic_log *log;
        unsigned active, owner, start_pc, resume_pc, substitute;
        unsigned source, stages, sink, stopped, collected, offset;
        unsigned cutoff, observed[SAC_TABLE + 1];
        uint32_t emitted, index, length;
        double current, end, step, aggregate;
        int accumulator_kind;
        char accumulator_name[DIHOS_SCRIPT_VAR_NAME_CAP];
        char line[DIHOS_SCRIPT_LINE_CAP], target[DIHOS_SCRIPT_VAR_NAME_CAP];
        char input[DIHOS_SCRIPT_VAR_VALUE_CAP], output[DIHOS_SCRIPT_VAR_VALUE_CAP];
        dihos_stream_stage stage[12];
    } dihos_value_stream;

    enum { DIHOS_SAC_SHELL_MAX = 8 };
    typedef struct dihos_script_prompt
    {
        char name[DIHOS_SCRIPT_FUNC_NAME_CAP];
        uint16_t header;
        uint8_t parent;
        dihos_mode_history history;
    } dihos_script_prompt;

    typedef struct dihos_script_runner
    {
        dihos_shell_session *session;
        char raw_path[DIHOS_SHELL_PATH_CAP];
        char friendly_path[DIHOS_SHELL_PATH_CAP];
        char script_dir[DIHOS_SHELL_PATH_CAP];
        char stdin_text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        char status_text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        char exit_text[DIHOS_SCRIPT_VAR_VALUE_CAP];
        char input_var[DIHOS_SCRIPT_VAR_NAME_CAP];
        char input_prompt[DIHOS_SCRIPT_VAR_VALUE_CAP];
        uint8_t line_kind[DIHOS_SCRIPT_MAX_LINES];
        uint16_t scope_at[DIHOS_SCRIPT_MAX_LINES], scope_end[DIHOS_SCRIPT_MAX_LINES];
        char lines[DIHOS_SCRIPT_MAX_LINES][DIHOS_SCRIPT_LINE_CAP];
        dihos_script_var vars[DIHOS_SCRIPT_MAX_VARS];
        dihos_script_label labels[DIHOS_SCRIPT_MAX_LABELS];
        dihos_script_function functions[DIHOS_SCRIPT_MAX_FUNCS];
        dihos_script_call_frame call_frames[DIHOS_SCRIPT_MAX_CALL_DEPTH];
        // Per-run journal of evaluated operands across cooperative function calls.
        char expression_data[65536];
        uint32_t expression_used, expression_cursor;
        dihos_deferred_command deferred[32];
        uint32_t deferred_count;
        dihos_value_stream stream;
        dihos_value_stream *nested_stream;
        char pending_command[DIHOS_SCRIPT_LINE_CAP];
        uint32_t pending_function; // one-based, zero when no call is pending
        dihos_script_loop_frame loop_frames[DIHOS_SCRIPT_MAX_LOOPS];
        char args[DIHOS_SCRIPT_MAX_ARGS][DIHOS_SCRIPT_VAR_VALUE_CAP];
        uint32_t line_count;
        uint32_t var_count;
        uint32_t label_count;
        uint32_t function_count;
        dihos_script_prompt prompts[DIHOS_SAC_SHELL_MAX];
        uint8_t prompt_count, active_prompt;
        uint32_t call_depth;
        uint32_t loop_depth;
        uint32_t arg_count;
        uint32_t pc;
        struct sac_task *tasks[2];
        dihos_script_var *task_result;
        uint8_t task_turn;
        uint64_t instruction_count;
        uint32_t instruction_limit;
        uint32_t rng_state;
        uint64_t sleep_until_tick;
        int last_status;
        int exit_status;
        uint8_t loaded;
        uint8_t finished;
        uint8_t waiting_input;
        uint8_t waiting_sleep;
        uint8_t rng_seeded;
        uint8_t module_count, import_count;
        dihos_script_module modules[DIHOS_SCRIPT_MAX_MODULES];
        dihos_script_import imports[DIHOS_SCRIPT_MAX_IMPORTS];
        dihos_script_gui_fn gui;
        void *gui_user;
        uint32_t gui_wait_handle;
        char gui_wait_target[DIHOS_SCRIPT_VAR_NAME_CAP];
    } dihos_script_runner;

    void dihos_shell_init(void);
    int dihos_shell_execute_line(const char *line);
    const char *dihos_shell_prompt(void);
    /* Kernel-frame hooks for the temporary trusted Mesa visual test. They
     * deliberately expose no renderer, shader, GPU-address, or EL0 API. */
    uint8_t dihos_shell_mesart_visual_frame_busy(void);
    void dihos_shell_mesart_visual_present_after_cpu(void);
    void dihos_shell_mesart_visual_submit_after_cpu(void);
    int dihos_shell_history_prev(const char *current_text, char *out, uint32_t out_cap);
    int dihos_shell_history_next(const char *current_text, char *out, uint32_t out_cap);
    const char *dihos_shell_next_command(uint32_t *cursor, const char **usage);
    int dihos_shell_complete(const char *input, char *out, uint32_t cap);
    int dihos_shell_complete_arguments_at(const dihos_shell_session *session, const char *cwd,
                                          uint32_t kind, const char *input, char *suffix, uint32_t cap);
    int dihos_shell_complete_arguments(const dihos_shell_session *session, uint32_t kind,
                                       const char *input, char *suffix, uint32_t capacity);
    int dihos_shell_background_prompt(dihos_shell_session *session, const char *line, int *status);
    int dihos_shell_start_script_job(dihos_shell_session *session, const char *path,
                                     const char *const *args, uint32_t count);
    int dihos_shell_is_echo_line(char *line);
    enum dihos_argument_kind
    {
        DIHOS_ARG_TEXT, DIHOS_ARG_LIST, DIHOS_ARG_DICT, DIHOS_ARG_TABLE, DIHOS_ARG_ITEM
    };
    int dihos_shell_complete_reference(const dihos_shell_session *session, const dihos_script_var *vars,
                                       uint32_t count, const char *line, char *suffix, uint32_t cap);
    enum dihos_argument_kind dihos_shell_argument_kind(const char *prefix, uint32_t length);
    int dihos_shell_parse_words(char *line, const char **words, uint32_t cap);
    int dihos_shell_mode_complete(uint32_t kind, const char *input, char *out, uint32_t cap);
    int dihos_mode_history_push(dihos_mode_history *history, const char *line);
    int dihos_mode_history_append(dihos_mode_history *history, const char *line, int deduplicate);
    const char *dihos_mode_history_at(const dihos_mode_history *history, uint32_t index);
    const char *dihos_mode_history_move(dihos_mode_history *history, int direction, const char *current);
    int dihos_shell_mode_execute(dihos_shell_session *session, dihos_shell_mode *mode, const char *line);
    int dihos_replay_next(const dihos_replay_buffer *input, uint32_t *offset,
                          dihos_replay_header *header, const char **payload);
    int dihos_replay_cells(const dihos_replay_header *header, const char *data, const char **cells);
    int dihos_replay_append(dihos_replay_buffer *out, const dihos_replay_header *header,
                            const char *payload);
    void dihos_shell_sac_help(dihos_shell_session *session);
    void dihos_shell_mode_close(dihos_shell_mode *mode);
    void dihos_shell_job_interrupt(dihos_shell_session *session, dihos_shell_mode *mode);
    void dihos_shell_mode_update(dihos_shell_session *session, dihos_shell_mode *mode);
    void dihos_shell_jobs_close(dihos_shell_session *session);
    void dihos_shell_jobs_update(void);
    uint32_t dihos_shell_jobs_snapshot(dihos_job_info *out, uint32_t capacity);
    void dihos_shell_remember(dihos_shell_session *session, const char *line);
    int dihos_shell_execute_prompt(dihos_shell_session *session, const char *line, const char *entered);
    struct dihos_diagnostic_log *dihos_stream_log_open(dihos_shell_session *session, char *args,
                                                        int append, const char *input, const char *output);
    int dihos_stream_log_close(dihos_shell_session *session, struct dihos_diagnostic_log *log);
    struct dihos_stream_writer *dihos_stream_output_open(dihos_shell_session *session, char *args,
                                                          int append, const char *source);
    int dihos_stream_output_line(struct dihos_stream_writer *writer, const char *text);
    int dihos_stream_output_end(struct dihos_stream_writer *writer, int abort);
    int dihos_stream_parse_field(char *command, dihos_stream_stage *stage);
    int dihos_stream_get_field(const dihos_stream_stage *stage, const char *line,
                               uint32_t *first, uint32_t *width);
    int dihos_shell_substitute(dihos_script_runner *runner, char *command);
    int dihos_shell_execute_script_line(dihos_shell_session *session, const char *line);
    int dihos_table_number(const char *text, double *value);
    void dihos_table_format(double value, char *out, uint32_t capacity);
    unsigned dihos_math_radix(const char *unit);
    int dihos_compute_cell(dihos_shell_session *session, const char *expression, const char **labels,
                           const char **cells, const dihos_replay_header *row, char *output, uint32_t cap, uint8_t *type);
    int dihos_script_calculate(dihos_shell_session *session, const char *expression, char *output, uint32_t cap, uint8_t *text_result);
    int dihos_search_arithmetic(const char *expression, char *output, uint32_t cap);
    int dihos_script_is_statement(const char *line);
    uint32_t dihos_script_export_vars(const dihos_script_runner *runner, dihos_script_var *out);
    int dihos_script_expand_prompt(dihos_script_runner *runner, dihos_shell_session *session,
                                   const dihos_script_var *vars, uint32_t count, int status,
                                   const char *line, char *out, uint32_t cap);
    int dihos_shell_execute_interactive(dihos_shell_session *session, const char *line);
    int dihos_script_load_text(dihos_script_runner *runner, dihos_shell_session *session,
                               const char *text, const dihos_script_var *vars, uint32_t count);

    void dihos_shell_clear_tables(dihos_shell_session *session);
    enum { DIHOS_CAPTURE_STRING, DIHOS_CAPTURE_NUMBER, DIHOS_CAPTURE_LINES };
    int dihos_shell_table_row(dihos_shell_session *session, const char *name, unsigned row,
                              const char **labels, const char **cells, dihos_replay_header *metadata);
    int dihos_script_table_target(dihos_script_runner *runner, const char *name);
    int dihos_script_capture(dihos_script_runner *runner, const char *name, const char *data, int kind);
    int dihos_script_capture_value(dihos_script_runner *runner, const char *name, const dihos_script_var *value);
    int dihos_script_value_command(dihos_shell_session *session, const char *command,
                                   const char *source, const char *arg, const char *option,
                                   uint32_t index, uint32_t count, dihos_script_var *result);
    int dihos_script_list_command(dihos_shell_session *session, const char *name,
                                  const char *text, uint32_t length, int drop);
    void dihos_shell_session_init(dihos_shell_session *session, const dihos_shell_io *io);
    int dihos_shell_session_execute_line(dihos_shell_session *session, const char *line);
    const char *dihos_shell_session_prompt(dihos_shell_session *session);
    int dihos_shell_session_history_prev(dihos_shell_session *session, const char *current_text, char *out, uint32_t out_cap);
    int dihos_shell_session_history_next(dihos_shell_session *session, const char *current_text, char *out, uint32_t out_cap);
    void dihos_shell_session_print(dihos_shell_session *session, const char *text);
    void dihos_shell_session_print_inline(dihos_shell_session *session, const char *text);
    void dihos_shell_session_warn(dihos_shell_session *session, const char *text);
    void dihos_shell_session_error(dihos_shell_session *session, const char *text);
    void dihos_shell_session_success(dihos_shell_session *session, const char *text);
    int dihos_shell_session_console_text(dihos_shell_session *session, char *out, uint32_t out_cap);
    void dihos_shell_session_set_title(dihos_shell_session *session, const char *title);

    int dihos_script_load_file(dihos_script_runner *runner, dihos_shell_session *session,
                               const char *raw_path, const char *friendly_path);
    int dihos_script_load_file_with_stdin(dihos_script_runner *runner, dihos_shell_session *session,
                                          const char *raw_path, const char *friendly_path,
                                          const char *stdin_text);
    int dihos_script_load_file_with_args(dihos_script_runner *runner, dihos_shell_session *session,
                                         const char *raw_path, const char *friendly_path,
                                         const char *stdin_text,
                                         const char *const *args, uint32_t arg_count);
    void dihos_script_cancel(dihos_script_runner *runner);
    void dihos_script_release_gui(dihos_script_runner *runner);
    int dihos_script_complete_imports(const char *cwd, const char *draft, const char *prefix,
                                      char *suffix, uint32_t capacity);
    int dihos_script_step(dihos_script_runner *runner, uint32_t budget);
    int dihos_script_finished(const dihos_script_runner *runner);
    int dihos_script_exit_status(const dihos_script_runner *runner);
    const char *dihos_script_exit_text(const dihos_script_runner *runner);
    int dihos_script_waiting_input(const dihos_script_runner *runner);
    const char *dihos_script_input_prompt(const dihos_script_runner *runner);
    int dihos_script_prompt_complete(const dihos_script_runner *runner, const char *line, char *suffix, uint32_t cap);
    int dihos_script_submit_input(dihos_script_runner *runner, const char *text);

#ifdef __cplusplus
}
#endif
