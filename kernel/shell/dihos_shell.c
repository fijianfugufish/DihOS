#include "shell/dihos_shell.h"

#include "apps/desktop_shell_api.h"
#include "bootinfo.h"
#include "asm/aa64_user.h"
#include "gpu/gpu_render.h"
#include "gpu/gpu_compositor.h"
#include "gpu/gpu_core.h"
#include "mesart/mesart_renderer.h"
#include "mesart/mesart_shader.h"
#include "process/dihos_process.h"
#include "process/dihos_user_runtime.h"
#include "system/cpu_info.h"
#include "filesystem/dihos_path.h"
#include "gpio/gpio.h"
#include "hardware_probes/acpi_dump.h"
#include "hardware_probes/acpi_probe_hid.h"
#include "hardware_probes/acpi_probe_hidi2c_ready.h"
#include "hardware_probes/acpi_probe_i2c.h"
#include "hardware_probes/touchpad_dsm.h"
#include "hardware_probes/touchpad_ps0.h"
#include "hardware_probes/touchpad_wake.h"
#include "i2c/i2c1_hidi2c.h"
#include "kwrappers/kfile.h"
#include "kwrappers/krenderbench.h"
#include "kwrappers/string.h"
#include "net/knet_usb.h"
#include "net/knet_link.h"
#include "hyperv/hyperv_diag.h"
#include "memory/pmem.h"
#include "system/dihos_time.h"
#include "terminal/terminal_api.h"
#include "usb/usb_ethernet.h"
#include "wifi/kwifi.h"
#include <stddef.h>
#include <stdint.h>

extern const boot_info *k_bootinfo_ptr;

#define DIHOS_SHELL_TOKEN_MAX 64u
#define DIHOS_SHELL_ARG_MAX 24u
#define DIHOS_SHELL_PIPELINE_MAX 8u
#define DIHOS_SHELL_TAIL_RING_MAX 128u

static const char *xhci_source_name(uint32_t source)
{
    switch (source)
    {
    case BOOTINFO_XHCI_SOURCE_DISCOVERED:
        return "discovered";
    case BOOTINFO_XHCI_SOURCE_FALLBACK_BUILTIN:
        return "fallback:builtin";
    default:
        return "unknown";
    }
}

typedef enum
{
    DIHOS_TOK_WORD = 1,
    DIHOS_TOK_PIPE,
    DIHOS_TOK_MERGE,
    DIHOS_TOK_AND,
    DIHOS_TOK_OR,
    DIHOS_TOK_SEMI,
    DIHOS_TOK_IN,
    DIHOS_TOK_OUT,
    DIHOS_TOK_APPEND,
    DIHOS_TOK_ERR,
    DIHOS_TOK_ERR_APPEND,
    DIHOS_TOK_CAPTURE,
    DIHOS_TOK_REPLAY
} dihos_token_type;

typedef struct
{
    uint8_t type;
    char *text;
    uint8_t literal;
} dihos_token;

typedef struct
{
    const char *key;
    const char *value;
} dihos_named_arg;

typedef struct dihos_row_set dihos_row_set;

typedef struct dihos_shell_stage
{
    dihos_shell_session *session;
    const char *name;
    const char *stdin_text;
    uint32_t stdin_len;
    const char *positional[DIHOS_SHELL_ARG_MAX];
    dihos_named_arg named[DIHOS_SHELL_ARG_MAX];
    uint8_t positional_count;
    uint8_t named_count;
    dihos_row_set *rows;
    const dihos_replay_buffer *replayed;
    dihos_replay_buffer *replay_out;
    uint8_t capture_only;
    uint8_t has_stdin;
    uint8_t table_overflow, text_result;
    dihos_script_var *typed_result;
} dihos_shell_stage;

typedef int (*dihos_shell_handler_fn)(dihos_shell_stage *stage);

typedef struct
{
    const char *name;
    const char *usage;
    const char *summary;
    uint8_t accepts_stdin;
    dihos_shell_handler_fn handler;
    const char *example;
} dihos_shell_command;

typedef struct
{
    char cwd[DIHOS_SHELL_PATH_CAP];
    char prompt[DIHOS_SHELL_PROMPT_CAP];
    char history[DIHOS_SHELL_HISTORY_MAX][DIHOS_SHELL_HISTORY_ENTRY_CAP];
    char history_draft[DIHOS_SHELL_HISTORY_ENTRY_CAP];
    uint16_t history_count;
    int history_browse_index;
} dihos_shell_state;

typedef struct
{
    char *dst;
    uint32_t cap;
    uint32_t len;
    uint8_t truncated;
} dihos_capture_buffer;

static dihos_shell_session G_default_shell;
static dihos_shell_session *G_active_shell = &G_default_shell;
static char G_console_scratch[DIHOS_SHELL_CAPTURE_CAP];
static uint8_t G_shell_trace = 0u;
static uint8_t G_shell_fallback_depth = 0u;
static dihos_process_table G_mesart_processes;
/* The experimental renderer service maps fixed GPU virtual addresses. Until
 * the persistent compositor service owns those mappings, a diagnostic run is
 * deliberately single-use per boot: remapping a fresh allocation at the same
 * IOVA without a proven live-SMMU TLB protocol is unsafe. */
static uint8_t G_mesart_selftest_consumed = 0u;

typedef struct dihos_mesart_visual_state
{
    mesart_renderer_service service;
    mesart_renderer_graphics_pipeline pipeline;
    uint8_t active;
    uint8_t submitted;
    uint8_t stop_requested;
    uint8_t borrowed_core_pipeline;
} dihos_mesart_visual_state;

static dihos_mesart_visual_state G_mesart_visual;

static void dihos_shell_default_print(const char *text, void *user);
static void dihos_shell_default_print_inline(const char *text, void *user);
static void dihos_shell_default_warn(const char *text, void *user);
static void dihos_shell_default_error(const char *text, void *user);
static void dihos_shell_default_success(const char *text, void *user);
static void dihos_shell_default_clear(void *user);
static void dihos_terminal_capture_begin_raw(uint8_t mirror_to_terminal, terminal_capture_sink_fn sink, void *user);
static void dihos_terminal_capture_end_raw(void);
static dihos_shell_session *dihos_current_shell(void);
static void dihos_shell_output_print(dihos_shell_session *session, const char *text);
static void dihos_shell_output_print_inline(dihos_shell_session *session, const char *text);
static void dihos_shell_output_warn(dihos_shell_session *session, const char *text);
static void dihos_shell_output_error(dihos_shell_session *session, const char *text);
static void dihos_shell_output_success(dihos_shell_session *session, const char *text);
static void dihos_shell_output_clear(dihos_shell_session *session);
static void dihos_shell_output_inline_hex64(dihos_shell_session *session, uint64_t value);
static void dihos_shell_output_inline_hex32(dihos_shell_session *session, uint32_t value);
static void dihos_shell_output_inline_hex8(dihos_shell_session *session, uint32_t value);
static void dihos_shell_capture_begin(dihos_shell_session *session, uint8_t mirror_to_terminal,
                                      dihos_shell_capture_sink_fn sink, void *user);
static void dihos_shell_capture_end(dihos_shell_session *session);

#define G_shell (*dihos_current_shell())
#define terminal_print(text) dihos_shell_output_print(dihos_current_shell(), (text))
#define terminal_print_inline(text) dihos_shell_output_print_inline(dihos_current_shell(), (text))
#define terminal_warn(text) dihos_shell_output_warn(dihos_current_shell(), (text))
#define terminal_error(text) dihos_shell_output_error(dihos_current_shell(), (text))
#define terminal_success(text) dihos_shell_output_success(dihos_current_shell(), (text))
#define terminal_clear_no_flush() dihos_shell_output_clear(dihos_current_shell())
#define terminal_print_inline_hex64(value) dihos_shell_output_inline_hex64(dihos_current_shell(), (value))
#define terminal_print_inline_hex32(value) dihos_shell_output_inline_hex32(dihos_current_shell(), (value))
#define terminal_print_inline_hex8(value) dihos_shell_output_inline_hex8(dihos_current_shell(), (value))
#define terminal_capture_begin(mirror, sink, user) dihos_shell_capture_begin(dihos_current_shell(), (mirror), (sink), (user))
#define terminal_capture_end() dihos_shell_capture_end(dihos_current_shell())

static int dihos_cmd_sys_help(dihos_shell_stage *stage);
static int dihos_cmd_sys_protect(dihos_shell_stage *stage);
static int dihos_cmd_sys_clear(dihos_shell_stage *stage);
static int dihos_cmd_sys_flush(dihos_shell_stage *stage);
static int dihos_cmd_sys_echo(dihos_shell_stage *stage);
static int dihos_cmd_sys_about(dihos_shell_stage *stage);
static int dihos_cmd_sys_boot(dihos_shell_stage *stage);
static int dihos_cmd_sys_history(dihos_shell_stage *stage);
static int dihos_cmd_terminal_setting(dihos_shell_stage *stage);
static int dihos_cmd_sys_status(dihos_shell_stage *stage);
static int dihos_cmd_sys_time(dihos_shell_stage *stage);
static int dihos_cmd_sys_run(dihos_shell_stage *stage);
static int dihos_cmd_sac_environment(dihos_shell_stage *stage);
static void dihos_protection_reset(void);
static int dihos_cmd_terminal_app(dihos_shell_stage *stage);
static int dihos_cmd_tool_mode(dihos_shell_stage *stage);
static int dihos_cmd_rows(dihos_shell_stage *stage);
static int dihos_cmd_file_hash(dihos_shell_stage *stage);
static int dihos_cmd_file_compare(dihos_shell_stage *stage);
static int dihos_cmd_text_page(dihos_shell_stage *stage);
static int dihos_transform_replay(dihos_shell_stage *stage);
static int dihos_cmd_lists(dihos_shell_stage *stage);
static int dihos_cmd_value(dihos_shell_stage *stage);
static int dihos_cmd_tables(dihos_shell_stage *stage);
static int dihos_capture_table_row(dihos_shell_stage *stage, const dihos_table_column *columns,
                                   uint32_t count, const char *const *cells);
static dihos_shell_stage *G_table_capture;
static int dihos_cmd_sys_which(dihos_shell_stage *stage);
static int dihos_cmd_sys_trace(dihos_shell_stage *stage);
static int dihos_cmd_fps(dihos_shell_stage *stage);
static int dihos_cmd_fps_on(dihos_shell_stage *stage);
static int dihos_cmd_fps_off(dihos_shell_stage *stage);
static int dihos_cmd_shader_ripple(dihos_shell_stage *stage);
static int dihos_cmd_wifi_networks(dihos_shell_stage *stage);
static int dihos_cmd_wifi_connect(dihos_shell_stage *stage);
static int dihos_cmd_wifi_current(dihos_shell_stage *stage);
static int dihos_cmd_wifi_supplicant(dihos_shell_stage *stage);
static int dihos_cmd_wifi_get(dihos_shell_stage *stage);
static int dihos_cmd_wifi_rx(dihos_shell_stage *stage);
static int dihos_cmd_hv_diag(dihos_shell_stage *stage) { (void)stage; hyperv_diag_print(); return 0; }
static int dihos_cmd_hv_trace(dihos_shell_stage *stage) {
    int enabled=stage->positional_count && strcmp(stage->positional[0],"on") == 0;
    hyperv_trace_enable(enabled); terminal_print(enabled ? "Hyper-V input tracing on" : "Hyper-V input tracing off"); return 0;
}
static int dihos_cmd_net_status(dihos_shell_stage *stage);
static int dihos_cmd_net_dhcp(dihos_shell_stage *stage);
static int dihos_cmd_net_get(dihos_shell_stage *stage);
static int dihos_cmd_fs_pwd(dihos_shell_stage *stage);
static int dihos_cmd_fs_cd(dihos_shell_stage *stage);
static int dihos_cmd_fs_list(dihos_shell_stage *stage);
static int dihos_cmd_fs_read(dihos_shell_stage *stage);
static int dihos_cmd_fs_stat(dihos_shell_stage *stage);
static int dihos_cmd_fs_make(dihos_shell_stage *stage);
static int dihos_cmd_fs_write(dihos_shell_stage *stage);
static int dihos_cmd_fs_copy(dihos_shell_stage *stage);
static int dihos_cmd_fs_copy_to(dihos_shell_stage *stage);
static int dihos_cmd_archive(dihos_shell_stage *stage);
static int dihos_strstr_ci(const char *haystack, const char *needle);
static int dihos_cmd_fs_move(dihos_shell_stage *stage);
static int dihos_cmd_fs_remove(dihos_shell_stage *stage);
static int dihos_cmd_fs_touch(dihos_shell_stage *stage);
static int dihos_cmd_fs_append(dihos_shell_stage *stage);
static int dihos_cmd_fs_find(dihos_shell_stage *stage);
static int dihos_cmd_fs_tree(dihos_shell_stage *stage);
static int dihos_cmd_hw_acpi(dihos_shell_stage *stage);
static int dihos_cmd_hw_touchpad(dihos_shell_stage *stage);
static int dihos_cmd_hw_gpio(dihos_shell_stage *stage);
static int dihos_cmd_text_head(dihos_shell_stage *stage);
static int dihos_cmd_text_tail(dihos_shell_stage *stage);
static int dihos_cmd_text_match(dihos_shell_stage *stage);
static int dihos_cmd_numbers(dihos_shell_stage *stage);
static int dihos_cmd_calculate(dihos_shell_stage *stage);
static int dihos_cmd_text_frequency(dihos_shell_stage *stage);
static int dihos_cmd_text_count(dihos_shell_stage *stage);
static int dihos_cmd_text_sort(dihos_shell_stage *stage);
static int dihos_cmd_text_uniq(dihos_shell_stage *stage);
static int dihos_cmd_text_tee(dihos_shell_stage *stage);
static int dihos_cmd_text_yes(dihos_shell_stage *stage);
static int dihos_cmd_text_cut(dihos_shell_stage *stage);
static int dihos_cmd_file_hexdump(dihos_shell_stage *stage);
static int dihos_cmd_file_strings(dihos_shell_stage *stage);
static int dihos_cmd_test_assert(dihos_shell_stage *stage);
static int dihos_cmd_test_assert_eq(dihos_shell_stage *stage);
static int dihos_cmd_test_fail(dihos_shell_stage *stage);
static int dihos_cmd_process_selftest(dihos_shell_stage *stage);
static int dihos_cmd_process_status(dihos_shell_stage *stage);
static int dihos_cmd_mesart_selftest(dihos_shell_stage *stage);
static int dihos_cmd_mesart_triangle(dihos_shell_stage *stage);
static int dihos_cmd_gpu_render_status(dihos_shell_stage *stage);
static int dihos_cmd_renderbench(dihos_shell_stage *stage);
static int dihos_cmd_gpu_ui(dihos_shell_stage *stage);
static int dihos_cmd_shell_fallback(dihos_shell_stage *stage);
static int dihos_shell_fallback_available(const char *name, char *friendly, char *raw);



static void dihos_table_row(const dihos_table_column *columns, uint32_t count,
                            const char *const *values);

#include "dihos_user_commands.inc"

// The interactive prompt routes typed sources to SAC before tokenization.
// A plain text pipeline cannot parse or preserve a SAC lambda.
static int dihos_cmd_stream_context(dihos_shell_stage *stage)
{
    (void)stage;
    terminal_error("Start a typed pipeline with stream from, stream lines, stream range or stream generate.");
    return -1;
}

static const dihos_shell_command G_commands[] = {
    {"data", "data", "Open the data prompt for filtering directory rows.", 0u, dihos_cmd_tool_mode},
    {"dite", "dite [path]", "Edit a text file in this terminal.", 0u, dihos_cmd_terminal_app},
    {"files browse", "files browse [path]", "Browse folders and preview text.", 0u, dihos_cmd_terminal_app},
    {"files append", "files append <path> [text...] [newline=yes] [unsafe=yes]", "Add text or piped input to a file.", 1u, dihos_cmd_fs_append, "files append todo.txt \"Practise every day\" newline=yes"},
    {"files compare", "files compare <left> <right>", "Compare two files.", 0u, dihos_cmd_file_compare},
    {"archive", "archive", "Open the archive prompt.", 0u, dihos_cmd_tool_mode},
    {"archive create", "archive create PATH SOURCE... [unsafe=yes]", "Pack files and directories as .tar, .tar.gz or .tgz.", 0u, dihos_cmd_archive, "archive create backup.tar.gz /Documents/Notes"},
    {"archive list", "archive list PATH", "List member names and byte sizes.", 0u, dihos_cmd_archive, "archive list backup.tar | rows json"},
    {"archive inspect", "archive inspect PATH", "Check headers and report file count and total bytes.", 0u, dihos_cmd_archive, "archive inspect backup.tar"},
    {"archive extract", "archive extract PATH FOLDER [apply=yes] [unsafe=yes]", "Preview or extract files without overwriting.", 0u, dihos_cmd_archive, "archive extract backup.tar /Backup"},
    {"files copy-to", "files copy-to FOLDER [apply=yes] [unsafe=yes]", "Preview piped file paths. Add apply=yes to copy into an existing folder without replacing files.", 1u, dihos_cmd_fs_copy_to, "files find /Projects kind=file pattern=*.sac | files copy-to /Backup"},
    {"files copy", "files copy <source> <destination> [replace=yes] [unsafe=yes]", "Copy a file to a path or into an existing folder.", 0u, dihos_cmd_fs_copy, "files copy notes/todo.txt backup/"},
    {"files extract-text", "files extract-text [path] [min=N]", "Print printable strings from a file or stdin.", 1u, dihos_cmd_file_strings},
    {"files find", "files find [path] [name=TEXT] [pattern=GLOB] [kind=file|dir] [ignore_case=yes] [max=N] [view=table]", "Search names or relative paths to a maximum depth.", 0u, dihos_cmd_fs_find, "files find /Documents pattern=**/*.sac kind=file view=table"},
    {"files go", "files go [path]", "Change the current working directory.", 0u, dihos_cmd_fs_cd},
    {"files hash", "files hash <path>", "Calculate a SHA-256 digest.", 0u, dihos_cmd_file_hash},
    {"files here", "files here", "Print the current friendly working directory.", 0u, dihos_cmd_fs_pwd},
    {"files info", "files info [path]", "Show file or directory details.", 0u, dihos_cmd_fs_stat},
    {"files inspect-bytes", "files inspect-bytes [path] [max=N]", "Print bytes as hex from a file or stdin.", 1u, dihos_cmd_file_hexdump},
    {"files list", "files list [path] [view=plain|long]", "List directory entries.", 0u, dihos_cmd_fs_list, "files list /OS"},
    {"files make-file", "files make-file [-f] [path]", "Create a file if needed.", 0u, dihos_cmd_fs_touch},
    {"files make-folder", "files make-folder [path] [unsafe=yes]", "Create a directory.", 0u, dihos_cmd_fs_make},
    {"files move", "files move [src] [dst] [unsafe=yes]", "Rename or move a path.", 0u, dihos_cmd_fs_move},
    {"files pick", "files pick [path]", "Find a file and open it in Dite.", 0u, dihos_cmd_tool_mode},
    {"files read", "files read [path]", "Read a text file and print it.", 0u, dihos_cmd_fs_read, "files read \"/My Notes.txt\""},
    {"files remove", "files remove [path] [recursive=yes] [unsafe=yes]", "Remove a file or directory.", 0u, dihos_cmd_fs_remove},
    {"files tree", "files tree [path] [max=N]", "Print a directory tree.", 0u, dihos_cmd_fs_tree},
    {"files write", "files write [path] [text...] [unsafe=yes]", "Write stdin or text into a file.", 1u, dihos_cmd_fs_write},
    {"gpu benchmark", "gpu benchmark [start 10|100|500 [width height]|idle|animate|status|stop|reset]", "Run a native desktop renderer workload and inspect render costs.", 0u, dihos_cmd_renderbench},
    {"gpu mesart-test", "gpu mesart-test", "Verify, admit, and run the signed EL0 renderer stub.", 0u, dihos_cmd_mesart_selftest},
    {"gpu render-status", "gpu render-status", "Show the driver-neutral GPU render dispatcher state.", 0u, dihos_cmd_gpu_render_status},
    {"gpu ripple", "gpu ripple [on|off|status]", "Control the signed GPU desktop ripple effect.", 0u, dihos_cmd_shader_ripple},
    {"gpu triangle", "gpu triangle start|stop|status", "Show the signed GPU triangle without blocking the desktop.", 0u, dihos_cmd_mesart_triangle},
    {"gpu ui", "gpu ui [on|off|status]", "Control GPU UI rasterization and inspect native pixel verification.", 0u, dihos_cmd_gpu_ui},
    {"hardware acpi", "hardware acpi [dump|hid|i2c]", "Run ACPI inspection helpers.", 0u, dihos_cmd_hw_acpi},
    {"hardware gpio", "hardware gpio [read|mode|write] ...", "Inspect or change GPIO state.", 0u, dihos_cmd_hw_gpio},
    {"hardware touchpad", "hardware touchpad [status|wake|ps0|dsm] [unsafe=yes]", "Inspect or poke HID-I2C touchpad state.", 0u, dihos_cmd_hw_touchpad},
    {"network", "network", "Open the network prompt.", 0u, dihos_cmd_tool_mode},
    {"network dhcp", "network dhcp [rounds=4]", "Run DHCP over the selected Ethernet interface.", 0u, dihos_cmd_net_dhcp},
    {"network get", "network get [url] [max=8192]", "Fetch an HTTP or experimental HTTPS URL through the selected Ethernet interface.", 0u, dihos_cmd_net_get},
    {"network status", "network status", "Show Ethernet IPv4 status.", 0u, dihos_cmd_net_status},
    {"stream from", "stream from LIST_OR_TABLE", "Read list items or table rows in order.", 0u, dihos_cmd_stream_context, "stream from [4,2,4] | math sum"},
    {"stream lines", "stream lines PATH", "Read lines from a quoted path or string variable.", 0u, dihos_cmd_stream_context, "stream lines \"/projects/data.txt\" | text field field=2 delim=space | math sum"},
    {"stream range", "stream range START to END [step N]", "Generate integers through the inclusive end.", 0u, dihos_cmd_stream_context, "stream range 1 to 10 step 2 | math sum"},
    {"stream generate", "stream generate NAME(ARGUMENTS)", "Call a SAC function that emits values with yield.", 0u, dihos_cmd_stream_context, "stream generate readings(5) | stream take 3"},
    {"stream map", "stream map {item => expression}", "Transform each item.", 1u, dihos_cmd_stream_context, "stream from [1,2,3] | stream map {x => x^2}"},
    {"stream filter", "stream filter {item => condition}", "Keep items matching a condition.", 1u, dihos_cmd_stream_context, "stream range 1 to 10 | stream filter {x => x%2 == 0}"},
    {"stream reduce", "stream reduce SEED {total, item => expression}", "Combine values into one result. Empty input returns the seed.", 1u, dihos_cmd_stream_context, "stream range 1 to 5 | stream reduce 1 {a,x => a*x}"},
    {"stream take", "stream take N", "Stop the source after N items reach this stage.", 1u, dihos_cmd_stream_context, "stream range 1 to 100 | stream take 3"},
    {"stream skip", "stream skip N", "Discard the first N items reaching this stage.", 1u, dihos_cmd_stream_context, "stream range 1 to 10 | stream skip 5"},
    {"stream distinct", "stream distinct", "Keep the first occurrence of each typed value.", 1u, dihos_cmd_stream_context, "stream from [2,1,2] | stream distinct"},
    {"stream batch", "stream batch N", "Group consecutive items into lists, including a short final list.", 1u, dihos_cmd_stream_context, "stream range 1 to 5 | stream batch 2"},
    {"stream flatten", "stream flatten", "Emit items from each incoming list in order.", 1u, dihos_cmd_stream_context, "stream from [[1,2],[3]] | stream flatten | math sum"},
    {"stream inspect", "stream inspect", "Count items and their types in a result dictionary.", 1u, dihos_cmd_stream_context, "stream from [1,true,null] | stream inspect -> report"},
    {"stream count", "stream count", "Count the items reaching this stage.", 1u, dihos_cmd_stream_context, "stream from [1,2,3] | stream count"},
    {"stream collect", "stream collect", "Build a bounded list of the remaining items.", 1u, dihos_cmd_stream_context, "stream range 1 to 5 | stream collect -> values"},
    {"math", "math", "Open the calculator prompt.", 0u, dihos_cmd_tool_mode},
    {"math eval", "math eval EXPRESSION", "Evaluate a SAC numeric expression.", 1u, dihos_cmd_calculate, "math eval \"sqrt(144) + 2^3\""},
#define SAC_MATH(name, arity, description) \
    {"math " #name, "math " #name " " SAC_ARGS_##arity, description, 1u, dihos_cmd_calculate},
#define SAC_ARGS_1 "VALUE"
#define SAC_ARGS_2 "A B"
#define SAC_ARGS_3 "VALUE from=UNIT to=UNIT"
#include "dihos_math_commands.inc"
#undef SAC_ARGS_3
#undef SAC_ARGS_2
#undef SAC_ARGS_1
#undef SAC_MATH
    {"math mean", "math mean [number...]", "Calculate the arithmetic mean.", 1u, dihos_cmd_numbers},
    {"math sum", "math sum [number...]", "Add signed numbers.", 1u, dihos_cmd_numbers, "math sum 4 2 4 7 3"},
    {"math average", "math average [number...]", "Calculate the arithmetic mean.", 1u, dihos_cmd_numbers, "files read projects/data.txt | text field field=2 delim=space | math average"},
    {"math min", "math min [number...]", "Return the smallest number.", 1u, dihos_cmd_numbers, "math min 4 -2 7"},
    {"math max", "math max [number...]", "Return the largest number.", 1u, dihos_cmd_numbers, "math max 4 -2 7"},
    {"math count", "math count [number...]", "Count numeric values.", 1u, dihos_cmd_numbers, "math count 4 2 4 7 3"},
    {"math range", "math range [number...]", "Subtract the minimum from the maximum.", 1u, dihos_cmd_numbers, "math range 4 2 4 7 3"},
    {"math median", "math median [number...]", "Find the middle value after sorting.", 1u, dihos_cmd_numbers, "math median 4 2 4 7 3"},
    {"math variance", "math variance [number...]", "Calculate population variance.", 1u, dihos_cmd_numbers, "math variance 4 2 4 7 3"},
    {"math stddev", "math stddev [number...]", "Calculate population standard deviation.", 1u, dihos_cmd_numbers, "math stddev 4 2 4 7 3"},
    {"math summary", "math summary [number...]", "Show count, minimum, maximum, range, mean, and spread.", 1u, dihos_cmd_numbers, "math summary 4 2 4 7 3"},
    {"process", "process", "Open the process prompt.", 0u, dihos_cmd_tool_mode},
    {"process run", "process run <path>", "Queue a static ARM64 user ELF image.", 0u, dihos_cmd_proc_run},
    {"process run-net", "process run-net <path>", "Queue an ARM64 ELF with explicit network access.", 0u, dihos_cmd_proc_run_net},
    {"process run-ui", "process run-ui <path>", "Queue an ARM64 ELF with an owned-window grant.", 0u, dihos_cmd_proc_run_ui},
    {"process run-web", "process run-web <path>", "Queue an ARM64 ELF with window and network grants.", 0u, dihos_cmd_proc_run_web},
    {"process selftest", "process selftest", "Run the isolated EL0 entry/exit smoke test.", 0u, dihos_cmd_process_selftest},
    {"process list", "process list", "List native processes and SACX tasks.", 0u, dihos_cmd_proc_list},
    {"process status", "process status", "Show EL0 task preemption and fault state.", 0u, dihos_cmd_process_status},
    {"process stop", "process stop", "Cancel and clean up EL0 process fixtures.", 0u, dihos_cmd_proc_stop},
    {"process test", "process test", "Start bounded, preemptible EL0 process fixtures.", 0u, dihos_cmd_proc_test},
    {"jobs", "jobs", "Open the background jobs prompt.", 0u, dihos_cmd_tool_mode},
    {"string upper", "string upper [TEXT]", "Uppercase ASCII letters.", 1u, dihos_cmd_value},
    {"string lower", "string lower [TEXT]", "Lowercase ASCII letters.", 1u, dihos_cmd_value},
    {"string trim", "string trim [TEXT]", "Remove surrounding whitespace.", 1u, dihos_cmd_value, "system echo \"  apple \" | string trim"},
    {"string length", "string length [TEXT]", "Count bytes.", 1u, dihos_cmd_value},
    {"string replace", "string replace [TEXT] from=OLD to=NEW", "Replace all literal matches.", 1u, dihos_cmd_value, "string replace \"one two\" from=two to=three"},
    {"string split", "string split [TEXT] delim=TEXT", "Split at a literal delimiter, keeping empty fields.", 1u, dihos_cmd_value, "string split \"apple::pear\" delim=:: -> fruit"},
    {"string join", "string join [$LIST] delim=TEXT", "Join a list or piped lines.", 1u, dihos_cmd_value, "string join $fruit delim=\", \" -> summary"},
    {"string slice", "string slice [TEXT] start=N [count=N]", "Extract bytes from a 1-based position.", 1u, dihos_cmd_value, "string slice banana start=2 count=3"},
    {"string contains", "string contains [TEXT] value=TEXT", "Test for a literal substring.", 1u, dihos_cmd_value},
    {"string starts", "string starts [TEXT] value=TEXT", "Test a prefix.", 1u, dihos_cmd_value},
    {"string ends", "string ends [TEXT] value=TEXT", "Test a suffix.", 1u, dihos_cmd_value},
    {"string pad", "string pad [TEXT] width=N [fill=CHAR] [side=left|right]", "Pad to a minimum byte width.", 1u, dihos_cmd_value, "string pad 42 width=5 side=left fill=0"},
    {"string format", "string format [TEXT] pattern=TEXT", "Replace each {} in a pattern with the input.", 1u, dihos_cmd_value, "string format apple pattern=\"Fruit: {}\""},
    {"lists append", "lists append $NAME VALUE|expr=EXPR", "Append text or a typed value to a list.", 0u, dihos_cmd_value, "lists append $scores expr=\"2 + 3\" -> updated"},
    {"lists insert", "lists insert $NAME VALUE|expr=EXPR index=N", "Insert an item before a 1-based position.", 0u, dihos_cmd_value, "lists insert $fruit pear index=1 -> updated"},
    {"lists remove", "lists remove $NAME index=N", "Remove one item by position.", 0u, dihos_cmd_value, "lists remove $fruit index=1 -> remaining"},
    {"lists reverse", "lists reverse $NAME", "Return items in reverse order.", 0u, dihos_cmd_value},
    {"lists sort", "lists sort $NAME [order=asc|desc]", "Sort numbers numerically or strings alphabetically.", 0u, dihos_cmd_value, "lists sort $scores order=desc -> ranked"},
    {"lists slice", "lists slice $NAME start=N [count=N]", "Return a range of items from a 1-based position.", 0u, dihos_cmd_value, "lists slice $ranked start=1 count=3 -> top"},
    {"dict keys", "dict keys $NAME", "List keys in insertion order.", 0u, dihos_cmd_value, "dict keys $settings -> fields"},
    {"dict values", "dict values $NAME", "Return a list of typed values.", 0u, dihos_cmd_value, "dict values $settings -> values"},
    {"dict lookup", "dict lookup $NAME KEY", "Read a value by key.", 0u, dihos_cmd_value, "dict lookup $settings theme -> theme"},
    {"dict merge", "dict merge $NAME $OTHER", "Combine dictionaries. The second wins on conflicts.", 0u, dihos_cmd_value, "dict merge $defaults $settings -> combined"},
    {"dict remove", "dict remove $NAME KEY", "Return a dictionary without a key.", 0u, dihos_cmd_value, "dict remove $settings theme -> reduced"},
    {"lists collect", "lists collect NAME", "Save input lines as a SAC list.", 1u, dihos_cmd_lists, "files read projects/data.txt | text field field=1 delim=space | lists collect fruits"},
    {"lists show", "lists show $NAME", "Emit a list as one item per line.", 0u, dihos_cmd_lists},
    {"lists drop", "lists drop $NAME", "Remove a SAC list.", 0u, dihos_cmd_lists},
    {"tables import", "tables import NAME [format=csv|json] [numbers=COL,...|columns=COL,...]", "CSV defaults to text. JSON accepts an array of flat objects.", 1u, dihos_cmd_tables, "files read inventory.csv | tables import inventory numbers=bytes"},
    {"tables collect", "tables collect NAME", "Save an incoming table in this session.", 1u, dihos_cmd_tables, "files list /Documents | tables collect inventory"},
    {"tables schema", "tables schema $NAME", "Inspect column types, value counts and nulls.", 0u, dihos_cmd_tables, "tables schema $sales"},
    {"tables show", "tables show $NAME", "Display or pipe a saved table.", 0u, dihos_cmd_tables, "tables show $inventory | rows csv > inventory.csv"},
    {"tables list", "tables list", "Show the names of saved tables.", 0u, dihos_cmd_tables},
    {"tables drop", "tables drop $NAME", "Remove a saved table.", 0u, dihos_cmd_tables},
    {"rows where", "rows where [name=TEXT] [kind=file|dir] [min=N] [max=N]", "Filter directory rows.", 1u, dihos_cmd_rows},
    {"rows compute", "rows compute name=NAME expr=\"EXPRESSION\"", "Append a calculated column using SAC row fields.", 1u, dihos_cmd_rows, "tables show $sales | rows compute name=doubleQty expr=\"row.qty * 2\""},
    {"rows schema", "rows schema", "Describe the columns of the input table.", 1u, dihos_cmd_rows, "files list /Documents | rows schema"},
    {"rows transpose", "rows transpose", "Turn up to seven rows into columns.", 1u, dihos_cmd_rows, "tables show $sales | rows take count=5 | rows transpose"},
    {"rows rename", "rows rename from=KEY to=NAME", "Change a column name in the result.", 1u, dihos_cmd_rows, "tables show $sales | rows rename from=qty to=units"},
    {"rows join", "rows join table=$NAME on=KEY [right=KEY] [kind=inner|left]", "Match rows against a saved table.", 1u, dihos_cmd_rows, "tables show $sales | rows join table=$prices on=fruit kind=left"},
    {"rows filter", "rows filter column=KEY value=VALUE [op=eq|ne|contains|lt|le|gt|ge]", "Keep rows matching a column condition.", 1u, dihos_cmd_rows, "tables show $sales | rows filter column=qty op=ge value=4"},
    {"rows distinct", "rows distinct [by=KEY,...]", "Keep the first row for each distinct key or whole row.", 1u, dihos_cmd_rows, "tables show $sales | rows distinct by=fruit"},
    {"rows sort", "rows sort by=KEY [order=asc|desc]", "Sort a table by one column.", 1u, dihos_cmd_rows, "tables show $sales | rows sort by=qty order=desc | rows take count=3"},
    {"rows take", "rows take count=N", "Keep the first N rows.", 1u, dihos_cmd_rows},
    {"rows group", "rows group by=KEY[,KEY,...]", "Count rows for each distinct key in first-seen order.", 1u, dihos_cmd_rows, "tables show fruitData | rows group by=fruit"},
    {"rows aggregate", "rows aggregate column=VALUE [by=KEY,...]", "Summarise numeric values with count, sum, average, min and max.", 1u, dihos_cmd_rows, "tables show fruitData | rows aggregate column=qty by=fruit"},
    {"rows select", "rows select columns=name,bytes", "Keep and reorder named columns.", 1u, dihos_cmd_rows},
    {"rows json", "rows json", "Export table rows as a JSON array of objects.", 1u, dihos_cmd_rows, "files list /Documents | rows json > inventory.json"},
    {"rows csv", "rows csv", "Write a table as CSV.", 1u, dihos_cmd_rows},
    {"rows values", "rows values column=NAME|row=N", "Emit a column or a 1-based row as text lines.", 1u, dihos_cmd_rows},
    {"rows names", "rows names", "Emit file names for a text pipeline.", 1u, dihos_cmd_rows},
    {"sac help", "sac help", "Show programming and multiline shortcuts.", 0u, dihos_cmd_sac_environment},
    {"sac vars", "sac vars", "List this terminal session's variables.", 0u, dihos_cmd_sac_environment},
    {"sac clear", "sac clear", "Clear this terminal session's variables.", 0u, dihos_cmd_sac_environment},
    {"system about", "system about", "Show DIHOS shell info.", 0u, dihos_cmd_sys_about},
    {"system boot", "system boot", "Show boot and firmware hints.", 0u, dihos_cmd_sys_boot},
    {"system clear", "system clear", "Clear the terminal surface.", 0u, dihos_cmd_sys_clear},
    {"system echo", "system echo [text...] [fg=RRGGBB] [bg=RRGGBB]", "Print text or forwarded stdin.", 1u, dihos_cmd_sys_echo},
    {"system flush", "system flush", "Flush the terminal log to storage.", 0u, dihos_cmd_sys_flush},
    {"system fps", "system fps [on|off|status]", "Control the desktop FPS overlay.", 0u, dihos_cmd_fps},
    {"system help", "system help [group [action]]", "Show DihOS commands and usage.", 0u, dihos_cmd_sys_help},
    {"terminal settings", "terminal settings", "Show this session's settings.", 0u, dihos_cmd_terminal_setting},
    {"terminal prompt", "terminal prompt <format|default>", "Use {cwd} for the current directory.", 0u, dihos_cmd_terminal_setting},
    {"terminal path", "terminal path <folder|default>", "Search folder/group/action.sac before system scripts.", 0u, dihos_cmd_terminal_setting},
    {"terminal profile", "terminal profile <on|off>", "Run this user's Terminal startup script after saving.", 0u, dihos_cmd_terminal_setting},
    {"terminal history", "terminal history <on|off|clear>", "Control recall or erase saved command history.", 0u, dihos_cmd_terminal_setting},
    {"terminal save", "terminal save", "Save prompt, path, profile and history preferences.", 0u, dihos_cmd_terminal_setting},
    {"system history", "system history", "Show recent DIHOS commands.", 0u, dihos_cmd_sys_history},
    {"system monitor", "system monitor", "Inspect tasks, memory, and uptime.", 0u, dihos_cmd_terminal_app},
    {"system protect", "system protect list|add|remove [path]", "Manage saved file and directory protection rules.", 0u, dihos_cmd_sys_protect},
    {"system resolve", "system resolve <group> <action>", "Show how a command resolves.", 0u, dihos_cmd_sys_which},
    {"system run", "system run [path] [args...] [background=yes] [out=name] [window=yes|no] [terminal=here]", "Run a .sac script or .sacx app.", 1u, dihos_cmd_sys_run},
    {"system status", "system status", "Show current shell and device status.", 0u, dihos_cmd_sys_status},
    {"system time", "system time [mode=ticks|seconds|fattime] [base=dec|hex]", "Show kernel time counters.", 0u, dihos_cmd_sys_time},
    {"system trace", "system trace [on|off|status]", "Toggle shell execution trace output.", 0u, dihos_cmd_sys_trace},
    {"test check", "test check exists|isfile|isdir PATH", "Fail if a simple condition is false.", 0u, dihos_cmd_test_assert},
    {"test equal", "test equal [lhs] [rhs]", "Fail if two values differ.", 0u, dihos_cmd_test_assert_eq},
    {"test fail", "test fail [message...]", "Return failure for tests.", 0u, dihos_cmd_test_fail},
    {"text count", "text count [mode=lines|words|chars]", "Count lines, words, or bytes.", 1u, dihos_cmd_text_count, "files read projects/data.txt | text count"},
    {"text field", "text field field=N [delim=,|space|tab|TEXT]", "Select a 1-based field on each line.", 1u, dihos_cmd_text_cut, "files read projects/data.txt | text field field=1 delim=space"},
    {"text frequency", "text frequency", "Count occurrences of each distinct line.", 1u, dihos_cmd_text_frequency, "files read projects/data.txt | text field field=1 delim=space | text frequency"},
    {"text head", "text head [lines=N]", "Keep the first N lines from stdin.", 1u, dihos_cmd_text_head},
    {"text match", "text match match=TEXT", "Keep matching lines or table rows.", 1u, dihos_cmd_text_match, "files read /notes.txt | text match needle=idea"},
    {"text page", "text page [path]", "Open searchable text in this terminal.", 1u, dihos_cmd_text_page},
    {"text repeat", "text repeat [text] [count=N]", "Print repeated text.", 0u, dihos_cmd_text_yes},
    {"text save-copy", "text save-copy [-f] [path]", "Write stdin to a file and pass it onward.", 1u, dihos_cmd_text_tee},
    {"text sort", "text sort", "Sort input lines.", 1u, dihos_cmd_text_sort, "files read projects/data.txt | text sort > projects/sorted.txt"},
    {"text tail", "text tail [lines=N]", "Keep the last N lines from stdin.", 1u, dihos_cmd_text_tail},
    {"text unique", "text unique", "Collapse adjacent duplicate input lines.", 1u, dihos_cmd_text_uniq, "files read projects/data.txt | text sort | text unique"},
    {"vm diagnose", "vm diagnose", "Show VM build, display, storage, input, network and recent input trace.", 0u, dihos_cmd_hv_diag},
    {"vm trace", "vm trace on|off", "Record bounded input trace in RAM.", 0u, dihos_cmd_hv_trace},
    {"wifi connect", "wifi connect ssid=NAME password=PASS [username=USER] [bssid=AA:BB:CC:DD:EE:FF] [channel=40|5200] [automate=yes|no]", "Save a WiFi connect request and optionally pin AP BSSID/channel; auth mode is chosen from scan when username is omitted.", 0u, dihos_cmd_wifi_connect},
    {"wifi current", "wifi current", "Show current WiFi connect target and state.", 0u, dihos_cmd_wifi_current},
    {"wifi get", "wifi get [url] [max=8192]", "Fetch file:// content or use USB Ethernet for HTTP/HTTPS.", 0u, dihos_cmd_wifi_get},
    {"wifi rx", "wifi rx [drain=yes|no] [max=4]", "Show WiFi RX queue state and optionally drain captured frames.", 0u, dihos_cmd_wifi_rx},
    {"wifi scan", "wifi scan [refresh=yes]", "Print WiFi networks, auto-scanning when the cache is empty.", 0u, dihos_cmd_wifi_networks},
    {"wifi supplicant", "wifi supplicant ready=yes|no", "Set enterprise supplicant readiness hint (does not by itself prove firmware key install).", 0u, dihos_cmd_wifi_supplicant},
};

static const dihos_shell_command G_fallback_command = {
    "<shell-script>", "<group> <action> [args...]", "Run /OS/System/Programs/Shell/<group>/<action>.sac.", 1u, dihos_cmd_shell_fallback};

static int dihos_is_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\r' || ch == '\n';
}

