#pragma once

#ifndef KBUTTON_H
#define KBUTTON_H

#include <stdint.h>
#include "kwrappers/colors.h"
#include "kwrappers/kgfx.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /*
     * Legacy widget API.
     * Kept for existing kernel apps and SACX compatibility; new UI work should
     * prefer the SACX UI backend APIs as they are added.
     */
    typedef struct
    {
        int idx;
    } kbutton_handle;

    typedef void (*kbutton_on_click_fn)(kbutton_handle button, void *user);

    enum { KBUTTON_CUSTOM, KBUTTON_STANDARD, KBUTTON_SELECTED, KBUTTON_CLOSE, KBUTTON_APP };
    typedef struct kbutton_style
    {
        kcolor fill;
        kcolor hover_fill;
        kcolor pressed_fill;
        kcolor outline;
        uint8_t alpha;
        uint8_t outline_alpha;
        uint16_t outline_width;
        uint16_t theme_role;
        uint32_t theme_app;
    } kbutton_style;

    static inline kbutton_style kbutton_style_default(void)
    {
        kbutton_style s;
        s.fill = dim_gray;
        s.hover_fill = slate_gray;
        s.pressed_fill = steel_blue;
        s.outline = white;
        s.alpha = 255;
        s.outline_alpha = 255;
        s.outline_width = 1;
        s.theme_role = KBUTTON_CUSTOM;
        s.theme_app = 0;
        return s;
    }

    void kbutton_init(void);
    void kbutton_session_draw(int x,int y,unsigned w,unsigned h,int selected,
                              int hovered,int pressed);
    kbutton_handle kbutton_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                    int32_t z, const kbutton_style *style,
                                    kbutton_on_click_fn on_click, void *user);
    int kbutton_destroy(kbutton_handle h);
    void kbutton_update_all(void);

    kgfx_obj_handle kbutton_root(kbutton_handle h);
    void kbutton_set_callback(kbutton_handle h, kbutton_on_click_fn on_click, void *user);
    void kbutton_set_theme_locks(kbutton_handle h, uint32_t locks);
    void kbutton_set_style(kbutton_handle h, const kbutton_style *style);
    void kbutton_bind_label(kbutton_handle h, kgfx_obj_handle label, kcolor preferred);
    void kbutton_set_enabled(kbutton_handle h, uint8_t enabled);
    int kbutton_enabled(kbutton_handle h);
    int kbutton_hovered(kbutton_handle h);
    int kbutton_pressed(kbutton_handle h);

#ifdef __cplusplus
}
#endif

#endif
