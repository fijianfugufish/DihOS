#include "kwrappers/ktextbox.h"
#include "system/ui_theme.h"
#include "kwrappers/kinput.h"
#include "kwrappers/kmouse.h"
#include "kwrappers/kwindow.h"
#include "system/kclipboard.h"
#include "system/dihos_time.h"
#include "kwrappers/ktext_timing.h"

#ifndef KTEXTBOX_MAX
#define KTEXTBOX_MAX 128
#endif

#define KTEXTBOX_TEXT_CAP 256
#define KTEXTBOX_DISPLAY_CAP (KTEXTBOX_TEXT_CAP + 2)
#define KTEXTBOX_MOUSE_LEFT 0x01u
#define KTEXTBOX_UNDO_DEPTH 8u

typedef struct
{
    int32_t x0, y0, x1, y1;
    uint8_t enabled;
} ktextbox_clip_rect;

typedef struct
{
    int32_t x;
    int32_t y;
    int32_t z;
    ktextbox_clip_rect clip;
    uint8_t valid;
} ktextbox_resolved_rect;

typedef struct
{
    uint16_t len;
    uint16_t caret;
    uint16_t sel_start;
    uint16_t sel_end;
    char text[KTEXTBOX_TEXT_CAP];
} ktextbox_snapshot;

typedef struct
{
    uint8_t used;
    uint8_t enabled;
    uint8_t hovered;
    uint8_t focused;
    uint8_t selecting;
    kgfx_obj_handle root;
    kgfx_obj_handle selection_obj;
    kgfx_obj_handle text_obj;
    kgfx_obj_handle caret_obj;
    const kfont *font;
    ktextbox_style style;
    ktextbox_on_submit_fn on_submit;
    void *user;
    uint16_t max_len;
    uint16_t len;
    uint16_t caret;
    uint16_t selection_anchor;
    uint16_t sel_start;
    uint16_t sel_end;
    uint16_t view_start;
    char text[KTEXTBOX_TEXT_CAP];
    char display[KTEXTBOX_DISPLAY_CAP];
    char decorated[KTEXTBOX_DISPLAY_CAP * sizeof(KTEXT_INLINE_COLOR("FFFFFF"))];
    char suggestion[KTEXTBOX_TEXT_CAP];
    uint32_t dismissed_hash, decoration_hash;
    uint8_t dismissed;
    ktextbox_decorate_fn decorate;
    ktextbox_on_paste_fn on_paste;
    ktextbox_snapshot undo[KTEXTBOX_UNDO_DEPTH];
    ktextbox_snapshot redo[KTEXTBOX_UNDO_DEPTH];
    uint8_t undo_count;
    uint8_t redo_count;
} ktextbox_slot;

static ktextbox_slot G_boxes[KTEXTBOX_MAX];
static uint8_t G_prev_buttons = 0;
static int G_focused_idx = -1;
static int G_selecting_idx = -1;
static uint64_t G_caret_reset_ms;
static uint8_t G_caret_phase;
static uint8_t G_repeat_usage = 0;
static uint64_t G_repeat_at_ms;

static const uint8_t G_printable_usages[] = {
    KEY_A, KEY_B, KEY_C, KEY_D, KEY_E, KEY_F, KEY_G, KEY_H, KEY_I, KEY_J, KEY_K, KEY_L, KEY_M,
    KEY_N, KEY_O, KEY_P, KEY_Q, KEY_R, KEY_S, KEY_T, KEY_U, KEY_V, KEY_W, KEY_X, KEY_Y, KEY_Z,
    KEY_1, KEY_2, KEY_3, KEY_4, KEY_5, KEY_6, KEY_7, KEY_8, KEY_9, KEY_0,
    KEY_SPACE, KEY_MINUS, KEY_EQUAL, KEY_LEFTBRACE, KEY_RIGHTBRACE, KEY_BACKSLASH,
    KEY_SEMICOLON, KEY_APOSTROPHE, KEY_GRAVE, KEY_COMMA, KEY_DOT, KEY_SLASH,
    KEY_KP_0, KEY_KP_1, KEY_KP_2, KEY_KP_3, KEY_KP_4, KEY_KP_5, KEY_KP_6, KEY_KP_7, KEY_KP_8, KEY_KP_9,
    KEY_KP_DOT, KEY_KP_PLUS, KEY_KP_MINUS, KEY_KP_ASTERISK, KEY_KP_SLASH
};

static inline int32_t ktextbox_max_i32(int32_t a, int32_t b)
{
    return (a > b) ? a : b;
}

static inline int32_t ktextbox_min_i32(int32_t a, int32_t b)
{
    return (a < b) ? a : b;
}

static inline uint16_t ktextbox_min_u16(uint16_t a, uint16_t b)
{
    return (a < b) ? a : b;
}

static inline uint16_t ktextbox_max_u16(uint16_t a, uint16_t b)
{
    return (a > b) ? a : b;
}

static inline uint16_t ktextbox_clamp_pos(const ktextbox_slot *slot, uint32_t pos)
{
    uint16_t len = slot ? slot->len : 0u;
    return pos > len ? len : (uint16_t)pos;
}

static uint8_t ktextbox_has_selection(const ktextbox_slot *slot)
{
    return (slot && slot->sel_start < slot->sel_end) ? 1u : 0u;
}

static void ktextbox_update_selection_from_anchor(ktextbox_slot *slot)
{
    if (!slot)
        return;

    slot->sel_start = ktextbox_min_u16(slot->selection_anchor, slot->caret);
    slot->sel_end = ktextbox_max_u16(slot->selection_anchor, slot->caret);
}

static void ktextbox_clear_selection(ktextbox_slot *slot)
{
    if (!slot)
        return;

    slot->selection_anchor = slot->caret;
    slot->sel_start = slot->caret;
    slot->sel_end = slot->caret;
}

static void ktextbox_take_snapshot(const ktextbox_slot *slot, ktextbox_snapshot *out)
{
    if (!slot || !out)
        return;

    out->len = slot->len;
    out->caret = slot->caret;
    out->sel_start = slot->sel_start;
    out->sel_end = slot->sel_end;
    for (uint32_t i = 0u; i < KTEXTBOX_TEXT_CAP; ++i)
        out->text[i] = slot->text[i];
}

static void ktextbox_restore_snapshot(ktextbox_slot *slot, const ktextbox_snapshot *snap)
{
    if (!slot || !snap)
        return;

    slot->len = snap->len;
    if (slot->len >= KTEXTBOX_TEXT_CAP)
        slot->len = KTEXTBOX_TEXT_CAP - 1u;

    for (uint32_t i = 0u; i < KTEXTBOX_TEXT_CAP; ++i)
        slot->text[i] = snap->text[i];
    slot->text[slot->len] = 0;

    slot->caret = snap->caret > slot->len ? slot->len : snap->caret;
    slot->sel_start = snap->sel_start > slot->len ? slot->len : snap->sel_start;
    slot->sel_end = snap->sel_end > slot->len ? slot->len : snap->sel_end;
    if (slot->sel_start > slot->sel_end)
    {
        uint16_t tmp = slot->sel_start;
        slot->sel_start = slot->sel_end;
        slot->sel_end = tmp;
    }
    slot->selection_anchor = slot->sel_start == slot->caret ? slot->sel_end : slot->sel_start;
    slot->view_start = 0;
}

