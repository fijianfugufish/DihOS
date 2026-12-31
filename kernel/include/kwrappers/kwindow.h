#pragma once

#ifndef KWINDOW_H
#define KWINDOW_H

#include <stdint.h>
#include "kwrappers/colors.h"
#include "system/ui_theme.h"
#include "kwrappers/kgfx.h"
#include "kwrappers/kbutton.h"
#include "kwrappers/ktext.h"

#ifdef __cplusplus
extern "C"
{
#endif

    /*
     * Legacy window API.
     * Kept for existing kernel apps and SACX compatibility; modal ownership was
     * added here so old and new controls share the same input blocking rules.
     */
    typedef struct
    {
        int idx;
        uint16_t generation;
    } kwindow_handle;

    typedef struct kwindow_style
    {
        kcolor body_fill;
        kcolor body_outline;
        kcolor titlebar_fill;
        kcolor title_color;
        kcolor close_text_color;
        kcolor fullscreen_text_color;
        kbutton_style close_button_style;
        kbutton_style fullscreen_button_style;
        uint16_t body_outline_width;
        uint32_t titlebar_height;
        uint32_t close_button_width;
        uint32_t close_button_height;
        uint32_t fullscreen_button_width;
        uint32_t fullscreen_button_height;
        uint32_t title_scale;
        uint32_t close_glyph_scale;
        uint32_t fullscreen_glyph_scale;
        uint32_t min_width, min_height;
        uint32_t theme_app;
        uint8_t inherit_theme;
        uint8_t remember_bounds;
    } kwindow_style;

    static inline kwindow_style kwindow_style_default(void)
    {
        kwindow_style s;
        s.body_fill = dark_gray;
        s.body_outline = blue;
        s.titlebar_fill = dark_slate_gray;
        s.title_color = white;
        s.close_text_color = white;
        s.fullscreen_text_color = black;
        s.close_button_style = kbutton_style_default();
        s.fullscreen_button_style = kbutton_style_default();
        s.close_button_style.fill = red;
        s.close_button_style.hover_fill = tomato;
        s.close_button_style.pressed_fill = dark_red;
        s.close_button_style.outline = white;
        s.close_button_style.outline_width = 1;
        s.fullscreen_button_style.fill = yellow;
        s.fullscreen_button_style.hover_fill = gold;
        s.fullscreen_button_style.pressed_fill = goldenrod;
        s.fullscreen_button_style.outline = white;
        s.fullscreen_button_style.outline_width = 1;
        s.body_outline_width = 2;
        s.titlebar_height = 42;
        s.close_button_width = 34;
        s.close_button_height = 30;
        s.fullscreen_button_width = 34;
        s.fullscreen_button_height = 30;
        s.title_scale = 3;
        s.close_glyph_scale = 3;
        s.fullscreen_glyph_scale = 3;
        s.theme_app = 0;
        s.inherit_theme = 1;
        s.remember_bounds = 0;
        s.min_width = 0;
        s.min_height = 0;
        return s;
    }

    void kwindow_init(void);
    void kwindow_load_bounds(void);
    void kwindow_flush_bounds(void);
    int kwindow_toggle_topmost(kwindow_handle window);
    int kwindow_topmost(kwindow_handle window);
    uint32_t kwindow_ui_scale_fp(void);
    uint32_t kwindow_ui_scale_u32(uint32_t px);
    int32_t kwindow_ui_scale_i32(int32_t px);
    uint32_t kwindow_ui_text_scale(uint32_t base_scale);
    kwindow_handle kwindow_create(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                  int32_t z, const kfont *font, const char *title,
                                  const kwindow_style *style);
    int kwindow_destroy(kwindow_handle h);
    void kwindow_update_all(void);

    void kwindow_set_visible(kwindow_handle h, uint8_t visible);
    int kwindow_visible(kwindow_handle h);
    int kwindow_set_fullscreen(kwindow_handle h,uint32_t fullscreen);
    int kwindow_fullscreen(kwindow_handle h);
    int kwindow_focused(kwindow_handle h);
    // Visual activation excludes popups. Use kwindow_focused for input routing.
    kwindow_handle kwindow_front_window(void);
    kwindow_handle kwindow_drop_target(int32_t x,int32_t y);
    int kwindow_raise(kwindow_handle h);
    /* Transient shell surface: keep normal hit testing, omit app chrome and switching. */
    void kwindow_make_popup(kwindow_handle h);
    void kwindow_sync_popup_effects(void);
    int kwindow_minimize(kwindow_handle h);
    enum { KWIN_RESTORE_OR_MINIMIZE, KWIN_LEFT, KWIN_RIGHT, KWIN_TOP_LEFT,
           KWIN_TOP_RIGHT, KWIN_BOTTOM_LEFT, KWIN_BOTTOM_RIGHT, KWIN_MAXIMIZE };
    int kwindow_snap(kwindow_handle window,unsigned zone);
    unsigned kwindow_snapped(kwindow_handle window);
    unsigned kwindow_take_assist(kwindow_handle *anchor);
    void kwindow_toggle_desktop(void);
    enum { KWIN_DESKTOP_LIMIT=8 };
    unsigned kwindow_desktop_current(void);
    unsigned kwindow_desktop_count(void);
    int kwindow_desktop_create(void);
    int kwindow_desktop_select(unsigned index);
    int kwindow_desktop_move(kwindow_handle window,unsigned index);
    int kwindow_desktop_close(void);
    int kwindow_layout_available(kwindow_handle window,unsigned zone,int preview);
    kwindow_handle kwindow_hovered_maximize(int32_t *center_x,int32_t *bottom);
    kgfx_obj_handle kwindow_snap_preview(void);
    uint32_t kwindow_app_key(kwindow_handle h);
    int kwindow_minimized(kwindow_handle h);
    /* Returns open windows in front-to-back order. */
    uint32_t kwindow_list_open(kwindow_handle *out, uint32_t capacity, uint8_t include_minimized);
    const char *kwindow_title(kwindow_handle h);
    void kwindow_set_title(kwindow_handle h, const char *title);
    kgfx_obj_handle kwindow_titlebar(kwindow_handle h);
    kgfx_obj_handle kwindow_title_text(kwindow_handle h);
    void kwindow_set_work_area_insets(uint32_t left, uint32_t top, uint32_t right, uint32_t bottom);
    void kwindow_register_dock(kgfx_obj_handle root);
    void kwindow_set_work_area_bottom_inset(uint32_t px);
    kgfx_obj_handle kwindow_root(kwindow_handle h);
    /* Returns visible top-level window roots. The compositor resolves their
     * final z/order from KGFX; no driver detail crosses this boundary. */
    uint32_t kwindow_collect_visible_roots(kgfx_obj_handle *out_roots,
                                           uint32_t capacity);
    int kwindow_point_can_receive_input(kwindow_handle h, int32_t x, int32_t y);
    int kwindow_obj_can_receive_input(kgfx_obj_handle h, int32_t x, int32_t y);
    int kwindow_set_modal_child(kwindow_handle parent, kwindow_handle child);
    int kwindow_clear_modal_child(kwindow_handle parent);
    int kwindow_has_active_modal(kwindow_handle parent);
    kwindow_handle kwindow_modal_parent(kwindow_handle child);
    kwindow_handle kwindow_modal_child(kwindow_handle parent);
    int kwindow_center_on_parent(kwindow_handle child, kwindow_handle parent);
    int kwindow_set_close_deferred(kwindow_handle h, uint8_t deferred);
    int kwindow_close_requested(kwindow_handle h);
    int kwindow_close_accept(kwindow_handle h);
    int kwindow_close_cancel(kwindow_handle h);

#ifdef __cplusplus
}
#endif

#endif
