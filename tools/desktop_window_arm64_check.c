#include "kernel/kwrappers/kwindow.c"
#include "kernel/apps/desktop_switcher.h"
#include "kwrappers/kinput_swipe.h"
const char *desktop_profile_path(const char *path){return path;}

static kfb screen;
static kgfx_obj objects[4];
static placement_file disk[2];
static unsigned file_index,writes;
static int writable=1;
void *memcpy(void *out,const void *in,size_t count)
{
    for(size_t i=0;i<count;++i)((uint8_t *)out)[i]=((const uint8_t *)in)[i];
    return out;
}
int kfile_open(KFile *f,const char *path,uint32_t flags)
{
    file_index=path==placement_paths[1];
    return 0;
}
int kfile_storage_writable(void){return writable;}
uint64_t kfile_size(KFile *f){return sizeof(placement_file);}
int kfile_read(KFile *f,void *buf,uint32_t n,uint32_t *count)
{
    memcpy(buf,&disk[file_index],n);*count=n;return 0;
}
int kfile_write(KFile *f,const void *buf,uint32_t n,uint32_t *count)
{
    ++writes;memcpy(&disk[file_index],buf,n);*count=n;return 0;
}
void kfile_close(KFile *f){}
const kfb *kgfx_info(void) { return &screen; }
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle handle)
{
    return handle.idx >= 0 && handle.idx < 4 ? &objects[handle.idx] : 0;
}
kbutton_handle unused_button(void) { return (kbutton_handle){-1}; }
int kbutton_hovered(kbutton_handle h){return h.idx==42;}
kgfx_obj_handle kbutton_root(kbutton_handle button)
{
    return (kgfx_obj_handle){button.idx==42?3:-1};
}
void kbutton_set_enabled(kbutton_handle button, uint8_t enabled)
{
    (void)button;
    (void)enabled;
}

static void setup_window(int idx, int z, int x, int y)
{
    kwindow_slot *slot = &G_windows[idx];
    slot->used = slot->visible = 1;
    slot->modal_parent_idx = slot->modal_child_idx = -1;
    slot->root = (kgfx_obj_handle){idx};
    slot->titlebar = (kgfx_obj_handle){-1};
    slot->minimize_text.idx=slot->minimize_button.idx=-1;
    objects[idx].kind = KGFX_OBJ_RECT;
    objects[idx].parent_idx = -1;
    objects[idx].visible = 1;
    objects[idx].z = z;
    objects[idx].u.rect.x = x;
    objects[idx].u.rect.y = y;
    objects[idx].u.rect.w = 600;
    objects[idx].u.rect.h = 300;
}

