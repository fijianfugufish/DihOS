#include "kernel/apps/ui_icons.hpp"
#include "kwrappers/ktext.h"
#include "sdk/sacx/include/sacx_ui_icons.h"
static kgfx_obj objects[3];
static unsigned probes,loads,destroyed,zoom=1,side=16,freed;
static uint32_t pixels[17*16];
struct kimg {unsigned w,h;uint32_t *px;};
enum {KIMG_BMP_FLAG_MAGENTA_TRANSPARENT=1};
static bool dock_icon_size(const char*,unsigned size){++probes;return size==side;}
static int kimg_load_bmp_flags(kimg *out,const char*,unsigned flags){
    if(flags!=1)return -1;
    ++loads;*out={16,16,pixels};return 0;
}
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h){return h.idx>=0 && h.idx<3?objects+h.idx:nullptr;}
kgfx_obj_handle kgfx_obj_add_image(const uint32_t*,unsigned,unsigned,int,int,unsigned){
    objects[2].kind=KGFX_OBJ_IMAGE;objects[2].u.image.sample_mode=1;return {2,1};
}
int kgfx_obj_destroy(kgfx_obj_handle){++destroyed;return 0;}
static int kwindow_ui_scale_i32(int n){return n*zoom;}
uint32_t ktext_measure_line_px(const kfont*,const char*,unsigned,int){return 30;}
#include "kernel/apps/ui_icons.inc"
static sacx_api api;
extern "C" int desktop_test_entry(){
    UiIconSlot slot={};
    auto draw=[&](UiIcon id,IconLayout how){place_ui_icon(slot,id,{0,1},{1,1},how);};
    auto &r=objects[0].u.rect;
    r.w=130;r.h=36;
    auto &image=objects[2];
    auto &label=objects[1];
    draw(UiIcon::ic_apps,IconLayout::Only);
    if(!image.visible || label.visible || image.u.image.x!=49 || image.u.image.w!=32 ||
       image.u.image.y!=2 || image.u.image.sample_mode!=KGFX_IMAGE_SAMPLE_NEAREST)return 1;
    r.h=r.w=32;draw(UiIcon::ic_apps,IconLayout::Only);
    if(image.u.image.w!=32 || image.u.image.x || image.u.image.y || label.visible)return 11;
    r.h=46;r.w=82;draw(UiIcon::ic_apps,IconLayout::Only);
    if(image.u.image.w!=42 || image.u.image.x!=20 || image.u.image.y!=2)return 12;
    r.w=130;
    r.h=32;draw(UiIcon::ic_apps,IconLayout::Center);
    if(image.u.image.w!=28 || image.u.image.y!=2 || !label.visible)return 10;
    r.w=260;r.h=72;
    zoom=2;
    draw(UiIcon::ic_apps,IconLayout::Center);
    if(loads!=1 || !label.visible || image.u.image.w!=64 || label.u.text.x!=168)return 2;
    r.w=40;
    draw(UiIcon::ic_apps,IconLayout::Center);
    if(image.visible || !label.visible || label.u.text.x!=20)return 3;
    r.w=260;side=32;
    for(int i=0;i<2;i++)draw(UiIcon::ic_power,IconLayout::Only);
    if(probes!=2 || image.visible || !label.visible)return 4;
    side=16;
    draw(UiIcon::ic_lock,IconLayout::Leading);
    if(destroyed!=1 || !image.visible || label.u.text.x!=92)return 5;
    draw(UiIcon::none,IconLayout::Leading);
    if(image.visible || label.u.text.x!=16)return 6;
    api.struct_size=sizeof api;
    api.img_load_bmp=[](const char *path,unsigned *out){
        const char *want="0:/OS/System/Images/UI/save.bmp";
        while(*want && *path==*want){++path;++want;}
        *out=7;return *path || *want?-1:0;
    };
    api.img_size=[](unsigned,unsigned *w,unsigned *h){*w=*h=side;return 0;};
    api.img_pixels=[](unsigned,unsigned **p,unsigned *stride){*p=pixels;*stride=17;return 0;};
    api.img_touch=[](unsigned){return 0;};
    api.img_destroy=[](unsigned){++freed;return 0;};
    pixels[16]=pixels[17]=0xffff00ff;pixels[18]=0xff121212;
    unsigned out=0;
    if(sacx_ui_icon_load(&api,SACX_ICON_save,&out) || out!=7 || pixels[17] ||
       pixels[16]!=0xffff00ff || pixels[18]!=0xff121212)return 7;
    side=32;
    if(!sacx_ui_icon_load(&api,SACX_ICON_save,&out) || freed!=1)return 8;
    if(!sacx_ui_icon_load(&api,SACX_ICON_COUNT,&out))return 9;
    return 0;
}