static void ktextbox_push_snapshot(ktextbox_snapshot *stack, uint8_t *count, const ktextbox_slot *slot)
{
    if (!stack || !count || !slot)
        return;

    if (*count >= KTEXTBOX_UNDO_DEPTH)
    {
        for (uint32_t i = 1u; i < KTEXTBOX_UNDO_DEPTH; ++i)
            stack[i - 1u] = stack[i];
        *count = KTEXTBOX_UNDO_DEPTH - 1u;
    }

    ktextbox_take_snapshot(slot, &stack[*count]);
    (*count)++;
}

static void ktextbox_record_undo(ktextbox_slot *slot)
{
    if (!slot)
        return;

    ktextbox_push_snapshot(slot->undo, &slot->undo_count, slot);
    slot->redo_count = 0u;
}

static inline int ktextbox_clip_intersect(ktextbox_clip_rect *dst, const ktextbox_clip_rect *other)
{
    if (!dst || !other || !dst->enabled || !other->enabled)
        return 1;

    dst->x0 = ktextbox_max_i32(dst->x0, other->x0);
    dst->y0 = ktextbox_max_i32(dst->y0, other->y0);
    dst->x1 = ktextbox_min_i32(dst->x1, other->x1);
    dst->y1 = ktextbox_min_i32(dst->y1, other->y1);
    return dst->x0 < dst->x1 && dst->y0 < dst->y1;
}

static void ktextbox_obj_local_origin(const kgfx_obj *o, int32_t *x, int32_t *y)
{
    if (!o || !x || !y)
        return;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        *x = o->u.rect.x;
        *y = o->u.rect.y;
        break;
    case KGFX_OBJ_CIRCLE:
        *x = o->u.circle.cx;
        *y = o->u.circle.cy;
        break;
    case KGFX_OBJ_TEXT:
        *x = o->u.text.x;
        *y = o->u.text.y;
        break;
    case KGFX_OBJ_IMAGE:
        *x = o->u.image.x;
        *y = o->u.image.y;
        break;
    default:
        *x = 0;
        *y = 0;
        break;
    }
}

static int ktextbox_parent_clip_bounds(const kgfx_obj *o, int32_t world_x, int32_t world_y, ktextbox_clip_rect *clip)
{
    if (!o || !clip)
        return 0;

    clip->enabled = 1;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        clip->x0 = world_x;
        clip->y0 = world_y;
        clip->x1 = world_x + (int32_t)o->u.rect.w;
        clip->y1 = world_y + (int32_t)o->u.rect.h;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    case KGFX_OBJ_CIRCLE:
        clip->x0 = world_x - (int32_t)o->u.circle.r;
        clip->y0 = world_y - (int32_t)o->u.circle.r;
        clip->x1 = world_x + (int32_t)o->u.circle.r + 1;
        clip->y1 = world_y + (int32_t)o->u.circle.r + 1;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    case KGFX_OBJ_IMAGE:
        clip->x0 = world_x;
        clip->y0 = world_y;
        clip->x1 = world_x + (int32_t)o->u.image.w;
        clip->y1 = world_y + (int32_t)o->u.image.h;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    default:
        return 0;
    }
}

static int ktextbox_resolve_obj(kgfx_obj_handle h, ktextbox_resolved_rect *out, uint32_t depth)
{
    const kfb *fb = 0;
    kgfx_obj *o = 0;
    int32_t local_x = 0;
    int32_t local_y = 0;
    ktextbox_resolved_rect parent = {0};
    ktextbox_clip_rect parent_bounds = {0};
    kgfx_obj_handle parent_handle;

    if (!out || depth > 32u)
        return 0;

    o = kgfx_obj_ref(h);
    fb = kgfx_info();
    if (!o || !fb)
        return 0;

    ktextbox_obj_local_origin(o, &local_x, &local_y);

    out->x = local_x;
    out->y = local_y;
    out->z = o->z;
    out->clip.enabled = 1;
    out->clip.x0 = 0;
    out->clip.y0 = 0;
    out->clip.x1 = (int32_t)fb->width;
    out->clip.y1 = (int32_t)fb->height;
    out->valid = 1;

    if (o->parent_idx < 0)
        return 1;

    parent_handle.idx = (int)o->parent_idx;
    parent_handle.generation = o->parent_generation;
    if (!kgfx_obj_ref(parent_handle) || !kgfx_obj_ref(parent_handle)->visible)
        return 0;
    if (!ktextbox_resolve_obj(parent_handle, &parent, depth + 1u))
        return 0;

    out->x += parent.x;
    out->y += parent.y;
    out->z += parent.z;
    out->clip = parent.clip;

    if (o->clip_to_parent && ktextbox_parent_clip_bounds(kgfx_obj_ref(parent_handle), parent.x, parent.y, &parent_bounds))
    {
        if (!ktextbox_clip_intersect(&out->clip, &parent_bounds))
            return 0;
    }

    return 1;
}

static int ktextbox_resolve_root_bounds(const ktextbox_slot *slot, ktextbox_resolved_rect *out)
{
    kgfx_obj *o = 0;

    if (!slot || !slot->used || !slot->enabled || !out)
        return 0;

    o = kgfx_obj_ref(slot->root);
    if (!o || !o->visible || o->kind != KGFX_OBJ_RECT)
        return 0;

    if (!ktextbox_resolve_obj(slot->root, out, 0))
        return 0;

    out->clip.x0 = ktextbox_max_i32(out->clip.x0, out->x);
    out->clip.y0 = ktextbox_max_i32(out->clip.y0, out->y);
    out->clip.x1 = ktextbox_min_i32(out->clip.x1, out->x + (int32_t)o->u.rect.w);
    out->clip.y1 = ktextbox_min_i32(out->clip.y1, out->y + (int32_t)o->u.rect.h);

    return out->clip.x0 < out->clip.x1 && out->clip.y0 < out->clip.y1;
}

static void ktextbox_delete_range(ktextbox_slot *slot, uint16_t start, uint16_t end)
{
    if (!slot || start >= end || start >= slot->len)
        return;

    if (end > slot->len)
        end = slot->len;

    for (uint16_t i = start; i <= slot->len - (end - start); ++i)
        slot->text[i] = slot->text[i + (end - start)];

    slot->len = (uint16_t)(slot->len - (end - start));
    slot->text[slot->len] = 0;
    slot->caret = start;
    ktextbox_clear_selection(slot);
}

static void ktextbox_insert_char_raw(ktextbox_slot *slot, char ch)
{
    uint16_t limit = 0;

    if (!slot || slot->caret > slot->len)
        return;

    limit = slot->max_len;
    if (limit == 0u || limit >= KTEXTBOX_TEXT_CAP)
        limit = KTEXTBOX_TEXT_CAP - 1u;
    if (slot->len >= limit)
        return;

    for (uint16_t i = slot->len; i > slot->caret; --i)
        slot->text[i] = slot->text[i - 1];

    slot->text[slot->caret] = ch;
    slot->len++;
    slot->caret++;
    slot->text[slot->len] = 0;
    ktextbox_clear_selection(slot);
}

