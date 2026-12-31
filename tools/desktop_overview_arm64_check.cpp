// Drive the shell's overview input with synthetic windows and hit rectangles.
// Window geometry and modal behaviour are covered by desktop_window_arm64_check.
#include "kwrappers/kinput.h"
struct kwindow_handle {int idx;};
using kgfx_obj_handle=int;
struct kmouse_state {int x,y,wheel,buttons;};
struct Rect {int x,y,w,h;};
struct Object {bool visible; struct { Rect rect; } u;};
static Object objects[20];
static kmouse_state mouse;
static int key,moved=-1,raised=-1,snapped=-1;
static unsigned current,desktops=1,assist,windows=7;
enum {KWIN_LEFT=1,KWIN_RIGHT=2,KWIN_DESKTOP_LIMIT=8,KMOUSE_CURSOR_ARROW=0};
int kinput_key_down(uint8_t k){return k==KEY_LGUI && key==KEY_TAB;}
int kinput_key_pressed(uint8_t k){return k==key;}
unsigned kinput_take_swipe(){return 0;}
char kinput_key_ascii(uint8_t k,uint8_t){return k==KEY_A?'a':0;}
static void kmouse_get_state(kmouse_state *m){*m=mouse;}
static int kmouse_buttons(){return mouse.buttons;}
static void kmouse_switch_cursor(int){}
static Object *kgfx_obj_ref(int i){return &objects[i];}
static void kgfx_gpu_force_composition_frame(){}
static void SetObjectVisible(int,int){}
static void copy_text(char *dst,unsigned cap,const char *src){
    while(--cap && *src)*dst++=*src++;
    *dst=0;
}
static unsigned kwindow_desktop_current(){return current;}
static unsigned kwindow_desktop_count(){return desktops;}
static void kwindow_desktop_create(){if(desktops<8)current=desktops++;}
static void kwindow_desktop_select(unsigned d){current=d;}
static int kwindow_desktop_close(){if(desktops==1)return -1;--desktops;if(current)--current;return 0;}
static int kwindow_desktop_move(kwindow_handle h,unsigned d){moved=h.idx;current=d;return 0;}
static unsigned kwindow_list_open(kwindow_handle *list,int,int){
    for(unsigned i=0;i<windows;i++)list[i].idx=i;
    return windows;
}
static bool switch_same(kwindow_handle a,kwindow_handle b){return a.idx==b.idx;}
static bool switch_valid(kwindow_handle h){return (unsigned)h.idx<windows;}
static kwindow_handle switch_dialog(kwindow_handle h){return h;}
static bool kwindow_has_active_modal(kwindow_handle){return false;}
static void kwindow_toggle_desktop(){}
static void kwindow_raise(kwindow_handle h){raised=h.idx;}
static unsigned kwindow_snapped(kwindow_handle){return KWIN_LEFT;}
static void kwindow_snap(kwindow_handle h,unsigned zone){if(zone==KWIN_RIGHT)snapped=h.idx;}
static bool kwindow_layout_available(kwindow_handle h,unsigned,int){return h.idx!=1;}
static unsigned kwindow_take_assist(kwindow_handle *h){h->idx=0;unsigned v=assist;assist=0;return v;}
static int kwindow_ui_scale_i32(int x){return x;}
struct DesktopShell {
    bool initialized_,font_,pending_gui;
    int desktop_hud_,desktop_until_,desktop_seen_,dock_poll_;
    kwindow_handle launcher_;
    struct {int active,resume_until;} switcher_;
    struct {bool tracking,ready;int preview;} desk_;
    struct {
        int root;
        struct {int frame;} tiles[14],cards[6];
        kwindow_handle items[64],anchor,held;
        unsigned count,selected,assist,desktop;
        int pressed,x,y;
        bool active,down,drag,editing,wait_release;
        char names[8][19],edit[19];
        unsigned refresh;
    } view_;
    void HidePopups(){}
    void ShowDesktopNumber(const char*){}
    void CloseDesktop();
    void CloseOverview();
    void OverviewWindows();
    bool OverviewFrame();
    void DrawOverview(const kmouse_state &){
        for(int i=0;i<14;i++)view_.tiles[i].frame=i;
        for(int i=0;i<6;i++)view_.cards[i].frame=i+14;
        for(int i=0;i<20;i++)objects[i]={true,{{10*i,0,10,10}}};
    }
};
#include "kernel/apps/desktop_overview.inc"
static DesktopShell shell;
#define CHECK(x) if(!(x))return __LINE__
static bool frame(int k=0,int x=0,int down=0){
    key=k;mouse.x=x;mouse.buttons=down;
    return shell.OverviewFrame();
}
extern "C" int desktop_test_entry(){
    shell.initialized_=shell.font_=true;
    auto &v=shell.view_;
    CHECK(!frame() && frame(KEY_TAB) && v.active && v.count==7);
    CHECK(frame(KEY_LEFT) && v.selected==6);
    CHECK(frame(KEY_ENTER) && raised==6 && !v.active);
    CHECK(frame(KEY_TAB) && frame(KEY_N) && desktops==2 && current==1);
    CHECK(frame(KEY_F2) && frame(KEY_A) && frame(KEY_ENTER) && v.names[1][0]=='a');
    CHECK(frame(KEY_1) && !current);
    CHECK(frame(0,151,1) && frame(0,11,1) && v.drag && frame(0,11) && moved==1 && current==1);
    CHECK(frame(KEY_DELETE) && desktops==1 && !v.names[1][0]);
    CHECK(frame(0,191,1));windows=3;
    CHECK(frame(0,191) && v.active && v.count==3 && raised==6);
    CHECK(frame(KEY_ESCAPE) && !v.active);
    assist=KWIN_RIGHT;
    CHECK(frame() && v.assist && v.count==1 && v.items[0].idx==2);
    CHECK(frame(KEY_ENTER) && snapped==2 && raised==2 && !v.active);
    windows=2;assist=KWIN_RIGHT;
    CHECK(!frame() && !v.active);
    return 0;
}
