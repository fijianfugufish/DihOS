#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

    struct kfont;
    typedef struct kimg kimg;

    typedef void (*sacx_runtime_print_fn)(const char *text, void *user);
    typedef struct sacx_network_stats {uint64_t slices,elapsed_ms,max_slice_ms;uint32_t active,queued;} sacx_network_stats;
    void sacx_runtime_get_network_stats(sacx_network_stats *out);
    void sacx_runtime_update_cursor(void);
    typedef void (*sacx_runtime_console_visible_fn)(uint8_t visible, void *user);
    struct sacx_terminal_io;
    typedef int (*sacx_runtime_terminal_fn)(uint32_t task_id, uint32_t operation,
                                           struct sacx_terminal_io *request, void *user);

    typedef struct sacx_runtime_io
    {
        sacx_runtime_print_fn print;
        sacx_runtime_console_visible_fn set_console_visible;
        void *user;
        sacx_runtime_terminal_fn terminal;
        uint8_t quiet_lifecycle;
    } sacx_runtime_io;

    enum
    {
        SACX_TASK_UNUSED = 0,
        SACX_TASK_READY = 1,
        SACX_TASK_SLEEPING = 2,
        SACX_TASK_EXITED = 3,
        SACX_TASK_FAULTED = 4,
    };

    typedef struct sacx_task_status
    {
        uint32_t task_id;
        uint32_t state;
        int32_t exit_status;
        uint64_t wake_tick;
        char message[128];
    } sacx_task_status;

    #define SACX_RUNTIME_TASK_CAPACITY 16u

    typedef struct sacx_task_info
    {
        uint32_t task_id;
        uint32_t state;
        uint32_t state_age;
        int32_t exit_status;
        uint64_t wake_tick;
        uint32_t arena_size;
        uint32_t image_size;
        uint32_t memory_size;
        uint32_t loaded_arch;
        uint32_t window_count;
        uint32_t gfx_count;
        uint32_t image_count;
        uint32_t preemptions;
        char friendly_path[128];
        char message[128];
    } sacx_task_info;

    int sacx_runtime_init(const struct kfont *font);
    void sacx_runtime_set_font(const struct kfont *font);
    void sacx_runtime_update(void);
    void sacx_runtime_network_poll(void);
    void sacx_runtime_panic_report(uint64_t pc,uint64_t lr,uint64_t sp);

    int sacx_runtime_launch(const char *raw_path,
                            const char *friendly_path,
                            const sacx_runtime_io *io,
                            uint32_t *out_task_id);
    int sacx_runtime_launch_ex(const char *raw_path,
                               const char *friendly_path,
                               const char *arg_raw_path,
                               const char *arg_friendly_path,
                               const sacx_runtime_io *io,
                               uint32_t *out_task_id);
    int sacx_runtime_launch_image(const char *raw_path,
                                  const char *friendly_path,
                                  const kimg *image,
                                  const sacx_runtime_io *io,
                                  uint32_t *out_task_id);

    void dihos_user_window_desktop_poll(void);
    int sacx_runtime_task_status(uint32_t task_id, sacx_task_status *out_status);
    uint32_t sacx_runtime_task_snapshot(sacx_task_info *out_items, uint32_t max_items);
    int sacx_runtime_task_has_window(uint32_t task_id);
    int sacx_runtime_task_focus(uint32_t task_id);
    int sacx_runtime_drop(const char *raw,int x,int y,int released,int directory);
    int sacx_runtime_task_cancel(uint32_t task_id, int32_t status, const char *message);
    int sacx_runtime_task_release(uint32_t task_id);

#ifdef __cplusplus
}
#endif