static void ktextbox_insert_char(ktextbox_slot *slot, char ch)
{
    if (!slot)
        return;

    ktextbox_record_undo(slot);
    if (ktextbox_has_selection(slot))
        ktextbox_delete_range(slot, slot->sel_start, slot->sel_end);
    ktextbox_insert_char_raw(slot, ch);
}

static void ktextbox_insert_text(ktextbox_slot *slot, const char *text, uint32_t len)
{
    if (!slot || !text || len == 0u)
        return;

    ktextbox_record_undo(slot);
    if (ktextbox_has_selection(slot))
        ktextbox_delete_range(slot, slot->sel_start, slot->sel_end);

    for (uint32_t i = 0u; i < len; ++i)
        ktextbox_insert_char_raw(slot, text[i]);
}

static void ktextbox_backspace(ktextbox_slot *slot)
{
    if (!slot)
        return;

    if (ktextbox_has_selection(slot))
    {
        ktextbox_record_undo(slot);
        ktextbox_delete_range(slot, slot->sel_start, slot->sel_end);
        return;
    }

    if (slot->len == 0 || slot->caret == 0 || slot->caret > slot->len)
        return;

    ktextbox_record_undo(slot);
    ktextbox_delete_range(slot, (uint16_t)(slot->caret - 1u), slot->caret);
}

static uint8_t ktextbox_word_space(char ch)
{
    return ch == ' ' || ch == '\t' || ch == '\n' || ch == '\r';
}

static void ktextbox_delete(ktextbox_slot *slot, uint8_t whole_word)
{
    if (!slot)
        return;

    if (ktextbox_has_selection(slot))
    {
        ktextbox_record_undo(slot);
        ktextbox_delete_range(slot, slot->sel_start, slot->sel_end);
        return;
    }

    if (slot->caret >= slot->len)
        return;

    uint16_t first = slot->caret;
    uint16_t last = first + 1u;
    if (whole_word)
    {
        if (ktextbox_word_space(slot->text[first]))
            while (first < slot->len && ktextbox_word_space(slot->text[first])) ++first;
        else
            while (first && !ktextbox_word_space(slot->text[first - 1u])) --first;
        last = first;
        while (last < slot->len && !ktextbox_word_space(slot->text[last])) ++last;
    }
    if (first != last)
    {
        ktextbox_record_undo(slot);
        ktextbox_delete_range(slot, first, last);
    }
}

static uint32_t ktextbox_char_width(const ktextbox_slot *slot, char ch)
{
    char glyph[2];
    uint32_t scale = 1u;

    if (!slot || !slot->font)
        return 0u;

    glyph[0] = ch;
    glyph[1] = 0;
    scale = slot->style.text_scale ? slot->style.text_scale : 1u;
    return ktext_measure_line_px(slot->font, glyph, scale, 0);
}

static uint32_t ktextbox_text_width_range(const ktextbox_slot *slot, uint16_t start, uint16_t end)
{
    uint32_t width = 0u;

    if (!slot || start >= end)
        return 0u;
    if (end > slot->len)
        end = slot->len;

    for (uint16_t i = start; i < end; ++i)
        width += ktextbox_char_width(slot, slot->text[i]) + 1u;
    return width;
}

static uint32_t ktextbox_caret_width(const ktextbox_slot *slot)
{
    uint32_t scale = 1u;

    if (!slot || !slot->font || !slot->focused)
        return 0u;
    if (slot->caret_obj.idx >= 0)
        return 2u;

    scale = slot->style.text_scale ? slot->style.text_scale : 1u;
    return ktext_measure_line_px(slot->font, "|", scale, 1);
}

static uint8_t ktextbox_caret_visible(const ktextbox_slot *slot)
{
    if (!slot || !slot->focused)
        return 0u;
    if (ktextbox_has_selection(slot))
        return 0u;

    return ktext_caret_phase(dihos_time_monotonic_ms(), G_caret_reset_ms) == 0u ? 1u : 0u;
}

static void ktextbox_reset_caret_blink(void)
{
    G_caret_reset_ms = dihos_time_monotonic_ms();
    G_caret_phase = 0u;
}

static void ktextbox_clear_repeat_state(void)
{
    G_repeat_usage = 0;
    G_repeat_at_ms = 0u;
}

static uint8_t ktextbox_key_repeat_trigger(uint8_t usage)
{
    return ktext_repeat_trigger(usage, kinput_key_pressed(usage),
        kinput_key_down(usage), dihos_time_monotonic_ms(),
        &G_repeat_usage, &G_repeat_at_ms);
}

static uint8_t ktextbox_shift_down(void)
{
    return (kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT)) ? 1u : 0u;
}

static uint8_t ktextbox_ctrl_down(void)
{
    return (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) ? 1u : 0u;
}

