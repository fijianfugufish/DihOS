#include "kwrappers/kbutton.h"
#include "system/ui_theme.h"
#include "../../sdk/sacx/include/sacx_ui_controls.h"
#include "hyperv/hyperv_diag.h"
#include "kwrappers/kmouse.h"
#include "kwrappers/kwindow.h"

#ifndef KBUTTON_MAX
#define KBUTTON_MAX 1024
#endif

#define KBUTTON_MOUSE_LEFT 0x01u

typedef struct
{
    int32_t x0, y0, x1, y1;
    uint8_t enabled;
} kbutton_clip_rect;

typedef struct
{
    int32_t x;
    int32_t y;
    int32_t z;
    kbutton_clip_rect clip;
    uint8_t valid;
} kbutton_resolved_rect;

typedef struct
{
    uint8_t used;
    uint8_t enabled;
    uint8_t hovered;
    uint8_t pressed;
    kgfx_obj_handle root;
    kgfx_obj_handle label;
    kcolor preferred;
    uint32_t locks, fade_start;
    kcolor fade_from;
    uint8_t fading;
    kbutton_style style;
    kbutton_on_click_fn on_click;
    void *user;
} kbutton_slot;

static kbutton_slot G_buttons[KBUTTON_MAX];
static uint8_t G_prev_buttons = 0;
static uint8_t G_prev_hovered[KBUTTON_MAX];
static uint8_t G_prev_pressed[KBUTTON_MAX];
static kbutton_resolved_rect G_resolved[KBUTTON_MAX];
static uint16_t G_active[KBUTTON_MAX];
static uint32_t G_active_count;

static inline int32_t kbutton_max_i32(int32_t a, int32_t b)
{
    return (a > b) ? a : b;
}

static inline int32_t kbutton_min_i32(int32_t a, int32_t b)
{
    return (a < b) ? a : b;
}

static inline int kbutton_clip_intersect(kbutton_clip_rect *dst, const kbutton_clip_rect *other)
{
    if (!dst || !other || !dst->enabled || !other->enabled)
        return 1;

    dst->x0 = kbutton_max_i32(dst->x0, other->x0);
    dst->y0 = kbutton_max_i32(dst->y0, other->y0);
    dst->x1 = kbutton_min_i32(dst->x1, other->x1);
    dst->y1 = kbutton_min_i32(dst->y1, other->y1);
    return dst->x0 < dst->x1 && dst->y0 < dst->y1;
}

static void kbutton_obj_local_origin(const kgfx_obj *o, int32_t *x, int32_t *y)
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

static int kbutton_parent_clip_bounds(const kgfx_obj *o, int32_t world_x, int32_t world_y, kbutton_clip_rect *clip)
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

static int kbutton_resolve_obj(kgfx_obj_handle h, kbutton_resolved_rect *out, uint32_t depth)
{
    const kfb *fb = 0;
    kgfx_obj *o = 0;
    int32_t local_x = 0;
    int32_t local_y = 0;
    kbutton_resolved_rect parent = {0};
    kbutton_clip_rect parent_bounds = {0};
    kgfx_obj_handle parent_handle;

    if (!out || depth > 32u)
        return 0;

    o = kgfx_obj_ref(h);
    fb = kgfx_info();
    if (!o || !fb)
        return 0;

    kbutton_obj_local_origin(o, &local_x, &local_y);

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
    if (!kbutton_resolve_obj(parent_handle, &parent, depth + 1u))
        return 0;

    out->x += parent.x;
    out->y += parent.y;
    out->z += parent.z;
    out->clip = parent.clip;

    if (o->clip_to_parent && kbutton_parent_clip_bounds(kgfx_obj_ref(parent_handle), parent.x, parent.y, &parent_bounds))
    {
        if (!kbutton_clip_intersect(&out->clip, &parent_bounds))
            return 0;
    }

    return 1;
}

static int kbutton_resolve_root_bounds(const kbutton_slot *slot, kbutton_resolved_rect *out)
{
    kgfx_obj *o = 0;

    if (!slot || !slot->used || !slot->enabled || !out)
        return 0;

    o = kgfx_obj_ref(slot->root);
    if (!o || !o->visible || o->kind != KGFX_OBJ_RECT)
        return 0;

    if (!kbutton_resolve_obj(slot->root, out, 0))
        return 0;

    out->clip.x0 = kbutton_max_i32(out->clip.x0, out->x);
    out->clip.y0 = kbutton_max_i32(out->clip.y0, out->y);
    out->clip.x1 = kbutton_min_i32(out->clip.x1, out->x + (int32_t)o->u.rect.w);
    out->clip.y1 = kbutton_min_i32(out->clip.y1, out->y + (int32_t)o->u.rect.h);

    return out->clip.x0 < out->clip.x1 && out->clip.y0 < out->clip.y1;
}

