#include "kwrappers/kui_list.hpp"
#include "kwrappers/kui_dialog.hpp"
#include "kwrappers/kui_controls.hpp"
#include "kwrappers/kinput_scroll.h"
#include "sdk/sacx/include/sacx_ui_controls.h"

static kgfx_obj objects[16];
ui_effects ui_visuals;
static kmouse_state pointer;
static int created,key;
static bool covered,shift;
kgfx_obj_handle kgfx_obj_add_rect(int32_t,int32_t,uint32_t,uint32_t,int32_t,kcolor,uint8_t visible){
    objects[++created].visible=visible;
    return {created,1};
}
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h){return h.idx>=0 && h.idx<16?objects+h.idx:nullptr;}
int32_t kwindow_ui_scale_i32(int32_t n){return n;}
int kwindow_point_can_receive_input(kwindow_handle,int32_t,int32_t){return !covered;}
uint8_t kmouse_buttons(){return pointer.buttons;}
void kmouse_get_state(kmouse_state *out){*out=pointer;}
int kinput_key_down(uint8_t k){return k==KEY_LSHIFT && shift;}
int kinput_key_pressed(uint8_t k){return k==key;}
void kinput_consume_key(uint8_t k){if(k==key)key=0;}

#define CHECK(condition) if(!(condition))return __LINE__
extern "C" int desktop_test_entry(){
    sacx_theme theme={};
    theme.button=1;theme.selected=2;theme.hover=3;theme.pressed=4;
    theme.danger=5;theme.disabled=6;
    CHECK(sacx_ui_button_fill(&theme,1,0,0,0,0)==1);
    CHECK(sacx_ui_button_fill(&theme,1,1,0,0,0)==2);
    CHECK(sacx_ui_button_fill(&theme,1,0,1,0,0)==3);
    CHECK(sacx_ui_button_fill(&theme,1,0,1,1,0)==4);
    CHECK(sacx_ui_button_fill(&theme,1,0,1,1,1)==5);
    CHECK(sacx_ui_button_fill(&theme,0,1,1,1,1)==6);
    CHECK(sacx_ui_ink(0xffff00,0xffffff)==0);
    CHECK(sacx_ui_ink(0x000080,0)==0xffffff);
    CHECK(sacx_ui_ink(0x181c23,0xf0f2ff)==0xf0f2ff);
    for(unsigned i=0;i<256;i++){
        unsigned bg=i*0x010101,ink=sacx_ui_ink(bg,0x6878f5);
        unsigned a=sacx_ui_luminance(bg)+3277,b=sacx_ui_luminance(ink)+3277;
        CHECK(2*a>=9*b || 2*b>=9*a);
    }
    KuiDialog d={};
    KuiConfirmation clear={};
    clear.begin(42);
    key=KEY_ENTER;CHECK(clear.dialog.poll()==KuiDialog::Cancel);
    CHECK(!clear.finish(42,false) && !clear.active);
    clear.begin(42);clear.refresh(43);
    CHECK(!clear.active && !clear.finish(43,true));
    clear.begin(43);CHECK(!clear.finish(44,true));
    clear.begin(44);
    key=KEY_TAB;CHECK(clear.dialog.poll()==KuiDialog::None);
    key=KEY_ENTER;CHECK(clear.dialog.poll()==KuiDialog::Primary);
    CHECK(clear.finish(44,true) && !clear.finish(44,true));
    d.begin(false,true,false,true);
    key=KEY_ENTER;CHECK(d.poll()==KuiDialog::Cancel && !key);
    key=KEY_LEFT;CHECK(d.poll()==KuiDialog::None && d.focus==KuiDialog::Primary);
    key=KEY_KP_ENTER;CHECK(d.poll()==KuiDialog::Primary);
    key=KEY_ESCAPE;CHECK(d.poll()==KuiDialog::Cancel);
    d.begin(false,false,false,true);
    key=KEY_TAB;d.poll();CHECK(d.focus==KuiDialog::Cancel);
    d.begin(true,true,false,false);
    key=KEY_RIGHT;d.poll();CHECK(key==KEY_RIGHT && d.focus==KuiDialog::Field);
    key=KEY_ENTER;CHECK(d.poll()==KuiDialog::Primary);
    shift=true;key=KEY_TAB;d.poll();CHECK(d.focus==KuiDialog::Cancel);
    d.begin(false,true,true,true);
    key=KEY_TAB;d.poll();CHECK(d.focus==KuiDialog::Alternate);
    KuiList list={};
    list.create({0,1});
    CHECK(list.layout(10,20,300,200,100,10,0)==284 && objects[1].visible);
    CHECK(objects[2].u.rect.h==20);
    auto update=[&](){return list.update({0,1},100,200,3);};
    pointer.x=150;pointer.y=250;pointer.wheel=-1;
    covered=true;CHECK(!update());
    covered=false;CHECK(update() && list.scroll.first==3);
    pointer.wheel=0;pointer.buttons=1;pointer.x=401;pointer.y=320;
    CHECK(update() && list.scroll.first==13);
    pointer.buttons=0;update();
    pointer.buttons=1;pointer.y=250;update();CHECK(list.scroll.dragging);
    pointer.x=600;pointer.y=600;CHECK(update() && list.scroll.first==90);
    pointer.buttons=0;update();CHECK(!list.scroll.dragging);
    CHECK(list.layout(10,20,300,200,5,10,90)==300 && !objects[1].visible && !list.scroll.first);
    list.layout(10,20,300,200,1024,10,17);
    pointer.x=401;pointer.y=225;pointer.buttons=1;
    CHECK(!update() && list.scroll.dragging && list.scroll.first==17);
    pointer.y+=10;CHECK(update() && list.scroll.first>17);
    pointer.y-=10;CHECK(update() && list.scroll.first==17);
    list.reset();
    list.create_viewport({0,1});
    list.layout(10,20,300,200,50,10,0);
    pointer.x=150;pointer.y=250;pointer.buttons=0;pointer.wheel=-1;
    auto tick=[&](unsigned now,bool motion=true){return list.update({0,1},100,200,1,now,motion,20);};
    CHECK(tick(100) && list.scroll.first==0 && list.offset>0 && list.offset<20);
    int firstOffset=list.offset;
    pointer.wheel=0;
    CHECK(tick(132) && list.offset>firstOffset && list.row_y(10,20)==200-list.offset);
    CHECK(tick(600) && list.scroll.first==1 && list.offset==8 && list.row_index(10)==11);
    CHECK(list.row_y(0,20)==-8 && list.row_y(10,20)==192 && objects[2].u.rect.y>4);
    pointer.buttons=1;CHECK(!tick(610) && list.offset==8);
    pointer.buttons=0;
    pointer.wheel=1;
    CHECK(tick(630) && list.scroll.first*20+list.offset<28 && list.scroll.first*20+list.offset>0);
    pointer.wheel=0;CHECK(tick(1100) && !list.offset);
    pointer.wheel=-4;
    CHECK(tick(1200,false) && list.scroll.first==5 && list.offset==12);
    pointer.wheel=-100;CHECK(tick(1300,false) && list.scroll.first==40 && list.offset==0);
    pointer.wheel=100;CHECK(tick(1400,false) && !list.scroll.first && !list.offset);
    pointer.wheel=0;pointer.x=401;pointer.y=226;pointer.buttons=1;
    tick(1410);CHECK(list.scroll.dragging);
    pointer.cursor_fraction_y=kinput_drag_fraction(20,500);
    CHECK(list.update({0,1},100,200,1,1412,true,20,500) && list.offset==5 && pointer.y==226);
    pointer.cursor_fraction_y=kinput_drag_fraction(40,500);
    CHECK(list.update({0,1},100,200,1,1414,true,20,25) && list.offset==10 && pointer.y==226);
    pointer.cursor_fraction_y=0;
    pointer.y+=3;CHECK(tick(1420) && list.offset==15 && !list.scroll.first);
    pointer.y+=160;CHECK(tick(1430) && list.scroll.first==40 && list.offset==0);
    pointer.buttons=0;tick(1440);CHECK(!list.scroll.dragging);
    pointer.x=150;pointer.y=250;
    int carry=0;
    for(int i=1;i<=8;i++){
        pointer.wheel=pointer.scroll_adjust96=0;
        kinput_scroll_add(12,96,&carry,&pointer.wheel,&pointer.scroll_adjust96);
        CHECK(pointer.wheel==(i==8));
        CHECK(tick(1440+16*i,false));
        CHECK(list.scroll.first*20+list.offset==800-(unsigned)(28*i/8));
    }
    CHECK(carry==0);
    pointer.wheel=pointer.scroll_adjust96=0;
    kinput_scroll_add(-5,6,&carry,&pointer.wheel,&pointer.scroll_adjust96);
    kinput_scroll_add(-1,6,&carry,&pointer.wheel,&pointer.scroll_adjust96);
    CHECK(pointer.wheel==-1 && !pointer.scroll_adjust96);
    CHECK(tick(1600,false) && list.scroll.first==40 && list.offset==0);
    pointer.wheel=0;pointer.scroll_adjust96=12;
    for(int i=0;i<8;i++)list.update({0,1},100,200,1,1610+i,false,20,25);
    CHECK(list.scroll.first*20+list.offset==793);
    pointer.scroll_adjust96=0;pointer.wheel=1;
    CHECK(list.update({0,1},100,200,1,1630,false,20,500));
    CHECK(list.scroll.first*20+list.offset==653);
    pointer.wheel=-1;
    CHECK(list.update({0,1},100,200,1,1640,false,20,125));
    CHECK(list.scroll.first*20+list.offset==688);
    sacx_ui_pan pan={};
    int pos=sacx_ui_pan_step(&pan,-1,28,500,100,true);
    for(unsigned i=1;i<8;i++){
        int next=sacx_ui_pan_step(&pan,-1,28,500,100+16*i,true);
        CHECK(next>pos && next<224);pos=next;
    }
    CHECK(sacx_ui_pan_step(&pan,1,28,500,228,true)<pos);
    CHECK(sacx_ui_pan_step(&pan,0,28,500,800,true)==pos-28);
    sacx_ui_wheel w={};
    CHECK(sacx_ui_wheel_step(&w,-3,0xfffffff0u,0,9,1)==-1);
    CHECK(!sacx_ui_wheel_step(&w,0,0,1,9,1));
    CHECK(sacx_ui_wheel_step(&w,0,18,1,9,1)==-1);
    CHECK(sacx_ui_wheel_step(&w,1,19,2,9,1)==1 && !w.pending);
    sacx_ui_choice menu={};
    CHECK(sacx_ui_tab_edge(376,4,4,0)==0);
    CHECK(sacx_ui_tab_edge(376,4,4,1)==95);
    CHECK(sacx_ui_tab_edge(376,4,3,2)==253);
    CHECK(sacx_ui_tab_edge(376,4,3,3)==376);
    sacx_ui_menu_search search={};
    const char *labels[]={"View","Startup apps","* Standard","Storage","Settings"};
    CHECK(sacx_ui_menu_find(&search,labels,5,-1,'s',0)==1);
    CHECK(sacx_ui_menu_find(&search,labels,5,1,'S',10)==2);
    CHECK(sacx_ui_menu_find(&search,labels,5,2,'t',20)==2);
    CHECK(sacx_ui_menu_find(&search,labels,5,2,'o',30)==3);
    CHECK(sacx_ui_menu_find(&search,labels,5,3,'q',50)==3);
    CHECK(sacx_ui_menu_find(&search,labels,5,3,'V',900)==0);
    sacx_ui_hover hover={};
    CHECK(!sacx_ui_hover_ready(&hover,1,0xfffffff0u,100));
    CHECK(sacx_ui_hover_ready(&hover,1,84,100));
    CHECK(!sacx_ui_hover_ready(&hover,2,90,100));
    CHECK(!sacx_ui_hover_ready(&hover,0,300,100));
    sacx_ui_choice_open(&menu,4,3);
    sacx_ui_choice_step(&menu,0);CHECK(menu.cursor==0);
    sacx_ui_choice_step(&menu,1);CHECK(menu.cursor==3);
    sacx_ui_choice_open(&menu,0,9);
    sacx_ui_choice_step(&menu,1);CHECK(!menu.count && !menu.cursor);
    KuiSlider slider={};
    slider.create({0,1});
    slider.layout(30,10,206,32,theme,25,500,25);
    CHECK(slider.hit(30,10) && !slider.hit(236,12));
    CHECK(slider.value(-90)==25 && slider.value(400)==500 && slider.value(133)==263);
    slider.paint(500);CHECK(kgfx_obj_ref(slider.thumb.id)->u.rect.x==220);
    slider.hide();CHECK(!slider.hit(31,11) && !kgfx_obj_ref(slider.thumb.id)->visible);
    KuiToggle mark={};
    mark.create({0,1});
    mark.layout({0,1},theme,200,36,false,false);
    int off=kgfx_obj_ref(mark.mark.id)->u.rect.x;
    mark.layout({0,1},theme,200,36,true,false);
    CHECK(kgfx_obj_ref(mark.mark.id)->u.rect.x==off+20);
    mark.layout({0,1},theme,200,36,false,true);CHECK(!kgfx_obj_ref(mark.mark.id)->visible);
    mark.layout({0,1},theme,200,36,true,true);CHECK(kgfx_obj_ref(mark.mark.id)->visible);
    KuiProgress meter={};
    meter.create({0,1});meter.layout(8,9,320,4,theme);
    meter.paint(7500,15000);
    CHECK(kgfx_obj_ref(meter.fill.id)->u.rect.w==160);
    meter.paint(0,0);
    CHECK(!kgfx_obj_ref(meter.track.id)->visible && !kgfx_obj_ref(meter.fill.id)->visible);
    CHECK(sacx_ui_progress_width(1ull<<63,UINT64_MAX,320)==160);
    CHECK(sacx_ui_progress_width(120,100,320)==320);
    return 0;
}