static void ktextbox_apply_visual(ktextbox_slot *slot)
{
    kgfx_obj *root = 0;
    kgfx_obj *selection = 0;
    kgfx_obj *text = 0;
    kcolor fill = black;
    kcolor outline = white;
    kcolor text_color = white;
    uint32_t text_h = 0;

    if (!slot || !slot->used)
        return;

    root = kgfx_obj_ref(slot->root);
    text = kgfx_obj_ref(slot->text_obj);
    if (!root || root->kind != KGFX_OBJ_RECT)
        return;

    fill = slot->style.fill;
    outline = slot->style.outline;
    text_color = slot->style.text_color;

    if (!slot->enabled)
    {
        fill = dim_gray;
        outline = slate_gray;
        text_color = gainsboro;
    }
    else if (slot->focused)
    {
        fill = slot->style.focus_fill;
        outline = slot->style.focus_outline;
    }
    else if (slot->hovered)
    {
        fill = slot->style.hover_fill;
    }

    sacx_theme theme;
    ui_theme_get(slot->style.theme_app, &theme);
    if (slot->style.inherit_theme || (theme.flags & SACX_THEME_ENFORCE))
    {
        fill = ui_rgb(!slot->enabled ? theme.disabled : slot->focused ? theme.field_focus :
                      slot->hovered ? theme.surface : theme.field);
        outline = ui_rgb(slot->enabled && slot->focused ? theme.accent : theme.border);
        text_color = ui_rgb(slot->enabled ? theme.text : theme.muted);
        kgfx_obj *caret = kgfx_obj_ref(slot->caret_obj);
        if (caret)
            caret->fill = ui_rgb(theme.accent);
    }
    root->u.rect.radius=(slot->style.inherit_theme || (theme.flags & SACX_THEME_ENFORCE)) ?
        (uint8_t)ui_visuals.control_radius : 0;
    root->fill = fill;
    root->alpha = slot->style.alpha;
    root->outline = outline;
    root->outline_alpha = slot->style.outline_alpha;
    root->outline_width = slot->style.outline_width;

    selection = kgfx_obj_ref(slot->selection_obj);
    if (!text || text->kind != KGFX_OBJ_TEXT)
    {
        if (selection)
            selection->visible = 0u;
        return;
    }

    text->u.text.font = slot->font;
    text->u.text.text = slot->decorate ? slot->decorated : slot->display;
    text->u.text.x = (int32_t)slot->style.padding_x;
    text->u.text.scale = slot->style.text_scale ? slot->style.text_scale : 1u;
    text->u.text.char_spacing = 1;
    text->u.text.line_spacing = 0;
    text->u.text.align = KTEXT_ALIGN_LEFT;
    text->fill = text_color;
    text->alpha = 255;
    text->visible = root->visible ? 1u : 0u;
    text->clip_to_parent = 1;
    text->outline_width = 0;

    text_h = slot->font ? ktext_scale_mul_px(slot->font->h, text->u.text.scale) : 0u;
    text->u.text.y = (int32_t)((root->u.rect.h > text_h)
                                   ? (root->u.rect.h - text_h) / 2u
                                   : 0u);

    if (selection && selection->kind == KGFX_OBJ_RECT)
    {
        uint32_t available_px = 0u;
        uint32_t prefix_px = 0u;
        uint32_t selected_px = 0u;
        uint16_t start = 0u;
        uint16_t end = 0u;
        int32_t inner = (int32_t)root->u.rect.w - ((int32_t)slot->style.padding_x * 2);

        selection->fill = steel_blue;
        selection->alpha = 150u;
        selection->outline_width = 0u;
        selection->outline_alpha = 0u;
        selection->clip_to_parent = 1u;

        if (inner > 0)
            available_px = (uint32_t)inner;

        if (!root->visible || !slot->focused || !ktextbox_has_selection(slot) || available_px == 0u)
        {
            selection->visible = 0u;
            return;
        }

        start = slot->sel_start < slot->view_start ? slot->view_start : slot->sel_start;
        end = slot->sel_end;
        if (start >= end)
        {
            selection->visible = 0u;
            return;
        }

        prefix_px = ktextbox_text_width_range(slot, slot->view_start, start);
        if (prefix_px >= available_px)
        {
            selection->visible = 0u;
            return;
        }

        selected_px = ktextbox_text_width_range(slot, start, end);
        if (prefix_px + selected_px > available_px)
            selected_px = available_px - prefix_px;
        if (selected_px == 0u)
        {
            selection->visible = 0u;
            return;
        }

        selection->fill = ui_rgb(theme.selection);
        selection->u.rect.x = (int32_t)slot->style.padding_x + (int32_t)prefix_px;
        selection->u.rect.y = text->u.text.y;
        selection->u.rect.w = selected_px;
        selection->u.rect.h = text_h ? text_h : root->u.rect.h;
        selection->visible = 1u;
    }
}

static void ktextbox_decorate_display(ktextbox_slot *slot, uint16_t start, uint32_t available)
{
    static const char *const colors[] = {
        KTEXT_INLINE_COLOR_RESET, KTEXT_INLINE_COLOR("82DCCC"),
        KTEXT_INLINE_COLOR("C4A8F0"), KTEXT_INLINE_COLOR("E6C484"),
        KTEXT_INLINE_COLOR("8DBAF3"), KTEXT_INLINE_COLOR("84909D")
    };
    uint8_t styles[KTEXTBOX_TEXT_CAP] = {0};
    slot->suggestion[0] = 0;
    uint32_t hash = 2166136261u;
    for (uint16_t i = 0; i < slot->len; ++i)
        hash = (hash ^ (uint8_t)slot->text[i]) * 16777619u;
    slot->decoration_hash = hash;
    if (slot->dismissed && slot->dismissed_hash != hash)
        slot->dismissed = 0u;
    const uint8_t suggest = slot->focused && slot->caret == slot->len &&
                            !ktextbox_has_selection(slot) && !slot->dismissed;
    slot->decorate(slot->text, styles, slot->suggestion,
                   suggest ? sizeof(slot->suggestion) : 0u, slot->user);

    uint32_t used = 0u, px = 0u;
    uint8_t previous = 0u;
    for (uint16_t i = 0; slot->display[i]; ++i)
    {
        const uint8_t style = start + i < KTEXTBOX_TEXT_CAP ? styles[start + i] : 0u;
        if (style != previous)
        {
            const char *tag = colors[style < 5u ? style : 0u];
            while (*tag) slot->decorated[used++] = *tag++;
            previous = style;
        }
        slot->decorated[used++] = slot->display[i];
        px += ktextbox_char_width(slot, slot->display[i]) + 1u;
    }
    if (slot->suggestion[0])
    {
        const char *tag = colors[5];
        while (*tag) slot->decorated[used++] = *tag++;
        for (uint16_t i = 0; slot->suggestion[i]; ++i)
        {
            const uint32_t width = ktextbox_char_width(slot, slot->suggestion[i]) + 1u;
            if (px + width > available || used + 1u >= sizeof(slot->decorated))
                break;
            slot->decorated[used++] = slot->suggestion[i];
            px += width;
        }
    }
    slot->decorated[used] = 0;
}

static void ktextbox_sync_display(ktextbox_slot *slot)
{
    kgfx_obj *root = 0;
    uint32_t available_px = 0;
    uint32_t caret_px = 0;
    uint32_t used_px = 0;
    uint16_t start = 0;
    uint16_t src = 0;
    uint16_t out_len = 0;
    uint8_t caret_drawn = 0;
    uint8_t caret_visible = 0;

    if (!slot || !slot->used)
        return;

    root = kgfx_obj_ref(slot->root);
    if (root && root->kind == KGFX_OBJ_RECT)
    {
        int32_t inner = (int32_t)root->u.rect.w - ((int32_t)slot->style.padding_x * 2);
        if (inner > 0)
            available_px = (uint32_t)inner;
    }

    caret_px = ktextbox_caret_width(slot);
    caret_visible = ktextbox_caret_visible(slot);

    if (slot->font && available_px > 0u)
    {
        start = slot->view_start;
        if (start > slot->caret)
            start = slot->caret;

        while (start < slot->caret)
        {
            uint32_t width = caret_px;

            for (uint16_t i = start; i < slot->caret; ++i)
                width += ktextbox_char_width(slot, slot->text[i]) + 1u;

            if (width <= available_px)
                break;
            start++;
        }
    }

    slot->view_start = start;
    src = start;

    for (;;)
    {
        if (slot->caret_obj.idx < 0 && caret_visible && !caret_drawn &&
            src == slot->caret && out_len < KTEXTBOX_DISPLAY_CAP - 1)
        {
            if (available_px > 0u && out_len > 0 && used_px + caret_px > available_px)
                break;

            slot->display[out_len++] = '|';
            caret_drawn = 1u;
            used_px += caret_px;
        }

        if (src >= slot->len || out_len >= KTEXTBOX_DISPLAY_CAP - 1)
            break;

        if (slot->font && available_px > 0u)
        {
            uint32_t ch_px = ktextbox_char_width(slot, slot->text[src]) + 1u;

            if (out_len > 0 && used_px + ch_px > available_px)
                break;

            used_px += ch_px;
        }

        slot->display[out_len++] = slot->text[src++];
    }

    if (slot->caret_obj.idx < 0 && caret_visible && !caret_drawn && out_len < KTEXTBOX_DISPLAY_CAP - 1)
    {
        if (available_px == 0u || out_len == 0 || used_px + caret_px <= available_px)
            slot->display[out_len++] = '|';
    }

    slot->display[out_len] = 0;
    if (slot->decorate)
        ktextbox_decorate_display(slot, start, available_px);
    ktextbox_apply_visual(slot);
    if (slot->caret_obj.idx >= 0)
    {
        kgfx_obj *caret = kgfx_obj_ref(slot->caret_obj);
        if (caret)
        {
            const uint32_t column = ktextbox_text_width_range(slot, start, slot->caret);
            caret->u.rect.x = (int32_t)(slot->style.padding_x + column);
            caret->u.rect.y = slot->style.padding_y;
            caret->u.rect.h = ktext_line_height(slot->font, slot->style.text_scale, 0);
            caret->visible = root->visible && caret_visible && column < available_px;
        }
    }
}