static char dihos_lower_ascii(char ch)
{
    if (ch >= 'A' && ch <= 'Z')
        return (char)(ch - 'A' + 'a');
    return ch;
}

static int dihos_has_sac_extension(const char *path)
{
    uint32_t len = 0u;

    if (!path)
        return 0;

    len = (uint32_t)strlen(path);
    if (len < 4u)
        return 0;

    path += len - 4u;
    return dihos_lower_ascii(path[0]) == '.' &&
           dihos_lower_ascii(path[1]) == 's' &&
           dihos_lower_ascii(path[2]) == 'a' &&
           dihos_lower_ascii(path[3]) == 'c';
}

static int dihos_has_sacx_extension(const char *path)
{
    uint32_t len = 0u;

    if (!path)
        return 0;

    len = (uint32_t)strlen(path);
    if (len < 5u)
        return 0;

    path += len - 5u;
    return dihos_lower_ascii(path[0]) == '.' &&
           dihos_lower_ascii(path[1]) == 's' &&
           dihos_lower_ascii(path[2]) == 'a' &&
           dihos_lower_ascii(path[3]) == 'c' &&
           dihos_lower_ascii(path[4]) == 'x';
}

static uint8_t dihos_is_yes(const char *value)
{
    if (!value)
        return 0u;

    return strcmp(value, "1") == 0 ||
           strcmp(value, "yes") == 0 ||
           strcmp(value, "true") == 0 ||
           strcmp(value, "on") == 0;
}

static uint8_t dihos_is_no(const char *value)
{
    if (!value)
        return 0u;

    return strcmp(value, "0") == 0 ||
           strcmp(value, "no") == 0 ||
           strcmp(value, "false") == 0 ||
           strcmp(value, "off") == 0 ||
           strcmp(value, "hidden") == 0;
}

static void dihos_copy_trunc(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0;

    if (!dst || cap == 0u)
        return;

    if (!src)
        src = "";

    while (src[i] && i + 1u < cap)
    {
        dst[i] = src[i];
        ++i;
    }

    dst[i] = 0;
}

static int dihos_append_cstr(char *dst, uint32_t cap, const char *src)
{
    uint32_t len = 0;
    uint32_t i = 0;

    if (!dst || !src || cap == 0u)
        return -1;

    len = (uint32_t)strlen(dst);
    while (src[i] && len + i + 1u < cap)
    {
        dst[len + i] = src[i];
        ++i;
    }

    if (src[i] != 0)
        return -1;

    dst[len + i] = 0;
    return 0;
}

static int dihos_starts_with(const char *text, const char *prefix)
{
    uint32_t i = 0u;

    if (!text || !prefix)
        return 0;

    while (prefix[i])
    {
        if (text[i] != prefix[i])
            return 0;
        ++i;
    }

    return 1;
}

static void dihos_shell_default_print(const char *text, void *user)
{
    (void)user;
    (terminal_print)(text);
}

static void dihos_shell_default_print_inline(const char *text, void *user)
{
    (void)user;
    (terminal_print_inline)(text);
}

static void dihos_shell_default_warn(const char *text, void *user)
{
    (void)user;
    (terminal_warn)(text);
}

static void dihos_shell_default_error(const char *text, void *user)
{
    (void)user;
    (terminal_error)(text);
}

static void dihos_shell_default_success(const char *text, void *user)
{
    (void)user;
    (terminal_success)(text);
}

static void dihos_shell_default_clear(void *user)
{
    (void)user;
    (terminal_clear_no_flush)();
}

static void dihos_terminal_capture_begin_raw(uint8_t mirror_to_terminal, terminal_capture_sink_fn sink, void *user)
{
    (terminal_capture_begin)(mirror_to_terminal, sink, user);
}

static void dihos_terminal_capture_end_raw(void)
{
    (terminal_capture_end)();
}

static dihos_shell_session *dihos_current_shell(void)
{
    return G_active_shell ? G_active_shell : &G_default_shell;
}

static void dihos_shell_capture_feed(dihos_shell_session *session, const char *prefix,
                                     const char *text, uint8_t append_newline)
{
    uint32_t text_len = 0u;

    if (!session || !session->capture_sink)
        return;

    if (prefix && prefix[0])
        session->capture_sink(prefix, (uint32_t)strlen(prefix), session->capture_user);
    if (text && text[0])
    {
        text_len = (uint32_t)strlen(text);
        session->capture_sink(text, text_len, session->capture_user);
    }
    if (append_newline && (!text || text_len == 0u || text[text_len - 1u] != '\n'))
        session->capture_sink("\n", 1u, session->capture_user);
}

static void dihos_shell_output_print(dihos_shell_session *session, const char *text)
{
    if (!session)
        session = &G_default_shell;
    dihos_shell_capture_feed(session, "", text, 1u);
    if (session->capture_sink && !session->capture_mirror)
        return;
    if (session->io.print)
        session->io.print(text ? text : "", session->io.user);
}

static void dihos_shell_output_print_inline(dihos_shell_session *session, const char *text)
{
    if (!session)
        session = &G_default_shell;
    dihos_shell_capture_feed(session, "", text, 0u);
    if (session->capture_sink && !session->capture_mirror)
        return;
    if (session->io.print_inline)
        session->io.print_inline(text ? text : "", session->io.user);
}

static struct dihos_diagnostic_log *dihos_diagnostic_open(const char *path, int append,
                                                          int override, const char *output, const char *input);
static int dihos_diagnostic_write(struct dihos_diagnostic_log *log, const char *prefix, const char *text);
static int dihos_diagnostic_close(struct dihos_diagnostic_log *log);

static void dihos_shell_output_warn(dihos_shell_session *session, const char *text)
{
    if (!session)
        session = &G_default_shell;
    if (session->merge_diagnostics && session->capture_sink)
    {
        dihos_shell_capture_feed(session, "[WARN] ", text, 1u);
        return;
    }
    if (session->diagnostics && !dihos_diagnostic_write(session->diagnostics, "[WARN] ", text))
        return;
    if (session->io.warn)
        session->io.warn(text ? text : "", session->io.user);
}

static void dihos_shell_output_error(dihos_shell_session *session, const char *text)
{
    if (!session)
        session = &G_default_shell;
    if (session->merge_diagnostics && session->capture_sink)
    {
        dihos_shell_capture_feed(session, "[ERROR] ", text, 1u);
        return;
    }
    if (session->diagnostics && !dihos_diagnostic_write(session->diagnostics, "[ERROR] ", text))
        return;
    if (session->io.error)
        session->io.error(text ? text : "", session->io.user);
}

static void dihos_shell_output_success(dihos_shell_session *session, const char *text)
{
    if (!session)
        session = &G_default_shell;
    dihos_shell_capture_feed(session, "[SUCCESS] ", text, 1u);
    if (session->capture_sink && !session->capture_mirror)
        return;
    if (session->io.success)
        session->io.success(text ? text : "", session->io.user);
}

static void dihos_shell_output_clear(dihos_shell_session *session)
{
    if (!session)
        session = &G_default_shell;
    if (session->io.clear)
        session->io.clear(session->io.user);
}

static void dihos_shell_hex_to_text(uint64_t value, uint8_t digits, char *out)
{
    const char *hex = "0123456789ABCDEF";

    out[0] = '0';
    out[1] = 'x';
    for (uint8_t i = 0u; i < digits; ++i)
    {
        uint8_t shift = (uint8_t)((digits - 1u - i) * 4u);
        out[2u + i] = hex[(value >> shift) & 0xFu];
    }
    out[2u + digits] = 0;
}

static void dihos_shell_output_inline_hex64(dihos_shell_session *session, uint64_t value)
{
    char buf[19];
    dihos_shell_hex_to_text(value, 16u, buf);
    dihos_shell_output_print_inline(session, buf);
}

static void dihos_shell_output_inline_hex32(dihos_shell_session *session, uint32_t value)
{
    char buf[11];
    dihos_shell_hex_to_text(value, 8u, buf);
    dihos_shell_output_print_inline(session, buf);
}

static void dihos_shell_output_inline_hex8(dihos_shell_session *session, uint32_t value)
{
    char buf[5];
    dihos_shell_hex_to_text((uint8_t)value, 2u, buf);
    dihos_shell_output_print_inline(session, buf);
}

static void dihos_shell_capture_begin(dihos_shell_session *session, uint8_t mirror_to_terminal,
                                      dihos_shell_capture_sink_fn sink, void *user)
{
    if (!session)
        session = &G_default_shell;
    session->capture_mirror = mirror_to_terminal ? 1u : 0u;
    session->capture_sink = sink;
    session->capture_user = user;
    dihos_terminal_capture_begin_raw(mirror_to_terminal, sink, user);
}

static void dihos_shell_capture_end(dihos_shell_session *session)
{
    if (!session)
        session = &G_default_shell;
    dihos_terminal_capture_end_raw();
    session->capture_mirror = 0u;
    session->capture_sink = 0;
    session->capture_user = 0;
}

static void dihos_update_prompt(void)
{
    ksb b;

    ksb_init(&b, G_shell.prompt, sizeof(G_shell.prompt));
    const char *format = G_shell.settings.prompt[0] ? G_shell.settings.prompt : "{cwd}>";
    for (const char *p = format; *p; ++p)
    {
        if (!strncmp(p, "{cwd}", 5))
        {
            ksb_puts(&b, G_shell.cwd[0] ? G_shell.cwd : "/");
            p += 4;
        }
        else ksb_putc(&b, *p);
    }
    ksb_putc(&b, ' ');
    if (b.overflow) dihos_copy_trunc(G_shell.prompt, sizeof(G_shell.prompt), "> ");
}

static void dihos_history_reset_browse(void)
{
    G_shell.history_browse_index = -1;
    G_shell.history_draft[0] = 0;
}

int dihos_history_sensitive(const char *line)
{
    return line && (dihos_strstr_ci(line, "password=") || dihos_strstr_ci(line, "passphrase=") ||
                    dihos_strstr_ci(line, "token=") || dihos_strstr_ci(line, "wifi connect"));
}

static void dihos_history_push(const char *line)
{
    if (G_shell.settings.private_history || dihos_history_sensitive(line)) return;
    if (!line || !line[0])
        return;

    if (G_shell.history_count > 0 &&
        strcmp(G_shell.history[G_shell.history_count - 1u], line) == 0)
    {
        dihos_history_reset_browse();
        return;
    }

    if (G_shell.history_count >= DIHOS_SHELL_HISTORY_MAX)
    {
        memmove(G_shell.history[0], G_shell.history[1],
                (DIHOS_SHELL_HISTORY_MAX - 1u) * DIHOS_SHELL_HISTORY_ENTRY_CAP);
        G_shell.history_count = DIHOS_SHELL_HISTORY_MAX - 1u;
    }

    dihos_copy_trunc(G_shell.history[G_shell.history_count],
                     DIHOS_SHELL_HISTORY_ENTRY_CAP, line);
    G_shell.history_count++;
    dihos_history_reset_browse();
}

static void dihos_u64_to_dec(uint64_t value, char *out, uint32_t cap)
{
    char tmp[32];
    uint32_t len = 0;
    uint32_t i = 0;

    if (!out || cap == 0u)
        return;

    if (value == 0u)
    {
        if (cap > 1u)
        {
            out[0] = '0';
            out[1] = 0;
        }
        else
        {
            out[0] = 0;
        }
        return;
    }

    while (value && len < sizeof(tmp))
    {
        tmp[len++] = (char)('0' + (value % 10u));
        value /= 10u;
    }

    while (len > 0u && i + 1u < cap)
        out[i++] = tmp[--len];

    out[i] = 0;
}

static void dihos_print_dec_value(uint64_t value)
{
    char buf[32];
    dihos_u64_to_dec(value, buf, sizeof(buf));
    terminal_print_inline(buf);
}

static void dihos_emit_text_span(const char *text, uint32_t len, uint8_t append_newline)
{
    char buf[256];
    uint32_t copied = 0;
    uint32_t chunk = 0;

    while (copied < len)
    {
        chunk = len - copied;
        if (chunk >= sizeof(buf))
            chunk = (uint32_t)sizeof(buf) - 1u;

        memcpy(buf, text + copied, chunk);
        buf[chunk] = 0;
        terminal_print_inline(buf);
        copied += chunk;
    }

    if (append_newline)
        terminal_print_inline("\n");
}

static void dihos_print_label_value(const char *label, const char *value)
{
    terminal_print_inline(label);
    terminal_print_inline(value ? value : "");
    terminal_print_inline("\n");
}

static void dihos_table_row(const dihos_table_column *columns, uint32_t count,
                            const char *const *values)
{
    if (G_table_capture && G_table_capture->session == dihos_current_shell())
    {
        if (dihos_capture_table_row(G_table_capture, columns, count, values))
            G_table_capture->table_overflow = 1u;
        return;
    }

    const dihos_shell_io *io = &G_shell.io;
    const uint32_t available = io->columns ? io->columns(io->user) : 80u;
    uint32_t required = 12u;
    char row[512];
    ksb builder;

    for (uint32_t i = 0u; i + 1u < count; ++i)
        required += columns[i].width + 2u;
    if (available < required && values && !io->present_table)
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            terminal_print_inline(columns[i].label);
            terminal_print_inline(": ");
            terminal_print_inline(values[i] ? values[i] : "");
            terminal_print_inline("\n");
        }
        terminal_print_inline("\n");
        return;
    }
    if (available < required && !io->present_table)
        return;

    ksb_init(&builder, row, sizeof(row));
    for (uint32_t i = 0u; i < count; ++i)
    {
        const char *value = values ? values[i] : columns[i].label;
        if (!value)
            value = "";
        const uint32_t len = (uint32_t)strlen(value);
        const uint32_t gap = columns[i].width > len ? columns[i].width - len : 0u;
        if (columns[i].right)
            for (uint32_t j = 0u; j < gap; ++j)
                ksb_putc(&builder, ' ');
        ksb_puts(&builder, value);
        if (i + 1u < count)
        {
            if (!columns[i].right)
                for (uint32_t j = 0u; j < gap; ++j)
                    ksb_putc(&builder, ' ');
            ksb_puts(&builder, "  ");
        }
    }
    ksb_putc(&builder, '\n');
    if (!values)
    {
        for (uint32_t i = 0u; i < count; ++i)
        {
            uint32_t width = columns[i].width;
            if (!width)
                width = (uint32_t)strlen(columns[i].label);
            for (uint32_t j = 0u; j < width; ++j)
                ksb_putc(&builder, '-');
            ksb_puts(&builder, i + 1u < count ? "  " : "\n");
        }
    }
    if (io->present_table && !G_shell.capture_sink)
        io->present_table(row, columns, count, values, io->user);
    else if (io->table && !G_shell.capture_sink)
        io->table(row, !values, io->user);
    else
        terminal_print_inline(row);
}

static int dihos_cmd_process_status(dihos_shell_stage *stage)
{
    dihos_user_task_info tasks[DIHOS_USER_TASKS];
    const uint32_t count = dihos_user_runtime_snapshot(tasks, DIHOS_USER_TASKS);
    static const char *const states[] = {
        "empty", "ready", "sleeping", "exited", "faulted", "stopped", "loading"
    };
    static const dihos_table_column columns[] = {
        {"Slot", 4u, 1u}, {"State", 9u, 0u}, {"Slices", 12u, 1u}, {"Preemptions", 11u, 1u}
    };

    if (count)
        dihos_table_row(columns, 4u, 0);
    for (uint32_t i = 0; i < count; ++i)
    {
        const dihos_user_task_info *task = &tasks[i];
        char slot[16], slices[24], preemptions[24];
        dihos_u64_to_dec(task->handle.slot, slot, sizeof(slot));
        dihos_u64_to_dec(task->slices, slices, sizeof(slices));
        dihos_u64_to_dec(task->preemptions, preemptions, sizeof(preemptions));
        const char *state = task->state < sizeof(states) / sizeof(states[0]) ? states[task->state] : "invalid";
        const char *row[] = {slot, state, slices, preemptions};
        dihos_table_row(columns, 4u, row);
    }
    return dihos_cmd_proc_status(stage);
}

static void dihos_print_label_hex32(const char *label, uint32_t value)
{
    terminal_print_inline(label);
    terminal_print_inline_hex32(value);
    terminal_print_inline("\n");
}

static void dihos_print_label_hex64(const char *label, uint64_t value)
{
    terminal_print_inline(label);
    terminal_print_inline_hex64(value);
    terminal_print_inline("\n");
}

static void dihos_error3(const char *a, const char *b, const char *c)
{
    char buf[256];
    ksb builder;

    ksb_init(&builder, buf, sizeof(buf));
    if (a)
        ksb_puts(&builder, a);
    if (b)
        ksb_puts(&builder, b);
    if (c)
        ksb_puts(&builder, c);

    terminal_error(buf);
}

static int dihos_parse_u32(const char *text, uint32_t *out)
{
    uint64_t value = 0;
    uint32_t base = 10u;
    uint32_t i = 0;

    if (!text || !text[0] || !out)
        return -1;

    if (text[0] == '0' && (text[1] == 'x' || text[1] == 'X'))
    {
        base = 16u;
        i = 2u;
        if (!text[i])
            return -1;
    }

    for (; text[i]; ++i)
    {
        uint32_t digit = 0;
        char ch = text[i];

        if (ch >= '0' && ch <= '9')
            digit = (uint32_t)(ch - '0');
        else if (base == 16u && ch >= 'a' && ch <= 'f')
            digit = 10u + (uint32_t)(ch - 'a');
        else if (base == 16u && ch >= 'A' && ch <= 'F')
            digit = 10u + (uint32_t)(ch - 'A');
        else
            return -1;

        if (digit >= base)
            return -1;

        value = (value * base) + digit;
        if (value > 0xFFFFFFFFu)
            return -1;
    }

    *out = (uint32_t)value;
    return 0;
}

static const char *dihos_stage_named(const dihos_shell_stage *stage, const char *key)
{
    uint32_t i = 0;

    if (!stage || !key)
        return 0;

    for (i = 0; i < stage->named_count; ++i)
    {
        if (strcmp(stage->named[i].key, key) == 0)
            return stage->named[i].value;
    }

    return 0;
}

static int dihos_stage_add_named(dihos_shell_stage *stage, const char *key, const char *value)
{
    uint32_t i = 0u;

    if (!stage || !key || !key[0])
        return -1;

    for (i = 0u; i < stage->named_count; ++i)
    {
        if (strcmp(stage->named[i].key, key) == 0)
        {
            stage->named[i].value = value ? value : "";
            return 0;
        }
    }

    if (stage->named_count >= DIHOS_SHELL_ARG_MAX)
        return -1;

    stage->named[stage->named_count].key = key;
    stage->named[stage->named_count].value = value ? value : "";
    stage->named_count++;
    return 0;
}

static int dihos_stage_add_positional(dihos_shell_stage *stage, const char *value)
{
    if (!stage)
        return -1;
    if (stage->positional_count >= DIHOS_SHELL_ARG_MAX)
        return -1;
    stage->positional[stage->positional_count++] = value ? value : "";
    return 0;
}