static void kbutton_resolve_visual(kbutton_slot *slot, kgfx_obj *o)
{
    kcolor fill = black;

    const kbutton_style *style = &slot->style;
    kcolor outline = style->outline;
    fill = style->fill;
    if (slot->pressed && slot->hovered)
        fill = style->pressed_fill;
    else if (slot->hovered)
        fill = style->hover_fill;
    if (style->theme_role || !slot->enabled)
    {
        sacx_theme theme;
        ui_theme_get(style->theme_app, &theme);
        if (!slot->enabled)
            fill = (slot->locks & SACX_LOCK_DISABLED) ? style->fill : ui_rgb(theme.disabled);
        else if (style->theme_role != KBUTTON_APP || (theme.flags & SACX_THEME_ENFORCE))
        {
            const int selected = style->theme_role == KBUTTON_SELECTED;
            const int close = style->theme_role == KBUTTON_CLOSE;
            uint32_t color = sacx_ui_button_fill(&theme,1,selected,slot->hovered,slot->pressed,close);
            uint32_t state = !slot->hovered ? SACX_LOCK_FILL :
                (slot->pressed ? SACX_LOCK_PRESSED : SACX_LOCK_HOVER);
            if (!(slot->locks & state))
                fill = ui_rgb(color);
            if (!(slot->locks & SACX_LOCK_OUTLINE))
                outline = ui_rgb(selected || slot->hovered ? theme.accent : theme.border);
        }
    }

    o->u.rect.radius=style->theme_role && !(slot->locks & SACX_LOCK_FILL) ?
        (uint8_t)ui_visuals.control_radius : 0;
    // Lift opaque desktop controls just above the panel. Pressing removes
    // that edge. Leave translucent rows and app-owned styles alone.
    if(style->theme_role==KBUTTON_STANDARD || style->theme_role==KBUTTON_SELECTED)
        o->u.rect.shadow=ui_visuals.shadow && style->alpha==255 && !slot->locks &&
            slot->enabled && !(slot->pressed && slot->hovered) ? 2 : 0;
    if (slot->fading) {
        unsigned t=ui_transition(ui_frame_ms-slot->fade_start,slot->pressed ?
            ui_visuals.hover_ms/2 : ui_visuals.hover_ms);
        if (t>=256 || !slot->enabled || slot->locks) slot->fading=0;
        else {
            fill.r=(slot->fade_from.r*(256-t)+fill.r*t+128)>>8;
            fill.g=(slot->fade_from.g*(256-t)+fill.g*t+128)>>8;
            fill.b=(slot->fade_from.b*(256-t)+fill.b*t+128)>>8;
        }
    }
    o->fill = fill;
    o->alpha = slot->style.alpha;
    o->outline = outline;
    o->outline_alpha = slot->style.outline_alpha;
    o->outline_width = slot->style.outline_width;
}

static void kbutton_apply_visual(kbutton_slot *slot)
{
    if (!slot || !slot->used) return;
    kgfx_obj *o=kgfx_obj_ref(slot->root);
    if (!o || o->kind!=KGFX_OBJ_RECT)return;
    kbutton_resolve_visual(slot,o);
    if(slot->label.idx<0)return;
    kgfx_obj *label=kgfx_obj_ref(slot->label);
    if(label && label->kind==KGFX_OBJ_TEXT){
        kcolor bg=o->fill,fg=slot->preferred;
        label->fill=ui_rgb(sacx_ui_ink((bg.r<<16)|(bg.g<<8)|bg.b,
                                      (fg.r<<16)|(fg.g<<8)|fg.b));
    }
}

void kbutton_bind_label(kbutton_handle h,kgfx_obj_handle label,kcolor preferred)
{
    if(h.idx<0 || h.idx>=KBUTTON_MAX || !G_buttons[h.idx].used)return;
    kbutton_slot *slot=&G_buttons[h.idx];
    slot->label=label;
    slot->preferred=preferred;
    kbutton_apply_visual(slot);
}