static void ktextbox_place_caret_from_mouse(ktextbox_slot *slot, const ktextbox_resolved_rect *resolved,
                                            int32_t mouse_x, uint8_t extend_selection)
{
    kgfx_obj *root = 0;
    int32_t local_x = 0;
    int32_t advance_x = 0;
    uint32_t caret_px = 0;
    uint16_t idx = 0;

    if (!slot || !resolved || !resolved->valid)
        return;

    root = kgfx_obj_ref(slot->root);
    if (!root || root->kind != KGFX_OBJ_RECT)
        return;

    local_x = mouse_x - resolved->x - (int32_t)slot->style.padding_x;
    if (local_x <= 0)
    {
        slot->caret = slot->view_start;
        if (extend_selection)
            ktextbox_update_selection_from_anchor(slot);
        else
            ktextbox_clear_selection(slot);
        ktextbox_reset_caret_blink();
        ktextbox_sync_display(slot);
        return;
    }

    caret_px = ktextbox_caret_width(slot);
    idx = slot->view_start;
    for (;;)
    {
        if (slot->caret_obj.idx < 0 && slot->focused && idx == slot->caret && caret_px > 0u)
        {
            int32_t caret_boundary = advance_x + (int32_t)(caret_px / 2u);

            if (local_x < caret_boundary)
            {
                slot->caret = idx;
                if (extend_selection)
                    ktextbox_update_selection_from_anchor(slot);
                else
                    ktextbox_clear_selection(slot);
                ktextbox_reset_caret_blink();
                ktextbox_sync_display(slot);
                return;
            }

            advance_x += (int32_t)caret_px;
        }

        if (idx >= slot->len)
            break;

        uint32_t ch_w = ktextbox_char_width(slot, slot->text[idx]);
        int32_t boundary = advance_x + (int32_t)(ch_w / 2u);

        if (local_x < boundary)
        {
            slot->caret = idx;
            if (extend_selection)
                ktextbox_update_selection_from_anchor(slot);
            else
                ktextbox_clear_selection(slot);
            ktextbox_reset_caret_blink();
            ktextbox_sync_display(slot);
            return;
        }

        advance_x += (int32_t)ch_w + 1;
        idx++;
    }

    slot->caret = slot->len;
    if (extend_selection)
        ktextbox_update_selection_from_anchor(slot);
    else
        ktextbox_clear_selection(slot);
    ktextbox_reset_caret_blink();
    ktextbox_sync_display(slot);
}

static void ktextbox_focus_slot(int idx)
{
    if (G_focused_idx >= 0 && G_focused_idx < KTEXTBOX_MAX && G_boxes[G_focused_idx].used)
    {
        G_boxes[G_focused_idx].focused = 0;
        G_boxes[G_focused_idx].selecting = 0u;
        ktextbox_clear_repeat_state();
        ktextbox_sync_display(&G_boxes[G_focused_idx]);
    }

    G_focused_idx = -1;
    G_selecting_idx = -1;

    if (idx >= 0 && idx < KTEXTBOX_MAX && G_boxes[idx].used && G_boxes[idx].enabled)
    {
        G_focused_idx = idx;
        G_boxes[idx].focused = 1;
        ktextbox_clear_repeat_state();
        ktextbox_reset_caret_blink();
        ktextbox_sync_display(&G_boxes[idx]);
    }
}

static void ktextbox_move_caret(ktextbox_slot *slot, uint16_t caret, uint8_t extend_selection)
{
    if (!slot)
        return;

    slot->caret = ktextbox_clamp_pos(slot, caret);
    if (extend_selection)
        ktextbox_update_selection_from_anchor(slot);
    else
        ktextbox_clear_selection(slot);
    ktextbox_reset_caret_blink();
}

static void ktextbox_select_all(ktextbox_slot *slot)
{
    if (!slot)
        return;

    slot->selection_anchor = 0u;
    slot->caret = slot->len;
    slot->sel_start = 0u;
    slot->sel_end = slot->len;
    ktextbox_reset_caret_blink();
}

static uint32_t ktextbox_copy_selection_slot(const ktextbox_slot *slot)
{
    if (!slot || !ktextbox_has_selection(slot))
        return 0u;

    return kclipboard_set_text(slot->text + slot->sel_start, (uint32_t)(slot->sel_end - slot->sel_start));
}

static uint32_t ktextbox_cut_selection_slot(ktextbox_slot *slot)
{
    uint32_t copied = 0u;

    if (!slot || !ktextbox_has_selection(slot))
        return 0u;

    copied = ktextbox_copy_selection_slot(slot);
    ktextbox_record_undo(slot);
    ktextbox_delete_range(slot, slot->sel_start, slot->sel_end);
    ktextbox_reset_caret_blink();
    return copied;
}

static uint32_t ktextbox_paste_slot(ktextbox_slot *slot)
{
    char clip[KTEXTBOX_TEXT_CAP];
    uint32_t clip_len = 0u;

    if (!slot)
        return 0u;

    if (slot->on_paste)
    {
        const uint32_t pasted = slot->on_paste(slot->text, slot->sel_start, slot->sel_end, slot->user);
        if (pasted) return pasted;
    }
    clip_len = kclipboard_copy_text(clip, sizeof(clip));
    if (clip_len == 0u)
        return 0u;

    ktextbox_insert_text(slot, clip, clip_len);
    ktextbox_reset_caret_blink();
    return clip_len;
}

static int ktextbox_undo_slot(ktextbox_slot *slot)
{
    ktextbox_snapshot snap;

    if (!slot || slot->undo_count == 0u)
        return -1;

    ktextbox_take_snapshot(slot, &snap);
    ktextbox_push_snapshot(slot->redo, &slot->redo_count, slot);
    slot->undo_count--;
    ktextbox_restore_snapshot(slot, &slot->undo[slot->undo_count]);
    slot->redo[slot->redo_count - 1u] = snap;
    ktextbox_reset_caret_blink();
    return 0;
}