static int dihos_stage_enable_force(dihos_shell_stage *stage)
{
    return dihos_stage_add_named(stage, "unsafe", "yes") == 0 &&
           dihos_stage_add_named(stage, "force", "yes") == 0 &&
           dihos_stage_add_named(stage, "replace", "yes") == 0
               ? 0
               : -1;
}

static int dihos_stage_apply_short_flag(dihos_shell_stage *stage, char flag)
{
    switch (flag)
    {
    case 'f':
        return dihos_stage_enable_force(stage);
    case 'r':
    case 'R':
        return dihos_stage_add_named(stage, "recursive", "yes");
    case 'l':
        return dihos_stage_add_named(stage, "long", "yes") == 0 &&
               dihos_stage_add_named(stage, "view", "long") == 0
                   ? 0
                   : -1;
    case 'p':
        return dihos_stage_add_named(stage, "parents", "yes");
    case 'i':
        return dihos_stage_add_named(stage, "ignore_case", "yes");
    case 'v':
        return dihos_stage_add_named(stage, "invert", "yes");
    case 'n':
        return dihos_stage_add_named(stage, "number", "yes");
    case 'a':
        return dihos_stage_add_named(stage, "append", "yes") == 0 &&
               dihos_stage_add_named(stage, "all", "yes") == 0
                   ? 0
                   : -1;
    case 'w':
        return dihos_stage_add_named(stage, "mode", "words");
    case 'c':
        return dihos_stage_add_named(stage, "mode", "chars");
    default:
        return -1;
    }
}

static int dihos_parse_shell_flag(dihos_shell_stage *stage, char *word)
{
    char *eq = 0;
    const char *value = "yes";

    if (!word || word[0] != '-' || word[1] == 0)
        return 0;
    if (word[1] >= '0' && word[1] <= '9')
        return 0;

    if (word[1] == '-')
    {
        const char *name = word + 2u;
        if (!name[0])
            return -1;

        eq = strchr(word, '=');
        if (eq)
        {
            *eq = 0;
            value = eq + 1u;
        }

        if (strcmp(name, "force") == 0)
            return dihos_stage_enable_force(stage) == 0 ? 1 : -1;
        if (strcmp(name, "recursive") == 0)
            return dihos_stage_add_named(stage, "recursive", value) == 0 ? 1 : -1;
        if (strcmp(name, "long") == 0)
            return dihos_stage_add_named(stage, "long", value) == 0 &&
                           dihos_stage_add_named(stage, "view", "long") == 0
                       ? 1
                       : -1;
        if (strcmp(name, "parents") == 0)
            return dihos_stage_add_named(stage, "parents", value) == 0 ? 1 : -1;
        if (strcmp(name, "ignore-case") == 0)
            return dihos_stage_add_named(stage, "ignore_case", value) == 0 ? 1 : -1;
        if (strcmp(name, "invert-match") == 0)
            return dihos_stage_add_named(stage, "invert", value) == 0 ? 1 : -1;
        if (strcmp(name, "lines") == 0)
            return dihos_stage_add_named(stage, "lines", value) == 0 ? 1 : -1;
        if (strcmp(name, "words") == 0)
            return dihos_stage_add_named(stage, "mode", "words") == 0 ? 1 : -1;
        if (strcmp(name, "chars") == 0 || strcmp(name, "bytes") == 0)
            return dihos_stage_add_named(stage, "mode", "chars") == 0 ? 1 : -1;
        if (strcmp(name, "append") == 0)
            return dihos_stage_add_named(stage, "append", value) == 0 ? 1 : -1;
        if (strcmp(name, "all") == 0)
            return dihos_stage_add_named(stage, "all", value) == 0 ? 1 : -1;
        if (strcmp(name, "number") == 0)
            return dihos_stage_add_named(stage, "number", value) == 0 ? 1 : -1;
        if (strcmp(name, "max") == 0)
            return dihos_stage_add_named(stage, "max", value) == 0 ? 1 : -1;
        if (strcmp(name, "min") == 0)
            return dihos_stage_add_named(stage, "min", value) == 0 ? 1 : -1;

        terminal_error("unknown flag");
        return -1;
    }

    for (uint32_t i = 1u; word[i]; ++i)
    {
        if (dihos_stage_apply_short_flag(stage, word[i]) != 0)
        {
            terminal_error("unknown flag");
            return -1;
        }
    }

    return 1;
}

static uint8_t dihos_stage_has_unsafe(const dihos_shell_stage *stage)
{
    return dihos_is_yes(dihos_stage_named(stage, "unsafe"));
}

static int dihos_require_unsafe(const dihos_shell_stage *stage, const char *label)
{
    if (dihos_stage_has_unsafe(stage))
        return 0;

    if (label && label[0])
        dihos_error3(label, " needs unsafe=yes", 0);
    else
        terminal_error("unsafe command requires unsafe=yes");

    return -1;
}

static int dihos_check_write_path(const char *path, int override, int subtree);

static const dihos_shell_command *dihos_find_command(const char *name)
{
    uint32_t i = 0;

    for (i = 0; i < (uint32_t)(sizeof(G_commands) / sizeof(G_commands[0])); ++i)
    {
        if (strcmp(G_commands[i].name, name) == 0)
            return &G_commands[i];
    }

    return 0;
}

static int dihos_developer_command(const char *name)
{
    return dihos_starts_with(name, "gpu ") || dihos_starts_with(name, "test ") ||
           strcmp(name, "process test") == 0 || strcmp(name, "process selftest") == 0 ||
           strcmp(name, "process stop") == 0 || strcmp(name, "vm trace") == 0 ||
           strcmp(name, "system trace") == 0;
}

static const struct { const char *name; uint32_t kind; } G_prompt_groups[] = {
    {"math", DIHOS_MODE_MATH}, {"data", DIHOS_MODE_DATA}, {"archive", DIHOS_MODE_ARCHIVE},
    {"jobs", DIHOS_MODE_JOBS}, {"network", DIHOS_MODE_NETWORK}, {"process", DIHOS_MODE_PROCESS}
};
#define DIHOS_PROMPT_GROUP_COUNT (sizeof(G_prompt_groups) / sizeof(*G_prompt_groups))

static uint32_t dihos_prompt_kind(const char *name)
{
    for (unsigned i = 0; i < DIHOS_PROMPT_GROUP_COUNT; ++i)
        if (!strcmp(name, G_prompt_groups[i].name)) return G_prompt_groups[i].kind;
    return DIHOS_MODE_NONE;
}

static const char *dihos_prompt_group(uint32_t kind)
{
    for (unsigned i = 0; i < DIHOS_PROMPT_GROUP_COUNT; ++i)
        if (kind == G_prompt_groups[i].kind) return G_prompt_groups[i].name;
    return 0;
}

static int dihos_single_word_command(const char *name)
{
    return strcmp(name, "dite") == 0 ||
           strcmp(name, "data") == 0 || strcmp(name, "jobs") == 0;
}

const char *dihos_shell_next_command(uint32_t *cursor, const char **usage)
{
    while (*cursor < sizeof(G_commands) / sizeof(G_commands[0]))
    {
        const uint32_t i = (*cursor)++;
        if (dihos_developer_command(G_commands[i].name)) continue;
        *usage = G_commands[i].usage;
        return G_commands[i].name;
    }
    return NULL;
}

int dihos_shell_complete(const char *input, char *out, uint32_t cap)
{
    const char *match = 0;
    uint32_t length = input ? (uint32_t)strlen(input) : 0u;
    uint32_t shared = 0u;
    uint32_t matches = 0u;

    if (!length || !out || cap < 2u)
        return 0;

    for (uint32_t i = 0u; i < sizeof(G_commands) / sizeof(G_commands[0]); ++i)
    {
        const char *name = G_commands[i].name;
        if (dihos_developer_command(name) || strncmp(name, input, length) != 0)
            continue;
        if (!match)
        {
            match = name;
            shared = (uint32_t)strlen(name);
        }
        else
        {
            uint32_t j = length;
            while (j < shared && match[j] == name[j])
                ++j;
            shared = j;
        }
        ++matches;
    }

    if (!match || (shared == length && matches > 1u) || shared + 2u > cap)
        return 0;
    memcpy(out, match, shared);
    if (matches == 1u)
        out[shared++] = ' ';
    out[shared] = 0;
    return 1;
}

static int dihos_resolve_raw_path(const char *input, char *friendly, char *raw)
{
    return dihos_path_resolve_raw(G_shell.cwd, input,
                                  friendly, DIHOS_SHELL_PATH_CAP,
                                  raw, DIHOS_SHELL_PATH_CAP);
}

static int dihos_join_raw_path(const char *base, const char *name, char *out, uint32_t cap)
{
    return dihos_path_join_raw(base, name, out, cap);
}

static int dihos_path_kind_raw(const char *raw)
{
    KDir dir;
    KFile file;

    if (!raw || !raw[0])
        return 0;

    if (kdir_open(&dir, raw) == 0)
    {
        kdir_close(&dir);
        return 2;
    }

    if (kfile_open(&file, raw, KFILE_READ) == 0)
    {
        kfile_close(&file);
        return 1;
    }

    return 0;
}

static int dihos_path_kind_friendly(const char *path)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];

    if (dihos_resolve_raw_path(path, friendly, raw) != 0)
        return 0;
    return dihos_path_kind_raw(raw);
}

static const char *dihos_path_basename(const char *friendly)
{
    const char *base = friendly;

    if (!friendly)
        return "";

    for (uint32_t i = 0u; friendly[i]; ++i)
    {
        if (friendly[i] == '/' && friendly[i + 1u])
            base = friendly + i + 1u;
    }

    return base ? base : "";
}

static int dihos_shell_name_segment_ok(const char *text)
{
    if (!text || !text[0])
        return 0;

    for (uint32_t i = 0u; text[i]; ++i)
    {
        char ch = text[i];
        if (ch == '/' || ch == '\\' || ch == ':' || ch == '.' || dihos_is_space(ch))
            return 0;
    }

    return 1;
}

static int dihos_command_name(const char *group, const char *action, char name[128])
{
    if (!dihos_shell_name_segment_ok(group) || !dihos_shell_name_segment_ok(action) ||
        strlen(group) >= 64u || strlen(action) >= 64u)
        return 0;

    ksb builder;
    ksb_init(&builder, name, 128u);
    ksb_puts(&builder, group);
    ksb_putc(&builder, ' ');
    ksb_puts(&builder, action);
    return !builder.overflow;
}

static int dihos_shell_build_fallback_path(const char *root, const char *name, char *friendly, uint32_t friendly_cap,
                                           char *raw, uint32_t raw_cap)
{
    char ns[64];
    char cmd[64];
    uint32_t ns_len = 0u;
    uint32_t cmd_len = 0u;
    const char *separator = 0;
    ksb b;

    if (!name || !friendly || friendly_cap == 0u || !raw || raw_cap == 0u)
        return -1;

    separator = strchr(name, ' ');
    if (!separator || separator == name || !separator[1] ||
        (uint32_t)(separator - name) >= sizeof(ns) || strlen(separator + 1) >= sizeof(cmd))
        return -1;

    for (const char *p = name; p < separator; ++p)
        ns[ns_len++] = *p;
    ns[ns_len] = 0;

    for (const char *p = separator + 1u; *p; ++p)
        cmd[cmd_len++] = *p;
    cmd[cmd_len] = 0;

    if (!dihos_shell_name_segment_ok(ns) || !dihos_shell_name_segment_ok(cmd))
        return -1;

    ksb_init(&b, friendly, friendly_cap);
    ksb_puts(&b, root);
    if (root[strlen(root) - 1] != '/') ksb_putc(&b, '/');
    ksb_puts(&b, ns);
    ksb_putc(&b, '/');
    ksb_puts(&b, cmd);
    ksb_puts(&b, ".sac");
    if (b.overflow)
        return -1;

    return dihos_path_friendly_to_raw(friendly, raw, raw_cap);
}

static int dihos_shell_fallback_available(const char *name, char *friendly, char *raw)
{
    char local_friendly[DIHOS_SHELL_PATH_CAP];
    char local_raw[DIHOS_SHELL_PATH_CAP];

    if (G_shell_fallback_depth >= 4u)
        return 0;

    if (G_shell.settings.search[0] &&
        !dihos_shell_build_fallback_path(G_shell.settings.search, name,
                                         friendly ? friendly : local_friendly, DIHOS_SHELL_PATH_CAP,
                                         raw ? raw : local_raw, DIHOS_SHELL_PATH_CAP) &&
        dihos_path_kind_raw(raw ? raw : local_raw) == 1) return 1;
    if (dihos_shell_build_fallback_path("/OS/System/Programs/Shell", name,
                                        friendly ? friendly : local_friendly, DIHOS_SHELL_PATH_CAP,
                                        raw ? raw : local_raw, DIHOS_SHELL_PATH_CAP) != 0)
        return 0;

    return dihos_path_kind_raw(raw ? raw : local_raw) == 1;
}

static void dihos_capture_sink(const char *text, uint32_t len, void *user)
{
    dihos_capture_buffer *capture = (dihos_capture_buffer *)user;
    uint32_t room = 0;

    if (!capture || !capture->dst || capture->cap == 0u || !text || len == 0u)
        return;

    if (capture->len + 1u >= capture->cap)
    {
        capture->truncated = 1u;
        return;
    }

    room = capture->cap - capture->len - 1u;
    if (len > room)
    {
        len = room;
        capture->truncated = 1u;
    }

    memcpy(capture->dst + capture->len, text, len);
    capture->len += len;
    capture->dst[capture->len] = 0;
}

static void dihos_external_terminal_sink(const char *text, uint32_t len, void *user)
{
    dihos_shell_session *session = (dihos_shell_session *)user;
    char chunk[256];
    uint32_t copied = 0u;

    if (!session || !text || len == 0u)
        return;

    while (copied < len)
    {
        uint32_t take = len - copied;
        if (take >= sizeof(chunk))
            take = (uint32_t)sizeof(chunk) - 1u;

        memcpy(chunk, text + copied, take);
        chunk[take] = 0;
        dihos_shell_output_print_inline(session, chunk);
        copied += take;
    }
}

static int dihos_tokenize(char *line, dihos_token *tokens, uint32_t *out_count)
{
    char *read = line;
    char *write = line;
    char *token_start = 0;
    uint32_t count = 0;
    uint8_t in_quote = 0;

    while (*read)
    {
        if (!in_quote && dihos_is_space(*read))
        {
            if (token_start)
            {
                *write++ = 0;
                token_start = 0;
            }
            ++read;
            continue;
        }

        // Only a separate, unquoted 2 directly followed by > is an operator.
        if (!in_quote && !token_start && read[0] == '2' && read[1] == '>')
        {
            if (count >= DIHOS_SHELL_TOKEN_MAX) return -1;
            int append = read[2] == '>';
            tokens[count++] = (dihos_token){append ? DIHOS_TOK_ERR_APPEND : DIHOS_TOK_ERR, 0, 0};
            read += append ? 3 : 2;
            continue;
        }

        if (!in_quote && !token_start && read[0] == '-' && read[1] == '>')
        {
            if (count >= DIHOS_SHELL_TOKEN_MAX) return -1;
            tokens[count++] = (dihos_token){DIHOS_TOK_CAPTURE, 0, 0};
            read += 2;
            continue;
        }

        if (!in_quote && (*read == ';' || *read == '|' || *read == '&' || *read == '<' || *read == '>'))
        {
            const char operation = *read;
            const uint8_t doubled = read[1] == operation;
            if (token_start)
            {
                *write++ = 0;
                token_start = 0;
            }

            if (count >= DIHOS_SHELL_TOKEN_MAX)
                return -1;

            if (operation == '<')
            {
                tokens[count++] = (dihos_token){DIHOS_TOK_IN, 0, 0};
                ++read;
                continue;
            }
            if (operation == '>')
            {
                tokens[count++] = (dihos_token){doubled ? DIHOS_TOK_APPEND : DIHOS_TOK_OUT, 0, 0};
                read += doubled ? 2u : 1u;
                continue;
            }

            if (operation == ';')
            {
                tokens[count].type = DIHOS_TOK_SEMI;
                tokens[count].text = 0;
                ++count;
                ++read;
                continue;
            }

            if (operation == '|')
            {
                if (doubled)
                {
                    tokens[count].type = DIHOS_TOK_OR;
                    tokens[count].text = 0;
                    ++count;
                    read += 2;
                }
                else
                {
                    int merge = read[1] == '&';
                    tokens[count++] = (dihos_token){merge ? DIHOS_TOK_MERGE : DIHOS_TOK_PIPE, 0, 0};
                    read += merge ? 2 : 1;
                }
                continue;
            }

            if (operation == '&')
            {
                if (!doubled)
                    return -1;

                tokens[count].type = DIHOS_TOK_AND;
                tokens[count].text = 0;
                ++count;
                read += 2;
                continue;
            }
        }

        if (!token_start && !in_quote && *read == '^' &&
            (!count || tokens[count - 1u].type == DIHOS_TOK_SEMI ||
             tokens[count - 1u].type == DIHOS_TOK_AND || tokens[count - 1u].type == DIHOS_TOK_OR))
        {
            const char *end = read + 1;
            if (*end == '^') ++end;
            else while (*end >= '0' && *end <= '9') ++end;
            if (!*end || dihos_is_space(*end))
            {
                if (count >= DIHOS_SHELL_TOKEN_MAX) return -1;
                tokens[count++] = (dihos_token){DIHOS_TOK_REPLAY, write, 0};
                while (read < end) *write++ = *read++;
                const int more = *end != 0;
                *write = 0;
                if (more)
                {
                    ++read;
                    ++write;
                }
                continue;
            }
        }

        if (!token_start)
        {
            if (count >= DIHOS_SHELL_TOKEN_MAX)
                return -1;

            token_start = write;
            tokens[count].type = DIHOS_TOK_WORD;
            tokens[count].text = token_start;
            tokens[count].literal = *read == '"' || *read == '\\';
            ++count;
        }

        if (*read == '"')
        {
            in_quote = in_quote ? 0u : 1u;
            ++read;
            continue;
        }

        if (*read == '\\')
        {
            ++read;
            if (!*read)
                return -1;
            if (in_quote && *read == 'n')
            {
                *write++ = '\n';
                ++read;
                continue;
            }
        }

        *write++ = *read++;
    }

    if (in_quote)
        return -1;

    *write = 0;
    *out_count = count;
    return 0;
}

// Classify a standalone variable before interpolation flattens it into text.
// Tokenize only when a candidate reference occurs. The marker stays inside
// this scratch buffer and can never become a command or user data.
enum dihos_argument_kind dihos_shell_argument_kind(const char *prefix, uint32_t length)
{
    char line[DIHOS_SHELL_LINE_CAP + 2];
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0;
    if (length > DIHOS_SHELL_LINE_CAP) return DIHOS_ARG_TEXT;
    memcpy(line, prefix, length);
    line[length] = '$';
    line[length + 1] = 0;
    if (dihos_tokenize(line, tokens, &count) || count < 3) return DIHOS_ARG_TEXT;
    unsigned first = count;
    while (first && tokens[first - 1].type == DIHOS_TOK_WORD) --first;
    if (first < count && !tokens[first].literal && tokens[first].text[0] == '^') ++first;
    if (count - first < 3) return DIHOS_ARG_TEXT;
    const char *group = tokens[first].text, *action = tokens[first + 1].text;
    const dihos_token *last = tokens + count - 1;
    if (last->literal) return DIHOS_ARG_TEXT;
    if (!strcmp(group, "rows") && !strcmp(action, "join") && !strcmp(last->text, "table=$"))
        return DIHOS_ARG_TABLE;
    if (strcmp(last->text, "$")) return DIHOS_ARG_TEXT;
    unsigned position = 0;
    for (unsigned i = first + 2; i + 1 < count; ++i)
        if (tokens[i].literal || !strchr(tokens[i].text, '=')) ++position;
    if (!strcmp(group, "lists"))
    {
        if (!position && strcmp(action, "collect")) return DIHOS_ARG_LIST;
        if (position == 1 && (!strcmp(action, "append") || !strcmp(action, "insert"))) return DIHOS_ARG_ITEM;
    }
    if (!strcmp(group, "string") && !strcmp(action, "join") && !position) return DIHOS_ARG_LIST;
    if (!strcmp(group, "dict") && (!position || (position == 1 && !strcmp(action, "merge"))))
        return DIHOS_ARG_DICT;
    if (!strcmp(group, "tables") && !position &&
        (!strcmp(action, "show") || !strcmp(action, "schema") || !strcmp(action, "drop")))
        return DIHOS_ARG_TABLE;
    return DIHOS_ARG_TEXT;
}

int dihos_shell_parse_words(char *line, const char **words, uint32_t cap)
{
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0u;
    if (dihos_tokenize(line, tokens, &count) != 0 || count > cap)
        return -1;
    for (uint32_t i = 0u; i < count; ++i)
    {
        if (tokens[i].type != DIHOS_TOK_WORD)
            return -1;
        words[i] = tokens[i].text;
    }
    return (int)count;
}

int dihos_shell_is_echo_line(char *line)
{
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0u;
    if (dihos_tokenize(line, tokens, &count) != 0 || count < 2u)
        return 0;
    for (uint32_t i = 0u; i < count; ++i)
        if (tokens[i].type != DIHOS_TOK_WORD)
            return 0;
    return strcmp(tokens[0].text, "system") == 0 && strcmp(tokens[1].text, "echo") == 0;
}

static int dihos_is_pipe(uint8_t type)
{
    return type == DIHOS_TOK_PIPE || type == DIHOS_TOK_MERGE;
}

static int dihos_parse_pipeline(const dihos_token *tokens, uint32_t start, uint32_t end,
                                uint32_t *cmd_starts, uint32_t *cmd_ends, uint32_t *out_count)
{
    uint32_t stage_count = 0;
    uint32_t i = start;
    uint32_t cmd_start = start;

    if (start >= end)
        return -1;

    while (i < end)
    {
        if (dihos_is_pipe(tokens[i].type))
        {
            if (i == cmd_start || stage_count >= DIHOS_SHELL_PIPELINE_MAX)
                return -1;

            cmd_starts[stage_count] = cmd_start;
            cmd_ends[stage_count] = i;
            ++stage_count;
            cmd_start = i + 1u;
        }
        else if (tokens[i].type != DIHOS_TOK_WORD)
        {
            return -1;
        }

        ++i;
    }

    if (cmd_start >= end || stage_count >= DIHOS_SHELL_PIPELINE_MAX)
        return -1;

    cmd_starts[stage_count] = cmd_start;
    cmd_ends[stage_count] = end;
    ++stage_count;
    *out_count = stage_count;
    return 0;
}

static dihos_row_set *dihos_rows_allocate(void);
static void dihos_rows_free(dihos_row_set *rows);
static int dihos_load_rows(dihos_row_set *rows, const char *path);

static int dihos_run_stage(const dihos_shell_command *command, dihos_shell_stage *stage)
{
    dihos_shell_stage *previous = G_table_capture;
    G_table_capture = stage->replay_out ? stage : 0;
    const int rc = stage->replayed && command->handler != dihos_cmd_tables
        ? dihos_transform_replay(stage) : command->handler(stage);
    G_table_capture = previous;
    if (!rc && stage->table_overflow)
    {
        terminal_error("table exceeds the pipeline limit");
        return -1;
    }
    return rc;
}

static int dihos_execute_stage(dihos_token *tokens, uint32_t start, uint32_t end,
                               const char *stdin_text, uint32_t stdin_len, uint8_t stdin_present,
                               uint8_t capture_only,
                               dihos_row_set *rows, const dihos_replay_buffer *replayed,
                               dihos_replay_buffer *replay_out, uint8_t *text_result, dihos_script_var *typed_result)
{
    dihos_shell_stage stage;
    char name[128];
    const dihos_shell_command *command = 0;
    uint32_t i = 0;
    int rc = 0;

    if (start >= end || tokens[start].type != DIHOS_TOK_WORD)
        return -1;

    const uint32_t command_words = dihos_single_word_command(tokens[start].text) ||
        (end == start + 1 && dihos_prompt_kind(tokens[start].text)) ? 1u : 2u;
    if (command_words == 1u)
        dihos_copy_trunc(name, sizeof(name), tokens[start].text);
    else if (start + 1u >= end || tokens[start + 1u].type != DIHOS_TOK_WORD ||
        !dihos_command_name(tokens[start].text, tokens[start + 1u].text, name))
    {
        dihos_error3("expected a command group and action. See system help. Input: ", tokens[start].text, 0);
        return -1;
    }

    memset(&stage, 0, sizeof(stage));
    stage.session = dihos_current_shell();
    stage.rows = rows;
    stage.replayed = replayed;
    stage.replay_out = replay_out;
    stage.typed_result = typed_result;
    stage.name = name;
    stage.stdin_text = stdin_text ? stdin_text : "";
    stage.stdin_len = stdin_present ? stdin_len : 0u;
    stage.capture_only = capture_only ? 1u : 0u;
    stage.has_stdin = stdin_present ? 1u : 0u;

    for (i = start + command_words; i < end; ++i)
    {
        char *word = tokens[i].text;
        char *eq = 0;
        int flag_rc = 0;

        if (tokens[i].type != DIHOS_TOK_WORD || !word)
            return -1;

        if (tokens[i].literal || !strncmp(name, "math ", 5u))
        {
            if (dihos_stage_add_positional(&stage, word)) return -1;
            continue;
        }

        if (!strcmp(name, "system run"))
        {
            static const char *const launch_options[] = {
                "background=", "out=", "window=", "terminal=", "hidden=", "no_window=", "stdin="
            };
            int option = 0;
            if (stage.positional_count)
                for (uint32_t j = 0; j < sizeof(launch_options) / sizeof(*launch_options); ++j)
                    if (dihos_starts_with(word, launch_options[j])) { option = 1; break; }
            if (!option)
            {
                if (dihos_stage_add_positional(&stage, word)) return -1;
                continue;
            }
        }

        flag_rc = dihos_parse_shell_flag(&stage, word);
        if (flag_rc < 0)
            return -1;
        if (flag_rc > 0)
            continue;

        eq = strchr(word, '=');
        if (eq && eq != word)
        {
            if (stage.named_count >= DIHOS_SHELL_ARG_MAX)
                return -1;
            *eq = 0;
            if (dihos_stage_add_named(&stage, word, eq + 1u) != 0)
                return -1;
        }
        else
        {
            if (dihos_stage_add_positional(&stage, word) != 0)
                return -1;
        }
    }

    command = dihos_find_command(stage.name);
    if (!command)
    {
        if (dihos_shell_fallback_available(stage.name, 0, 0))
            command = &G_fallback_command;
        else
        {
            dihos_error3("unknown DihOS command. Try system help ", tokens[start].text, 0);
            return -1;
        }
    }

    if (stage.has_stdin && !command->accepts_stdin)
    {
        dihos_error3("command does not accept piped stdin ", command->name, 0);
        return -1;
    }

    if (capture_only)
    {
        rc = dihos_run_stage(command, &stage);
        *text_result = stage.text_result;
        return rc;
    }
    dihos_terminal_capture_begin_raw(0u, dihos_external_terminal_sink, dihos_current_shell());
    if (G_shell_trace)
    {
        terminal_print_inline("trace: ");
        terminal_print_inline(stage.name);
        terminal_print_inline(command == &G_fallback_command ? " -> shell script\n" : " -> builtin\n");
    }
    rc = dihos_run_stage(command, &stage);
    if (G_shell_trace)
    {
        terminal_print_inline("trace: status ");
        if (rc < 0)
            terminal_print_inline("-");
        dihos_print_dec_value(rc < 0 ? (uint64_t)(-rc) : (uint64_t)rc);
        terminal_print_inline("\n");
    }
    dihos_terminal_capture_end_raw();
    return rc;
}

static int dihos_row_stage(const dihos_token *tokens, uint32_t start)
{
    return strcmp(tokens[start].text, "rows") == 0;
}

static int dihos_replay_plain(const dihos_replay_buffer *records, char *output, uint32_t cap,
                               uint32_t *length, int allow_tables);
static int dihos_redirect_output(const char *path, int append, int override, const char *text, uint32_t length);

static int dihos_try_stream_pipeline(dihos_token *tokens, const uint32_t *starts, const uint32_t *ends,
                                     uint32_t stages, const char *redirect, int append, int override, const char *target, int *result);

static int dihos_replay_starts_table(const dihos_replay_buffer *input)
{
    dihos_replay_header header;
    if (!input || input->length < sizeof(header)) return 0;
    memcpy(&header, input->data, sizeof(header));
    return header.kind == DIHOS_REPLAY_HEADER;
}

// Preserve the schema only when the consumer can use it. Text reductions
// such as "text match | text count" still receive a plain list of names.
static int dihos_match_table_chain(const dihos_token *tokens, const uint32_t *starts,
                                   const uint32_t *ends, unsigned stages, unsigned first)
{
    for (unsigned i = first; i < stages; ++i)
    {
        unsigned start = starts[i];
        if (ends[i] - start < 2) return 0;
        if (!strcmp(tokens[start].text, "rows") || !strcmp(tokens[start].text, "tables")) return 1;
        if (strcmp(tokens[start].text, "text") || strcmp(tokens[start + 1].text, "match")) return 0;
    }
    return 1;
}