// Resolve normal controls without registering callbacks in the paused desktop.
void kbutton_session_draw(int x,int y,unsigned w,unsigned h,int selected,int hovered,int pressed)
{
    kbutton_slot slot={0};
    kgfx_obj o={0};
    slot.enabled=1; slot.hovered=hovered; slot.pressed=pressed;
    slot.style=kbutton_style_default();
    slot.style.theme_role=selected ? KBUTTON_SELECTED : KBUTTON_STANDARD;
    kbutton_resolve_visual(&slot,&o);
    kgfx_session_rect(x,y,w,h,o.fill,o.outline,o.outline_width,o.u.rect.radius,o.u.rect.shadow);
}

void kbutton_init(void)
{
    for (uint32_t i = 0; i < KBUTTON_MAX; ++i)
        G_buttons[i] = (kbutton_slot){0};
    G_prev_buttons = 0;
    G_active_count = 0u;
}

kbutton_handle kbutton_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                int32_t z, const kbutton_style *style,
                                kbutton_on_click_fn on_click, void *user)
{
    kbutton_handle hnd = {-1};
    kbutton_style resolved_style = kbutton_style_default();
    kgfx_obj_handle root = {-1};

    if (style)
        resolved_style = *style;
    else
        resolved_style.theme_role = KBUTTON_STANDARD;

    for (uint32_t i = 0; i < KBUTTON_MAX; ++i)
    {
        if (G_buttons[i].used)
            continue;

        root = kgfx_obj_add_rect(x, y, w, h, z, resolved_style.fill, 1);
        if (root.idx < 0)
            return hnd;

        G_buttons[i].locks = 0;
        G_buttons[i].fading=0;
        G_buttons[i].used = 1;
        G_buttons[i].enabled = 1;
        G_buttons[i].hovered = 0;
        G_buttons[i].pressed = 0;
        G_buttons[i].root = root;
        G_buttons[i].label.idx = -1;
        G_buttons[i].style = resolved_style;
        G_buttons[i].on_click = on_click;
        G_buttons[i].user = user;
        uint32_t position=G_active_count;
        while(position && G_active[position-1u]>i) { G_active[position]=G_active[position-1u];--position; }
        G_active[position]=(uint16_t)i;++G_active_count;
        kbutton_apply_visual(&G_buttons[i]);

        hnd.idx = (int)i;
        return hnd;
    }

    return hnd;
}

int kbutton_destroy(kbutton_handle h)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return -1;

    kgfx_obj_destroy(G_buttons[h.idx].root);
    G_buttons[h.idx] = (kbutton_slot){0};
    for(uint32_t i=0u;i<G_active_count;++i)if(G_active[i]==(uint16_t)h.idx) {
        for(uint32_t j=i+1u;j<G_active_count;++j)G_active[j-1u]=G_active[j];
        --G_active_count;break;
    }
    return 0;
}