static int ktextbox_redo_slot(ktextbox_slot *slot)
{
    ktextbox_snapshot snap;

    if (!slot || slot->redo_count == 0u)
        return -1;

    ktextbox_take_snapshot(slot, &snap);
    ktextbox_push_snapshot(slot->undo, &slot->undo_count, slot);
    slot->redo_count--;
    ktextbox_restore_snapshot(slot, &slot->redo[slot->redo_count]);
    slot->undo[slot->undo_count - 1u] = snap;
    ktextbox_reset_caret_blink();
    return 0;
}

void ktextbox_init(void)
{
    for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
        G_boxes[i] = (ktextbox_slot){0};

    G_prev_buttons = 0;
    G_focused_idx = -1;
    G_selecting_idx = -1;
    G_caret_reset_ms = dihos_time_monotonic_ms();
    G_caret_phase = 0u;
    ktextbox_clear_repeat_state();
}

ktextbox_handle ktextbox_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                  int32_t z, const kfont *font,
                                  const ktextbox_style *style,
                                  ktextbox_on_submit_fn on_submit, void *user)
{
    ktextbox_handle hnd = {-1};
    ktextbox_style resolved_style = ktextbox_style_default();
    kgfx_obj_handle root = {-1};
    kgfx_obj_handle selection = {-1};
    kgfx_obj_handle text = {-1};
    kgfx_obj_handle caret = {-1};

    if (!font)
        return hnd;

    if (style)
        resolved_style = *style;
    else
        resolved_style.inherit_theme = 1;
    if (resolved_style.text_scale == 0u)
        resolved_style.text_scale = 1u;

    for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
    {
        if (G_boxes[i].used)
            continue;

        root = kgfx_obj_add_rect(x, y, w, h, z, resolved_style.fill, 1);
        if (root.idx < 0)
            return hnd;

        selection = kgfx_obj_add_rect((int32_t)resolved_style.padding_x,
                                      (int32_t)resolved_style.padding_y,
                                      1, 1, 0, steel_blue, 0);
        if (selection.idx < 0)
        {
            kgfx_obj_destroy(root);
            return hnd;
        }

        text = kgfx_obj_add_text(font, "",
                                 (int32_t)resolved_style.padding_x,
                                 (int32_t)resolved_style.padding_y,
                                 1,
                                 resolved_style.text_color,
                                 255,
                                 resolved_style.text_scale,
                                 1,
                                 0,
                                 KTEXT_ALIGN_LEFT,
                                 1);
        if (text.idx < 0)
        {
            kgfx_obj_destroy(selection);
            kgfx_obj_destroy(root);
            return hnd;
        }

        kgfx_obj_set_parent(selection, root);
        kgfx_obj_set_clip_to_parent(selection, 1);
        kgfx_obj_set_parent(text, root);
        if (font->fixed_advance)
        {
            caret = kgfx_obj_add_rect(0, 0, 2, 1, 2, resolved_style.text_color, 0);
            if (caret.idx >= 0)
            {
                kgfx_obj_set_parent(caret, root);
                kgfx_obj_set_clip_to_parent(caret, 1);
            }
        }

        G_boxes[i] = (ktextbox_slot){0};
        G_boxes[i].used = 1;
        G_boxes[i].enabled = 1;
        G_boxes[i].root = root;
        G_boxes[i].selection_obj = selection;
        G_boxes[i].text_obj = text;
        G_boxes[i].caret_obj = caret;
        G_boxes[i].font = font;
        G_boxes[i].style = resolved_style;
        G_boxes[i].on_submit = on_submit;
        G_boxes[i].user = user;
        G_boxes[i].max_len = KTEXTBOX_TEXT_CAP - 1u;
        G_boxes[i].caret = 0;
        G_boxes[i].selection_anchor = 0;
        G_boxes[i].sel_start = 0;
        G_boxes[i].sel_end = 0;
        G_boxes[i].view_start = 0;
        G_boxes[i].text[0] = 0;
        G_boxes[i].display[0] = 0;
        ktextbox_sync_display(&G_boxes[i]);

        hnd.idx = (int)i;
        return hnd;
    }

    return hnd;
}

int ktextbox_destroy(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return -1;

    if (G_focused_idx == h.idx)
        G_focused_idx = -1;
    if (G_selecting_idx == h.idx)
        G_selecting_idx = -1;

    if (G_boxes[h.idx].text_obj.idx >= 0)
        kgfx_obj_destroy(G_boxes[h.idx].text_obj);
    if (G_boxes[h.idx].caret_obj.idx >= 0)
        kgfx_obj_destroy(G_boxes[h.idx].caret_obj);
    if (G_boxes[h.idx].selection_obj.idx >= 0)
        kgfx_obj_destroy(G_boxes[h.idx].selection_obj);
    if (G_boxes[h.idx].root.idx >= 0)
        kgfx_obj_destroy(G_boxes[h.idx].root);

    G_boxes[h.idx] = (ktextbox_slot){0};
    return 0;
}