static int dihos_execute_pipeline(dihos_token *tokens, uint32_t *cmd_starts,
                                  uint32_t *cmd_ends, uint32_t stage_count, uint32_t selector,
                                  const char *redirect, int append, int override, const char *target)
{
    const char *stdin_text = 0;
    uint32_t stdin_len = 0;
    uint8_t stdin_present = selector != 0u;
    dihos_row_set *rows = 0;
    dihos_replay_buffer records[2] = {{0}};
    dihos_replay_buffer *input = 0;
    const uint32_t record_pages = DIHOS_SHELL_CAPTURE_CAP / 4096u;
    int merged_status = 0, has_merge = 0;
    for (unsigned i = 0; i + 1 < stage_count; ++i)
        if (tokens[cmd_ends[i]].type == DIHOS_TOK_MERGE) has_merge = 1;
    int structured = !has_merge && !selector && stage_count > 1u && cmd_ends[0] - cmd_starts[0] >= 2u &&
                     strcmp(tokens[cmd_starts[0]].text, "files") == 0 &&
                     strcmp(tokens[cmd_starts[0] + 1u].text, "list") == 0 &&
                     dihos_row_stage(tokens, cmd_starts[1]);
    int rc = -1;
    if (!has_merge && !selector && dihos_try_stream_pipeline(tokens, cmd_starts, cmd_ends, stage_count, redirect, append, override, target, &rc))
        return rc;
    if (selector)
    {
        if (!G_shell.io.replay || !G_shell.terminal_command)
        {
            terminal_error("output references need an interactive terminal");
            goto cleanup;
        }
        records[0].data = (char *)pmem_alloc_pages(record_pages);
        records[0].capacity = DIHOS_SHELL_CAPTURE_CAP;
        if (!records[0].data) goto no_memory;
        if (G_shell.io.replay(selector, &records[0], G_shell.io.user))
        {
            terminal_error("referenced output is missing or too large");
            goto cleanup;
        }
        input = &records[0];
    }
    if (structured)
    {
        rows = dihos_rows_allocate();
        if (!rows) goto no_memory;
    }

    for (uint32_t i = 0; i < stage_count; ++i)
    {
        const uint32_t start = cmd_starts[i];
        const char *group = tokens[start].text;
        const char *action = cmd_ends[i] - start >= 2u ? tokens[start + 1u].text : "";
        const int collects = !strcmp(group, "tables") && !strcmp(action, "collect");
        const int finding = !strcmp(group, "files") && !strcmp(action, "find");
        int shows_table = !strcmp(group, "tables") && (!strcmp(action, "show") || !strcmp(action, "schema"));
        if (!strcmp(group, "archive") && (!strcmp(action, "list") || !strcmp(action, "inspect") ||
                                          !strcmp(action, "extract"))) shows_table = 1;
        if (!strcmp(group, "files") && !strcmp(action, "copy-to"))
        {
            shows_table = 1;
            for (unsigned arg = start + 2; arg < cmd_ends[i]; ++arg)
                if (!tokens[arg].literal && !strncmp(tokens[arg].text, "apply=", 6) &&
                    dihos_is_yes(tokens[arg].text + 6)) shows_table = 0;
        }
        if (finding)
            for (unsigned arg = start + 2; arg < cmd_ends[i]; ++arg)
                if (!tokens[arg].literal && !strcmp(tokens[arg].text, "view=table")) shows_table = 1;
        if (structured && i && !dihos_row_stage(tokens, start) && !collects)
        {
            terminal_error("use rows names, rows csv or rows json before passing a table to a text command");
            rc = -1;
            goto cleanup;
        }
        const int converts = dihos_row_stage(tokens, start) &&
                             (!strcmp(action, "names") || !strcmp(action, "csv") || !strcmp(action, "json") ||
                              !strcmp(action, "values"));
        const int selects = dihos_row_stage(tokens, start) &&
                            (!strcmp(action, "select") || !strcmp(action, "group") || !strcmp(action, "aggregate") ||
                             !strcmp(action, "compute") || !strcmp(action, "schema") || !strcmp(action, "transpose") ||
                             !strcmp(action, "rename") || !strcmp(action, "join") ||
                             !strcmp(action, "distinct") || !strcmp(action, "filter") ||
                             (input && (!strcmp(action, "sort") || !strcmp(action, "take"))));
        const int matches = strcmp(group, "text") == 0 && strcmp(action, "match") == 0;
        const int pages = strcmp(group, "text") == 0 && strcmp(action, "page") == 0;
        const int next = i + 1u < stage_count;
        const int capture_only = next || redirect || target;
        const int listing = !strcmp(group, "files") && !strcmp(action, "list");
        int plain_listing = 0;
        if (listing)
            for (unsigned arg = start + 2; arg < cmd_ends[i]; ++arg)
                if (!tokens[arg].literal && !strcmp(tokens[arg].text, "view=plain")) plain_listing = 1;
        const int table_listing = listing && !plain_listing;
        const int save_table = target && !next && (shows_table || (!converts && dihos_row_stage(tokens, start)) ||
            table_listing || (matches && dihos_replay_starts_table(input)));
        dihos_replay_buffer *out = 0;
        char *capture_dst = capture_only ? G_shell.pipe_buffers[i & 1u] : 0;

        if (input && !converts && !selects && !matches && !collects)
        {
            char *plain = G_shell.pipe_buffers[(i & 1u) ^ 1u];
            if (dihos_replay_plain(input, plain, DIHOS_SHELL_CAPTURE_CAP, &stdin_len, pages))
            {
                terminal_error("use rows names, rows csv or rows json to convert table input to text");
                rc = -1;
                goto cleanup;
            }
            stdin_text = plain;
            input = 0;
        }

        const uint32_t next_start = next ? cmd_starts[i + 1u] : 0u;
        const int next_collects = next && cmd_ends[i + 1u] - next_start >= 2u &&
            !strcmp(tokens[next_start].text, "tables") && !strcmp(tokens[next_start + 1u].text, "collect");
        const int filter_table = target && table_listing && next && !structured &&
            dihos_match_table_chain(tokens, cmd_starts, cmd_ends, stage_count, i + 1);
        if (save_table || filter_table || (next && (shows_table || (input && (matches || selects)) ||
                     (structured && selects) || (next_collects && !converts))))
        {
            out = input == &records[0] ? &records[1] : &records[0];
            if (!out->data)
            {
                out->data = (char *)pmem_alloc_pages(record_pages);
                out->capacity = DIHOS_SHELL_CAPTURE_CAP;
                if (!out->data) goto no_memory;
            }
            out->length = 0;
        }
        // The last stage may need its own workspace (for example a join index).
        // Release any previous replay that is no longer an input or output.
        if (!next)
            for (unsigned r = 0; r < 2; ++r)
                if (records[r].data && &records[r] != input && &records[r] != out)
                {
                    pmem_free_pages(records[r].data, record_pages);
                    records[r] = (dihos_replay_buffer){0};
                }
        // Capture the whole stage, including errors during argument checking.
        int merge = next && tokens[cmd_ends[i]].type == DIHOS_TOK_MERGE;
        if (merge && out)
        {
            terminal_error("use rows csv, rows json or rows names before merging diagnostics with a table");
            rc = -1;
            goto cleanup;
        }
        dihos_capture_buffer capture = {.dst = capture_dst, .cap = DIHOS_SHELL_CAPTURE_CAP};
        uint8_t previous_merge = G_shell.merge_diagnostics;
        if (capture_only)
        {
            capture_dst[0] = 0;
            G_shell.merge_diagnostics = merge;
            terminal_capture_begin(0u, dihos_capture_sink, &capture);
        }
        dihos_script_var typed;
        typed.kind = 0;
        uint8_t text_result = 0;
        rc = dihos_execute_stage(tokens, start, cmd_ends[i], stdin_text, stdin_len, stdin_present,
                                 (uint8_t)capture_only, structured ? rows : 0, input, out, &text_result,
                                 target && !next ? &typed : 0);
        if (capture_only)
        {
            terminal_capture_end();
            G_shell.merge_diagnostics = previous_merge;
        }
        if (capture.truncated)
        {
            terminal_error("DIHOS pipe buffer overflow");
            rc = -1;
            goto cleanup;
        }
        if (rc && merge && capture.len)
        {
            if (!merged_status) merged_status = rc;
        }
        else if (rc)
        {
            if (capture.len)
            {
                terminal_print_inline(capture_dst);
                if (capture_dst[capture.len - 1] != '\n') terminal_print_inline("\n");
            }
            goto cleanup;
        }
        // A merge lets the consumer inspect a failure, but the pipeline
        // still failed. Never publish a partial capture or redirected file.
        if (!next && merged_status) { rc = merged_status; goto cleanup; }
        if (out && next_collects && capture_dst[0])
        {
            terminal_error("table collection needs table output without extra text");
            rc = -1;
            goto cleanup;
        }
        if (target && !next)
        {
            if (save_table)
            {
                // Only the output is needed while copying the result into session storage.
                if (input && input != out)
                {
                    pmem_free_pages(input->data, record_pages);
                    input->data = 0;
                }
                if (rows) { dihos_rows_free(rows); rows = 0; }
                if (!*target)
                {
                    terminal_error("Use -> name for a table or convert it with rows names, rows csv or rows json.");
                    rc = -1;
                    goto cleanup;
                }
                if (!dihos_script_table_target(G_shell.script_runner, target))
                {
                    terminal_error("Choose an unused variable name for the table.");
                    rc = -1;
                    goto cleanup;
                }
                dihos_shell_stage store = {0};
                store.session = dihos_current_shell();
                store.name = "tables collect";
                store.replayed = out;
                store.positional[0] = target;
                store.positional_count = 1;
                rc = dihos_cmd_tables(&store);
            }
            else
            {
                int shape = DIHOS_CAPTURE_STRING;
                if ((!strcmp(group, "math") && !text_result && strcmp(action, "summary")) ||
                    (!strcmp(group, "text") && !strcmp(action, "count"))) shape = DIHOS_CAPTURE_NUMBER;
                else if (finding || plain_listing || !strcmp(group, "text") || (!strcmp(group, "rows") && strcmp(action, "csv") && strcmp(action, "json")))
                    shape = DIHOS_CAPTURE_LINES;
                rc = typed.kind ? dihos_script_capture_value(G_shell.script_runner, target, &typed) :
                                  dihos_script_capture(G_shell.script_runner, target, capture_dst, shape);
                if (rc) terminal_error("Cannot capture result. Check the target, type and value size.");
            }
            goto cleanup;
        }
        input = out;
        if (converts || selects || collects || out) structured = 0;
        if (capture_only)
        {
            stdin_text = capture_dst;
            stdin_len = (uint32_t)strlen(capture_dst);
            stdin_present = 1u;
        }
    }
    if (redirect)
        rc = dihos_redirect_output(redirect, append, override, stdin_text, stdin_len);
    goto cleanup;
no_memory:
    terminal_error("could not allocate pipeline input");
    rc = -1;
cleanup:
    if (rows) dihos_rows_free(rows);
    for (uint32_t i = 0; i < 2u; ++i)
        if (records[i].data) pmem_free_pages(records[i].data, record_pages);
    return rc;
}

static int dihos_execute_tokens(dihos_token *tokens, uint32_t count, int substitute)
{
    uint8_t gate_op = DIHOS_TOK_SEMI;
    uint32_t index = 0;
    int last_status = 0;

    while (index < count)
    {
        uint32_t cmd_starts[DIHOS_SHELL_PIPELINE_MAX];
        uint32_t cmd_ends[DIHOS_SHELL_PIPELINE_MAX];
        uint32_t stage_count = 0;
        uint32_t range_end = index;
        uint8_t next_gate = 0u;
        int should_run = 1;

        while (range_end < count &&
               tokens[range_end].type != DIHOS_TOK_AND &&
               tokens[range_end].type != DIHOS_TOK_OR &&
               tokens[range_end].type != DIHOS_TOK_SEMI)
        {
            ++range_end;
        }

        uint32_t selector = 0u, first = index, last = range_end;
        const char *redirect = 0, *errors = 0, *target = substitute ? "" : 0;
        int append = 0, override = 0, error_append = 0, error_override = 0;
        // Parse trailing destinations in either order. An override belongs
        // only to the immediately preceding file, never to the other sink.
        while (last >= first + 2)
        {
            unsigned end = last;
            int unsafe = 0;
            if (end >= first + 3 && tokens[end - 1].type == DIHOS_TOK_WORD &&
                !tokens[end - 1].literal && !strncmp(tokens[end - 1].text, "unsafe=", 7) &&
                tokens[end - 2].type == DIHOS_TOK_WORD)
            {
                unsafe = dihos_is_yes(tokens[end - 1].text + 7);
                --end;
            }
            if (tokens[end - 1].type != DIHOS_TOK_WORD) break;
            int op = tokens[end - 2].type;
            const char *path = tokens[end - 1].text;
            if (op == DIHOS_TOK_CAPTURE && end == last)
            {
                if (!G_shell.script_runner || target)
                {
                    terminal_error("Capture requires a SAC session and one target.");
                    return -1;
                }
                target = path;
            }
            else if (op == DIHOS_TOK_OUT || op == DIHOS_TOK_APPEND)
            {
                if (redirect) { terminal_error("duplicate output redirection"); return -1; }
                redirect = path;
                append = op == DIHOS_TOK_APPEND;
                override = unsafe;
            }
            else if (op == DIHOS_TOK_ERR || op == DIHOS_TOK_ERR_APPEND)
            {
                if (errors) { terminal_error("duplicate error redirection"); return -1; }
                errors = path;
                error_append = op == DIHOS_TOK_ERR_APPEND;
                error_override = unsafe;
            }
            else break;
            last = end - 2;
        }
        if (first < last && tokens[first].type == DIHOS_TOK_REPLAY)
        {
            const char *word = tokens[first++].text + 1;
            if (*word == '^') selector = DIHOS_REPLAY_ALL;
            else if (!*word) selector = 1u;
            else if (dihos_parse_u32(word, &selector) || !selector || selector == DIHOS_REPLAY_ALL)
            {
                terminal_error("invalid output reference");
                return -1;
            }
        }
        // Normalise a first-stage input redirection into files read PATH | ...
        // Keep later command ranges intact for &&, || and semicolon handling.
        dihos_token normalized[DIHOS_SHELL_TOKEN_MAX + 2];
        dihos_token *pipeline = tokens;
        for (uint32_t at = first; at < last && !dihos_is_pipe(tokens[at].type); ++at)
        {
            if (tokens[at].type != DIHOS_TOK_IN) continue;
            if (selector || at == first || at + 1 >= last || tokens[at+1].type != DIHOS_TOK_WORD ||
                (at + 2 != last && !dihos_is_pipe(tokens[at+2].type)))
            {
                terminal_error("Place < PATH at the end of the first command.");
                return -1;
            }
            normalized[0] = (dihos_token){DIHOS_TOK_WORD, "files", 0};
            normalized[1] = (dihos_token){DIHOS_TOK_WORD, "read", 0};
            normalized[2] = tokens[at + 1];
            normalized[3] = (dihos_token){DIHOS_TOK_PIPE, 0, 0};
            memcpy(normalized + 4, tokens + first, (at - first) * sizeof(*tokens));
            memcpy(normalized + 4 + at - first, tokens + at + 2, (last - at - 2) * sizeof(*tokens));
            pipeline = normalized;
            last = last - first + 2;
            first = 0;
            break;
        }
        if ((target && redirect) || first == last || dihos_parse_pipeline(pipeline, first, last,
                                                  cmd_starts, cmd_ends, &stage_count) != 0)
        {
            terminal_error("DIHOS syntax error");
            return -1;
        }

        if (gate_op == DIHOS_TOK_AND && last_status != 0)
            should_run = 0;
        else if (gate_op == DIHOS_TOK_OR && last_status == 0)
            should_run = 0;

        if (should_run)
        {
            struct dihos_diagnostic_log *previous = G_shell.diagnostics, *log = 0;
            if (errors)
            {
                unsigned start = cmd_starts[0];
                const char *input = cmd_ends[0] >= start + 3 && !strcmp(pipeline[start].text, "files") &&
                                    !strcmp(pipeline[start + 1].text, "read") ? pipeline[start + 2].text : 0;
                log = dihos_diagnostic_open(errors, error_append, error_override, redirect, input);
                if (log) G_shell.diagnostics = log;
            }
            last_status = errors && !log ? -1 :
                dihos_execute_pipeline(pipeline, cmd_starts, cmd_ends, stage_count, selector, redirect, append, override, target);
            G_shell.diagnostics = previous;
            if (log && dihos_diagnostic_close(log)) last_status = -1;
        }

        if (range_end >= count)
            break;

        next_gate = tokens[range_end].type;
        if (G_shell.script_runner && last_status && next_gate == DIHOS_TOK_SEMI)
            return last_status;
        index = range_end + 1u;
        gate_op = next_gate;

        if (index >= count)
        {
            terminal_error("DIHOS syntax error");
            return -1;
        }
    }

    return last_status;
}

static int dihos_resolve_path_or_cwd(const char *input, char *friendly, char *raw)
{
    if (dihos_resolve_raw_path(input ? input : G_shell.cwd, friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }

    return 0;
}

static int dihos_is_console_runtime_token(const char *text)
{
    return text && strcmp(text, "%console%") == 0;
}

static const char *dihos_current_console_text(void)
{
    if (dihos_shell_session_console_text(dihos_current_shell(), G_console_scratch,
                                         sizeof(G_console_scratch)) != 0)
        G_console_scratch[0] = 0;
    return G_console_scratch;
}

static int dihos_join_positionals(const dihos_shell_stage *stage, uint32_t start, char *out, uint32_t cap)
{
    uint32_t i = 0;
    uint32_t len = 0;

    if (!out || cap == 0u)
        return -1;

    out[0] = 0;

    for (i = start; i < stage->positional_count; ++i)
    {
        const char *piece = stage->positional[i];
        uint32_t piece_len = 0;

        if (!piece)
            continue;
        if (dihos_is_console_runtime_token(piece))
            piece = dihos_current_console_text();

        piece_len = (uint32_t)strlen(piece);
        if (len + piece_len + 2u >= cap)
            return -1;

        if (len > 0u)
            out[len++] = ' ';

        memcpy(out + len, piece, piece_len);
        len += piece_len;
        out[len] = 0;
    }

    return 0;
}

static int dihos_remove_path_recursive(const char *raw_path)
{
    KDir dir;
    kdirent ent;
    char child[DIHOS_SHELL_PATH_CAP];

    if (!raw_path || strcmp(raw_path, "0:/") == 0)
        return -1;

    if (kdir_open(&dir, raw_path) != 0)
        return kfile_unlink(raw_path);

    while (kdir_next(&dir, &ent) > 0)
    {
        if (dihos_join_raw_path(raw_path, ent.name, child, sizeof(child)) != 0)
        {
            kdir_close(&dir);
            return -1;
        }

        if (ent.is_dir)
        {
            if (dihos_remove_path_recursive(child) != 0)
            {
                kdir_close(&dir);
                return -1;
            }
        }
        else if (kfile_unlink(child) != 0)
        {
            kdir_close(&dir);
            return -1;
        }
    }

    kdir_close(&dir);
    return kfile_unlink(raw_path);
}

static int dihos_require_stdin(const dihos_shell_stage *stage, const char *label)
{
    if (stage && stage->has_stdin)
        return 0;

    if (label)
        terminal_error(label);
    else
        terminal_error("command requires stdin");
    return -1;
}

static void dihos_help_table(const char *label, const char *const entries[][2], uint32_t count)
{
    const dihos_table_column columns[] = {{label, 24u, 0u}, {"Description", 0u, 0u}};
    dihos_table_row(columns, 2u, 0);
    for (uint32_t i = 0u; i < count; ++i)
        dihos_table_row(columns, 2u, entries[i]);
}

static dihos_shell_session *dihos_shell_enter(dihos_shell_session *session);
static void dihos_shell_leave(dihos_shell_session *previous);

void dihos_shell_sac_help(dihos_shell_session *session)
{
    static const char *const entries[][2] = {
        {"let name = expression", "Quote strings. Use bare names in code and $name in commands."},
        {"const rate: int = 2", "Declare a constant. Types include int, float, bool, string, list and dict."},
        {"total += rate", "Update a binding. Interpolate with ${total * 2} in a command."},
        {"export name / unexport name", "Pass or stop passing a global value to new SAC files."},
        {"shell inventory", "Open a local prompt. Close its declaration with end."},
        {"command add(name, n: int)", "Declare inside shell. Use help, quit or Ctrl+D at the prompt."},
        {"async scale(7) -> work", "Start a function task in this run. Up to two tasks."},
        {"await work -> result", "Collect a task result or use await all(a, b) -> results."},
        {"fn scale(x, k = 2)", "Return an expression. Call with scale(7) or scale 7 -> result."},
        {"try / catch reason", "Handle a failure. Unhandled failures stop scripts."},
        {"unset name", "Remove one variable."},
        {"sac vars / sac clear", "List or clear this terminal's variables."},
        {"Ctrl+Enter", "Open or run the inline multiline editor."},
        {"Enter / Escape", "Add a line or collapse the editor with the draft saved."},
        {"if / for / while / fn", "Write blocks in the editor. Close each block with end."},
        {"system run <path>", "Run a saved SAC script or SACX app."},
        {"Ctrl+C", "Stop a running script."}
    };
    dihos_shell_session *previous = dihos_shell_enter(session);
    dihos_help_table("Command or key", entries, sizeof(entries) / sizeof(entries[0]));
    dihos_shell_leave(previous);
}

static int dihos_cmd_sys_help(dihos_shell_stage *stage)
{
    static const char *const overview[][2] = {
        {"files", "Browse, inspect, edit, and manage files."},
        {"archive", "Open the archive prompt or manage tar and gzip tar files."},
        {"text", "Read and process text streams."},
        {"string", "Transform one string, split fields or join items."},
        {"dict", "Read and combine SAC dictionaries."},
        {"stream", "Transform typed SAC values, file lines and generated sequences."},
        {"math", "Evaluate expressions, analyse values, or enter the calculator."},
        {"rows", "Filter, sort, and export tables."},
        {"lists", "Collect, edit and reorder SAC lists."},
        {"tables", "Save and reuse tables in this session."},
        {"network", "Inspect Ethernet and fetch content."},
        {"wifi", "Scan and connect to wireless networks."},
        {"hardware", "Inspect devices and firmware."},
        {"vm", "Inspect the virtual machine."},
        {"process", "Run and inspect user processes."},
        {"system", "Use shell, launch, and system tools."},
        {"terminal", "Configure history, startup profile, prompt and search path."},
        {"dite", "Edit a text file."},
        {"data", "Work with directory rows in a subshell."},
        {"jobs", "Manage background scripts and copies."},
        {"sac", "Manage programming help and session variables."},
        {"syntax", "Command notation and operators."},
        {"developer", "Diagnostics and test fixtures."}
    };
    static const char *const syntax[][2] = {
        {"\"text with spaces\"", "Keep a value together. Backslash escapes the next character."},
        {"key=value", "Set a named option."},
        {"< path", "Read the first command's input from a file."},
        {"$name", "Read a value. Collection commands accept $list, $dict or $table."},
        {"-> name", "Capture a result in SAC. Leave the destination name bare."},
        {"|", "Pass a result to the next command."},
        {"|&", "Include diagnostics in the next text stage. Failures keep their status."},
        {";", "Run the next command after the first finishes."},
        {"&& / ||", "Run the next command on success or failure."},
        {"^ / ^N", "Use the last result or the Nth most recent result."},
        {"^^", "Use retained output from this terminal."},
        {"> / >>", "Create or append a file. Put unsafe=yes after protected paths."},
        {"2> / 2>>", "Create or append a command log for errors and warnings."}
    };
    if (stage->positional_count == 0u)
    {
        dihos_help_table("Group or mode", overview, sizeof(overview) / sizeof(overview[0]));
        return 0;
    }
    if (stage->positional_count > 2u)
        return -1;

    const char *group = stage->positional[0];
    if (stage->positional_count == 1u && strcmp(group, "syntax") == 0)
    {
        dihos_help_table("Notation", syntax, sizeof(syntax) / sizeof(syntax[0]));
        return 0;
    }
    if (stage->positional_count == 2u || dihos_single_word_command(group))
    {
        char name[128];
        if (stage->positional_count == 2u)
        {
            if (!dihos_command_name(group, stage->positional[1], name))
                return -1;
        }
        else
            dihos_copy_trunc(name, sizeof(name), group);
        const dihos_shell_command *command = dihos_find_command(name);
        if (command)
        {
            static const struct {const char *name, *arguments;} details[] = {
                {"archive create", "Use .tar.gz or .tgz for gzip. Directories include their contents. Limit 256 entries, 16 path levels and 32 MiB expanded for gzip."},
                {"archive extract", "The folder must exist. Preview first, then add apply=yes. Existing top-level paths are never merged or replaced. Completed files remain after an I/O failure."},
                {"archive inspect", "Validates header checksums, names, sizes and end markers. Gzip also checks the payload CRC."},
                {"stream distinct", "The first matching value wins. Numbers and text are separate. Up to 4096 entries within 256 KiB."},
                {"stream batch", "N must be positive. Each batch including its type information must fit a 2 KiB list."},
                {"stream flatten", "Expand one list level. Empty lists emit nothing. Use another flatten for deeper nesting."},
                {"stream inspect", "Final stage. Returns count, numbers, strings, booleans, nulls, lists, dicts and tables."},
                {"string split", "delim is literal and can contain several characters. Empty fields are kept. Capture with -> NAME for a typed list."},
                {"string join", "Use $list or pipe lines into this command. Quote delimiters that contain spaces."},
                {"lists append", "A bare word adds text. Use $value to retain its type or expr= for a calculation. The original list stays unchanged."},
                {"lists insert", "Positions start at 1. Use $value for a typed item or expr= for a calculation. Capture the result with -> NAME."},
                {"lists sort", "All items must be numbers or all strings. Equal items keep their order. The original list stays unchanged."},
                {"dict merge", "Pass two dictionaries, e.g. $defaults $settings. Right-hand values replace matching keys. New keys are added at the end."},
                {"text field", "field starts at 1. delim defaults to comma. Use space for runs of spaces or tabs, tab for one tab, or quote an exact string. Missing fields are skipped."},
                {"text count", "mode defaults to lines. Use words for whitespace-separated words or chars for bytes."},
                {"text match", "match is literal text. ignore_case=yes folds case, invert=yes keeps nonmatching lines, and number=yes numbers matching text lines."},
                {"text sort", "Sorts text alphabetically. A following text unique removes duplicate lines."},
                {"text unique", "Removes adjacent repeats. Sort first to remove duplicates anywhere in the input."},
                {"text frequency", "Counts exact, nonempty lines in first-seen order. Extract a field first to count values in one column."},
                {"math eval", "Use parentheses, powers, pi, e, tau and nested functions. Trig defaults to radians."},
                {"rows compute", "Use lowercase row fields and SAC expressions. Results can be numbers, strings, booleans or null. Mark numeric CSV columns at import."},
                {"rows schema", "Types reflect observed non-null cells. Mixed means more than one type. Empty columns may have unknown type."},
                {"rows transpose", "The first column contains original labels. Each input row becomes row1, row2 and so on. Limit the input with rows take."},
                {"rows join", "Use right= for a different key name. Inner keeps matches. Left fills missing cells with null. Rename duplicate columns first."},
                {"rows rename", "Use -> NAME to save the result as a new table. The original stays unchanged."},
                {"rows filter", "eq, ne and contains compare exact text. lt, le, gt and ge compare numbers. Missing values are skipped."},
                {"rows distinct", "Omit by= to compare whole rows. Multiple keys use commas. Up to 4096 distinct keys."},
                {"rows group", "Group by up to seven columns. Keys retain their types. Use rows select to choose result columns."},
                {"rows aggregate", "Omit by= for a single summary. Use up to three keys. Nulls, empty fields and directory size placeholders are skipped."},
                {"tables import", "CSV uses numbers=qty,price. JSON preserves scalar types. Use columns=id,name to specify the schema for an empty array."},
                {"math convert", "Bases: binary octal decimal hex (2 8 10 16). Example: math convert FF from=hex to=decimal. Units by group: mm cm m km in ft yd mi / mg g kg oz lb / ms s min h day / m/s km/h mph / deg rad turn / C F K / ml l m3 / B kB MB GB KiB MiB GiB. Use math convert 32 from=F to=C."},
                {"math root", "math root -27 3 gives -3. Even roots require a nonnegative value."},
                {"math atan2", "math atan2 1 -1 unit=degrees gives 135."},
                {"math sin", "Angle in radians. Add unit=degrees to use degrees."},
                {"math cos", "Angle in radians. Add unit=degrees to use degrees."},
                {"math tan", "Angle in radians. Add unit=degrees to use degrees."},
                {"math sum", "Give signed numbers as arguments or pipe one per line. Blank input lines are ignored."},
                {"math average", "Give numbers as arguments or pipe one per line. The result is rounded to three decimal places."},
                {"math min", "Give signed numbers as arguments or pipe one per line."},
                {"math max", "Give signed numbers as arguments or pipe one per line."},
                {"math median", "Give numbers as arguments or pipe one per line. For an even count, average the middle two. Accepts up to 65536 numbers."},
                {"math variance", "Give numbers as arguments or pipe one per line. Uses the population formula, dividing by the count."},
                {"math stddev", "The square root of population variance, in the same units as the input."},
                {"math summary", "Give numbers as arguments or pipe one per line. Mean and spread are rounded to three decimal places."},
                {"files append", "newline=yes starts appended text on a fresh line when the file needs a separator. Existing line endings and appended text are preserved."},
                {"files find", "Match a name with * or ?. Use ** for zero or more folders in relative paths. max defaults to 6 and allows 0 to 16. view=table includes Type, Depth, Name and Path."},
                {"files copy-to", "One source path per line, up to 256 files. All names must be distinct. A failed write stops the batch and keeps completed copies."},
                {"files copy", "A destination ending in / must be an existing folder. replace=yes allows replacing a file. Relative paths start at files here."},
            };
            const char *entries[5][2] = {
                {"Usage", command->usage}, {"Description", command->summary},
                {"Accepts input", command->accepts_stdin ? "Yes" : "No"}
            };
            uint32_t count = 3u;
            for (uint32_t i = 0; i < sizeof(details) / sizeof(*details); ++i)
                if (!strcmp(command->name, details[i].name))
                {
                    entries[count][0] = "Arguments";
                    entries[count++][1] = details[i].arguments;
                    break;
                }
            if (command->example)
            {
                entries[count][0] = "Example";
                entries[count++][1] = command->example;
            }
            dihos_help_table("Field", entries, count);
            return 0;
        }

        char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
        if (dihos_shell_fallback_available(name, friendly, raw))
        {
            const char *entries[][2] = {
                {"Command", name}, {"Script", friendly}, {"Accepts input", "Yes"}
            };
            dihos_help_table("Field", entries, 3u);
            return 0;
        }
        terminal_error("no help for that command");
        return -1;
    }

    const int developer = strcmp(group, "developer") == 0;
    const uint32_t length = (uint32_t)strlen(group);
    const dihos_table_column columns[] = {{"Command", 24u, 0u}, {"Description", 0u, 0u}};
    int found = 0;
    for (uint32_t i = 0u; i < sizeof(G_commands) / sizeof(G_commands[0]); ++i)
    {
        const dihos_shell_command *command = &G_commands[i];
        const int dev = dihos_developer_command(command->name);
        if (developer ? !dev : dev ||
            strncmp(command->name, group, length) || command->name[length] != ' ')
            continue;
        const char *values[] = {command->name, command->summary};
        if (!found) dihos_table_row(columns, 2u, 0);
        found = 1;
        dihos_table_row(columns, 2u, values);
    }
    if (developer)
    {
        const char *values[] = {"test run", "Run the packaged shell checks."};
        if (!found) dihos_table_row(columns, 2u, 0);
        dihos_table_row(columns, 2u, values);
        found = 1;
    }
    if (!found) terminal_error("unknown command group");
    return found ? 0 : -1;
}

static int dihos_cmd_sys_clear(dihos_shell_stage *stage)
{
    (void)stage;

    if (stage->capture_only)
    {
        terminal_error("system clear cannot run inside a pipe");
        return -1;
    }

    terminal_clear_no_flush();
    return 0;
}

static int dihos_cmd_sys_flush(dihos_shell_stage *stage)
{
    (void)stage;

    terminal_success("Saved the terminal log.");
    terminal_flush_log();
    return 0;
}

static int dihos_echo_color(const char *value, uint32_t *rgb)
{
    *rgb = 0x1000000u;
    if (!value) return 0;
    if (strlen(value) != 6u) return -1;
    *rgb = 0u;
    for (uint32_t i = 0u; i < 6u; ++i)
    {
        const char c = dihos_lower_ascii(value[i]);
        if (c >= '0' && c <= '9') *rgb = (*rgb << 4) | (uint32_t)(c - '0');
        else if (c >= 'a' && c <= 'f') *rgb = (*rgb << 4) | (uint32_t)(10 + c - 'a');
        else return -1;
    }
    return 0;
}

static int dihos_cmd_sys_echo(dihos_shell_stage *stage)
{
    char joined[1024];
    uint32_t fg, bg;
    if (dihos_echo_color(dihos_stage_named(stage, "fg"), &fg) != 0 ||
        dihos_echo_color(dihos_stage_named(stage, "bg"), &bg) != 0)
    {
        terminal_error("echo colors need six hexadecimal digits");
        return -1;
    }
    const char *output = stage->has_stdin ? stage->stdin_text : "";
    if (stage->positional_count)
    {
        if (dihos_join_positionals(stage, 0u, joined, sizeof(joined)) != 0)
        {
            terminal_error("echo text is too long");
            return -1;
        }
        output = joined;
    }
    const uint32_t len = (uint32_t)strlen(output);
    if (!stage->capture_only && !G_shell.capture_sink && G_shell.io.colored &&
        (fg < 0x1000000u || bg < 0x1000000u))
        G_shell.io.colored(output, fg, bg, G_shell.io.user);
    else if (len && output[len - 1u] == '\n')
        terminal_print_inline(output);
    else if (len || !stage->has_stdin)
        terminal_print(output);
    return 0;
}

static int dihos_cmd_sys_about(dihos_shell_stage *stage)
{
    (void)stage;

    terminal_print("DIHOS shell v1");
    terminal_print("syntax: namespace:verb positional... key=value");
    terminal_print("features: prompt, cwd, history, &&, ||, ;, |");
    terminal_print("paths: / root, ./ current directory, ../ parent directory, 0:/ raw disk root");
    return 0;
}

static int dihos_cmd_sys_boot(dihos_shell_stage *stage)
{
    (void)stage;

    if (!k_bootinfo_ptr)
    {
        terminal_error("boot info is unavailable");
        return -1;
    }

    terminal_print_inline("\n");
    dihos_print_label_hex64("fb_base: ", k_bootinfo_ptr->fb.fb_base);
    terminal_print_inline("fb_size: ");
    dihos_print_dec_value(k_bootinfo_ptr->fb.fb_size);
    terminal_print_inline("\n");
    terminal_print_inline("fb_dims: ");
    dihos_print_dec_value(k_bootinfo_ptr->fb.width);
    terminal_print_inline(" x ");
    dihos_print_dec_value(k_bootinfo_ptr->fb.height);
    terminal_print_inline("\n");
    dihos_print_label_hex64("acpi_rsdp: ", k_bootinfo_ptr->acpi_rsdp);
    dihos_print_label_hex64("xhci_mmio: ", k_bootinfo_ptr->xhci_mmio_base);
    terminal_print_inline("xhci_count: ");
    dihos_print_dec_value(k_bootinfo_ptr->xhci_mmio_count);
    terminal_print_inline("\n");
    {
        uint32_t count = k_bootinfo_ptr->xhci_mmio_count;
        if (count > BOOTINFO_XHCI_MMIO_MAX)
            count = BOOTINFO_XHCI_MMIO_MAX;
        for (uint32_t i = 0; i < count; ++i)
        {
            dihos_print_label_hex64("xhci_base: ", k_bootinfo_ptr->xhci_mmio_bases[i]);
            terminal_print_inline("xhci_source: ");
            terminal_print_inline(xhci_source_name(k_bootinfo_ptr->xhci_mmio_sources[i]));
            terminal_print_inline("\n");
        }
    }
    dihos_print_label_hex64("tlmm_mmio: ", k_bootinfo_ptr->tlmm_mmio_base);
    dihos_print_label_hex64("kernel_base: ", k_bootinfo_ptr->kernel_base_phys);
    dihos_print_label_hex64("sacx_exec_pool: ", k_bootinfo_ptr->sacx_exec_pool_base_phys);
    dihos_print_label_hex64("sacx_exec_size: ", k_bootinfo_ptr->sacx_exec_pool_size_bytes);
    return 0;
}

static int dihos_cmd_terminal_setting(dihos_shell_stage *stage)
{
    dihos_terminal_settings *prefs = &G_shell.settings;
    const char *action = stage->name + 9;
    int no_arg = !strcmp(action, "settings") || !strcmp(action, "save");
    if (!G_shell.interactive || stage->capture_only || stage->has_stdin || stage->named_count ||
        stage->positional_count != (unsigned)!no_arg)
    {
        terminal_error("Use a standalone terminal command. See system help terminal.");
        return -1;
    }
    const char *value = no_arg ? "" : stage->positional[0];
    if (!strcmp(action, "settings"))
    {
        dihos_print_label_value("Prompt: ", prefs->prompt[0] ? prefs->prompt : "{cwd}>");
        dihos_print_label_value("Search path: ", prefs->search[0] ? prefs->search : "system only");
        dihos_print_label_value("Startup profile: ", prefs->profile ? "on" : "off");
        dihos_print_label_value("History: ", prefs->private_history ? "off" : "on");
        return 0;
    }
    if (!strcmp(action, "prompt"))
    {
        if (!*value || strlen(value) >= sizeof(prefs->prompt)) goto bad_prompt;
        for (const char *p = value; *p; ++p)
            if ((unsigned char)*p < 32 || (unsigned char)*p > 126) goto bad_prompt;
        dihos_copy_trunc(prefs->prompt, sizeof(prefs->prompt), !strcmp(value, "default") ? "" : value);
        return 0;
bad_prompt:
        terminal_error("Use 1 to 95 printable ASCII characters for the prompt.");
        return -1;
    }
    if (!strcmp(action, "path"))
    {
        char friendly[DIHOS_SHELL_PATH_CAP], raw[DIHOS_SHELL_PATH_CAP];
        if (!strcmp(value, "default")) { prefs->search[0] = 0; return 0; }
        if (!*value || dihos_resolve_raw_path(value, friendly, raw) ||
            strlen(friendly) >= sizeof(prefs->search) || dihos_path_kind_raw(raw) != 2)
        {
            terminal_error("Choose an existing directory with a path under 256 bytes.");
            return -1;
        }
        dihos_copy_trunc(prefs->search, sizeof(prefs->search), friendly);
        return 0;
    }
    if (!strcmp(action, "save") || (!strcmp(action, "history") && !strcmp(value, "clear")))
    {
        if (G_shell.io.preferences) return G_shell.io.preferences(action, G_shell.io.user);
        terminal_error("Storage settings require the main terminal.");
        return -1;
    }
    if (strcmp(value, "on") && strcmp(value, "off"))
    {
        terminal_error("Choose on or off.");
        return -1;
    }
    if (!strcmp(action, "profile")) prefs->profile = !strcmp(value, "on");
    else prefs->private_history = !strcmp(value, "off");
    return 0;
}

static int dihos_cmd_sys_history(dihos_shell_stage *stage)
{
    uint32_t i = 0;
    (void)stage;

    for (i = 0; i < G_shell.history_count; ++i)
    {
        terminal_print_inline("#");
        dihos_print_dec_value(i + 1u);
        terminal_print_inline(": ");
        terminal_print_inline(G_shell.history[i]);
        terminal_print_inline("\n");
    }

    return 0;
}

static int dihos_cmd_sys_status(dihos_shell_stage *stage)
{
    const hidi2c_device *kbd = i2c1_hidi2c_keyboard();
    const hidi2c_device *tpd = i2c1_hidi2c_touchpad();
    (void)stage;

    char history[16];
    dihos_u64_to_dec(G_shell.history_count, history, sizeof(history));
    static const dihos_table_column columns[] = {{"Setting", 18u, 0u}, {"Value", 0u, 0u}};
    const char *rows[][2] = {
        {"Directory", G_shell.cwd},
        {"History entries", history},
        {"ACPI RSDP", (k_bootinfo_ptr && k_bootinfo_ptr->acpi_rsdp) ? "present" : "absent"},
        {"I2C keyboard", (kbd && kbd->online) ? "online" : "offline"},
        {"I2C touchpad", (tpd && tpd->online) ? "online" : "offline"}
    };
    dihos_table_row(columns, 2u, 0);
    for (uint32_t i = 0u; i < sizeof(rows) / sizeof(rows[0]); ++i)
        dihos_table_row(columns, 2u, rows[i]);
    return 0;
}

static int dihos_cmd_sys_time(dihos_shell_stage *stage)
{
    const char *mode = dihos_stage_named(stage, "mode");
    const char *base = dihos_stage_named(stage, "base");
    uint64_t value = 0u;

    if (!mode || strcmp(mode, "ticks") == 0)
        value = dihos_time_ticks();
    else if (strcmp(mode, "seconds") == 0)
        value = dihos_time_seconds();
    else if (strcmp(mode, "fattime") == 0)
        value = (uint64_t)dihos_time_fattime();
    else
    {
        terminal_error("system time mode must be ticks, seconds, or fattime");
        return -1;
    }

    if (base && strcmp(base, "hex") == 0)
    {
        terminal_print_inline_hex64(value);
        terminal_print_inline("\n");
    }
    else
    {
        dihos_print_dec_value(value);
        terminal_print_inline("\n");
    }

    return 0;
}

static int dihos_cmd_sys_which(dihos_shell_stage *stage)
{
    const dihos_shell_command *cmd = 0;
    char name[128];
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];

    if (stage->positional_count == 1u && dihos_single_word_command(stage->positional[0]))
        dihos_copy_trunc(name, sizeof(name), stage->positional[0]);
    else if (stage->positional_count != 2u ||
        !dihos_command_name(stage->positional[0], stage->positional[1], name))
    {
        terminal_error("usage: system resolve <group> <action>");
        return -1;
    }

    cmd = dihos_find_command(name);
    if (cmd)
    {
        dihos_print_label_value("command: ", cmd->name);
        terminal_print("type: builtin");
        dihos_print_label_value("usage: ", cmd->usage);
        return 0;
    }

    if (dihos_shell_fallback_available(name, friendly, raw))
    {
        dihos_print_label_value("command: ", name);
        terminal_print("type: shell script fallback");
        dihos_print_label_value("script: ", friendly);
        dihos_print_label_value("raw: ", raw);
        return 0;
    }

    terminal_error("command not found");
    return -1;
}