void kbutton_update_all(void)
{
    static uint32_t last_revision;
    uint32_t revision = ui_theme_revision();
    if (last_revision != revision)
    {
        last_revision = revision;
        for (uint32_t i = 0; i < G_active_count; ++i)
        {
            kbutton_slot *slot = &G_buttons[G_active[i]];
            if (slot->style.theme_role || !slot->enabled)
                kbutton_apply_visual(slot);
        }
    }
    kmouse_state mouse = {0};
    uint8_t left_now = 0;
    uint8_t left_pressed = 0;
    uint8_t left_released = 0;
    int hovered_idx = -1;
    int32_t hovered_z = 0;
    /* Callbacks may destroy or create controls. Iterate a stable list and
     * retain slot-index tie order, without scanning all unused pool slots. */
    uint16_t active[KBUTTON_MAX];
    uint32_t count=G_active_count;
    for(uint32_t p=0u;p<count;++p)active[p]=G_active[p];

    kmouse_get_state(&mouse);

    left_now = (mouse.buttons & KBUTTON_MOUSE_LEFT) ? 1u : 0u;
    left_pressed = left_now && !(G_prev_buttons & KBUTTON_MOUSE_LEFT);
    left_released = !left_now && (G_prev_buttons & KBUTTON_MOUSE_LEFT);

    for (uint32_t p = 0; p < count; ++p)
    {
        uint32_t i=active[p];
        int inside = 0;

        G_prev_hovered[i] = G_buttons[i].hovered;
        G_prev_pressed[i] = G_buttons[i].pressed;
        G_resolved[i] = (kbutton_resolved_rect){0};
        G_buttons[i].hovered = 0;

        if (!kbutton_resolve_root_bounds(&G_buttons[i], &G_resolved[i]))
            continue;

        inside = mouse.x >= G_resolved[i].clip.x0 && mouse.y >= G_resolved[i].clip.y0 &&
                 mouse.x < G_resolved[i].clip.x1 && mouse.y < G_resolved[i].clip.y1;
        if (inside && !kwindow_obj_can_receive_input(G_buttons[i].root, mouse.x, mouse.y))
            inside = 0;

        if (inside && (hovered_idx < 0 || G_resolved[i].z >= hovered_z))
        {
            hovered_idx = (int)i;
            hovered_z = G_resolved[i].z;
        }
    }

    if (left_pressed || left_released)
        hyperv_trace("button",mouse.x,mouse.y,hovered_idx,left_now);

    if (hovered_idx >= 0)
    {
        G_buttons[hovered_idx].hovered = 1;
        (void)kmouse_set_cursor(KMOUSE_CURSOR_LINK);
    }

    if (left_pressed)
    {
        for (uint32_t p = 0; p < count; ++p)
            G_buttons[active[p]].pressed = 0;
        if (hovered_idx >= 0)
            G_buttons[hovered_idx].pressed = 1;
    }

    if (left_released)
    {
        for (uint32_t p = 0; p < count; ++p)
        {
            uint32_t i=active[p];
            if (G_buttons[i].pressed && G_buttons[i].hovered && G_buttons[i].on_click)
                G_buttons[i].on_click((kbutton_handle){(int)i}, G_buttons[i].user);
            G_buttons[i].pressed = 0;
        }
    }
    else if (!left_now)
    {
        for (uint32_t p = 0; p < count; ++p)
            G_buttons[active[p]].pressed = 0;
    }

    for (uint32_t p = 0; p < count; ++p) {
        uint32_t i=active[p];
        kbutton_slot *slot=&G_buttons[i];
        if (!slot->used) continue;
        int changed=slot->hovered!=G_prev_hovered[i] || slot->pressed!=G_prev_pressed[i];
        if (changed && ui_visuals.hover_ms && slot->style.theme_role && !slot->locks) {
            kgfx_obj *root=kgfx_obj_ref(slot->root);
            if (root) {
                slot->fade_from=root->fill;
                slot->fade_start=ui_frame_ms;
                slot->fading=1;
            }
        }
        if (changed || slot->fading) kbutton_apply_visual(slot);
    }

    G_prev_buttons = mouse.buttons;
}

kgfx_obj_handle kbutton_root(kbutton_handle h)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return (kgfx_obj_handle){-1};
    return G_buttons[h.idx].root;
}

void kbutton_set_callback(kbutton_handle h, kbutton_on_click_fn on_click, void *user)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return;
    G_buttons[h.idx].on_click = on_click;
    G_buttons[h.idx].user = user;
}

void kbutton_set_theme_locks(kbutton_handle h, uint32_t locks)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return;
    G_buttons[h.idx].locks = locks;
    kbutton_apply_visual(&G_buttons[h.idx]);
}

void kbutton_set_style(kbutton_handle h, const kbutton_style *style)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used || !style)
        return;

    G_buttons[h.idx].style = *style;
    kbutton_apply_visual(&G_buttons[h.idx]);
}

void kbutton_set_enabled(kbutton_handle h, uint8_t enabled)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return;

    enabled = enabled ? 1u : 0u;
    if (G_buttons[h.idx].enabled == enabled)
        return;

    G_buttons[h.idx].enabled = enabled;
    if (!G_buttons[h.idx].enabled)
    {
        G_buttons[h.idx].hovered = 0;
        G_buttons[h.idx].pressed = 0;
    }
    kbutton_apply_visual(&G_buttons[h.idx]);
}

int kbutton_enabled(kbutton_handle h)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return 0;
    return G_buttons[h.idx].enabled != 0;
}

int kbutton_hovered(kbutton_handle h)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return 0;
    return G_buttons[h.idx].hovered != 0;
}

int kbutton_pressed(kbutton_handle h)
{
    if (h.idx < 0 || h.idx >= KBUTTON_MAX || !G_buttons[h.idx].used)
        return 0;
    return G_buttons[h.idx].pressed != 0;
}