void ktextbox_update_all(void)
{
    static uint32_t last_revision;
    uint32_t revision = ui_theme_revision();
    if (revision != last_revision)
    {
        last_revision = revision;
        for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
            if (G_boxes[i].used)
                ktextbox_apply_visual(&G_boxes[i]);
    }
    kmouse_state mouse = {0};
    uint8_t left_now = 0;
    uint8_t left_pressed = 0;
    uint8_t left_released = 0;
    uint8_t needs_blink_refresh = 0;
    int hovered_idx = -1;
    int32_t hovered_z = 0;
    ktextbox_resolved_rect resolved[KTEXTBOX_MAX];

    kmouse_get_state(&mouse);
    if (G_repeat_usage && kinput_key_released(G_repeat_usage))
        ktextbox_clear_repeat_state();
    uint8_t phase = ktext_caret_phase(dihos_time_monotonic_ms(), G_caret_reset_ms);
    needs_blink_refresh = phase != G_caret_phase;
    G_caret_phase = phase;


    left_now = (mouse.buttons & KTEXTBOX_MOUSE_LEFT) ? 1u : 0u;
    left_pressed = left_now && !(G_prev_buttons & KTEXTBOX_MOUSE_LEFT);
    left_released = !left_now && (G_prev_buttons & KTEXTBOX_MOUSE_LEFT);

    for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
    {
        int inside = 0;

        resolved[i] = (ktextbox_resolved_rect){0};
        G_boxes[i].hovered = 0;

        if (!ktextbox_resolve_root_bounds(&G_boxes[i], &resolved[i]))
            continue;

        inside = mouse.x >= resolved[i].clip.x0 && mouse.y >= resolved[i].clip.y0 &&
                 mouse.x < resolved[i].clip.x1 && mouse.y < resolved[i].clip.y1;
        if (inside && !kwindow_obj_can_receive_input(G_boxes[i].root, mouse.x, mouse.y))
            inside = 0;

        if (inside && (hovered_idx < 0 || resolved[i].z >= hovered_z))
        {
            hovered_idx = (int)i;
            hovered_z = resolved[i].z;
        }
    }

    if (hovered_idx >= 0)
    {
        G_boxes[hovered_idx].hovered = 1;
        (void)kmouse_set_cursor(KMOUSE_CURSOR_BEAM);
    }

    if (left_pressed)
    {
        ktextbox_focus_slot(hovered_idx);
        if (hovered_idx >= 0)
        {
            uint8_t extend = ktextbox_shift_down();
            ktextbox_place_caret_from_mouse(&G_boxes[hovered_idx], &resolved[hovered_idx], mouse.x, extend);
            G_boxes[hovered_idx].selecting = 1u;
            G_selecting_idx = hovered_idx;
        }
    }
    else if (left_now && G_selecting_idx >= 0 && G_selecting_idx < KTEXTBOX_MAX &&
             G_boxes[G_selecting_idx].used && G_boxes[G_selecting_idx].enabled &&
             G_boxes[G_selecting_idx].selecting)
    {
        ktextbox_place_caret_from_mouse(&G_boxes[G_selecting_idx], &resolved[G_selecting_idx], mouse.x, 1u);
    }

    if (left_released || !left_now)
    {
        if (G_selecting_idx >= 0 && G_selecting_idx < KTEXTBOX_MAX)
            G_boxes[G_selecting_idx].selecting = 0u;
        G_selecting_idx = -1;
    }

    if (G_focused_idx >= 0 && G_focused_idx < KTEXTBOX_MAX && G_boxes[G_focused_idx].used && G_boxes[G_focused_idx].enabled)
    {
        ktextbox_slot *slot = &G_boxes[G_focused_idx];
        uint8_t shift = ktextbox_shift_down();
        uint8_t ctrl = ktextbox_ctrl_down();

        if (kinput_key_pressed(KEY_TAB) && slot->decorate && slot->suggestion[0])
        {
            uint32_t len = 0u;
            while (slot->suggestion[len]) ++len;
            if (slot->len + len <= slot->max_len)
            {
                ktextbox_record_undo(slot);
                ktextbox_insert_text(slot, slot->suggestion, len);
                ktextbox_reset_caret_blink();
                ktextbox_sync_display(slot);
            }
        }
        else if (kinput_key_pressed(KEY_ESCAPE))
        {
            if (slot->decorate && slot->suggestion[0])
            {
                slot->dismissed = 1u;
                slot->dismissed_hash = slot->decoration_hash;
                ktextbox_sync_display(slot);
            }
            else
                ktextbox_focus_slot(-1);
        }
        else
        {
            if (ctrl)
            {
                if (kinput_key_pressed(KEY_A))
                    ktextbox_select_all(slot);
                if (kinput_key_pressed(KEY_C))
                    (void)ktextbox_copy_selection_slot(slot);
                if (kinput_key_pressed(KEY_X))
                    (void)ktextbox_cut_selection_slot(slot);
                if (kinput_key_pressed(KEY_V))
                    (void)ktextbox_paste_slot(slot);
                if (kinput_key_pressed(KEY_Z))
                    (void)ktextbox_undo_slot(slot);
                if (kinput_key_pressed(KEY_Y))
                    (void)ktextbox_redo_slot(slot);
            }

            if (!ctrl)
            {
                if (ktextbox_key_repeat_trigger(KEY_BACKSPACE))
                {
                    ktextbox_backspace(slot);
                    ktextbox_reset_caret_blink();
                }
                if (ktextbox_key_repeat_trigger(KEY_DELETE))
                {
                    ktextbox_delete(slot, shift);
                    ktextbox_reset_caret_blink();
                }

                if (ktextbox_key_repeat_trigger(KEY_LEFT))
                {
                    if (!shift && ktextbox_has_selection(slot))
                        ktextbox_move_caret(slot, slot->sel_start, 0u);
                    else if (slot->caret > 0)
                        ktextbox_move_caret(slot, (uint16_t)(slot->caret - 1u), shift);
                }
                if (ktextbox_key_repeat_trigger(KEY_RIGHT))
                {
                    if (!shift && ktextbox_has_selection(slot))
                        ktextbox_move_caret(slot, slot->sel_end, 0u);
                    else if (slot->caret < slot->len)
                        ktextbox_move_caret(slot, (uint16_t)(slot->caret + 1u), shift);
                }
                if (ktextbox_key_repeat_trigger(KEY_HOME))
                    ktextbox_move_caret(slot, 0u, shift);
                if (ktextbox_key_repeat_trigger(KEY_END))
                    ktextbox_move_caret(slot, slot->len, shift);
            }

            if (kinput_key_pressed(KEY_ENTER) || kinput_key_pressed(KEY_KP_ENTER))
            {
                if (slot->on_submit)
                    slot->on_submit((ktextbox_handle){G_focused_idx}, slot->text, slot->user);

                if (G_focused_idx >= 0 && G_focused_idx < KTEXTBOX_MAX && G_boxes[G_focused_idx].used)
                    slot = &G_boxes[G_focused_idx];
                else
                    slot = 0;
            }

            if (slot)
            {
                if (!ctrl)
                {
                    for (uint32_t i = 0; i < (uint32_t)(sizeof(G_printable_usages) / sizeof(G_printable_usages[0])); ++i)
                    {
                        uint8_t usage = G_printable_usages[i];
                        char ch = 0;

                        if (!ktextbox_key_repeat_trigger(usage))
                            continue;

                        ch = kinput_key_ascii(usage, shift);
                        if (ch)
                        {
                            ktextbox_insert_char(slot, ch);
                            ktextbox_reset_caret_blink();
                        }
                    }
                }

                ktextbox_sync_display(slot);
            }
        }
    }
    else if (needs_blink_refresh)
    {
        for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
        {
            if (G_boxes[i].used && G_boxes[i].focused)
                ktextbox_sync_display(&G_boxes[i]);
        }
    }

    for (uint32_t i = 0; i < KTEXTBOX_MAX; ++i)
        if (G_boxes[i].used)
            ktextbox_apply_visual(&G_boxes[i]);

    G_prev_buttons = mouse.buttons;
}

kgfx_obj_handle ktextbox_root(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return (kgfx_obj_handle){-1};
    return G_boxes[h.idx].root;
}

void ktextbox_set_callback(ktextbox_handle h, ktextbox_on_submit_fn on_submit, void *user)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    G_boxes[h.idx].on_submit = on_submit;
    G_boxes[h.idx].user = user;
}

void ktextbox_set_style(ktextbox_handle h, const ktextbox_style *style)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used || !style)
        return;
    G_boxes[h.idx].style = *style;
    ktextbox_sync_display(&G_boxes[h.idx]);
}

void ktextbox_set_enabled(ktextbox_handle h, uint8_t enabled)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    enabled = enabled ? 1u : 0u;
    if (G_boxes[h.idx].enabled == enabled)
        return;

    G_boxes[h.idx].enabled = enabled;
    if (!G_boxes[h.idx].enabled && G_focused_idx == h.idx)
        G_focused_idx = -1;
    if (!G_boxes[h.idx].enabled && G_selecting_idx == h.idx)
        G_selecting_idx = -1;
    G_boxes[h.idx].hovered = 0;
    G_boxes[h.idx].focused = 0;
    G_boxes[h.idx].selecting = 0u;
    ktextbox_clear_selection(&G_boxes[h.idx]);
    ktextbox_sync_display(&G_boxes[h.idx]);
}

