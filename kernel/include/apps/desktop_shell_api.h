#pragma once

#include <stdint.h>
#include "kwrappers/kgfx.h"

#ifdef __cplusplus
extern "C"
{
#endif

    typedef struct kfont kfont;

    void desktop_shell_init(const kfont *font);
    void desktop_profile_init(const kfont *font,int usb);
    const char *desktop_profile_path(const char *path);
    int desktop_session_frame(void);
    void desktop_shell_handle_input(void);
    int desktop_overview_frame(void);
    void desktop_shell_update(void);
    void desktop_shell_files_changed(const char *path);
    int desktop_shell_drop_file(const char *path,int x,int y,int released,int directory);
    void desktop_shell_recent(const char *path,int directory,int note);
    void desktop_shell_saved(const char *path);
    // Return nonzero if the shell handled the request. Otherwise use the built-in handler.
    int desktop_shell_open_associated(const char *path,int choose);
    void desktop_shell_capture_result(const char *status,const char *saved_path);
    int desktop_shell_local_date(uint32_t fields[6]);
    int desktop_shell_notify(const char *package,uint32_t task,const char *message);
    void desktop_shell_set_fps_visible(uint8_t visible);
    uint8_t desktop_shell_fps_visible(void);
    kgfx_obj_handle desktop_shell_fps_label(void);
    uint32_t desktop_shell_collect_gpu_foreground_roots(
        kgfx_obj_handle *out_roots, uint32_t capacity);

#ifdef __cplusplus
}
#endif