static int dihos_cmd_sys_trace(dihos_shell_stage *stage)
{
    const char *mode = stage->positional_count > 0u ? stage->positional[0] : "status";

    if (strcmp(mode, "on") == 0 || strcmp(mode, "yes") == 0 || strcmp(mode, "1") == 0)
    {
        G_shell_trace = 1u;
        terminal_success("Enabled shell tracing.");
        return 0;
    }

    if (strcmp(mode, "off") == 0 || strcmp(mode, "no") == 0 || strcmp(mode, "0") == 0)
    {
        G_shell_trace = 0u;
        terminal_success("Disabled shell tracing.");
        return 0;
    }

    if (strcmp(mode, "status") != 0)
    {
        terminal_error("trace needs on, off, or status");
        return -1;
    }

    terminal_print_inline("trace: ");
    terminal_print_inline(G_shell_trace ? "on\n" : "off\n");
    return 0;
}

static int dihos_cmd_fps_on(dihos_shell_stage *stage)
{
    (void)stage;
    desktop_shell_set_fps_visible(1u);
    terminal_success("Enabled the FPS overlay.");
    return 0;
}

static int dihos_cmd_fps_off(dihos_shell_stage *stage)
{
    (void)stage;
    desktop_shell_set_fps_visible(0u);
    terminal_success("Disabled the FPS overlay.");
    return 0;
}

static int dihos_cmd_fps(dihos_shell_stage *stage)
{
    const char *mode = stage->positional_count > 0u ? stage->positional[0] : "status";

    if (strcmp(mode, "on") == 0)
        return dihos_cmd_fps_on(stage);
    if (strcmp(mode, "off") == 0)
        return dihos_cmd_fps_off(stage);
    if (strcmp(mode, "status") != 0)
    {
        terminal_error("fps needs on, off, or status");
        return -1;
    }
    terminal_print_inline("FPS overlay: ");
    terminal_print_inline(desktop_shell_fps_visible() ? "on\n" : "off\n");
    return 0;
}

static int dihos_cmd_shader_ripple(dihos_shell_stage *stage)
{
    const char *mode = stage->positional_count > 0u
        ? stage->positional[0] : "status";

    if (strcmp(mode, "on") == 0)
    {
        if (gpu_compositor_set_ripple(1u) != 0)
        {
            terminal_error("desktop ripple shader is unavailable");
            return -1;
        }
        terminal_success("desktop ripple shader enabled");
        return 0;
    }
    if (strcmp(mode, "off") == 0)
    {
        (void)gpu_compositor_set_ripple(0u);
        terminal_success("desktop ripple shader disabled");
        return 0;
    }
    if (strcmp(mode, "status") != 0)
    {
        terminal_error("gpu ripple needs on, off, or status");
        return -1;
    }
    terminal_print_inline("Desktop ripple shader: ");
    if (!gpu_compositor_ripple_available())
        terminal_print_inline("unavailable\n");
    else
        terminal_print_inline(gpu_compositor_ripple_enabled()
            ? "on\n" : "off\n");
    return 0;
}

static int dihos_cmd_wifi_networks(dihos_shell_stage *stage)
{
    const char *refresh_text = dihos_stage_named(stage, "refresh");
    uint32_t count = 0u;
    int refresh = dihos_is_yes(refresh_text);
    int auto_refresh = 0;

    terminal_print_inline("\n");

    if (!refresh)
    {
        (void)kwifi_network_poll(32u);
        count = kwifi_network_count();
        if (count == 0u && !kwifi_network_scan_running())
        {
            refresh = 1;
            auto_refresh = 1;
        }
        else if (count == 0u)
        {
            terminal_warn("wifi scan already running; waiting for results");
            terminal_print_inline("\n");
            (void)kwifi_network_poll(KWIFI_NETWORK_SCAN_POLL_ROUNDS);
        }
    }

    if (refresh)
    {
        if (kwifi_network_refresh())
        {
            terminal_success(auto_refresh ? "wifi scan auto-refresh queued" : "wifi scan refresh queued");
            terminal_print_inline("\n");
            terminal_print_inline("wifi scan listening for results...\n");
            (void)kwifi_network_poll(KWIFI_NETWORK_SCAN_POLL_ROUNDS);
        }
        else
        {
            terminal_warn(kwifi_network_scan_running() ? "wifi scan refresh skipped; previous scan still running" : "wifi scan refresh skipped");
            terminal_print_inline("\n");
            (void)kwifi_network_poll(kwifi_network_scan_running() ? KWIFI_NETWORK_SCAN_POLL_ROUNDS : 32u);
        }
    }

    count = kwifi_network_count();

    terminal_print("wifi networks: ");
    dihos_print_dec_value(count);
    terminal_print_inline("\n");

    if (count == 0u)
    {
        terminal_warn("no WiFi networks discovered yet");
        return 0;
    }

    static const dihos_table_column columns[] = {{"#", 4u, 1u}, {"Auth", 16u, 0u}, {"Network", 0u, 0u}};
    dihos_table_row(columns, 3u, 0);
    for (uint32_t i = 0u; i < count; ++i)
    {
        const char *name = kwifi_network_name(i);
        char index[16];
        dihos_u64_to_dec(i + 1u, index, sizeof(index));
        const char *values[] = {index, kwifi_network_auth_mode(i),
                                kwifi_network_hidden(i) || !name || !*name ? "<hidden>" : name};
        dihos_table_row(columns, 3u, values);
    }

    return 0;
}

static int dihos_cmd_wifi_connect(dihos_shell_stage *stage)
{
    const char *ssid = dihos_stage_named(stage, "ssid");
    const char *username = dihos_stage_named(stage, "username");
    const char *password = dihos_stage_named(stage, "password");
    const char *bssid = dihos_stage_named(stage, "bssid");
    const char *channel = dihos_stage_named(stage, "channel");
    const char *automate_text = dihos_stage_named(stage, "automate");
    uint32_t automate = 1u;

    if (!ssid && stage->positional_count > 0u)
        ssid = stage->positional[0];

    if (automate_text && automate_text[0])
        automate = dihos_is_yes(automate_text) ? 1u : 0u;

    if (!ssid || !ssid[0])
    {
        terminal_error("wifi connect needs ssid=NAME");
        return -1;
    }

    if (!password || !password[0])
    {
        terminal_error("wifi connect needs password=PASS");
        return -1;
    }

    if (!kwifi_connect_request(ssid, username, password, bssid, channel))
    {
        terminal_error("wifi connect request failed");
        return -1;
    }

    if (automate)
    {
#if defined(__aarch64__)
        if (username && username[0])
            (void)kwifi_set_supplicant_ready(1u);
#endif
        for (uint32_t i = 0u; i < 4u; ++i)
            (void)kwifi_poll_connection(8u);

        if (kwifi_current_connected())
            terminal_success("wifi link reports connected");
        else
            terminal_warn(kwifi_current_status());
    }

    terminal_success("wifi connect request queued");
    return 0;
}

static int dihos_cmd_wifi_current(dihos_shell_stage *stage)
{
    kwifi_poll_native_auth();
    const char *ssid = kwifi_current_ssid();
    const char *username = kwifi_current_username();
    const char *status = kwifi_current_status();
    const char *auth_mode = kwifi_current_auth_mode();
    const char *eap_phase = kwifi_current_eap_phase();
    const char *peap_phase = kwifi_current_peap_phase();
    (void)stage;

    terminal_print("wifi current:");
    terminal_print_inline("  connected: ");
    terminal_print_inline(kwifi_current_connected() ? "yes\n" : "no\n");
    terminal_print_inline("  ssid: ");
    terminal_print_inline((ssid && ssid[0]) ? ssid : "<none>");
    terminal_print_inline("\n");
    terminal_print_inline("  username: ");
    terminal_print_inline((username && username[0]) ? username : "<none>");
    terminal_print_inline("\n");
    terminal_print_inline("  auth_mode: ");
    terminal_print_inline((auth_mode && auth_mode[0]) ? auth_mode : "none");
    terminal_print_inline("\n");
    terminal_print_inline("  eap_phase: ");
    terminal_print_inline((eap_phase && eap_phase[0]) ? eap_phase : "none");
    terminal_print_inline("\n");
    terminal_print_inline("  peap_phase: ");
    terminal_print_inline((peap_phase && peap_phase[0]) ? peap_phase : "none");
    terminal_print_inline("\n");
    terminal_print_inline("  status: ");
    terminal_print_inline((status && status[0]) ? status : "idle");
    terminal_print_inline("\n");
    terminal_print_inline("  rx_queue: ");
    dihos_print_dec_value(kwifi_rx_queue_count());
    terminal_print_inline(" (dropped ");
    dihos_print_dec_value(kwifi_rx_queue_dropped());
    terminal_print_inline(")\n");
    return 0;
}

static int dihos_cmd_wifi_supplicant(dihos_shell_stage *stage)
{
    const char *ready_text = dihos_stage_named(stage, "ready");
    uint32_t ready = 0u;

    if (!ready_text || !ready_text[0])
    {
        terminal_error("wifi supplicant needs ready=yes|no");
        return -1;
    }

    ready = dihos_is_yes(ready_text) ? 1u : 0u;
    if (!kwifi_set_supplicant_ready(ready))
    {
        terminal_error("wifi supplicant update rejected (enterprise connect not active)");
        return -1;
    }

    terminal_print(kwifi_current_status());
    return 0;
}

static int dihos_cmd_wifi_get(dihos_shell_stage *stage)
{
    const char *url = dihos_stage_named(stage, "url");
    const char *max_text = dihos_stage_named(stage, "max");
    uint32_t max_bytes = 8192u;

    if (!url && stage->positional_count > 0u)
        url = stage->positional[0];

    if (!url || !url[0])
    {
        terminal_error("wifi get needs a URL");
        return -1;
    }

    if (max_text && max_text[0])
    {
        if (dihos_parse_u32(max_text, &max_bytes) != 0)
        {
            terminal_error("wifi get max must be an integer");
            return -1;
        }

        if (max_bytes < 128u)
            max_bytes = 128u;
        if (max_bytes > 65536u)
            max_bytes = 65536u;
    }

    if (!kwifi_current_connected())
    {
        if (dihos_starts_with(url, "http://") || dihos_starts_with(url, "https://"))
        {
            terminal_warn("wifi get: WiFi not connected; trying USB Ethernet");
            return knet_usb_get_url(url, max_bytes);
        }
        terminal_error("wifi get requires an active WiFi connection");
        return -1;
    }

    if (dihos_starts_with(url, "file://"))
    {
        const char *path = url + 7u;
        char friendly[DIHOS_SHELL_PATH_CAP];
        char raw[DIHOS_SHELL_PATH_CAP];
        const char *open_path = 0;
        KFile file;
        char buf[512];
        uint32_t total = 0u;
        uint8_t saw_output = 0u;
        uint8_t ended_with_newline = 1u;

        if (!path || !path[0])
        {
            terminal_error("wifi get file:// URL is missing a path");
            return -1;
        }

        if (path[0] && path[1] && path[2] && path[1] == ':' && path[2] == '/')
            open_path = path;
        else
        {
            if (dihos_resolve_raw_path(path, friendly, raw) != 0)
            {
                terminal_error("wifi get file:// path is invalid");
                return -1;
            }
            open_path = raw;
        }

        if (kfile_open(&file, open_path, KFILE_READ) != 0)
        {
            terminal_error("wifi get cannot open file URL target");
            return -1;
        }

        for (;;)
        {
            uint32_t got = 0u;
            uint32_t want = (uint32_t)sizeof(buf) - 1u;
            uint32_t remaining = (total < max_bytes) ? (max_bytes - total) : 0u;
            if (remaining < want)
                want = remaining;
            if (want == 0u)
                break;

            if (kfile_read(&file, buf, want, &got) != 0 || got == 0u)
                break;

            buf[got] = 0;
            terminal_print_inline(buf);
            ended_with_newline = (buf[got - 1u] == '\n') ? 1u : 0u;
            saw_output = 1u;
            total += got;
        }

        kfile_close(&file);

        if (saw_output && !ended_with_newline)
            terminal_print_inline("\n");

        if (total >= max_bytes)
            terminal_warn("wifi get output truncated by max= limit");

        return 0;
    }

    if (dihos_starts_with(url, "http://") || dihos_starts_with(url, "https://"))
    {
        terminal_warn("wifi get: using USB Ethernet HTTP transport");
        return knet_usb_get_url(url, max_bytes);
    }

    terminal_error("wifi get supports file://, http://, or https:// URLs");
    return -1;
}

static void dihos_print_ip32(uint32_t ip)
{
    dihos_print_dec_value((ip >> 24) & 0xFFu);
    terminal_print_inline(".");
    dihos_print_dec_value((ip >> 16) & 0xFFu);
    terminal_print_inline(".");
    dihos_print_dec_value((ip >> 8) & 0xFFu);
    terminal_print_inline(".");
    dihos_print_dec_value(ip & 0xFFu);
}

static int dihos_cmd_net_status(dihos_shell_stage *stage)
{
    knet_usb_status st;
    knet_link_status usb_st;
    (void)stage;
    knet_usb_get_status(&st);
    knet_link_get_status(&usb_st);

    terminal_print("net status:");
    if (usb_st.detail[0])
        terminal_print(usb_st.detail);
    terminal_print_inline("  link=");
    terminal_print_inline(st.link_online ? "online\n" : "offline\n");
    terminal_print_inline("  configured=");
    terminal_print_inline(st.configured ? "yes\n" : "no\n");
    terminal_print_inline("  mac=");
    for (uint32_t i = 0u; i < 6u; ++i)
    {
        if (i)
            terminal_print_inline(":");
        terminal_print_inline_hex8(st.mac[i]);
    }
    terminal_print_inline("\n");
    terminal_print_inline("  ip=");
    dihos_print_ip32(st.ip);
    terminal_print_inline(" mask=");
    dihos_print_ip32(st.mask);
    terminal_print_inline("\n");
    terminal_print_inline("  router=");
    dihos_print_ip32(st.router);
    terminal_print_inline(" dns=");
    dihos_print_ip32(st.dns);
    terminal_print_inline("\n");
    terminal_print_inline("  router_mac=");
    if (st.router_mac_valid)
    {
        for (uint32_t i = 0u; i < 6u; ++i)
        {
            if (i)
                terminal_print_inline(":");
            terminal_print_inline_hex8(st.router_mac[i]);
        }
        terminal_print_inline("\n");
    }
    else
    {
        terminal_print_inline("(unresolved)\n");
    }
    if (st.detail[0])
        terminal_print(st.detail);
    return st.link_online ? 0 : -1;
}

static int dihos_cmd_net_dhcp(dihos_shell_stage *stage)
{
    const char *rounds_text = dihos_stage_named(stage, "rounds");
    uint32_t rounds = 4u;
    if (!rounds_text && stage->positional_count > 0u)
        rounds_text = stage->positional[0];
    if (rounds_text && rounds_text[0])
    {
        if (dihos_parse_u32(rounds_text, &rounds) != 0)
        {
            terminal_error("network dhcp rounds must be an integer");
            return -1;
        }
    }
    return knet_usb_dhcp(rounds);
}

static int dihos_cmd_net_get(dihos_shell_stage *stage)
{
    const char *url = dihos_stage_named(stage, "url");
    const char *max_text = dihos_stage_named(stage, "max");
    uint32_t max_bytes = 8192u;

    if (!url && stage->positional_count > 0u)
        url = stage->positional[0];
    if (!url || !url[0])
    {
        terminal_error("network get needs a URL");
        return -1;
    }
    if (max_text && max_text[0])
    {
        if (dihos_parse_u32(max_text, &max_bytes) != 0)
        {
            terminal_error("network get max must be an integer");
            return -1;
        }
    }
    if (dihos_starts_with(url, "http://") || dihos_starts_with(url, "https://"))
        return knet_usb_get_url(url, max_bytes);
    terminal_error("network get supports http:// or https:// URLs");
    return -1;
}

static int dihos_cmd_wifi_rx(dihos_shell_stage *stage)
{
    const char *drain_text = dihos_stage_named(stage, "drain");
    const char *max_text = dihos_stage_named(stage, "max");
    uint32_t drain = 0u;
    uint32_t max_frames = 4u;
    uint32_t queued = kwifi_rx_queue_count();
    uint32_t dropped = kwifi_rx_queue_dropped();

    if (drain_text && drain_text[0])
        drain = dihos_is_yes(drain_text) ? 1u : 0u;
    if (max_text && max_text[0])
    {
        if (dihos_parse_u32(max_text, &max_frames) != 0)
        {
            terminal_error("wifi rx max must be an integer");
            return -1;
        }
        if (max_frames == 0u)
            max_frames = 1u;
        if (max_frames > 32u)
            max_frames = 32u;
    }

    terminal_print("wifi rx:");
    terminal_print_inline("  queued: ");
    dihos_print_dec_value(queued);
    terminal_print_inline("\n");
    terminal_print_inline("  dropped: ");
    dihos_print_dec_value(dropped);
    terminal_print_inline("\n");

    if (!drain)
        return 0;

    for (uint32_t i = 0u; i < max_frames; ++i)
    {
        uint8_t frame[2048];
        uint32_t frame_len = 0u;
        uint32_t frame_kind = 0u;
        uint32_t preview = 0u;

        if (!kwifi_rx_frame_pop(frame, sizeof(frame), &frame_len, &frame_kind))
            break;

        terminal_print("  frame ");
        dihos_print_dec_value(i + 1u);
        terminal_print(" kind=");
        terminal_print_inline_hex64(frame_kind);
        uint8_t is_dp_payload = 0u;
        uint8_t is_htt_msg = 0u;
        uint8_t is_mgmt_frame = 0u;
        terminal_print(" class=");
        if (frame_kind & 0x80000000u)
        {
            is_dp_payload = 1u;
            terminal_print_inline("dp-payload");
        }
        else if (frame_kind & 0x40000000u)
            terminal_print_inline("dp-unmatched-desc");
        else if ((frame_kind & 0xFF000000u) == 0x20000000u || frame_kind <= 0xFFu)
        {
            is_htt_msg = 1u;
            terminal_print_inline("htt-msg");
        }
        else if ((frame_kind & 0xFF000000u) == 0x10000000u)
        {
            is_mgmt_frame = 1u;
            terminal_print_inline("wmi-mgmt-rx");
        }
        else
            terminal_print_inline("unknown");
        terminal_print(" len=");
        dihos_print_dec_value(frame_len);
        terminal_print_inline("\n");

        if (is_dp_payload && frame_len >= 14u)
        {
            uint16_t ethertype = (uint16_t)((uint16_t)frame[12] << 8) | (uint16_t)frame[13];
            terminal_print_inline("    ethertype: ");
            terminal_print_inline_hex8((uint8_t)(ethertype >> 8));
            terminal_print_inline_hex8((uint8_t)(ethertype & 0xFFu));
            if (ethertype == 0x0800u)
                terminal_print_inline(" (IPv4)");
            else if (ethertype == 0x0806u)
                terminal_print_inline(" (ARP)");
            else if (ethertype == 0x86DDu)
                terminal_print_inline(" (IPv6)");
            terminal_print_inline("\n");
        }
        else if (is_htt_msg)
        {
            uint8_t msg_id = (uint8_t)(frame_kind & 0xFFu);
            terminal_print_inline("    htt_msg_id: ");
            terminal_print_inline_hex8(msg_id);
            terminal_print_inline("\n");
        }
        else if (is_mgmt_frame && frame_len >= 2u)
        {
            uint16_t fc = (uint16_t)frame[0] | ((uint16_t)frame[1] << 8);
            uint8_t subtype = (uint8_t)((fc >> 4) & 0xFu);
            terminal_print_inline("    mgmt_subtype: ");
            terminal_print_inline_hex8(subtype);
            if (subtype == 0u)
                terminal_print_inline(" (assoc-req)");
            else if (subtype == 1u)
                terminal_print_inline(" (assoc-resp)");
            else if (subtype == 2u)
                terminal_print_inline(" (reassoc-req)");
            else if (subtype == 3u)
                terminal_print_inline(" (reassoc-resp)");
            else if (subtype == 10u)
                terminal_print_inline(" (disassoc)");
            else if (subtype == 11u)
                terminal_print_inline(" (auth)");
            else if (subtype == 12u)
                terminal_print_inline(" (deauth)");
            else if (subtype == 13u)
                terminal_print_inline(" (action)");
            terminal_print_inline("\n");
        }

        preview = frame_len;
        if (preview > 24u)
            preview = 24u;
        terminal_print_inline("    bytes:");
        for (uint32_t b = 0u; b < preview; ++b)
        {
            terminal_print_inline(" ");
            terminal_print_inline_hex8(frame[b]);
        }
        if (frame_len > preview)
            terminal_print_inline(" ...");
        terminal_print_inline("\n");
    }

    return 0;
}