int desktop_test_entry(void)
{
    kwindow_handle windows[3];
    screen.width = 1920;
    screen.height = 1080;
    setup_window(0, 2, 0, 0);
    setup_window(1, 3, 1000, 680);
    setup_window(2, 4, 1200, 700);
    objects[3].kind=KGFX_OBJ_RECT;objects[3].visible=1;
    objects[3].u.rect=(kgfx_rect_data){.x=0,.y=1020,.w=1920,.h=60};
    kwindow_register_dock((kgfx_obj_handle){3,0});
    if(kwindow_drop_target(1300,800).idx!=2)return 201;
    G_windows[2].titlebar=(kgfx_obj_handle){2,0};
    if(kwindow_drop_target(1300,800).idx>=0)return 202;
    G_windows[2].titlebar.idx=-1;
    objects[3].u.rect.y=780;
    if(kwindow_drop_target(1300,800).idx>=0)return 203;
    objects[3].u.rect.y=1020;
    if(!dock_covers(1919,1079) || dock_covers(1920,1080) || dock_covers(0,1019))return 97;
    objects[3].visible=0;
    if(dock_covers(120,1050))return 98;
    kwindow_register_dock((kgfx_obj_handle){-1,0});
    kwindow_handle first={0,0},second={1,0};
    if(kwindow_toggle_topmost(first)!=1 || !kwindow_raise(second) ||
       objects[0].z<=objects[1].z || kwindow_front_window().idx!=1 ||
       !kwindow_focused(second) || kwindow_focused(first))return 89;
    G_windows[2].popup=1;refresh_stack_offsets();
    if(kwindow_drop_target(1300,800).idx>=0)return 204;
    if(!kwindow_raise((kwindow_handle){2,0}) || objects[2].z<=objects[0].z)return 90;
    G_windows[2].popup=0;refresh_stack_offsets();
    if(kwindow_toggle_topmost(first)!=0 || objects[0].z>=objects[1].z)return 91;
    kwindow_load_bounds();
    kwindow_slot *slot=&G_windows[0];
    slot->style.theme_app=77;slot->style.remember_bounds=1;
    remember_window(slot,&objects[0]);kwindow_flush_bounds();
    if(writes)return 92;
    ui_frame_ms+=700;kwindow_flush_bounds();
    objects[0].u.rect.x=60;
    remember_window(slot,&objects[0]);ui_frame_ms+=700;writable=0;kwindow_flush_bounds();
    if(writes!=1)return 93;
    writable=1;ui_frame_ms+=5000;kwindow_flush_bounds();kwindow_load_bounds();
    if(writes!=2 || placements.entries[0].x!=60)return 94;
    disk[0].entries[0].x=999;
    kwindow_load_bounds();
    int32_t left=-1,top=-1;uint32_t w=0,h=0;
    slot->visible=0;
    restore_window(&slot->style,&left,&top,&w,&h);
    if(left || top || w!=600 || h!=300)return 95;
    slot->visible=1;slot->style.remember_bounds=0;objects[0].u.rect.x=0;
    objects[0].z=2;objects[1].z=3;objects[2].z=4;
    static desktop_switcher sw;
    switch_step(&sw,0,100);
    if(sw.count!=3 || sw.items[sw.selected].idx!=1)return 60;
    switch_step(&sw,0,200);
    if(sw.items[sw.selected].idx!=0 || kwindow_front_window().idx!=2)return 61;
    switch_step(&sw,1,300);
    if(sw.items[sw.selected].idx!=1)return 62;
    switch_finish(&sw,0,400);
    if(kwindow_front_window().idx!=2)return 63;
    switch_step(&sw,0,500);switch_finish(&sw,1,510);
    if(kwindow_front_window().idx!=1)return 64;
    switch_step(&sw,0,600);switch_finish(&sw,1,610);
    if(kwindow_front_window().idx!=0)return 65;
    switch_step(&sw,0,700);switch_finish(&sw,1,710);
    if(kwindow_front_window().idx!=2)return 66;
    switch_step(&sw,1,2000);
    if(sw.items[sw.selected].idx!=1)return 67;
    ++G_window_generation[1];
    switch_finish(&sw,1,2020);
    if(kwindow_front_window().idx!=2)return 68;
    G_window_generation[1]=0;
    objects[0].z=2;objects[1].z=3;objects[2].z=4;
    G_windows[2].modal_parent_idx=1;
    G_windows[1].modal_child_idx=2;
    if(kwindow_drop_target(1100,800).idx>=0)return 205;
    kwindow_minimize_click(unused_button(),&G_windows[1]);
    kwindow_minimize_click(unused_button(),&G_windows[2]);
    if(!G_windows[1].visible || !G_windows[2].visible)return 101;
    if(kwindow_toggle_topmost((kwindow_handle){2,0})!=1 ||
       !kwindow_topmost(second) || objects[2].z<=objects[1].z ||
       kwindow_toggle_topmost(second)!=0)return 96;
    switch_step(&sw,0,3000);
    if(sw.count!=2 || sw.items[sw.selected].idx!=0)return 70;
    switch_step(&sw,0,3010);
    if(sw.items[sw.selected].idx!=1)return 71;
    switch_finish(&sw,1,3020);
    if(kwindow_front_window().idx!=2 || objects[1].z>=objects[2].z)return 72;
    if(kwindow_desktop_create() || kwindow_desktop_current()!=1 ||
       kwindow_list_open(windows,3,1) || objects[2].visible ||
       !kwindow_visible((kwindow_handle){2,0}) || G_windows[2].minimized)return 80;
    if(kwindow_desktop_select(0) || kwindow_front_window().idx!=2)return 81;
    if(kwindow_desktop_move((kwindow_handle){2,0},1) ||
       !objects[1].visible || !objects[2].visible || objects[0].visible ||
       kwindow_list_open(windows,3,1)!=2 || kwindow_front_window().idx!=2)return 82;
    if(kwindow_desktop_close() || !objects[0].visible || kwindow_desktop_count()!=1 ||
       !kwindow_desktop_close() || !kwindow_desktop_select(1))return 83;
    while(kwindow_desktop_count()<KWIN_DESKTOP_LIMIT)if(kwindow_desktop_create())return 84;
    if(!kwindow_desktop_create())return 85;
    while(kwindow_desktop_count()>1)if(kwindow_desktop_close())return 86;
    G_windows[2].modal_parent_idx=G_windows[1].modal_child_idx=-1;
    objects[0].z=2;objects[1].z=3;objects[2].z=4;
    kwindow_minimize_click(unused_button(),&G_windows[1]);
    if(!kwindow_minimized((kwindow_handle){1,0}) || G_windows[1].close_requested)return 73;
    switch_step(&sw,0,3900);
    switch_finish(&sw,1,3910);
    if(!G_windows[1].visible || G_windows[1].minimized || kwindow_front_window().idx!=1)return 74;
    objects[0].z=2;objects[1].z=3;objects[2].z=4;
    if (kwindow_list_open(windows, 2, 0) != 2 || windows[0].idx != 2 || windows[1].idx != 1)
        return 11;
    if (kwindow_minimize(windows[0]) != 0 || !kwindow_minimized(windows[0]) ||
        kwindow_visible(windows[0]))
        return 12;
    if (kwindow_list_open(windows, 3, 0) != 2 || windows[0].idx != 1)
        return 13;
    if (kwindow_list_open(windows, 3, 1) != 3 || windows[0].idx != 2)
        return 14;
    if (!kwindow_raise(windows[0]) || kwindow_minimized(windows[0]) || !kwindow_visible(windows[0]))
        return 15;
    if(kwindow_minimize(windows[2]))return 50;
    kwindow_toggle_desktop();
    if(kwindow_front_window().idx!=-1)return 51;
    kwindow_toggle_desktop();
    if(!kwindow_minimized(windows[2]) || kwindow_front_window().idx!=windows[0].idx ||
       !kwindow_visible(windows[1]))return 52;
    kwindow_set_visible(windows[2],1);
    if (kwindow_set_fullscreen(windows[0], 1) != 0)
        return 16;
    kwindow_set_work_area_insets(84, 52, 92, 60);
    if (objects[0].u.rect.x != 84 || objects[0].u.rect.y != 52 ||
        objects[2].u.rect.x != 84 || objects[2].u.rect.y != 52 ||
        objects[2].u.rect.w != 1744 || objects[2].u.rect.h != 968)
        return 17;
    if (kwindow_set_fullscreen(windows[0], 0) != 0 || objects[2].u.rect.w != 600 ||
        objects[2].u.rect.h != 300 || objects[2].u.rect.x != 1200)
        return 18;
    screen.width = 800;
    screen.height = 600;
    kwindow_set_work_area_insets(0, 0, 70, 0);
    if (objects[2].u.rect.x != 130 || objects[2].u.rect.y != 300)
        return 19;
    G_windows[2].title_text.idx=G_windows[2].close_text.idx=G_windows[2].fullscreen_text.idx=-1;
    kwindow_make_popup(windows[0]);
    if(!kwindow_visible(windows[0]) || kwindow_list_open(windows,3,1)!=2 ||
       windows[0].idx==2 || windows[1].idx==2) return 20;
    // A popup owns keyboard input without changing the highlighted app.
    kwindow_handle popup={2,0}, app={1,0}, other={0,0};
    kwindow_minimize_click(unused_button(),&G_windows[2]);
    if(!kwindow_visible(popup) || kwindow_minimized(popup))return 102;
    switch_step(&sw,0,4000);
    if(sw.count!=2 || sw.items[sw.selected].idx!=0)return 69;
    switch_finish(&sw,0,4050);
    if(!kwindow_focused(popup) || kwindow_focused(app) || kwindow_front_window().idx!=1) return 25;
    kwindow_set_visible(popup,0);
    if(!kwindow_focused(app) || kwindow_front_window().idx!=1) return 26;
    kwindow_raise(other);
    kwindow_set_visible(popup,1);
    kwindow_raise(popup);
    if(!kwindow_focused(popup) || kwindow_front_window().idx!=0) return 27;
    if(kwindow_minimize(other) || kwindow_front_window().idx!=1) return 28;
    if(kwindow_minimize(app) || kwindow_front_window().idx!=-1) return 29;
    kwindow_raise(app);
    ui_visuals=ui_effects_default();
    kwindow_handle anim={1};
    ui_frame_ms=500;
    if(kwindow_minimize(anim)||kwindow_visible(anim)||!objects[1].visible||!G_windows[1].motion)return 21;
    ui_frame_ms+=80; kwindow_motion_step(&G_windows[1],0);
    if(!objects[1].u.rect.reveal || objects[1].u.rect.reveal>=256)return 22;
    ui_frame_ms+=100;kwindow_motion_step(&G_windows[1],0);
    if(objects[1].visible || G_windows[1].motion) return 23;
    kwindow_raise(anim);
    ui_frame_ms+=200;kwindow_motion_step(&G_windows[1],0);
    if(!objects[1].visible || objects[1].u.rect.reveal || G_windows[1].motion)return 24;
    ui_visuals.motion_ms=0;
    if(!kwindow_snap(popup,KWIN_LEFT))return 30;
    kgfx_rect_data *r=&objects[1].u.rect;
    r->x=90;r->y=60;r->w=300;r->h=210;
    screen.width=801;screen.height=601;
    kwindow_set_work_area_insets(0,0,0,50);
    G_windows[1].fullscreen_button.idx=42;
    objects[3].kind=KGFX_OBJ_RECT;
    objects[3].visible=1;
    objects[3].parent_idx=-1;
    objects[3].u.rect=(kgfx_rect_data){.x=250,.y=60,.w=40,.h=30};
    int32_t cx,by;
    if(kwindow_hovered_maximize(&cx,&by).idx!=1 || cx!=270 || by!=90)return 53;
    G_windows[1].fullscreen_button.idx=-1;
    for(unsigned zone=KWIN_LEFT;zone<=KWIN_BOTTOM_RIGHT;zone++)
        if(!kwindow_layout_available(app,zone,0) || r->w!=300)return 54;
    if(kwindow_snap(app,KWIN_RIGHT) || r->x!=400 || r->w!=401 || r->h!=551)return 31;
    kwindow_handle anchor;
    if(kwindow_take_assist(&anchor)!=KWIN_LEFT || anchor.idx!=app.idx || kwindow_take_assist(&anchor))return 110;
    if(!kwindow_layout_available(other,KWIN_LEFT,0))return 111;
    kwindow_raise(other);
    if(kwindow_snap(other,KWIN_LEFT) || kwindow_take_assist(&anchor))return 112;
    G_windows[1].resize_edges=KWINDOW_RESIZE_LEFT;
    if(!resize_split(&G_windows[1],20) || r->x!=420 || r->w!=381 || objects[0].u.rect.w!=420)return 113;
    G_windows[1].style.min_width=350;
    if(!resize_split(&G_windows[1],200) || r->w!=350 || objects[0].u.rect.w!=451)return 114;
    G_windows[1].style.min_width=0;
    G_windows[1].resize_edges=KWINDOW_RESIZE_RIGHT;
    if(resize_split(&G_windows[1],5))return 115;
    G_windows[1].resize_edges=0;
    if(kwindow_snap(other,0) || kwindow_snap(other,KWIN_LEFT) || objects[0].u.rect.w!=451)return 118;
    kwindow_snap(other,0);kwindow_minimize(other);kwindow_raise(app);
    kinput_swipe gesture={0};
    if(kinput_swipe_step(&gesture,2,400,400,0) || kinput_swipe_step(&gesture,3,400,400,0) ||
       kinput_swipe_step(&gesture,3,450,300,0) || kinput_swipe_step(&gesture,3,400,100,0)!=KSWIPE_UP ||
       kinput_swipe_step(&gesture,3,400,0,0) || kinput_swipe_step(&gesture,2,500,0,0))return 116;
    kinput_swipe_step(&gesture,0,0,0,0);
    kinput_swipe_step(&gesture,3,400,400,0);
    if(kinput_swipe_step(&gesture,3,100,405,0)!=KSWIPE_LEFT)return 117;
    if(kwindow_snap(app,KWIN_BOTTOM_LEFT) || r->x!=0 || r->y!=275 || r->h!=276)return 32;
    if(kwindow_snap(app,KWIN_MAXIMIZE) || !kwindow_fullscreen(app))return 33;
    kwindow_set_work_area_insets(60,10,1,1);
    if(kwindow_snap(app,0) || r->x!=60 || r->y!=305 || r->w!=370 || r->h!=295)return 34;
    if(kwindow_snap(app,0) || r->x!=90 || r->y!=60 || r->w!=300 || r->h!=210)return 35;
    if(snap_zone(0,0)!=KWIN_TOP_LEFT || snap_zone(400,0)!=KWIN_MAXIMIZE ||
       snap_zone(800,600)!=KWIN_BOTTOM_RIGHT || snap_zone(400,400)!=0)return 36;
    G_windows[1].style.min_width=380;
    if(kwindow_layout_available(app,KWIN_RIGHT,0))return 55;
    if(!kwindow_snap(app,KWIN_RIGHT) || r->w!=300)return 37;
    G_windows[1].style.min_width=0;
    if(kwindow_snap(app,KWIN_LEFT))return 38;
    drag_start_x=245;drag_start_y=20;drag_moved=0;
    snap_drag(&G_windows[1],&objects[1],400,120,155,100);
    if(r->w!=300 || r->x!=250 || r->y!=110 || G_windows[1].snap)return 39;
    if(kwindow_snap(app,0)||!kwindow_minimized(app))return 40;
    drag_moved=0;drag_start_x=106;drag_start_y=140;ui_frame_ms=1000;
    if(title_double_click(1,106,140))return 41;
    ui_frame_ms+=140;
    if(!title_double_click(1,107,140))return 42;
    if(title_double_click(1,106,140))return 43;
    ui_frame_ms+=420;
    if(title_double_click(1,106,140))return 44;
    drag_moved=1;
    if(title_double_click(1,106,140))return 45;
    ui_visuals=ui_effects_default();
    ui_visuals.opacity=70;
    ui_visuals.blur=1;
    kwindow_set_visible(popup,1);
    if(!objects[2].u.rect.blur || objects[2].alpha!=178)return 46;
    kwindow_set_visible(popup,0);
    if(!objects[2].visible || G_windows[2].motion!=WIN_EXIT)return 47;
    G_windows[0].popup=1;
    kwindow_set_visible(other,1);
    if(objects[2].visible || G_windows[2].motion)return 48;
    kwindow_set_visible(other,0);
    ui_visuals.blur=0;
    kwindow_set_visible(popup,1);
    if(objects[0].visible || objects[2].u.rect.blur || objects[2].alpha!=178)return 49;
    ui_visuals.blur=1;ui_visuals.opacity=55;
    kwindow_sync_popup_effects();
    ui_frame_ms+=500;kwindow_motion_step(&G_windows[2],0);
    if(!objects[2].visible || !objects[2].u.rect.blur || objects[2].alpha!=140)return 87;
    kwindow_set_visible(popup,0);
    ui_visuals.blur=0;ui_visuals.opacity=100;
    kwindow_sync_popup_effects();
    if(objects[2].visible || G_windows[2].motion || objects[2].u.rect.blur || objects[2].alpha!=255)return 88;
    return 0;
}