int ktextbox_enabled(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0;
    return G_boxes[h.idx].enabled != 0;
}

void ktextbox_set_focus(ktextbox_handle h, uint8_t focused)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    if (focused)
        ktextbox_focus_slot(h.idx);
    else if (G_focused_idx == h.idx)
        ktextbox_focus_slot(-1);
}

void ktextbox_clear_focus(void)
{
    ktextbox_focus_slot(-1);
}

int ktextbox_paste_focused(void)
{
    int idx=G_focused_idx;
    if(idx<0 || idx>=KTEXTBOX_MAX || !G_boxes[idx].used || !G_boxes[idx].enabled)return 0;
    kwindow_handle front=kwindow_front_window();
    if(!kwindow_focused(front))return 0;
    kgfx_obj_handle root=kwindow_root(front),h=G_boxes[idx].root;
    for(unsigned depth=0;depth<32;++depth){
        kgfx_obj *o=kgfx_obj_ref(h);
        if(!o || !o->visible)return 0;
        if(root.idx==h.idx && root.generation==h.generation)
            return ktextbox_paste((ktextbox_handle){idx})!=0;
        h=(kgfx_obj_handle){o->parent_idx,o->parent_generation};
    }
    return 0;
}

int ktextbox_focused(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0;
    return G_boxes[h.idx].focused != 0;
}

void ktextbox_set_bounds(ktextbox_handle h, int32_t x, int32_t y, uint32_t w, uint32_t h_px)
{
    kgfx_obj *root = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    root = kgfx_obj_ref(G_boxes[h.idx].root);
    if (!root || root->kind != KGFX_OBJ_RECT)
        return;

    root->u.rect.x = x;
    root->u.rect.y = y;
    root->u.rect.w = w;
    root->u.rect.h = h_px;
    ktextbox_sync_display(&G_boxes[h.idx]);
}

void ktextbox_set_font(ktextbox_handle h, const kfont *font)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used || !font)
        return;

    G_boxes[h.idx].font = font;
    ktextbox_sync_display(&G_boxes[h.idx]);
}

void ktextbox_set_paste_callback(ktextbox_handle h, ktextbox_on_paste_fn on_paste)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;
    G_boxes[h.idx].on_paste = on_paste;
}

void ktextbox_set_decoration(ktextbox_handle h, ktextbox_decorate_fn decorate)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;
    G_boxes[h.idx].decorate = decorate;
    ktextbox_sync_display(&G_boxes[h.idx]);
}

void ktextbox_set_text(ktextbox_handle h, const char *text)
{
    uint16_t len = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    if (!text)
        text = "";

    while (text[len] && len < KTEXTBOX_TEXT_CAP - 1)
    {
        G_boxes[h.idx].text[len] = text[len];
        len++;
    }

    G_boxes[h.idx].text[len] = 0;
    G_boxes[h.idx].len = len;
    G_boxes[h.idx].caret = len;
    G_boxes[h.idx].selection_anchor = len;
    G_boxes[h.idx].sel_start = len;
    G_boxes[h.idx].sel_end = len;
    G_boxes[h.idx].view_start = 0;
    G_boxes[h.idx].undo_count = 0u;
    G_boxes[h.idx].redo_count = 0u;
    ktextbox_clear_repeat_state();
    ktextbox_reset_caret_blink();
    ktextbox_sync_display(&G_boxes[h.idx]);
}

void ktextbox_clear(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    G_boxes[h.idx].len = 0;
    G_boxes[h.idx].caret = 0;
    G_boxes[h.idx].selection_anchor = 0;
    G_boxes[h.idx].sel_start = 0;
    G_boxes[h.idx].sel_end = 0;
    G_boxes[h.idx].view_start = 0;
    G_boxes[h.idx].text[0] = 0;
    G_boxes[h.idx].undo_count = 0u;
    G_boxes[h.idx].redo_count = 0u;
    ktextbox_sync_display(&G_boxes[h.idx]);
}

const char *ktextbox_text(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return "";
    return G_boxes[h.idx].text;
}

void ktextbox_select(ktextbox_handle h, uint32_t start, uint32_t end)
{
    ktextbox_slot *slot = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    slot = &G_boxes[h.idx];
    slot->sel_start = ktextbox_clamp_pos(slot, start);
    slot->sel_end = ktextbox_clamp_pos(slot, end);
    if (slot->sel_start > slot->sel_end)
    {
        uint16_t tmp = slot->sel_start;
        slot->sel_start = slot->sel_end;
        slot->sel_end = tmp;
    }
    slot->selection_anchor = slot->sel_start;
    slot->caret = slot->sel_end;
    ktextbox_reset_caret_blink();
    ktextbox_sync_display(slot);
}

int ktextbox_selection(ktextbox_handle h, uint32_t *out_start, uint32_t *out_end)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used || !out_start || !out_end)
        return -1;

    *out_start = G_boxes[h.idx].sel_start;
    *out_end = G_boxes[h.idx].sel_end;
    return 0;
}

uint32_t ktextbox_copy_selection(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0u;
    return ktextbox_copy_selection_slot(&G_boxes[h.idx]);
}

uint32_t ktextbox_cut_selection(ktextbox_handle h)
{
    uint32_t copied = 0u;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0u;

    copied = ktextbox_cut_selection_slot(&G_boxes[h.idx]);
    ktextbox_sync_display(&G_boxes[h.idx]);
    return copied;
}

uint32_t ktextbox_paste(ktextbox_handle h)
{
    uint32_t pasted = 0u;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0u;

    pasted = ktextbox_paste_slot(&G_boxes[h.idx]);
    ktextbox_sync_display(&G_boxes[h.idx]);
    return pasted;
}

int ktextbox_undo(ktextbox_handle h)
{
    int rc = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return -1;

    rc = ktextbox_undo_slot(&G_boxes[h.idx]);
    ktextbox_sync_display(&G_boxes[h.idx]);
    return rc;
}

int ktextbox_redo(ktextbox_handle h)
{
    int rc = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return -1;

    rc = ktextbox_redo_slot(&G_boxes[h.idx]);
    ktextbox_sync_display(&G_boxes[h.idx]);
    return rc;
}

void ktextbox_set_max_len(ktextbox_handle h, uint32_t max_len)
{
    ktextbox_slot *slot = 0;

    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return;

    slot = &G_boxes[h.idx];
    if (max_len == 0u || max_len >= KTEXTBOX_TEXT_CAP)
        max_len = KTEXTBOX_TEXT_CAP - 1u;
    slot->max_len = (uint16_t)max_len;
    if (slot->len > slot->max_len)
    {
        slot->len = slot->max_len;
        slot->text[slot->len] = 0;
        slot->caret = slot->len;
        ktextbox_clear_selection(slot);
    }
    ktextbox_sync_display(slot);
}

uint32_t ktextbox_max_len(ktextbox_handle h)
{
    if (h.idx < 0 || h.idx >= KTEXTBOX_MAX || !G_boxes[h.idx].used)
        return 0u;
    return G_boxes[h.idx].max_len;
}