static int dihos_foreground(dihos_shell_stage *stage, const char *raw, const char *friendly,
                            const char *arg_raw, const char *arg_friendly)
{
    if (!stage->session->interactive || stage->capture_only || stage->has_stdin ||
        !stage->session->io.foreground)
    {
        terminal_error("this command needs a standalone interactive terminal");
        return -1;
    }
    if (stage->session->io.foreground(raw, friendly, arg_raw, arg_friendly,
                                      stage->session->io.user) == 0)
        return 0;
    terminal_error("unable to start the terminal app");
    return -1;
}

static int dihos_cmd_terminal_app(dihos_shell_stage *stage)
{
    const char *program = 0;
    const char *arg = stage->positional_count ? stage->positional[0] : 0;
    char raw[DIHOS_SHELL_PATH_CAP], friendly[DIHOS_SHELL_PATH_CAP];
    if (strcmp(stage->name, "sac") == 0)
        return stage->positional_count ? -1 : dihos_foreground(stage, 0, 0, 0, 0);
    if (strcmp(stage->name, "system monitor") == 0)
    {
        if (arg) return -1;
        program = "0:/OS/System/Programs/terminal_monitor.sacx";
    }
    else if (strcmp(stage->name, "files browse") == 0)
    {
        program = "0:/OS/System/Programs/terminal_browser.sacx";
        if (!arg) arg = stage->session->cwd;
    }
    else
    {
        program = "0:/OS/System/Programs/dite.sacx";
        if (!arg) arg = stage->session->cwd;
    }
    if (stage->positional_count > 1u ||
        (arg && dihos_resolve_raw_path(arg, friendly, raw) != 0))
        return -1;
    return dihos_foreground(stage, program, program + 2, arg ? raw : 0, arg ? friendly : 0);
}

static int dihos_cmd_sys_run(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    char arg_storage[DIHOS_SCRIPT_MAX_ARGS][DIHOS_SCRIPT_VAR_VALUE_CAP];
    const char *script_args[DIHOS_SCRIPT_MAX_ARGS];
    const char *stdin_text = 0;
    uint32_t stdin_len = 0u;
    uint32_t stdin_pos = 0u;
    uint32_t arg_count = 0u;
    uint32_t launch_flags = TERMINAL_OPEN_FLAG_NONE;
    uint8_t have_stdin = 0u;
    uint8_t hide_window = 0u;
    char stdin_line[DIHOS_SCRIPT_VAR_VALUE_CAP];
    const char *window_mode = 0;
    dihos_script_runner *runner = 0;
    int rc = 0;

    G_shell.run_status_text[0] = 0;

    if (stage->positional_count == 0u)
    {
        terminal_error("system run needs a script/app path");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid script/app path");
        return -1;
    }

    const char *background = dihos_stage_named(stage, "background");
    if (background && !dihos_is_yes(background) && !dihos_is_no(background))
    {
        terminal_error("background must be yes or no");
        return -1;
    }
    if (dihos_is_yes(background))
    {
        if (!G_shell.interactive || stage->has_stdin || stage->capture_only || stage->named_count != 1u)
        {
            terminal_error("Use system run <file.sac> [args...] background=yes as a standalone command.");
            return -1;
        }
        return dihos_shell_start_script_job(&G_shell, stage->positional[0], stage->positional + 1u,
                                            stage->positional_count - 1u);
    }

    if (dihos_has_sacx_extension(friendly))
    {
        const char *terminal = dihos_stage_named(stage, "terminal");
        if (terminal)
        {
            char arg_raw[DIHOS_SHELL_PATH_CAP], arg_friendly[DIHOS_SHELL_PATH_CAP];
            const char *arg = stage->positional_count > 1u ? stage->positional[1] : 0;
            if (strcmp(terminal, "here") != 0 || stage->positional_count > 2u ||
                dihos_stage_named(stage, "window") || dihos_stage_named(stage, "hidden") ||
                dihos_stage_named(stage, "no_window") ||
                (arg && dihos_resolve_raw_path(arg, arg_friendly, arg_raw) != 0))
                return -1;
            return dihos_foreground(stage, raw, friendly, arg ? arg_raw : 0, arg ? arg_friendly : 0);
        }
        window_mode = dihos_stage_named(stage, "window");
        if (window_mode && dihos_is_no(window_mode))
            hide_window = 1u;
        if (dihos_is_yes(dihos_stage_named(stage, "hidden")) ||
            dihos_is_yes(dihos_stage_named(stage, "no_window")))
            hide_window = 1u;
        if (hide_window)
            launch_flags |= TERMINAL_OPEN_FLAG_NO_WINDOW;

        if (stage->positional_count > 1u)
            terminal_warn("system run .sacx currently ignores extra args/stdin");

        if (terminal_open_program_ex(raw, friendly, launch_flags) != 0)
        {
            terminal_error("unable to launch .sacx app");
            return -1;
        }

        if (hide_window)
            dihos_copy_trunc(G_shell.run_status_text, sizeof(G_shell.run_status_text), "launched sacx app (hidden window)");
        else
            dihos_copy_trunc(G_shell.run_status_text, sizeof(G_shell.run_status_text), "launched sacx app");
        return 0;
    }

    if (!dihos_has_sac_extension(friendly))
    {
        terminal_error("system run supports .sac and .sacx files");
        return -1;
    }

    if (stage->positional_count > 1u + DIHOS_SCRIPT_MAX_ARGS)
    {
        terminal_error("system run supports up to 16 script args");
        return -1;
    }

    for (uint32_t i = 1u; i < stage->positional_count; ++i)
    {
        const char *pos = stage->positional[i];
        uint32_t len = 0u;

        if (pos && strcmp(pos, "out") == 0)
        {
            if (i + 2u < stage->positional_count &&
                stage->positional[i + 1u] &&
                stage->positional[i + 2u] &&
                strcmp(stage->positional[i + 1u], "=") == 0)
            {
                i += 2u;
                continue;
            }

            if (i + 1u < stage->positional_count &&
                stage->positional[i + 1u] &&
                stage->positional[i + 1u][0] == '=')
            {
                ++i;
                continue;
            }
        }

        dihos_copy_trunc(arg_storage[arg_count], sizeof(arg_storage[arg_count]), stage->positional[i]);
        len = (uint32_t)strlen(arg_storage[arg_count]);
        while (len > 0u && arg_storage[arg_count][len - 1u] == ',')
            arg_storage[arg_count][--len] = 0;

        if (!arg_storage[arg_count][0])
            continue;

        script_args[arg_count] = arg_storage[arg_count];
        ++arg_count;
    }

    if (stage->has_stdin)
    {
        have_stdin = 1u;
        stdin_text = stage->stdin_text ? stage->stdin_text : "";
        stdin_len = stage->stdin_len;
    }
    else if (dihos_stage_named(stage, "stdin"))
    {
        have_stdin = 1u;
        stdin_text = dihos_stage_named(stage, "stdin");
        stdin_len = (uint32_t)strlen(stdin_text);
    }
    else
    {
        stdin_text = "";
        stdin_len = 0u;
    }

    if (G_shell.interactive && G_shell.io.run_script && !have_stdin && !stage->capture_only &&
        stage->named_count == (background != 0))
        return G_shell.io.run_script(raw, friendly, script_args, arg_count, G_shell.io.user);

    const uint64_t runner_pages = (sizeof(*runner) + 4095u) / 4096u;
    runner = (dihos_script_runner *)pmem_alloc_pages(runner_pages);
    if (!runner)
    {
        terminal_error("system run could not allocate script state");
        return -1;
    }

    if (dihos_script_load_file_with_args(runner, &G_shell, raw, friendly, stdin_text, script_args, arg_count) != 0)
    {
        rc = -1;
        goto release_runner;
    }

    // This path runs to completion on the caller's stack without desktop polling.
    runner->instruction_limit = DIHOS_SCRIPT_BUFFERED_LIMIT;
    for (;;)
    {
        const uint8_t interactive = G_shell.interactive, terminal_command = G_shell.terminal_command;
        G_shell.interactive = G_shell.terminal_command = 0u;
        rc = dihos_script_step(runner, DIHOS_SCRIPT_STEP_BUDGET);
        G_shell.interactive = interactive;
        G_shell.terminal_command = terminal_command;
        if (rc < 0)
            goto release_runner;
        if (rc > 0)
            break;

        if (dihos_script_waiting_input(runner))
        {
            if (have_stdin)
            {
                uint32_t out_len = 0u;
                uint8_t have_line = 0u;
                if (stdin_pos < stdin_len)
                {
                    have_line = 1u;
                    while (stdin_pos < stdin_len)
                    {
                        char ch = stdin_text[stdin_pos++];

                        if (ch == '\r')
                        {
                            if (stdin_pos < stdin_len && stdin_text[stdin_pos] == '\n')
                                ++stdin_pos;
                            break;
                        }
                        if (ch == '\n')
                            break;

                        if (out_len + 1u < sizeof(stdin_line))
                            stdin_line[out_len++] = ch;
                    }
                }

                stdin_line[out_len] = 0;

                if (have_line)
                {
                    if (dihos_script_submit_input(runner, stdin_line) != 0)
                    {
                        terminal_error("failed to feed script input");
                        rc = -1;
                        goto release_runner;
                    }
                    continue;
                }

                terminal_error("system run stdin exhausted while script requested input");
                rc = -1;
                goto release_runner;
            }

            terminal_error("system run requires piped stdin for input");
            rc = -1;
            goto release_runner;
        }
    }

    dihos_copy_trunc(G_shell.run_status_text, sizeof(G_shell.run_status_text), dihos_script_exit_text(runner));
    rc = dihos_script_exit_status(runner);
release_runner:
    if (runner->loaded && !runner->finished) dihos_script_cancel(runner);
    pmem_free_pages(runner, runner_pages);
    return rc;
}

static int dihos_cmd_sac_environment(dihos_shell_stage *stage)
{
    if (stage->positional_count || stage->named_count) return -1;
    if (!strcmp(stage->name, "sac help"))
    {
        dihos_shell_sac_help(stage->session);
        return 0;
    }
    if (!stage->session->io.environment || !stage->session->interactive || stage->capture_only)
    {
        terminal_error("Use this command at the main terminal prompt.");
        return -1;
    }
    return stage->session->io.environment(!strcmp(stage->name, "sac clear"), stage->session->io.user);
}

static int dihos_cmd_shell_fallback(dihos_shell_stage *stage)
{
    dihos_shell_stage run_stage;
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    char named_args[DIHOS_SHELL_ARG_MAX][DIHOS_SCRIPT_VAR_VALUE_CAP];
    uint32_t i = 0u;
    int rc = 0;

    if (!stage || !stage->name)
        return -1;

    if (!dihos_shell_fallback_available(stage->name, friendly, raw))
    {
        dihos_error3("unknown DIHOS command ", stage->name, 0);
        return -1;
    }

    if (G_shell_fallback_depth >= 4u)
    {
        terminal_error("shell script fallback recursion limit reached");
        return -1;
    }

    memset(&run_stage, 0, sizeof(run_stage));
    run_stage.session = stage->session;
    run_stage.name = "system run";
    run_stage.stdin_text = stage->stdin_text;
    run_stage.stdin_len = stage->stdin_len;
    run_stage.capture_only = stage->capture_only;
    run_stage.has_stdin = stage->has_stdin;
    run_stage.positional[run_stage.positional_count++] = friendly;

    for (i = 0u; i < stage->positional_count && run_stage.positional_count < DIHOS_SHELL_ARG_MAX; ++i)
        run_stage.positional[run_stage.positional_count++] = stage->positional[i];

    for (i = 0u; i < stage->named_count && run_stage.positional_count < DIHOS_SHELL_ARG_MAX; ++i)
    {
        ksb b;
        ksb_init(&b, named_args[i], sizeof(named_args[i]));
        ksb_puts(&b, stage->named[i].key);
        ksb_putc(&b, '=');
        ksb_puts(&b, stage->named[i].value);
        if (!b.overflow)
            run_stage.positional[run_stage.positional_count++] = named_args[i];
    }

    if (G_shell_trace && !stage->capture_only)
    {
        dihos_print_label_value("trace: fallback script: ", friendly);
        dihos_print_label_value("trace: fallback raw: ", raw);
    }

    ++G_shell_fallback_depth;
    rc = dihos_cmd_sys_run(&run_stage);
    --G_shell_fallback_depth;
    return rc;
}

static int dihos_mkdir_parents_friendly(const char *friendly, int *created)
{
    char partial[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    uint32_t len = 0u;

    if (!friendly || friendly[0] != '/')
        return -1;
    if (strcmp(friendly, "/") == 0)
        return 0;

    partial[0] = '/';
    partial[1] = 0;
    len = 1u;

    for (uint32_t i = 1u;; ++i)
    {
        char ch = friendly[i];
        uint8_t at_end = ch == 0;

        if (ch != '/' && ch != 0)
        {
            if (len + 1u >= sizeof(partial))
                return -1;
            partial[len++] = ch;
            partial[len] = 0;
            continue;
        }

        if (len > 1u)
        {
            if (dihos_path_friendly_to_raw(partial, raw, sizeof(raw)) != 0) return -1;
            const FRESULT result = f_mkdir(raw);
            if (result == FR_OK)
            {
                if (at_end) *created = 1;
            }
            else
            {
                if (result != FR_EXIST) return -1;
                KDir dir;
                if (kdir_open(&dir, raw)) return -1;
                kdir_close(&dir);
            }
        }

        if (at_end)
            break;

        if (len > 1u && partial[len - 1u] != '/')
        {
            if (len + 1u >= sizeof(partial))
                return -1;
            partial[len++] = '/';
            partial[len] = 0;
        }
    }

    return 0;
}

static int dihos_resolve_destination_path(const char *src_friendly, const char *dst_input,
                                          char *dst_friendly, char *dst_raw)
{
    char base_friendly[DIHOS_SHELL_PATH_CAP];
    char base_raw[DIHOS_SHELL_PATH_CAP];

    if (!src_friendly || !dst_input || !dst_friendly || !dst_raw)
        return -1;

    if (dihos_resolve_raw_path(dst_input, base_friendly, base_raw) != 0)
    {
        terminal_error("Invalid destination path.");
        return -1;
    }

    if (dihos_path_kind_raw(base_raw) == 2)
    {
        const char *base = dihos_path_basename(src_friendly);
        if (!base || !base[0] || strcmp(base, "/") == 0)
            return -1;
        if (dihos_path_join_friendly(base_friendly, base, dst_friendly, DIHOS_SHELL_PATH_CAP) != 0)
            return -1;
        return dihos_path_friendly_to_raw(dst_friendly, dst_raw, DIHOS_SHELL_PATH_CAP);
    }

    const size_t length = strlen(dst_input);
    if (length && (dst_input[length - 1u] == '/' || dst_input[length - 1u] == '\\'))
    {
        dihos_error3("Destination folder does not exist: \"", base_friendly, "\".");
        return -1;
    }
    dihos_copy_trunc(dst_friendly, DIHOS_SHELL_PATH_CAP, base_friendly);
    dihos_copy_trunc(dst_raw, DIHOS_SHELL_PATH_CAP, base_raw);
    return 0;
}

static int dihos_cmd_fs_pwd(dihos_shell_stage *stage)
{
    (void)stage;
    terminal_print(G_shell.cwd);
    return 0;
}

static int dihos_cmd_fs_cd(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KDir dir;

    if (dihos_resolve_path_or_cwd(stage->positional_count > 0 ? stage->positional[0] : G_shell.cwd,
                                  friendly, raw) != 0)
        return -1;

    if (kdir_open(&dir, raw) != 0)
    {
        terminal_error("target is not a directory");
        return -1;
    }

    kdir_close(&dir);
    dihos_copy_trunc(G_shell.cwd, sizeof(G_shell.cwd), friendly);
    dihos_update_prompt();
    return 0;
}

static int dihos_cmd_fs_list(dihos_shell_stage *stage)
{
    if (stage->rows)
    {
        if (stage->positional_count > 1u || stage->named_count)
        {
            terminal_error("use files list [path] when piping directory rows");
            return -1;
        }
        return dihos_load_rows(stage->rows, stage->positional_count ? stage->positional[0] : G_shell.cwd);
    }

    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KDir dir;
    kdirent ent;
    const char *view = dihos_stage_named(stage, "view");
    const int table = (stage->replay_out || (!stage->capture_only && !G_shell.capture_sink)) &&
                      (!view || strcmp(view, "long") == 0);
    static const dihos_table_column columns[] = {{"Type", 6u, 0u}, {"Bytes", 10u, 1u}, {"Name", 0u, 0u}};

    if (dihos_resolve_path_or_cwd(stage->positional_count > 0 ? stage->positional[0] : G_shell.cwd,
                                  friendly, raw) != 0)
        return -1;

    if (kdir_open(&dir, raw) != 0)
    {
        terminal_error("cannot open directory");
        return -1;
    }

    if (table)
        dihos_table_row(columns, 3u, 0);
    int result;
    while ((result = kdir_next(&dir, &ent)) > 0)
    {
        if (table)
        {
            char size[24];
            dihos_u64_to_dec(ent.size, size, sizeof(size));
            const char *values[] = {ent.is_dir ? "Dir" : "File", ent.is_dir ? "-" : size, ent.name};
            dihos_table_row(columns, 3u, values);
            continue;
        }
        if (view && strcmp(view, "long") == 0)
        {
            terminal_print_inline(ent.is_dir ? "[dir] " : "[file] ");
            if (!ent.is_dir)
            {
                dihos_print_dec_value(ent.size);
                terminal_print_inline(" ");
            }
        }

        terminal_print_inline(ent.name);
        terminal_print_inline("\n");
    }

    kdir_close(&dir);
    if (result < 0) terminal_error("directory read failed");
    return result < 0 ? -1 : 0;
}

static void dihos_file_error(const char *action, const char *path, int result)
{
    const char *reason;
    switch (result)
    {
    case FR_NO_PATH: reason = "parent folder does not exist"; break;
    case FR_NO_FILE: reason = "file does not exist"; break;
    case FR_INVALID_NAME: reason = "invalid file or folder name"; break;
    case FR_WRITE_PROTECTED: reason = "drive is read-only"; break;
    case FR_NOT_READY: reason = "drive is unavailable"; break;
    case FR_NO_FILESYSTEM: reason = "drive has no readable filesystem"; break;
    case FR_DISK_ERR: reason = "drive reported an I/O error"; break;
    case FR_DENIED: reason = "filesystem denied the operation or has insufficient space"; break;
    case FR_LOCKED: reason = "file is in use"; break;
    case FR_TIMEOUT: reason = "drive timed out"; break;
    case FR_EXIST: reason = "destination already exists"; break;
    case FR_OK: reason = "drive returned fewer bytes than requested"; break;
    default: reason = "filesystem operation failed"; break;
    }
    char text[DIHOS_SHELL_PATH_CAP + 128u];
    ksb message;
    ksb_init(&message, text, sizeof(text));
    ksb_puts(&message, action);
    ksb_puts(&message, " \"");
    ksb_puts(&message, path);
    ksb_puts(&message, "\" (");
    ksb_puts(&message, reason);
    ksb_puts(&message, ").");
    terminal_error(text);
}

static int dihos_cmd_fs_read(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KFile file;
    char buf[4096u + 1u];
    uint32_t got = 0;
    uint8_t saw_output = 0;
    uint8_t ended_with_newline = 1u;

    if (stage->positional_count == 0)
    {
        terminal_error("files read needs a path");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }

    if (kfile_open(&file, raw, KFILE_READ) != 0)
    {
        dihos_file_error("Could not open", friendly, kfile_last_result());
        return -1;
    }

    for (;;)
    {
        if (kfile_read(&file, buf, (uint32_t)sizeof(buf) - 1u, &got))
        {
            dihos_file_error("Could not read", friendly, kfile_last_result());
            kfile_close(&file);
            return -1;
        }
        if (!got) break;

        buf[got] = 0;
        terminal_print_inline(buf);
        ended_with_newline = (buf[got - 1u] == '\n') ? 1u : 0u;
        saw_output = 1u;
    }

    kfile_close(&file);

    if (saw_output && !ended_with_newline)
        terminal_print_inline("\n");

    return 0;
}

static int dihos_cmd_fs_stat(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KDir dir;
    KFile file;

    if (dihos_resolve_path_or_cwd(stage->positional_count > 0 ? stage->positional[0] : G_shell.cwd,
                                  friendly, raw) != 0)
        return -1;

    dihos_print_label_value("path: ", friendly);
    if (kdir_open(&dir, raw) == 0)
    {
        kdir_close(&dir);
        terminal_print("type: dir");
        return 0;
    }

    if (kfile_open(&file, raw, KFILE_READ) == 0)
    {
        terminal_print("type: file");
        terminal_print_inline("size: ");
        dihos_print_dec_value(kfile_size(&file));
        terminal_print_inline("\n");
        kfile_close(&file);
        return 0;
    }

    terminal_error("path not found");
    return -1;
}

static void dihos_file_success(const char *action, const char *path)
{
    char text[DIHOS_SHELL_PATH_CAP + 48u];
    ksb message;
    ksb_init(&message, text, sizeof(text));
    ksb_puts(&message, action);
    ksb_puts(&message, " \"");
    ksb_puts(&message, path);
    ksb_puts(&message, "\".");
    terminal_success(text);
}

static int dihos_cmd_fs_make(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    uint8_t parents = dihos_is_yes(dihos_stage_named(stage, "parents"));

    if (stage->positional_count == 0)
    {
        terminal_error("files make-folder needs a path");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }
    if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 0)) return -1;

    if (parents)
    {
        int created = 0;
        if (dihos_mkdir_parents_friendly(friendly, &created))
        {
            terminal_error("failed to create parent directories");
            return -1;
        }
        dihos_file_success(created ? "Created folder" : "Folder already exists at", friendly);
        return 0;
    }

    if (kfile_mkdir(raw) != 0)
    {
        dihos_file_error("Could not create the folder", friendly, kfile_last_result());
        return -1;
    }

    dihos_file_success("Created folder", friendly);
    return 0;
}

static int dihos_cmd_fs_write(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    char joined[1024];
    const char *text = 0;
    KFile file;
    uint32_t wrote = 0;

    if (stage->positional_count == 0)
    {
        terminal_error("files write needs a path");
        return -1;
    }

    if (stage->has_stdin)
    {
        text = stage->stdin_text;
    }
    else if (stage->positional_count == 2u && dihos_is_console_runtime_token(stage->positional[1]))
    {
        text = dihos_current_console_text();
    }
    else if (dihos_stage_named(stage, "text"))
    {
        text = dihos_stage_named(stage, "text");
        if (dihos_is_console_runtime_token(text))
            text = dihos_current_console_text();
    }
    else
    {
        if (dihos_join_positionals(stage, 1u, joined, sizeof(joined)) != 0)
        {
            terminal_error("write text is too long");
            return -1;
        }
        text = joined;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }
    if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 0)) return -1;

    if (kfile_open(&file, raw, KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC) != 0)
    {
        dihos_file_error("Could not open for writing", friendly, kfile_last_result());
        return -1;
    }

    const uint32_t length = text ? (uint32_t)strlen(text) : 0u;
    if (length && (kfile_write(&file, text, length, &wrote) || wrote != length))
    {
        dihos_file_error("Could not write to", friendly, kfile_last_result());
        kfile_close(&file);
        return -1;
    }

    const FRESULT closed = f_close(&file.fil);
    if (closed != FR_OK)
    {
        dihos_file_error("Could not finish saving", friendly, closed);
        return -1;
    }
    dihos_file_success("Wrote file", friendly);
    return 0;
}

static int dihos_cmd_fs_touch(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KFile file;

    if (stage->positional_count == 0u)
    {
        terminal_error("files make-file needs a path");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }
    if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 0)) return -1;

    const int kind = dihos_path_kind_raw(raw);
    if (kind == 2)
    {
        terminal_error("The file path points to a folder.");
        return -1;
    }
    if (kind == 1)
    {
        dihos_file_success("File already exists at", friendly);
        return 0;
    }

    if (kfile_open(&file, raw, KFILE_WRITE | KFILE_CREATE) != 0)
    {
        dihos_file_error("Could not create the file", friendly, kfile_last_result());
        return -1;
    }

    kfile_close(&file);
    dihos_file_success("Created file", friendly);
    return 0;
}

static int dihos_cmd_fs_append(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    char joined[1024];
    const char *text = 0;
    KFile file;
    uint32_t wrote = 0;

    if (stage->positional_count == 0u)
    {
        terminal_error("append needs a path");
        return -1;
    }

    if (stage->has_stdin)
        text = stage->stdin_text;
    else if (dihos_stage_named(stage, "text"))
        text = dihos_stage_named(stage, "text");
    else
    {
        if (dihos_join_positionals(stage, 1u, joined, sizeof(joined)) != 0)
        {
            terminal_error("append text is too long");
            return -1;
        }
        text = joined;
    }

    if (dihos_is_console_runtime_token(text))
        text = dihos_current_console_text();

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }
    if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 0)) return -1;

    const char *newline = dihos_stage_named(stage, "newline");
    if (newline && !dihos_is_yes(newline) && !dihos_is_no(newline))
    {
        terminal_error("newline must be yes or no");
        return -1;
    }
    const int separate = dihos_is_yes(newline) && text && *text && *text != '\n' && *text != '\r';
    const uint32_t flags = KFILE_WRITE | KFILE_CREATE | KFILE_APPEND | (separate ? KFILE_READ : 0u);
    if (kfile_open(&file, raw, flags))
    {
        dihos_file_error("Could not open for append", friendly, kfile_last_result());
        return -1;
    }

    const uint64_t original = kfile_size(&file);
    if (separate && original)
    {
        char last = 0;
        uint32_t got = 0;
        if (kfile_seek(&file, original - 1u) || kfile_read(&file, &last, 1u, &got) || got != 1u)
        {
            dihos_file_error("Could not read the line ending in", friendly, kfile_last_result());
            kfile_close(&file);
            return -1;
        }
        if (last != '\n' && last != '\r' && (kfile_write(&file, "\n", 1u, &wrote) || wrote != 1u))
        {
            dihos_file_error("Could not add a newline to", friendly, kfile_last_result());
            kfile_close(&file);
            return -1;
        }
    }

    const uint32_t length = text ? (uint32_t)strlen(text) : 0u;
    if (length && (kfile_write(&file, text, length, &wrote) || wrote != length))
    {
        const int result = kfile_last_result();
        if (f_lseek(&file.fil, (FSIZE_t)original) != FR_OK || f_truncate(&file.fil) != FR_OK)
            terminal_warn("Could not roll back the partial append.");
        kfile_close(&file);
        dihos_file_error("Could not append to", friendly, result);
        return -1;
    }

    const FRESULT closed = f_close(&file.fil);
    if (closed != FR_OK)
    {
        dihos_file_error("Could not finish saving", friendly, closed);
        return -1;
    }
    dihos_file_success("Appended to file", friendly);
    return 0;
}

static int dihos_copy_file_raw(const char *src, const char *dst,
                               const char *src_path, const char *dst_path, int exclusive)
{
    KFile in;
    KFile out;
    char buf[8192];
    uint32_t got = 0;
    uint32_t wrote = 0;

    if (kfile_open(&in, src, KFILE_READ))
    {
        dihos_file_error("Could not open the source", src_path, kfile_last_result());
        return -1;
    }

    // A batch must also refuse a destination created after its preview.
    FRESULT created = FR_OK;
    if (exclusive) created = f_open(&out.fil, dst, FA_WRITE | FA_CREATE_NEW);
    if (exclusive ? created != FR_OK : kfile_open(&out, dst, KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC))
    {
        dihos_file_error("Could not open the destination", dst_path, exclusive ? created : kfile_last_result());
        kfile_close(&in);
        return -1;
    }

    int result = 0;
    for (;;)
    {
        if (kfile_read(&in, buf, sizeof(buf), &got))
        {
            dihos_file_error("Could not read the source", src_path, kfile_last_result());
            result = -1;
            break;
        }
        if (!got) break;
        if (kfile_write(&out, buf, got, &wrote) || wrote != got)
        {
            dihos_file_error("Could not write the destination", dst_path, kfile_last_result());
            result = -1;
            break;
        }
    }
    kfile_close(&in);
    const FRESULT closed = f_close(&out.fil);
    if (!result && closed != FR_OK)
    {
        dihos_file_error("Could not finish saving the destination", dst_path, closed);
        result = -1;
    }
    if (result && kfile_unlink(dst))
        dihos_error3("A partial copy remains at \"", dst_path, "\".");
    return result;
}

static int dihos_cmd_fs_copy(dihos_shell_stage *stage)
{
    char src_friendly[DIHOS_SHELL_PATH_CAP];
    char src_raw[DIHOS_SHELL_PATH_CAP];
    char dst_friendly[DIHOS_SHELL_PATH_CAP];
    char dst_raw[DIHOS_SHELL_PATH_CAP];
    int src_kind = 0;
    int dst_kind = 0;
    uint8_t replace = dihos_is_yes(dihos_stage_named(stage, "replace")) ||
                      dihos_is_yes(dihos_stage_named(stage, "force"));

    if (stage->positional_count < 2u)
    {
        terminal_error("files copy needs src and dst");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], src_friendly, src_raw))
    {
        terminal_error("Invalid source path.");
        return -1;
    }
    if (dihos_resolve_destination_path(src_friendly, stage->positional[1], dst_friendly, dst_raw))
        return -1;
    const int override = dihos_stage_has_unsafe(stage);
    if (dihos_check_write_path(dst_friendly, override, 0)) return -1;

    if (strlen(src_raw) == strlen(dst_raw) && dihos_strstr_ci(src_raw, dst_raw))
    {
        terminal_error("Source and destination are the same file.");
        return -1;
    }
    src_kind = dihos_path_kind_raw(src_raw);
    if (src_kind == 0)
    {
        dihos_file_error("Could not find the source", src_friendly, kfile_last_result());
        return -1;
    }
    if (src_kind == 2)
    {
        terminal_error("copy currently supports files, not directories");
        return -1;
    }

    dst_kind = dihos_path_kind_raw(dst_raw);
    if (dst_kind == 2)
    {
        terminal_error("copy destination is a directory");
        return -1;
    }
    if (dst_kind == 1 && !replace)
    {
        terminal_error("copy destination exists; use -f or replace=yes");
        return -1;
    }
    if (dst_kind == 1 && replace && kfile_unlink(dst_raw) != 0)
    {
        dihos_file_error("Could not replace the destination", dst_friendly, kfile_last_result());
        return -1;
    }

    if (dihos_copy_file_raw(src_raw, dst_raw, src_friendly, dst_friendly, 0)) return -1;

    dihos_file_success("Copied file to", dst_friendly);
    return 0;
}