uint32_t ktext_scale_from_fp(uint32_t fp) { return fp; }
uint32_t ktext_scale_mul_px(uint32_t px, uint32_t scale) { return px * scale; }
kgfx_obj_handle kgfx_obj_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                  int32_t z, kcolor fill, uint8_t visible)
{ return (kgfx_obj_handle){-1}; }
kgfx_obj_handle kgfx_obj_add_text(const kfont *font, const char *text, int32_t x,
                                  int32_t y, int32_t z, kcolor color, uint8_t alpha,
                                  uint32_t scale, int32_t cs, int32_t ls,
                                  ktext_align align, uint8_t visible)
{ return (kgfx_obj_handle){-1}; }
kbutton_handle kbutton_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                int32_t z, const kbutton_style *style,
                                kbutton_on_click_fn click, void *user)
{ return (kbutton_handle){-1}; }
int kbutton_destroy(kbutton_handle h) { return 0; }
int kgfx_obj_destroy(kgfx_obj_handle h) { return 0; }
void kmouse_get_state(kmouse_state *out) { *out = (kmouse_state){0}; }
int kmouse_set_cursor(kmouse_cursor cursor) { return 0; }

#include "kernel/system/ui_theme.c"
void kbutton_set_style(kbutton_handle h,const kbutton_style *s){}
void kbutton_bind_label(kbutton_handle h,kgfx_obj_handle label,kcolor preferred){}
