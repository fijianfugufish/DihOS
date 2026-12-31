#pragma once
#include "kwrappers/kui_scroll.h"
#include "kwrappers/kgfx.h"
#include "kwrappers/kwindow.h"
#include "kwrappers/kmouse.h"
#include "system/ui_effects.h"
#include "../../../sdk/sacx/include/sacx_ui_controls.h"

// The view owns its scrollbar. Row widgets remain with the caller.
struct KuiList {
    kui_scroll scroll;
    sacx_ui_pan pan;
    kgfx_obj_handle track,thumb;
    // Optional clipped viewport. The caller allocates one extra row for
    // the item leaving the screen and binds each button's displayed index.
    kgfx_obj_handle viewport;
    int offset,pitch,grab_pixel,grab_fraction;
    int left,top,width,height,rail;

    void create(kgfx_obj_handle parent){
        viewport.idx=-1;
        track=kgfx_obj_add_rect(0,0,1,1,6,kcolor{45,51,63},0);
        thumb=kgfx_obj_add_rect(0,0,1,1,1,kcolor{154,169,190},1);
        kgfx_obj_set_parent(track,parent);
        kgfx_obj_set_parent(thumb,track);
        kgfx_obj_set_clip_to_parent(track,1);
        kgfx_obj_set_clip_to_parent(thumb,1);
    }
    kgfx_obj_handle create_viewport(kgfx_obj_handle parent){
        viewport=kgfx_obj_add_rect(0,0,1,1,1,kcolor{},1);
        if(auto view=kgfx_obj_ref(viewport)){
            view->alpha=0;view->outline_width=0;
            kgfx_obj_set_parent(viewport,parent);
            return viewport;
        }
        return parent;
    }
    void stop(){pan={};pitch=offset=0;}
    unsigned row_index(unsigned slot)const{
        return scroll.first+slot;
    }
    int row_y(unsigned slot,int step)const{
        return (viewport.idx<0?top:0)+(int)slot*step-offset;
    }
    void sync_thumb(){
        auto bar=kgfx_obj_ref(thumb);
        if(!pitch || !bar || !kui_scroll_limit(&scroll))return;
        int64_t end=(int64_t)kui_scroll_limit(&scroll)*pitch;
        int64_t pixel=(int64_t)scroll.first*pitch+offset;
        bar->u.rect.y=(int)((pixel*(height-(int)bar->u.rect.h)+end/2)/end);
    }
    int row_x()const{return viewport.idx<0?left:0;}
    void reset(){
        stop();
        scroll.dragging=0;
        scroll.down=!!(kmouse_buttons()&1);
    }
    void colors(kcolor background,kcolor handle){
        if(auto bg=kgfx_obj_ref(track))bg->fill=background;
        if(auto bar=kgfx_obj_ref(thumb))bar->fill=handle;
    }
    int layout(int x,int y,int w,int h,unsigned count,unsigned rows,unsigned first,int size=0){
        left=x;top=y;width=w;height=h;
        if(scroll.first!=first || scroll.count!=count || scroll.capacity!=rows)stop();
        if(auto view=kgfx_obj_ref(viewport)){
            view->u.rect.x=x;view->u.rect.y=y;view->u.rect.w=w;view->u.rect.h=h;
        }
        kui_scroll_configure(&scroll,count,rows);
        kui_scroll_set(&scroll,first);
        rail=size>0?size:kwindow_ui_scale_i32(14);
        auto bg=kgfx_obj_ref(track),bar=kgfx_obj_ref(thumb);
        if(!bg || !bar || w<=2*rail || h<=16 || !kui_scroll_limit(&scroll)){
            if(bg)bg->visible=0;
            rail=0;scroll.dragging=0;
            return w;
        }
        bg->visible=1;
        bg->u.rect.x=x+w-rail;bg->u.rect.y=y;
        bg->u.rect.w=rail;bg->u.rect.h=h;
        int offset=0;
        bar->u.rect.h=kui_scroll_thumb(&scroll,h,&offset);
        bar->u.rect.x=2;bar->u.rect.y=offset;
        bar->u.rect.w=rail>4?rail-4:1;
        sync_thumb();
        return w-rail-2;
    }
    bool update(kwindow_handle owner,int parent_x,int parent_y,int lines,
                uint32_t now=0,bool animate=false,int step=0,unsigned speed=100){
        kmouse_state m={};kmouse_get_state(&m);
        int x=m.x-parent_x-left,y=m.y-parent_y-top;
        bool inside=x>=0 && x<width && y>=0 && y<height &&
            kwindow_point_can_receive_input(owner,m.x,m.y);
        int wheel=(m.buttons&1)?0:m.wheel*lines;
        if(viewport.idx<0 || step<=0)
            return kui_scroll_pointer(&scroll,height,y,inside,rail && x>=width-rail,m.buttons&1,wheel);
        int limit=(int)kui_scroll_limit(&scroll)*step;
        int old=(int)scroll.first*step+offset;
        if(pitch!=step || old>limit){
            pitch=step;
            pan.position=pan.target=(int64_t)(old>limit?limit:old)*256;
            scroll.dragging=0;
        }
        bool down=m.buttons&1;
        auto bar=kgfx_obj_ref(thumb);
        if(down && !scroll.down){
            pan.position=pan.target=(int64_t)(old>limit?limit:old)*256;
            if(inside && rail && x>=width-rail && bar){
                int top=bar->u.rect.y,size=bar->u.rect.h;
                if(y>=top && y<top+size){
                    scroll.dragging=1;scroll.start_y=y;grab_pixel=old;scroll.grab=y-top;
                    grab_fraction=m.cursor_fraction_y;
                }else wheel=y<top?(int)scroll.capacity:-(int)scroll.capacity;
            }
        }
        scroll.down=down;
        if(!down)scroll.dragging=0;
        if(scroll.dragging && bar){
            int travel=height-(int)bar->u.rect.h;
            if(travel>0){
                int64_t dy=(int64_t)(y-scroll.start_y)*256+m.cursor_fraction_y-grab_fraction;
                int64_t v=(int64_t)grab_pixel*256+dy*limit/travel;
                int64_t end=(int64_t)limit*256;
                if(y!=scroll.start_y && y<=scroll.grab)v=0;
                if(y!=scroll.start_y && y>=travel+scroll.grab)v=end;
                pan.position=pan.target=v<0?0:v>end?end:v;
            }
        }
        int unit=down?step:kwindow_ui_scale_i32(28);
        int64_t delta96=(int64_t)wheel*96+(down?0:(int64_t)m.scroll_adjust96*lines);
        int pixel=sacx_ui_pan_scaled(&pan,inside?delta96:0,unit,limit,now,animate && !down,down?100:speed);
        scroll.first=pixel/step;offset=pixel%step;
        sync_thumb();
        return pixel!=old;
    }
};