#include "dihos_shell_batch.inc"

static int dihos_cmd_fs_move(dihos_shell_stage *stage)
{
    char src_friendly[DIHOS_SHELL_PATH_CAP];
    char src_raw[DIHOS_SHELL_PATH_CAP];
    char dst_friendly[DIHOS_SHELL_PATH_CAP];
    char dst_raw[DIHOS_SHELL_PATH_CAP];
    int src_kind = 0;
    int dst_kind = 0;
    uint8_t replace = dihos_is_yes(dihos_stage_named(stage, "replace")) ||
                      dihos_is_yes(dihos_stage_named(stage, "force"));

    if (stage->positional_count < 2u)
    {
        terminal_error("files move needs src and dst");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], src_friendly, src_raw))
    {
        terminal_error("Invalid source path.");
        return -1;
    }
    if (dihos_resolve_destination_path(src_friendly, stage->positional[1], dst_friendly, dst_raw))
        return -1;
    const int override = dihos_stage_has_unsafe(stage);
    if (dihos_check_write_path(dst_friendly, override, 0) || dihos_check_write_path(src_friendly, override, 1)) return -1;

    if (strcmp(src_friendly, "/") == 0)
    {
        terminal_error("refusing to move shell root");
        return -1;
    }

    src_kind = dihos_path_kind_raw(src_raw);
    if (src_kind == 0)
    {
        terminal_error("move source not found");
        return -1;
    }
    if (strcmp(src_raw, dst_raw) == 0)
    {
        dihos_file_success("Already at", dst_friendly);
        return 0;
    }

    dst_kind = dihos_path_kind_raw(dst_raw);
    if (dst_kind == 2)
    {
        terminal_error("move destination is a directory");
        return -1;
    }
    if (dst_kind == 1 && !replace)
    {
        terminal_error("move destination exists; use -f or replace=yes");
        return -1;
    }
    if (dst_kind == 1 && replace && kfile_unlink(dst_raw) != 0)
    {
        terminal_error("move could not replace destination");
        return -1;
    }

    if (kfile_rename(src_raw, dst_raw) != 0)
    {
        dihos_file_error("Could not move to", dst_friendly, kfile_last_result());
        return -1;
    }

    dihos_file_success("Moved to", dst_friendly);
    return 0;
}

static int dihos_cmd_fs_remove(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    uint8_t recursive = dihos_is_yes(dihos_stage_named(stage, "recursive"));
    uint8_t force = dihos_is_yes(dihos_stage_named(stage, "force"));

    if (stage->positional_count == 0u)
    {
        terminal_error("files remove needs a path");
        return -1;
    }

    if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
    {
        terminal_error("invalid path");
        return -1;
    }
    if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 1)) return -1;

    if (force && dihos_path_kind_raw(raw) == 0)
        return 0;

    if (strcmp(friendly, "/") == 0)
    {
        terminal_error("refusing to remove shell root");
        return -1;
    }

    if (recursive)
    {
        if (dihos_remove_path_recursive(raw) != 0)
        {
            terminal_error("recursive remove failed");
            return -1;
        }
    }
    else if (kfile_unlink(raw) != 0)
    {
        dihos_file_error("Could not remove", friendly, kfile_last_result());
        return -1;
    }

    dihos_file_success("Removed", friendly);
    return 0;
}

#include "dihos_shell_find.inc"

static int dihos_cmd_hw_acpi(dihos_shell_stage *stage)
{
    uint64_t rsdp = (k_bootinfo_ptr ? k_bootinfo_ptr->acpi_rsdp : 0u);

    if (stage->positional_count == 0u)
    {
        terminal_error("hardware acpi needs dump, hid, or i2c");
        return -1;
    }

    if (!rsdp)
    {
        terminal_error("ACPI RSDP is unavailable");
        return -1;
    }

    if (strcmp(stage->positional[0], "dump") == 0)
    {
        acpi_dump_all(rsdp);
        return 0;
    }
    if (strcmp(stage->positional[0], "hid") == 0)
    {
        acpi_probe_hid_from_rsdp(rsdp);
        return 0;
    }
    if (strcmp(stage->positional[0], "i2c") == 0)
    {
        acpi_probe_i2c_from_rsdp(rsdp);
        return 0;
    }

    terminal_error("unknown hardware acpi mode");
    return -1;
}

static int dihos_cmd_hw_touchpad(dihos_shell_stage *stage)
{
    const hidi2c_device *kbd = i2c1_hidi2c_keyboard();
    const hidi2c_device *tpd = i2c1_hidi2c_touchpad();
    uint64_t rsdp = (k_bootinfo_ptr ? k_bootinfo_ptr->acpi_rsdp : 0u);

    if (stage->positional_count == 0u)
    {
        terminal_error("hardware touchpad needs status, wake, ps0, or dsm");
        return -1;
    }

    if (strcmp(stage->positional[0], "status") == 0)
    {
        if (kbd)
        {
            terminal_print("keyboard:");
            dihos_print_label_value("  name: ", kbd->name ? kbd->name : "unknown");
            dihos_print_label_hex32("  addr: ", kbd->i2c_addr_7bit);
            dihos_print_label_hex32("  desc_reg: ", kbd->hid_desc_reg);
            terminal_print_inline("  online: ");
            terminal_print_inline(kbd->online ? "yes\n" : "no\n");
        }

        if (tpd)
        {
            terminal_print("touchpad:");
            dihos_print_label_value("  name: ", tpd->name ? tpd->name : "unknown");
            dihos_print_label_hex32("  addr: ", tpd->i2c_addr_7bit);
            dihos_print_label_hex32("  desc_reg: ", tpd->hid_desc_reg);
            terminal_print_inline("  online: ");
            terminal_print_inline(tpd->online ? "yes\n" : "no\n");
            terminal_print_inline("  report_desc_len: ");
            dihos_print_dec_value(tpd->report_desc_len);
            terminal_print_inline("\n");
        }

        if (!kbd && !tpd)
            terminal_warn("no HID-I2C devices are currently cached");
        return 0;
    }

    if (!rsdp)
    {
        terminal_error("ACPI RSDP is unavailable");
        return -1;
    }

    if (dihos_require_unsafe(stage, "hardware touchpad") != 0)
        return -1;

    if (strcmp(stage->positional[0], "wake") == 0)
        return touchpad_try_wake_from_acpi(rsdp);
    if (strcmp(stage->positional[0], "ps0") == 0)
        return touchpad_run_ps0(rsdp);
    if (strcmp(stage->positional[0], "dsm") == 0)
        return touchpad_run_dsm(rsdp);

    terminal_error("unknown hardware touchpad mode");
    return -1;
}

static int dihos_cmd_hw_gpio(dihos_shell_stage *stage)
{
    const char *pin_text = dihos_stage_named(stage, "pin");
    uint32_t pin = 0;

    if (stage->positional_count == 0u)
    {
        terminal_error("hardware gpio needs read, mode, or write");
        return -1;
    }

    if (!pin_text || dihos_parse_u32(pin_text, &pin) != 0)
    {
        terminal_error("hardware gpio needs pin=VALUE");
        return -1;
    }

    if (strcmp(stage->positional[0], "read") == 0)
    {
        uint32_t level = 0;
        if (gpio_read(pin, &level) != 0)
        {
            terminal_error("gpio read failed");
            return -1;
        }

        dihos_print_label_hex32("pin: ", pin);
        dihos_print_label_hex32("value: ", level);
        return 0;
    }

    if (dihos_require_unsafe(stage, "hardware gpio") != 0)
        return -1;

    if (strcmp(stage->positional[0], "mode") == 0)
    {
        const char *dir = dihos_stage_named(stage, "dir");
        int rc = -1;

        if (!dir)
        {
            terminal_error("hardware gpio mode needs dir=in or dir=out");
            return -1;
        }

        if (strcmp(dir, "in") == 0 || strcmp(dir, "input") == 0)
            rc = gpio_set_input(pin);
        else if (strcmp(dir, "out") == 0 || strcmp(dir, "output") == 0)
            rc = gpio_set_output(pin);
        else
            rc = -1;

        if (rc != 0)
        {
            terminal_error("gpio mode change failed");
            return -1;
        }

        terminal_success("gpio mode updated");
        return 0;
    }

    if (strcmp(stage->positional[0], "write") == 0)
    {
        const char *value_text = dihos_stage_named(stage, "value");
        gpio_value value = GPIO_VALUE_LOW;

        if (!value_text)
        {
            terminal_error("hardware gpio write needs value=0 or value=1");
            return -1;
        }

        if (strcmp(value_text, "1") == 0 || strcmp(value_text, "high") == 0)
            value = GPIO_VALUE_HIGH;
        else if (strcmp(value_text, "0") == 0 || strcmp(value_text, "low") == 0)
            value = GPIO_VALUE_LOW;
        else
        {
            terminal_error("invalid gpio value");
            return -1;
        }

        if (gpio_write(pin, value) != 0)
        {
            terminal_error("gpio write failed");
            return -1;
        }

        terminal_success("gpio write complete");
        return 0;
    }

    terminal_error("unknown hardware gpio mode");
    return -1;
}

static int dihos_char_equal_fold(char a, char b)
{
    return dihos_lower_ascii(a) == dihos_lower_ascii(b);
}

static int dihos_strstr_ci(const char *haystack, const char *needle)
{
    uint32_t needle_len = 0u;

    if (!haystack || !needle)
        return 0;
    if (!needle[0])
        return 1;

    needle_len = (uint32_t)strlen(needle);
    for (uint32_t i = 0u; haystack[i]; ++i)
    {
        uint32_t j = 0u;
        while (j < needle_len && haystack[i + j] &&
               dihos_char_equal_fold(haystack[i + j], needle[j]))
            ++j;
        if (j == needle_len)
            return 1;
    }

    return 0;
}

static int dihos_text_resolve_lines(const dihos_shell_stage *stage, uint32_t *out_lines)
{
    const char *lines_text = dihos_stage_named(stage, "lines");
    uint32_t lines = 10u;

    if (!lines_text && stage->positional_count > 0u)
    {
        const char *pos = stage->positional[0];
        if (pos && pos[0] == '-' && pos[1] >= '0' && pos[1] <= '9')
            lines_text = pos + 1u;
        else
            lines_text = pos;
    }

    if (lines_text && dihos_parse_u32(lines_text, &lines) != 0)
        return -1;

    if (lines == 0u)
        lines = 1u;

    if (lines > DIHOS_SHELL_TAIL_RING_MAX)
        lines = DIHOS_SHELL_TAIL_RING_MAX;

    *out_lines = lines;
    return 0;
}

static int dihos_cmd_text_head(dihos_shell_stage *stage)
{
    uint32_t lines = 10u;
    uint32_t start = 0u;
    uint32_t i = 0u;
    uint32_t printed = 0u;

    if (dihos_require_stdin(stage, "text head needs piped stdin") != 0)
        return -1;

    if (dihos_text_resolve_lines(stage, &lines) != 0)
    {
        terminal_error("invalid lines value");
        return -1;
    }

    for (i = 0u; i < stage->stdin_len && printed < lines; ++i)
    {
        if (stage->stdin_text[i] == '\n')
        {
            dihos_emit_text_span(stage->stdin_text + start, i - start, 1u);
            start = i + 1u;
            ++printed;
        }
    }

    if (printed < lines && start < stage->stdin_len)
        dihos_emit_text_span(stage->stdin_text + start, stage->stdin_len - start, 1u);

    return 0;
}

static int dihos_cmd_text_tail(dihos_shell_stage *stage)
{
    uint32_t lines = 10u;
    uint32_t starts[DIHOS_SHELL_TAIL_RING_MAX];
    uint32_t count = 0u;
    uint32_t ring_index = 0u;
    uint32_t line_start = 0u;
    uint32_t i = 0u;
    uint32_t begin = 0u;

    if (dihos_require_stdin(stage, "text tail needs piped stdin") != 0)
        return -1;

    if (dihos_text_resolve_lines(stage, &lines) != 0)
    {
        terminal_error("invalid lines value");
        return -1;
    }

    starts[0] = 0u;
    count = 1u;

    for (i = 0u; i < stage->stdin_len; ++i)
    {
        if (stage->stdin_text[i] != '\n')
            continue;

        line_start = i + 1u;
        if (line_start >= stage->stdin_len)
            continue;

        if (count < lines)
        {
            starts[count++] = line_start;
        }
        else
        {
            starts[ring_index] = line_start;
            ring_index = (ring_index + 1u) % lines;
        }
    }

    if (count >= lines)
        begin = starts[ring_index % lines];
    else
        begin = starts[0];

    if (begin < stage->stdin_len)
    {
        terminal_print_inline(stage->stdin_text + begin);
        if (stage->stdin_text[stage->stdin_len - 1u] != '\n')
            terminal_print_inline("\n");
    }

    return 0;
}

static int dihos_cmd_text_match(dihos_shell_stage *stage)
{
    const char *needle = dihos_stage_named(stage, "needle");
    if (!needle) needle = dihos_stage_named(stage, "match");
    uint32_t start = 0u;
    uint32_t i = 0u;
    uint32_t line_no = 1u;
    uint8_t ignore_case = dihos_is_yes(dihos_stage_named(stage, "ignore_case"));
    uint8_t invert = dihos_is_yes(dihos_stage_named(stage, "invert"));
    uint8_t number = dihos_is_yes(dihos_stage_named(stage, "number"));

    if (dihos_require_stdin(stage, "text match needs piped stdin") != 0)
        return -1;

    if (!needle && stage->positional_count > 0u)
        needle = stage->positional[0];

    if (!needle || !needle[0])
    {
        terminal_error("text match needs match=TEXT");
        return -1;
    }

    for (i = 0u; i <= stage->stdin_len && start < stage->stdin_len; ++i)
    {
        if (i != stage->stdin_len && stage->stdin_text[i] != '\n')
            continue;

        {
            char line[512];
            uint32_t len = i - start;
            if (len >= sizeof(line))
                len = (uint32_t)sizeof(line) - 1u;
            memcpy(line, stage->stdin_text + start, len);
            line[len] = 0;

            {
                int matched = ignore_case ? dihos_strstr_ci(line, needle) : (strstr(line, needle) != 0);
                if (invert)
                    matched = !matched;
                if (matched)
                {
                    if (number)
                    {
                        dihos_print_dec_value(line_no);
                        terminal_print_inline(":");
                    }
                    terminal_print(line);
                }
            }
        }

        start = i + 1u;
        ++line_no;
    }

    return 0;
}

static int dihos_cmd_text_count(dihos_shell_stage *stage)
{
    const char *mode = dihos_stage_named(stage, "mode");
    uint64_t count = 0u;
    uint32_t i = 0u;
    uint8_t in_word = 0u;

    if (dihos_require_stdin(stage, "text count needs piped stdin") != 0)
        return -1;

    if (!mode || strcmp(mode, "lines") == 0)
    {
        for (i = 0u; i < stage->stdin_len; ++i)
            if (stage->stdin_text[i] == '\n')
                ++count;

        if (stage->stdin_len > 0u && stage->stdin_text[stage->stdin_len - 1u] != '\n')
            ++count;
    }
    else if (strcmp(mode, "chars") == 0)
    {
        count = stage->stdin_len;
    }
    else if (strcmp(mode, "words") == 0)
    {
        for (i = 0u; i < stage->stdin_len; ++i)
        {
            if (dihos_is_space(stage->stdin_text[i]))
                in_word = 0u;
            else if (!in_word)
            {
                in_word = 1u;
                ++count;
            }
        }
    }
    else
    {
        terminal_error("invalid count mode");
        return -1;
    }

    terminal_print_inline("count: ");
    dihos_print_dec_value(count);
    terminal_print_inline("\n");
    return 0;
}

static void dihos_count_text_units(const char *text, uint32_t len, uint64_t *lines, uint64_t *words, uint64_t *chars)
{
    uint8_t in_word = 0u;

    if (lines)
        *lines = 0u;
    if (words)
        *words = 0u;
    if (chars)
        *chars = len;

    for (uint32_t i = 0u; i < len; ++i)
    {
        if (text[i] == '\n' && lines)
            (*lines)++;

        if (dihos_is_space(text[i]))
            in_word = 0u;
        else if (!in_word)
        {
            in_word = 1u;
            if (words)
                (*words)++;
        }
    }

    if (lines && len > 0u && text[len - 1u] != '\n')
        (*lines)++;
}

static int dihos_line_compare(const char *a, const char *b)
{
    return strcmp(a ? a : "", b ? b : "");
}

static int dihos_cmd_text_sort(dihos_shell_stage *stage)
{
    char lines[96][256];
    uint32_t line_count = 0u;
    uint32_t start = 0u;

    if (dihos_require_stdin(stage, "sort needs piped stdin") != 0)
        return -1;

    for (uint32_t i = 0u; i <= stage->stdin_len && start < stage->stdin_len && line_count < 96u; ++i)
    {
        if (i != stage->stdin_len && stage->stdin_text[i] != '\n')
            continue;

        {
            uint32_t len = i - start;
            if (len >= sizeof(lines[0]))
                len = (uint32_t)sizeof(lines[0]) - 1u;
            memcpy(lines[line_count], stage->stdin_text + start, len);
            lines[line_count][len] = 0;
            ++line_count;
            start = i + 1u;
        }
    }

    for (uint32_t i = 1u; i < line_count; ++i)
    {
        char tmp[256];
        uint32_t j = i;
        dihos_copy_trunc(tmp, sizeof(tmp), lines[i]);
        while (j > 0u && dihos_line_compare(lines[j - 1u], tmp) > 0)
        {
            dihos_copy_trunc(lines[j], sizeof(lines[j]), lines[j - 1u]);
            --j;
        }
        dihos_copy_trunc(lines[j], sizeof(lines[j]), tmp);
    }

    for (uint32_t i = 0u; i < line_count; ++i)
        terminal_print(lines[i]);

    if (line_count == 96u)
        terminal_warn("sort output truncated at 96 lines");
    return 0;
}

static int dihos_cmd_text_uniq(dihos_shell_stage *stage)
{
    char prev[512];
    uint8_t have_prev = 0u;
    uint32_t start = 0u;

    if (dihos_require_stdin(stage, "uniq needs piped stdin") != 0)
        return -1;

    prev[0] = 0;
    for (uint32_t i = 0u; i <= stage->stdin_len && start < stage->stdin_len; ++i)
    {
        if (i != stage->stdin_len && stage->stdin_text[i] != '\n')
            continue;

        {
            char line[512];
            uint32_t len = i - start;
            if (len >= sizeof(line))
                len = (uint32_t)sizeof(line) - 1u;
            memcpy(line, stage->stdin_text + start, len);
            line[len] = 0;

            if (!have_prev || strcmp(prev, line) != 0)
            {
                terminal_print(line);
                dihos_copy_trunc(prev, sizeof(prev), line);
                have_prev = 1u;
            }
        }
        start = i + 1u;
    }

    return 0;
}

static int dihos_cmd_text_tee(dihos_shell_stage *stage)
{
    char friendly[DIHOS_SHELL_PATH_CAP];
    char raw[DIHOS_SHELL_PATH_CAP];
    KFile file;
    uint32_t wrote = 0u;
    uint32_t flags = KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC;

    if (dihos_require_stdin(stage, "tee needs piped stdin") != 0)
        return -1;

    if (stage->positional_count > 0u)
    {
        if (dihos_is_yes(dihos_stage_named(stage, "append")))
            flags = KFILE_WRITE | KFILE_CREATE | KFILE_APPEND;

        if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
        {
            terminal_error("invalid path");
            return -1;
        }

        if (dihos_check_write_path(friendly, dihos_stage_has_unsafe(stage), 0)) return -1;

        if (kfile_open(&file, raw, flags) != 0)
        {
            terminal_error("tee cannot open output file");
            return -1;
        }

        if (stage->stdin_len > 0u &&
            kfile_write(&file, stage->stdin_text, stage->stdin_len, &wrote) != 0)
        {
            kfile_close(&file);
            terminal_error("tee write failed");
            return -1;
        }
        kfile_close(&file);
    }

    terminal_print_inline(stage->stdin_text);
    if (stage->stdin_len > 0u && stage->stdin_text[stage->stdin_len - 1u] != '\n')
        terminal_print_inline("\n");
    return 0;
}

static int dihos_cmd_text_yes(dihos_shell_stage *stage)
{
    const char *count_text = dihos_stage_named(stage, "count");
    char text[256];
    uint32_t count = 10u;

    if (count_text && dihos_parse_u32(count_text, &count) != 0)
    {
        terminal_error("yes count must be an integer");
        return -1;
    }
    if (count > 256u)
        count = 256u;

    if (stage->positional_count > 0u)
    {
        if (dihos_join_positionals(stage, 0u, text, sizeof(text)) != 0)
        {
            terminal_error("yes text is too long");
            return -1;
        }
    }
    else
    {
        dihos_copy_trunc(text, sizeof(text), "y");
    }

    for (uint32_t i = 0u; i < count; ++i)
        terminal_print(text);
    return 0;
}

static int dihos_pick_field(const char *text, uint32_t start, uint32_t end,
                            uint32_t field, int spaces, const char *delimiter, uint32_t width,
                            uint32_t *offset, uint32_t *length)
{
    uint32_t cursor = start;
    uint32_t current = 1;
    if (spaces)
    {
        while (cursor < end && (text[cursor] == ' ' || text[cursor] == '\t')) ++cursor;
        for (; cursor < end; ++current)
        {
            const uint32_t first = cursor;
            while (cursor < end && text[cursor] != ' ' && text[cursor] != '\t') ++cursor;
            if (current == field)
            {
                *offset = first;
                *length = cursor - first;
                return 1;
            }
            while (cursor < end && (text[cursor] == ' ' || text[cursor] == '\t')) ++cursor;
        }
    }
    else
    {
        uint32_t first = start;
        while (cursor <= end)
        {
            if (cursor < end && (width > end - cursor || memcmp(text + cursor, delimiter, width)))
            {
                ++cursor;
                continue;
            }
            if (current++ == field)
            {
                *offset = first;
                *length = cursor - first;
                return 1;
            }
            if (cursor == end) break;
            cursor += width;
            first = cursor;
        }
    }
    return 0;
}

static int dihos_cmd_text_cut(dihos_shell_stage *stage)
{
    const char *field_text = dihos_stage_named(stage, "field");
    const char *delim_text = dihos_stage_named(stage, "delim");
    uint32_t field = 1u;
    uint32_t start = 0u;
    const int spaces = delim_text && !strcmp(delim_text, "space");
    const char *delimiter = !delim_text ? "," : !strcmp(delim_text, "tab") ? "\t" : delim_text;
    if (!strncmp(delimiter, "literal:", 8u)) delimiter += 8u;
    const uint32_t width = (uint32_t)strlen(delimiter);

    if (dihos_require_stdin(stage, "text field needs piped input")) return -1;
    if (!field_text && stage->positional_count) field_text = stage->positional[0];
    if (!field_text || dihos_parse_u32(field_text, &field) || !field)
    {
        terminal_error("text field needs a field number starting at 1");
        return -1;
    }
    if (!width || strchr(delimiter, '\n') || strchr(delimiter, '\r'))
    {
        terminal_error("The delimiter must be nonempty and fit on one line.");
        return -1;
    }

    for (uint32_t i = 0; i <= stage->stdin_len && start < stage->stdin_len; ++i)
    {
        if (i != stage->stdin_len && stage->stdin_text[i] != '\n') continue;
        const char *text = stage->stdin_text;
        const uint32_t end = i > start && text[i - 1u] == '\r' ? i - 1u : i;
        uint32_t offset, length;
        if (dihos_pick_field(text, start, end, field, spaces, delimiter, width, &offset, &length))
            dihos_emit_text_span(text + offset, length, 1u);
        start = i + 1u;
    }

    return 0;
}

static void dihos_emit_hexdump_bytes(const uint8_t *data, uint32_t len, uint32_t base_offset)
{
    uint32_t offset = 0u;

    while (offset < len)
    {
        uint32_t take = len - offset;
        if (take > 16u)
            take = 16u;

        terminal_print_inline_hex32(base_offset + offset);
        terminal_print_inline(":");
        for (uint32_t i = 0u; i < take; ++i)
        {
            terminal_print_inline(" ");
            terminal_print_inline_hex8(data[offset + i]);
        }
        terminal_print_inline("\n");
        offset += take;
    }
}

static int dihos_cmd_file_hexdump(dihos_shell_stage *stage)
{
    const char *max_text = dihos_stage_named(stage, "max");
    uint32_t max_bytes = 512u;

    if (max_text && dihos_parse_u32(max_text, &max_bytes) != 0)
    {
        terminal_error("hexdump max must be an integer");
        return -1;
    }
    if (max_bytes > 4096u)
        max_bytes = 4096u;

    if (stage->has_stdin)
    {
        uint32_t len = stage->stdin_len < max_bytes ? stage->stdin_len : max_bytes;
        dihos_emit_hexdump_bytes((const uint8_t *)stage->stdin_text, len, 0u);
        return 0;
    }

    if (stage->positional_count > 0u)
    {
        char friendly[DIHOS_SHELL_PATH_CAP];
        char raw[DIHOS_SHELL_PATH_CAP];
        KFile file;
        uint8_t buf[256];
        uint32_t offset = 0u;

        if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
        {
            terminal_error("invalid path");
            return -1;
        }
        if (kfile_open(&file, raw, KFILE_READ) != 0)
        {
            terminal_error("hexdump cannot open file");
            return -1;
        }
        while (offset < max_bytes)
        {
            uint32_t want = max_bytes - offset;
            uint32_t got = 0u;
            if (want > sizeof(buf))
                want = (uint32_t)sizeof(buf);
            if (kfile_read(&file, buf, want, &got) != 0 || got == 0u)
                break;
            dihos_emit_hexdump_bytes(buf, got, offset);
            offset += got;
        }
        kfile_close(&file);
        return 0;
    }

    terminal_error("hexdump needs a path or piped stdin");
    return -1;
}

static int dihos_is_printable_ascii(char ch)
{
    return ch >= 32 && ch <= 126;
}

static void dihos_strings_feed_char(char ch, char *buf, uint32_t *len, uint32_t min)
{
    if (dihos_is_printable_ascii(ch))
    {
        if (*len + 1u < 160u)
        {
            buf[*len] = ch;
            (*len)++;
            buf[*len] = 0;
        }
        return;
    }

    if (*len >= min)
        terminal_print(buf);
    *len = 0u;
    buf[0] = 0;
}

static int dihos_cmd_file_strings(dihos_shell_stage *stage)
{
    const char *min_text = dihos_stage_named(stage, "min");
    uint32_t min_len = 4u;
    char seq[160];
    uint32_t seq_len = 0u;

    if (min_text && dihos_parse_u32(min_text, &min_len) != 0)
    {
        terminal_error("strings min must be an integer");
        return -1;
    }
    if (min_len == 0u)
        min_len = 1u;
    if (min_len > 64u)
        min_len = 64u;

    seq[0] = 0;
    if (stage->has_stdin)
    {
        for (uint32_t i = 0u; i < stage->stdin_len; ++i)
            dihos_strings_feed_char(stage->stdin_text[i], seq, &seq_len, min_len);
        dihos_strings_feed_char(0, seq, &seq_len, min_len);
        return 0;
    }

    if (stage->positional_count > 0u)
    {
        char friendly[DIHOS_SHELL_PATH_CAP];
        char raw[DIHOS_SHELL_PATH_CAP];
        KFile file;
        char buf[256];

        if (dihos_resolve_raw_path(stage->positional[0], friendly, raw) != 0)
        {
            terminal_error("invalid path");
            return -1;
        }
        if (kfile_open(&file, raw, KFILE_READ) != 0)
        {
            terminal_error("strings cannot open file");
            return -1;
        }
        for (;;)
        {
            uint32_t got = 0u;
            if (kfile_read(&file, buf, (uint32_t)sizeof(buf), &got) != 0 || got == 0u)
                break;
            for (uint32_t i = 0u; i < got; ++i)
                dihos_strings_feed_char(buf[i], seq, &seq_len, min_len);
        }
        kfile_close(&file);
        dihos_strings_feed_char(0, seq, &seq_len, min_len);
        return 0;
    }

    terminal_error("strings needs a path or piped stdin");
    return -1;
}

static int dihos_cmd_test_assert(dihos_shell_stage *stage)
{
    const char *mode = stage->positional_count > 0u ? stage->positional[0] : "";
    const char *path = stage->positional_count > 1u ? stage->positional[1] : "";
    int kind = 0;
    int ok = 0;

    if (!mode[0] || !path[0])
    {
        terminal_error("assert needs exists|isfile|isdir PATH");
        return -1;
    }

    kind = dihos_path_kind_friendly(path);
    if (strcmp(mode, "exists") == 0)
        ok = kind != 0;
    else if (strcmp(mode, "isfile") == 0)
        ok = kind == 1;
    else if (strcmp(mode, "isdir") == 0)
        ok = kind == 2;
    else
    {
        terminal_error("assert condition must be exists, isfile, or isdir");
        return -1;
    }

    if (!ok)
    {
        terminal_error("assert failed");
        return -1;
    }

    terminal_success("assert passed");
    return 0;
}

static int dihos_cmd_test_assert_eq(dihos_shell_stage *stage)
{
    if (stage->positional_count < 2u)
    {
        terminal_error("test equal needs two values");
        return -1;
    }

    if (strcmp(stage->positional[0], stage->positional[1]) != 0)
    {
        terminal_error("test equal failed");
        return -1;
    }

    terminal_success("test equal passed");
    return 0;
}

static int dihos_cmd_test_fail(dihos_shell_stage *stage)
{
    char msg[256];

    if (stage->positional_count > 0u && dihos_join_positionals(stage, 0u, msg, sizeof(msg)) == 0)
        terminal_error(msg);
    else
        terminal_error("fail");
    return -1;
}

static int dihos_cmd_process_selftest(dihos_shell_stage *stage)
{
    (void)stage;
#if defined(DIHOS_ARCH_AARCH64) || defined(KERNEL_ARCH_AA64) || defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
    uint64_t status = 0u;
    int rc = aa64_user_selftest(&status);

    if (rc != 0)
    {
        terminal_error("EL0 process self-test failed rc=");
        terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
        terminal_print(" status=");
        terminal_print_inline_hex64(status);
        return -1;
    }
    terminal_success("EL0 process self-test passed status=");
    terminal_print_inline_hex64(status);
    return 0;
#else
    terminal_error("EL0 process self-test is only available on AArch64");
    return -1;
#endif
}

