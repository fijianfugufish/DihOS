// Exercise the production pointer handler with deterministic input frames.
#include "kernel/apps/desktop_grid.h"
struct kmouse_state {int x,y,buttons;};
static kmouse_state mouse;
static unsigned ui_frame_ms;
static bool ctrl,covered,escape;
static int drops,previews;
enum {FR_NO_FILE=1};
static int f_stat(const char*,void*){return 0;}
static int kfile_rename(const char*,const char*){return 0;}
#include "kernel/apps/desktop_storage.inc"
static int desktop_shell_drop_file(const char *path,int,int,int released,int directory){
    if(directory)return 0;
    const char *expected="0:/Desktop/Test.txt";
    while(*path && *path==*expected){++path;++expected;}
    if(*path || *expected)return 0;
    if(released)++drops;else ++previews;
    return 1;
}
enum {KEY_ESCAPE,KEY_LCTRL,KEY_RCTRL,Folder,Bin,Document};
static void kmouse_get_state(kmouse_state *m){*m=mouse;}
static bool kinput_key_pressed(int){return escape;}
static bool kinput_key_down(int){return ctrl;}
static void kinput_consume_key(int){}
static bool kwindow_obj_can_receive_input(int,int,int){return !covered;}
static int kwindow_root(int i){return i;}
static bool kwindow_visible(int i){return i!=0;}
static bool kwindow_has_active_modal(int id){return id==7;}
static bool kwindow_focused(int){return true;}
static int desk_px(int v){return v;}
struct TestObject {bool visible;struct {struct {int x,y,w,h;} rect;} u;};
static TestObject objects[8];
static TestObject *kgfx_obj_ref(int id){return &objects[id];}
static void SetObjectVisible(int id,bool on){objects[id].visible=on;}
struct DesktopShell {
    int wallpaper_frame_,launcher_,quick_,notifications_,calendar_,picker_;
    struct {
        DeskGrid grid;
        DeskLayout layout;
        int hover,last,anchor,count,cells[4],buttons,mx,my,down_x,down_y,menu,marquee;
        int edge,bar,screen_w,screen_h,target;
        unsigned last_click;
        uint64_t selected,prior;
        bool drag,tracking,ctrl,suppress_click;
        struct {int kind;const char *name;} items[4];
        struct {int base;} tiles[4];
    } desk_;
    int opened,saved,moved;
    bool DockInput(kmouse_state,int){return false;}
    void HidePopups(){desk_.menu=0;}
    void DeskMenu(int){desk_.menu=6;}
    void DrawDesk(){}
    void DeskOpen(int i){opened=i+1;}
    void SaveDesk(){++saved;}
    void DeskTransfer(int i){moved=i+1;}
    void DeskInput();
    void frame(int x,int y,int buttons){mouse={x,y,buttons};ui_frame_ms+=20;DeskInput();}
};
#include "kernel/apps/desktop_pointer.inc"
static DesktopShell shell;
extern "C" int desktop_test_entry()
{
    auto &s=shell;auto &d=s.desk_;
    d.grid={10,10,100,100,6,5,false};d.count=4;
    d.screen_w=650;d.screen_h=600;d.bar=60;
    d.hover=d.last=-1;d.marquee=5;
    for(int i=0;i<4;i++){d.cells[i]=i;d.tiles[i].base=i;d.items[i].kind=Document;}
    d.items[0].kind=Bin;d.items[3].kind=Folder;
    covered=true;s.frame(50,160,1);s.frame(50,160,0);
    if(d.selected)return 1;
    covered=false;
    for(int i=0;i<2;i++){s.frame(50,160,1);s.frame(50,160,0);}
    if(s.opened!=2 || d.selected!=2)return 2;
    ctrl=true;s.frame(50,250,1);s.frame(50,250,0);ctrl=false;
    if(d.selected!=6)return 3;
    s.frame(50,160,1);s.frame(150,160,1);s.frame(150,160,0);
    if(d.cells[1]!=6 || d.cells[2]!=7 || s.saved!=1)return 4;
    s.frame(270,295,1);s.frame(122,112,1);
    if(d.selected!=6 || !objects[5].visible)return 5;
    s.frame(122,112,0);
    if(objects[5].visible)return 6;
    s.frame(150,160,1);s.frame(45,340,0);
    if(s.moved!=4)return 7;
    s.frame(150,160,1);s.frame(45,40,0);
    if(s.moved!=1)return 8;
    s.frame(150,160,2);
    if(!d.menu || d.target!=1)return 9;
    s.HidePopups();s.frame(150,160,0);
    s.frame(400,560,2);
    if(d.menu)return 10;
    s.frame(400,360,0);s.frame(400,360,2);
    if(!d.menu || d.target!=-1 || d.selected)return 11;
    s.HidePopups();s.frame(400,360,0);
    d.items[1].name="Test.txt";
    s.frame(150,160,1);covered=true;
    s.frame(430,160,1);s.frame(430,160,0);
    if(drops!=1 || previews!=1 || s.saved!=1 || d.cells[1]!=6)return 12;
    covered=false;s.frame(150,160,1);covered=true;
    s.frame(430,160,1);escape=true;s.frame(430,160,1);
    escape=false;s.frame(430,160,0);
    if(drops!=1 || d.tracking || d.drag)return 13;
    s.launcher_=7;covered=false;s.frame(150,160,1);covered=true;
    s.frame(430,160,1);s.frame(430,160,0);
    if(drops!=2 || d.tracking || d.drag || d.cells[1]!=6)return 16;
    s.launcher_=0;
    covered=false;d.layout.across=DeskLayout::HideIcons;
    s.frame(150,160,1);
    if(d.tracking || d.hover!=-1)return 14;
    s.frame(150,160,0);s.frame(150,160,2);
    if(!d.menu || d.target!=-1)return 15;
    return 0;
}
