#pragma once
#include "kwrappers/kgfx.h"
#include "kwrappers/kwindow.h"
#include "system/ui_theme.h"
#include "../../../sdk/sacx/include/sacx_ui_controls.h"

// The caller owns the button, focus and preference. Child geometry is
// clipped to the button and never creates a separate input target.
struct KuiShape {
    kgfx_obj_handle id;
    void create(kgfx_obj_handle parent,int z){
        id=kgfx_obj_add_rect(0,0,1,1,z,ui_rgb(0),0);
        if(id.idx<0)return;
        kgfx_obj_set_parent(id,parent);
        kgfx_obj_set_clip_to_parent(id,1);
    }
    void hide(){if(auto o=kgfx_obj_ref(id))o->visible=0;}
    void draw(int x,int y,int w,int h,unsigned colour,int radius=0){
        auto o=kgfx_obj_ref(id);
        if(!o)return;
        o->visible=w>0 && h>0;
        if(!o->visible)return;
        auto &r=o->u.rect;
        r.x=x;r.y=y;r.w=w;r.h=h;r.radius=radius;
        o->fill=ui_rgb(colour);o->outline_width=0;
    }
};

struct KuiProgress {
    KuiShape track,fill;
    int x,y,width,height;
    unsigned background,accent;
    void create(kgfx_obj_handle parent){track.create(parent,2);fill.create(parent,3);}
    void layout(int left,int top,int w,int h,const sacx_theme &t){
        x=left;y=top;width=w;height=h;background=t.track;accent=t.accent;
    }
    void paint(uint64_t value,uint64_t total){
        if(!total || width<=0 || height<=0){track.hide();fill.hide();return;}
        track.draw(x,y,width,height,background);
        fill.draw(x,y,sacx_ui_progress_width(value,total,width),height,accent);
    }
};

struct KuiToggle {
    KuiShape track,mark;
    void create(kgfx_obj_handle parent){track.create(parent,2);mark.create(parent,3);}
    void layout(kgfx_obj_handle label,const sacx_theme &t,int w,int h,bool on,bool checkbox){
        int pad=kwindow_ui_scale_i32(10),side=kwindow_ui_scale_i32(20);
        if(side>h-4)side=h-4;
        int span=checkbox?side:side*2;
        if(auto o=kgfx_obj_ref(label)){
            o->u.text.align=KTEXT_ALIGN_LEFT;
            o->u.text.x=pad;
        }
        int x=w-span-pad,y=(h-side)/2;
        unsigned bg=on?t.accent:t.field;
        int radius=checkbox?0:(ui_visuals.control_radius?side/2:0);
        track.draw(x,y,span,side,bg,radius);
        if(auto o=kgfx_obj_ref(track.id)){
            o->outline=ui_rgb(on?t.accent:t.thumb);
            o->outline_width=1;o->outline_alpha=255;
        }
        if(checkbox && !on){mark.hide();return;}
        int gap=checkbox?side/4:side/6;
        mark.draw(x+gap+(on?span-side:0),y+gap,side-2*gap,side-2*gap,
                  sacx_ui_ink(bg,t.text),radius?radius-gap:0);
    }
};

struct KuiSlider {
    KuiShape track,fill,thumb;
    sacx_ui_range range;
    int x,y,w,h,size,current;
    unsigned accent,ink;
    void create(kgfx_obj_handle parent){
        track.create(parent,3);fill.create(parent,4);thumb.create(parent,5);
    }
    void hide(){w=0;track.hide();fill.hide();thumb.hide();}
    bool hit(int mx,int my)const{return w>0 && mx>=x && mx<x+w && my>=y && my<y+h;}
    int value(int mx)const{return sacx_ui_range_value(range,mx-x-size/2);}
    void paint(int v){
        current=v;
        int pos=sacx_ui_range_position(range,v),mid=y+h/2;
        int thickness=kwindow_ui_scale_i32(4);
        fill.draw(x,mid-thickness/2,pos+size/2,thickness,accent);
        thumb.draw(x+pos,mid-size/2,size,size,ink,ui_visuals.control_radius?size/2:0);
        if(auto o=kgfx_obj_ref(thumb.id)){
            o->outline_width=1;o->outline_alpha=255;o->outline=ui_rgb(accent);
        }
    }
    void layout(int left,int top,int width,int height,const sacx_theme &t,int low,int high,int v){
        size=kwindow_ui_scale_i32(16);
        if(width<3*size || height<size){hide();return;}
        x=left;y=top;w=width;h=height;range={low,high,w-size};
        accent=t.accent;ink=sacx_ui_ink(t.background,t.text);
        int thickness=kwindow_ui_scale_i32(4);
        track.draw(x,y+h/2-thickness/2,w,thickness,t.track);
        paint(v);
    }
};