static int dihos_cmd_gpu_ui(dihos_shell_stage *stage)
{
    const char *mode=stage->positional_count?stage->positional[0]:"status";
    if(stage->positional_count>1u)return -1;
    if(strcmp(mode,"status")) {
        if(kgfx_gpu_ui_busy()){terminal_warn("GPU UI job still owns its resources; retry after completion");return -1;}
        if(!strcmp(mode,"on"))kgfx_gpu_ui_enable(1u);
        else if(!strcmp(mode,"off"))kgfx_gpu_ui_enable(0u);
        else return -1;
    }
    const uint32_t status=kgfx_gpu_ui_status();
    terminal_print(status==0u?"GPU UI disabled":status==1u?"GPU UI armed; native pixel verification pending":
        status==2u?"GPU UI active; native pixel verification passed":"GPU UI failed verification or submission; CPU rasterization active");
    terminal_print(kgfx_gpu_ui_busy()?" job=in-flight":" job=idle");
    terminal_print(" popup-blur=");
    terminal_print(gpu_compositor_popup_filter_mode());
    terminal_print(" gpu-blur-submissions=");
    terminal_print_inline_hex32(gpu_compositor_popup_filter_submissions());
    terminal_print(" last-open-popup-pixels=");
    terminal_print(gpu_compositor_popup_probe());
    if(status==3u) {
        kgfx_gpu_ui_diagnostic diagnostic;kgfx_gpu_ui_diagnostic_read(&diagnostic);
        terminal_print(diagnostic.foreground?" failure-pass=foreground":" failure-pass=window");
        if(diagnostic.parity) {
            terminal_print(" pixel-x/y expected/actual=");
            terminal_print_inline_hex32(diagnostic.x);terminal_print_inline_hex32(diagnostic.y);
            terminal_print_inline_hex32(diagnostic.expected);terminal_print_inline_hex32(diagnostic.actual);
        } else {
            terminal_print(" submission-error (signed32)=");
            terminal_print_inline_hex32((uint32_t)diagnostic.error);
        }
    }
    terminal_flush_log();return 0;
}

static int dihos_cmd_renderbench(dihos_shell_stage *stage)
{
    const char *mode=stage->positional_count?stage->positional[0]:"status";
    if(!strcmp(mode,"start")) {
        const kfb *fb=kgfx_info();uint32_t count=100u,width=fb?fb->width:0u,height=fb?fb->height:0u;
        if((stage->positional_count!=1u && stage->positional_count!=2u && stage->positional_count!=4u) ||
           (stage->positional_count>=2u && dihos_parse_u32(stage->positional[1],&count)) ||
           (stage->positional_count==4u && (dihos_parse_u32(stage->positional[2],&width) ||
                                          dihos_parse_u32(stage->positional[3],&height))) ||
           krenderbench_start(count,width,height)) {
            terminal_error("renderbench: use start 10|100|500 [width height] within the display bounds");return -1;
        }
        terminal_success("Renderer benchmark started; one-second warm-up, then 16 ms updates. Use renderbench status or stop.");
        return 0;
    }
    if(stage->positional_count>1u)return -1;
    if(!strcmp(mode,"stop"))krenderbench_stop();
    else if(!strcmp(mode,"idle"))krenderbench_animate(0u);
    else if(!strcmp(mode,"animate"))krenderbench_animate(1u);
    else if(!strcmp(mode,"reset"))kgfx_render_metrics_reset();
    else if(strcmp(mode,"status"))return -1;
    krenderbench_report report;krenderbench_read(&report);
    kgfx_render_metrics metrics;kgfx_render_metrics_read(&metrics);
    terminal_print(report.active?"renderbench running":"renderbench stopped");
#define RBVAL(label,value) do { terminal_print(" " label "=");dihos_print_dec_value(value); } while(0)
    RBVAL("buttons",report.buttons);RBVAL("width",report.width);RBVAL("height",report.height);
    RBVAL("elapsed-ms",report.elapsed_ms);RBVAL("animate",report.animate);RBVAL("clicks",report.clicks);
    RBVAL("scene-samples",report.scene_samples);RBVAL("scene-p95-us",report.scene_p95_us);
    RBVAL("present-samples",report.present_samples);RBVAL("present-p95-us",report.present_p95_us);
    RBVAL("present-over-16667us",report.present_over_budget);
    RBVAL("gpu-job-samples",report.gpu_samples);RBVAL("gpu-job-p95-us",report.gpu_p95_us);
    RBVAL("gpu-job-over-16667us",report.gpu_over_budget);
    RBVAL("calls",metrics.calls);RBVAL("base-idle-calls",metrics.idle_calls);
    RBVAL("layer-builds",metrics.layer_builds);RBVAL("layer-pixels",metrics.layer_paint_pixels);
    RBVAL("layer-clean-bytes",metrics.layer_clean_bytes);RBVAL("objects-visited",metrics.objects_visited);
    RBVAL("objects-drawn",metrics.objects_drawn);RBVAL("objects-occluded",metrics.objects_occluded);
    RBVAL("present-bytes",metrics.present_bytes);RBVAL("flush-bytes",metrics.flush_bytes);
    RBVAL("last-scene-us",metrics.last_total_us);RBVAL("last-base-paint-us",metrics.last_paint_us);
    RBVAL("gpu-ui-state",kgfx_gpu_ui_status());RBVAL("gpu-ui-jobs",metrics.gpu_jobs);
    RBVAL("gpu-ui-draws",metrics.gpu_draws);RBVAL("gpu-ui-vertices",metrics.gpu_vertices);
    RBVAL("gpu-upload-bytes",metrics.gpu_upload_bytes);RBVAL("gpu-parity-failures",metrics.gpu_parity_failures);
    RBVAL("gpu-submit-errors",metrics.gpu_submit_errors);
    RBVAL("last-gpu-job-us",metrics.gpu_last_job_us);RBVAL("max-gpu-job-us",metrics.gpu_max_job_us);
    terminal_print(" gpu-last-error=");if(metrics.gpu_last_error<0)terminal_print_inline("-");
    dihos_print_dec_value(metrics.gpu_last_error<0?(uint64_t)(-(int64_t)metrics.gpu_last_error):(uint64_t)metrics.gpu_last_error);
#undef RBVAL
    terminal_print(gpu_compositor_core_ready()?" GPU composition active":" CPU fallback active");
    terminal_flush_log();return 0;
}

static int dihos_cmd_gpu_render_status(dihos_shell_stage *stage)
{
    gpu_render_status status = {0};
    const gpu_render_backend_info *backend;

    (void)stage;
    gpu_render_query_status(&status);
    backend = gpu_render_backend();
    terminal_print("GPU render ABI=");
    terminal_print_inline_hex64(status.abi_version);
    terminal_print(" core-pipelines=");
    terminal_print(gpu_compositor_core_ready() ?
                       "solid+textured" : "unavailable");
    terminal_print(" mode=");
    if (!status.accelerator_ready)
    {
        terminal_print("cpu-fallback");
        terminal_print(" (no hardware backend registered)");
        terminal_flush_log();
        return 0;
    }
    terminal_print("accelerated backend=");
    terminal_print(backend ? backend->name : "unknown");
    terminal_print(" caps=");
    terminal_print_inline_hex64(status.capabilities);
    terminal_flush_log();
    return 0;
}

static void dihos_mesart_visual_release(void)
{
    dihos_process_handle process;

    if (!G_mesart_visual.active)
        return;
    gpu_core_mesart_3d_discard_cached();
    if (!G_mesart_visual.borrowed_core_pipeline)
    {
        process = G_mesart_visual.service.process;
        mesart_renderer_release(&G_mesart_visual.service);
        (void)dihos_process_reap(&G_mesart_processes, process);
    }
    G_mesart_visual = (dihos_mesart_visual_state){0};
}

uint8_t dihos_shell_mesart_visual_frame_busy(void)
{
    if (!G_mesart_visual.active)
        return 0u;
    if (!gpu_core_mesart_3d_busy() && G_mesart_visual.stop_requested)
    {
        dihos_mesart_visual_release();
        return 0u;
    }
    /* GPU work and cached presentation never suppress KGFX. The completed
     * shader surface is overlaid after the normal CPU frame instead. */
    return 0u;
}

void dihos_shell_mesart_visual_present_after_cpu(void)
{
    if (!G_mesart_visual.active || G_mesart_visual.stop_requested ||
        !G_mesart_visual.submitted)
        return;
    (void)gpu_core_mesart_3d_present_cached();
}

void dihos_shell_mesart_visual_submit_after_cpu(void)
{
    int rc;
    uint64_t fence = 0u;

    if (!G_mesart_visual.active || G_mesart_visual.stop_requested ||
        G_mesart_visual.submitted || gpu_core_mesart_3d_busy())
        return;
    rc = gpu_core_mesart_3d_kick(&G_mesart_visual.pipeline, &fence);
    if (rc == 0)
    {
        G_mesart_visual.submitted = 1u;
        return;
    }
    terminal_error("Mesart visual triangle stopped; GPU kick rc=");
    terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
    dihos_mesart_visual_release();
}

static void dihos_mesart_visual_abort_start(mesart_renderer_service *service)
{
    dihos_process_handle process;

    if (!service)
        return;
    process = service->process;
    (void)dihos_process_fault(&G_mesart_processes, process);
    mesart_renderer_release(service);
    (void)dihos_process_reap(&G_mesart_processes, process);
}

static int dihos_cmd_mesart_triangle(dihos_shell_stage *stage)
{
#if defined(DIHOS_ARCH_AARCH64) || defined(KERNEL_ARCH_AA64) || defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
    const char *mode = (stage && stage->positional_count) ?
        stage->positional[0] : "status";
    mesart_renderer_service service = {0};
    mesart_renderer_graphics_pipeline pipeline = {0};
    int rc;

    if (strcmp(mode, "status") == 0)
    {
        terminal_print("Mesart visual triangle=");
        terminal_print(G_mesart_visual.active ?
                       (G_mesart_visual.stop_requested ? "stopping" : "running") :
                       "stopped");
        terminal_print(" gpu-busy=");
        terminal_print(gpu_core_mesart_3d_busy() ? "yes" : "no");
        terminal_print(" frame-submitted=");
        terminal_print(G_mesart_visual.submitted ? "yes" : "no");
        terminal_print(" frame-ready=");
        terminal_print(gpu_core_mesart_3d_frame_ready() ? "yes" : "no");
        terminal_flush_log();
        return 0;
    }
    if (strcmp(mode, "stop") == 0)
    {
        if (!G_mesart_visual.active)
            terminal_print("Mesart visual triangle is already stopped");
        else if (gpu_core_mesart_3d_busy())
        {
            G_mesart_visual.stop_requested = 1u;
            terminal_print("Mesart visual triangle will stop after its current GPU fence");
        }
        else
        {
            dihos_mesart_visual_release();
            terminal_success("Mesart visual triangle stopped");
        }
        terminal_flush_log();
        return 0;
    }
    if (strcmp(mode, "start") != 0)
    {
        terminal_error("usage: gpu triangle start|stop|status");
        terminal_flush_log();
        return -1;
    }
    if (G_mesart_visual.active)
    {
        terminal_print("Mesart visual triangle is already running");
        terminal_flush_log();
        return 0;
    }
    if (G_mesart_selftest_consumed)
    {
        terminal_error("Mesart triangle must be the first renderer use after boot; reboot, then run gpu triangle start");
        terminal_flush_log();
        return -1;
    }

    /* Normal boots already own a persistent, verified compositor catalogue.
     * Reuse its textured pipeline instead of remapping the same fixed shader
     * aperture for a shell visual test. */
    {
        const mesart_renderer_graphics_pipeline *core =
            gpu_compositor_core_pipeline(
                GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED);
        if (core)
        {
            G_mesart_visual.pipeline = *core;
            G_mesart_visual.active = 1u;
            G_mesart_visual.borrowed_core_pipeline = 1u;
            terminal_success("Mesart core textured pipeline queued asynchronously; KGFX remains live");
            terminal_flush_log();
            return 0;
        }
    }

    /* Retain this one verified service for the visual lifetime. That avoids
     * both a live IOVA replacement and the old command's repeated diagnostic
     * allocation/release cycle. */
    G_mesart_selftest_consumed = 1u;
    dihos_process_init(&G_mesart_processes);
    rc = mesart_renderer_admit(&G_mesart_processes, "0:/OS/MesaRuntime",
                               &service);
    if (rc != 0)
        goto failed;
    if (dihos_process_set_running(&G_mesart_processes, service.process) != 0)
    {
        rc = -2;
        goto failed;
    }
    /* The visual path consumes only the verified MIR3/MPIP assets.  Do not
     * enter the Mesart stub or run its blocking CP write witness here: the
     * real render is submitted after this shell turn and completed by the
     * once-per-frame fence poll. `gpu mesart-test` retains the full EL0 and
     * syscall witness when that diagnostic is explicitly requested. */
    if (mesart_renderer_prepare_graphics_pipeline(
            &service, &(mesart_renderer_graphics_request){
                .fragment_texture_count = 1u,
            }, &pipeline) != 0 ||
        gpu_core_mesart_3d_preflight(&pipeline, &(uint32_t){0}) != 0)
    {
        rc = -5;
        goto failed;
    }
    if (dihos_process_exit(&G_mesart_processes, service.process) != 0)
    {
        rc = -6;
        goto failed;
    }
    G_mesart_visual.service = service;
    G_mesart_visual.pipeline = pipeline;
    G_mesart_visual.active = 1u;
    terminal_success("Mesart textured triangle queued asynchronously; KGFX remains live and composites the completed shader surface each frame");
    terminal_flush_log();
    return 0;

failed:
    terminal_error("Mesart visual triangle setup failed rc=");
    terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
    dihos_mesart_visual_abort_start(&service);
    terminal_flush_log();
    return -1;
#else
    (void)stage;
    terminal_error("Mesart visual triangle is only available on AArch64");
    return -1;
#endif
}

static int dihos_cmd_mesart_selftest(dihos_shell_stage *stage)
{
#if defined(DIHOS_ARCH_AARCH64) || defined(KERNEL_ARCH_AA64) || defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
    mesart_renderer_service service = {0};
    mesart_renderer_graphics_pipeline graphics_pipeline = {0};
    dihos_process_info info;
    gpu_scheduler_client scheduler_client;
    uint64_t status = 0u;
    uint64_t completed_fence = 0u;
    uint64_t bootstrap_gpu_va = 0u;
    uint64_t command_gpu_va = 0u;
    uint64_t resource_arena_gpu_va = 0u;
    uint64_t vertex_shader_gpu_va = 0u;
    uint64_t fragment_shader_gpu_va = 0u;
    uint32_t graphics_preflight_dwords = 0u;
    uint64_t graphics_fence = 0u;
    uint32_t shader_count = 0u;
    int enter_rc;
    int rc;

    if (dihos_stage_named(stage, "show"))
    {
        terminal_warn("gpu mesart-test show mode was removed; it used a blocking diagnostic loop");
        terminal_flush_log();
        return -1;
    }
    if (G_mesart_selftest_consumed)
    {
        terminal_warn("Mesart self-test is single-use per boot; reboot before running it again");
        terminal_flush_log();
        return 0;
    }
    G_mesart_selftest_consumed = 1u;

    dihos_process_init(&G_mesart_processes);
    rc = mesart_renderer_admit(&G_mesart_processes, "0:/OS/MesaRuntime",
                               &service);
    if (rc != 0)
    {
        terminal_error("Mesart admission rejected rc=");
        terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
        terminal_flush_log();
        return -1;
    }
    if (dihos_process_set_running(&G_mesart_processes, service.process) != 0)
    {
        terminal_error("Mesart admitted but could not enter RUNNING state");
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    enter_rc = aa64_user_enter_with_handler(&service.vm, service.image.entry_va,
                                            service.stack_top_va, &status,
                                            mesart_renderer_syscall, &service);
    if (enter_rc != 0 || (status & DIHOS_EL0_EXIT_FAULT) ||
        status != 0x4d535254u)
    {
        terminal_error("Mesart EL0 stub failed enter-rc=");
        terminal_print_inline_hex64((uint64_t)(uint32_t)(-enter_rc));
        terminal_print(" status=");
        terminal_print_inline_hex64(status);
        terminal_print(" mesart-op=");
        terminal_print_inline_hex64(service.last_syscall_operation);
        terminal_print(" mesart-rc=");
        terminal_print_inline_hex64(
            (uint64_t)(uint32_t)(-service.last_syscall_result));
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    if (mesart_renderer_test_complete_queued(&service) != 0)
    {
        terminal_error("Mesart queued test submission could not be completed");
        terminal_print(" backend-rc=");
        terminal_print_inline_hex64(
            (uint64_t)(uint32_t)(-service.last_backend_result));
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    if (service.shader_count != 0u &&
        mesart_renderer_prepare_graphics_pipeline(
            &service, &(mesart_renderer_graphics_request){0},
            &graphics_pipeline) != 0)
    {
        terminal_error("Mesart signed shader pair failed graphics preflight");
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    if (graphics_pipeline.ready &&
        (rc = gpu_core_mesart_3d_preflight(&graphics_pipeline,
                                            &graphics_preflight_dwords)) != 0)
    {
        terminal_error("Mesart A7xx 3D state preflight rejected signed pipeline");
        terminal_print(" 3d-preflight-rc=");
        terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    if (graphics_pipeline.ready &&
        (rc = gpu_core_mesart_3d_submit(&graphics_pipeline,
                                        &graphics_fence)) != 0)
    {
        terminal_error("Mesart signed A7xx triangle submission failed");
        terminal_print(" 3d-backend-rc=");
        terminal_print_inline_hex64((uint64_t)(uint32_t)(-rc));
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    completed_fence = service.command_buffer.completed_fence;
    if (dihos_process_exit(&G_mesart_processes, service.process) != 0 ||
        dihos_process_query(&G_mesart_processes, service.process, &info) != 0)
    {
        terminal_error("Mesart process supervisor finalization failed");
        (void)dihos_process_fault(&G_mesart_processes, service.process);
        mesart_renderer_release(&service);
        (void)dihos_process_reap(&G_mesart_processes, service.process);
        terminal_flush_log();
        return -1;
    }
    scheduler_client = service.scheduler_client;
    bootstrap_gpu_va = service.buffers[0].gpu_va;
    resource_arena_gpu_va = service.buffers[1].gpu_va;
    command_gpu_va = service.command_buffer.gpu_va;
    shader_count = service.shader_count;
    for (uint32_t i = 0u; i < shader_count; ++i)
    {
        if (service.shaders[i].stage == MESART_IR3_SHADER_VERTEX)
            vertex_shader_gpu_va = service.shaders[i].code_gpu_va;
        else if (service.shaders[i].stage == MESART_IR3_SHADER_FRAGMENT)
            fragment_shader_gpu_va = service.shaders[i].code_gpu_va;
    }
    mesart_renderer_release(&service);
    (void)dihos_process_reap(&G_mesart_processes, info.handle);
    terminal_success("Mesart Mesa runtime/winsys + ordered hardware resource-write/fence test passed status=");
    terminal_print_inline_hex64(status);
    terminal_print(" address-space=");
    terminal_print_inline_hex64(info.address_space_id);
    terminal_print(" scheduler-slot=");
    terminal_print_inline_hex64(scheduler_client.slot);
    terminal_print(" test-fence=");
    terminal_print_inline_hex64(completed_fence);
    terminal_print(" bootstrap-gpu-va=");
    terminal_print_inline_hex64(bootstrap_gpu_va);
    terminal_print(" command-gpu-va=");
    terminal_print_inline_hex64(command_gpu_va);
    terminal_print(" resource-arena-gpu-va=");
    terminal_print_inline_hex64(resource_arena_gpu_va);
    terminal_print(" signed-ir3-stages=");
    terminal_print_inline_hex64(shader_count);
    terminal_print(" vertex-ir3-gpu-va=");
    terminal_print_inline_hex64(vertex_shader_gpu_va);
    terminal_print(" fragment-ir3-gpu-va=");
    terminal_print_inline_hex64(fragment_shader_gpu_va);
    if (graphics_pipeline.ready)
    {
        terminal_print(" graphics-preflight=ready");
        terminal_print(" vertex-uniform-vec4s=");
        terminal_print_inline_hex64(graphics_pipeline.vertex_uniform_vec4s);
        terminal_print(" fragment-uniform-vec4s=");
        terminal_print_inline_hex64(graphics_pipeline.fragment_uniform_vec4s);
        terminal_print(" pipeline-reflection=");
        terminal_print(graphics_pipeline.pipeline_reflection_ready ? "ready" : "pending");
        terminal_print(" a7xx-3d-state-dwords=");
        terminal_print_inline_hex64(graphics_preflight_dwords);
        terminal_print(" a7xx-3d-triangle-fence=");
        terminal_print_inline_hex64(graphics_fence);
    }
    terminal_flush_log();
    return 0;
#else
    terminal_error("Mesart EL0 self-test is only available on AArch64");
    return -1;
#endif
}

static dihos_shell_session *dihos_shell_enter(dihos_shell_session *session)
{
    dihos_shell_session *previous = G_active_shell;
    G_active_shell = session ? session : &G_default_shell;
    return previous;
}

static void dihos_shell_leave(dihos_shell_session *previous)
{
    G_active_shell = previous ? previous : &G_default_shell;
}

static void dihos_shell_set_io_defaults(dihos_shell_session *session, const dihos_shell_io *io)
{
    memset(&session->io, 0, sizeof(session->io));
    if (io)
        session->io = *io;

    if (!session->io.print)
        session->io.print = dihos_shell_default_print;
    if (!session->io.print_inline)
        session->io.print_inline = dihos_shell_default_print_inline;
    if (!session->io.warn)
        session->io.warn = dihos_shell_default_warn;
    if (!session->io.error)
        session->io.error = dihos_shell_default_error;
    if (!session->io.success)
        session->io.success = dihos_shell_default_success;
    if (!session->io.clear)
        session->io.clear = dihos_shell_default_clear;
}

void dihos_shell_session_init(dihos_shell_session *session, const dihos_shell_io *io)
{
    dihos_shell_session *previous = 0;

    if (!session)
        return;

    memset(session, 0, sizeof(*session));
    dihos_shell_set_io_defaults(session, io);
    dihos_copy_trunc(session->cwd, sizeof(session->cwd), "/");
    previous = dihos_shell_enter(session);
    dihos_history_reset_browse();
    dihos_update_prompt();
    dihos_shell_leave(previous);
}

void dihos_shell_init(void)
{
    dihos_protection_reset();
    dihos_shell_clear_tables(&G_default_shell);
    dihos_shell_session_init(&G_default_shell, 0);
}

static int dihos_shell_execute_line_current(const char *line, const char *entered)
{
    char buffer[DIHOS_SHELL_LINE_CAP];
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0u;
    uint32_t i = 0u;
    uint8_t has_text = 0u;
    int rc = 0;

    if (!line)
        return 0;

    dihos_copy_trunc(buffer, sizeof(buffer), line);
    if (!buffer[0])
    {
        dihos_history_reset_browse();
        return 0;
    }

    for (i = 0u; buffer[i]; ++i)
    {
        if (!dihos_is_space(buffer[i]))
        {
            has_text = 1u;
            break;
        }
    }

    if (!has_text)
    {
        dihos_history_reset_browse();
        return 0;
    }

    if (entered) dihos_history_push(entered);

    if (dihos_tokenize(buffer, tokens, &count) != 0)
    {
        terminal_error("DIHOS parse error");
        return -1;
    }

    if (count == 0u)
        return 0;

    rc = dihos_execute_tokens(tokens, count, 0);
    dihos_update_prompt();
    return rc;
}

int dihos_shell_execute_prompt(dihos_shell_session *session, const char *line, const char *entered)
{
    char scratch[DIHOS_SHELL_LINE_CAP];
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0u;
    int standalone = 0;
    dihos_copy_trunc(scratch, sizeof(scratch), line);
    if (dihos_tokenize(scratch, tokens, &count) == 0 && count)
    {
        standalone = 1;
        for (uint32_t i = 0; i < count; ++i)
            if (tokens[i].type != DIHOS_TOK_WORD)
                standalone = 0;
    }
    session->interactive = (uint8_t)standalone;
    session->terminal_command = 1u;
    dihos_shell_session *previous = dihos_shell_enter(session);
    const int result = dihos_shell_execute_line_current(line, entered);
    dihos_shell_leave(previous);
    session->terminal_command = 0u;
    session->interactive = 0u;
    return result;
}

int dihos_shell_execute_interactive(dihos_shell_session *session, const char *line)
{
    int status;
    if (dihos_shell_background_prompt(session, line, &status)) return status;
    return dihos_shell_execute_prompt(session, line, line);
}

void dihos_shell_remember(dihos_shell_session *session, const char *line)
{
    dihos_shell_session *previous = dihos_shell_enter(session);
    dihos_history_push(line);
    dihos_shell_leave(previous);
}

// Substitution owns the final capture. Reject competing sinks and command
// chains before executing any stage, including when supplied via interpolation.
int dihos_shell_substitute(dihos_script_runner *runner, char *command)
{
    dihos_token tokens[DIHOS_SHELL_TOKEN_MAX];
    uint32_t count = 0;
    if (!runner || !runner->session || dihos_tokenize(command, tokens, &count) || !count)
        return -1;
    for (unsigned i = 0; i < count; ++i)
        if (tokens[i].type != DIHOS_TOK_WORD && !dihos_is_pipe(tokens[i].type) &&
            tokens[i].type != DIHOS_TOK_IN && tokens[i].type != DIHOS_TOK_REPLAY)
            return -1;
    dihos_shell_session *previous = dihos_shell_enter(runner->session);
    dihos_script_runner *outer = G_shell.script_runner;
    G_shell.script_runner = runner;
    int rc = dihos_execute_tokens(tokens, count, 1);
    G_shell.script_runner = outer;
    dihos_shell_leave(previous);
    return rc;
}

int dihos_shell_execute_script_line(dihos_shell_session *session, const char *line)
{
    dihos_shell_session *previous = dihos_shell_enter(session ? session : &G_default_shell);
    const int result = dihos_shell_execute_line_current(line, 0);
    dihos_shell_leave(previous);
    return result;
}

int dihos_shell_session_execute_line(dihos_shell_session *session, const char *line)
{
    dihos_shell_session *previous = dihos_shell_enter(session ? session : &G_default_shell);
    int rc = dihos_shell_execute_line_current(line, line);
    dihos_shell_leave(previous);
    return rc;
}

int dihos_shell_execute_line(const char *line)
{
    return dihos_shell_session_execute_line(&G_default_shell, line);
}

const char *dihos_shell_session_prompt(dihos_shell_session *session)
{
    dihos_shell_session *previous = 0;

    if (!session)
        session = &G_default_shell;

    previous = dihos_shell_enter(session);
    if (!G_shell.prompt[0])
        dihos_update_prompt();
    dihos_shell_leave(previous);
    return session->prompt;
}

const char *dihos_shell_prompt(void)
{
    return dihos_shell_session_prompt(&G_default_shell);
}

int dihos_shell_session_history_prev(dihos_shell_session *session, const char *current_text, char *out, uint32_t out_cap)
{
    if (!session)
        session = &G_default_shell;

    if (!out || out_cap == 0u || session->history_count == 0u)
        return 0;

    if (session->history_browse_index < 0)
    {
        dihos_copy_trunc(session->history_draft, sizeof(session->history_draft),
                         current_text ? current_text : "");
        session->history_browse_index = (int)session->history_count - 1;
    }
    else if (session->history_browse_index > 0)
    {
        session->history_browse_index--;
    }

    dihos_copy_trunc(out, out_cap, session->history[session->history_browse_index]);
    return 1;
}

int dihos_shell_history_prev(const char *current_text, char *out, uint32_t out_cap)
{
    return dihos_shell_session_history_prev(&G_default_shell, current_text, out, out_cap);
}

int dihos_shell_session_history_next(dihos_shell_session *session, const char *current_text, char *out, uint32_t out_cap)
{
    (void)current_text;

    if (!session)
        session = &G_default_shell;

    if (!out || out_cap == 0u || session->history_browse_index < 0)
        return 0;

    if (session->history_browse_index < (int)session->history_count - 1)
    {
        session->history_browse_index++;
        dihos_copy_trunc(out, out_cap, session->history[session->history_browse_index]);
        return 1;
    }

    session->history_browse_index = -1;
    dihos_copy_trunc(out, out_cap, session->history_draft);
    return 1;
}

int dihos_shell_history_next(const char *current_text, char *out, uint32_t out_cap)
{
    return dihos_shell_session_history_next(&G_default_shell, current_text, out, out_cap);
}

void dihos_shell_session_print(dihos_shell_session *session, const char *text)
{
    dihos_shell_output_print(session ? session : &G_default_shell, text);
}

void dihos_shell_session_print_inline(dihos_shell_session *session, const char *text)
{
    dihos_shell_output_print_inline(session ? session : &G_default_shell, text);
}

void dihos_shell_session_warn(dihos_shell_session *session, const char *text)
{
    dihos_shell_output_warn(session ? session : &G_default_shell, text);
}

void dihos_shell_session_error(dihos_shell_session *session, const char *text)
{
    dihos_shell_output_error(session ? session : &G_default_shell, text);
}

void dihos_shell_session_success(dihos_shell_session *session, const char *text)
{
    dihos_shell_output_success(session ? session : &G_default_shell, text);
}

int dihos_shell_session_console_text(dihos_shell_session *session, char *out, uint32_t out_cap)
{
    if (!out || out_cap == 0u)
        return -1;

    out[0] = 0;
    if (!session)
        session = &G_default_shell;

    if (session->io.console_text)
        return session->io.console_text(out, out_cap, session->io.user);

    return 0;
}

void dihos_shell_session_set_title(dihos_shell_session *session, const char *title)
{
    if (!session)
        session = &G_default_shell;

    if (session->io.set_title)
        session->io.set_title(title ? title : "", session->io.user);
}

#include "dihos_shell_protect.inc"

int dihos_terminal_write_allowed(const char *path)
{
    return path && !dihos_check_write_path(path, 0, 0);
}

#include "dihos_shell_tools.inc"
#include "dihos_shell_value_args.inc"

#include "dihos_shell_replay.inc"
#include "dihos_shell_archive.inc"
#include "dihos_shell_collections.inc"
#include "dihos_shell_join.inc"
#include "dihos_shell_columns.inc"

#include "dihos_shell_complete.inc"

#include "dihos_shell_text_stats.inc"

#include "dihos_shell_stream.inc"

#include "dihos_shell_gzip.inc"
