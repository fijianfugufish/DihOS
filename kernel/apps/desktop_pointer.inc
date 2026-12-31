void DesktopShell::DeskInput()
{
    auto &d=desk_;
    kmouse_state m={};kmouse_get_state(&m);
    int pressed=m.buttons&~d.buttons;
    d.buttons=m.buttons;
    d.suppress_click=false;
    if(!d.tracking && DockInput(m,pressed))return;
    if(kwindow_visible(d.menu)){
        if(kinput_key_pressed(KEY_ESCAPE)){
            kinput_consume_key(KEY_ESCAPE);HidePopups();return;
        }
        auto o=kgfx_obj_ref(kwindow_root(d.menu));
        if(!o || !kwindow_focused(d.menu) || (pressed &&
           (m.x<o->u.rect.x || m.y<o->u.rect.y ||
            m.x-o->u.rect.x>=(int)o->u.rect.w || m.y-o->u.rect.y>=(int)o->u.rect.h)))
            HidePopups();
        return;
    }
    bool picker_only=kwindow_visible(launcher_) && kwindow_has_active_modal(launcher_);
    if((kwindow_visible(launcher_) && !picker_only) || kwindow_visible(notifications_) ||
       kwindow_visible(quick_) || kwindow_visible(calendar_) || kwindow_visible(picker_))return;
    auto &g=d.grid;
    int x=m.x,y=m.y,cell=g.at(x,y),hit=-1;
    bool free=x>=(d.edge==2?d.bar:0) && y>=(d.edge==1?d.bar:0) &&
        x<d.screen_w-(d.edge==3?d.bar:0) && y<d.screen_h-(d.edge==0?d.bar:0) &&
        kwindow_obj_can_receive_input(wallpaper_frame_,x,y);
    if(free && !d.layout.hidden())for(int i=0;i<d.count;++i)if(d.cells[i]==cell){hit=i;break;}
    if(!d.tracking && hit!=d.hover){
        d.hover=hit;DrawDesk();
    }
    if(!d.tracking && !free)return;
    if(picker_only && !d.tracking && (!(pressed&1) || hit<0 ||
       (d.items[hit].kind!=Document && d.items[hit].kind!=Folder)))return;
    if(!d.tracking && (pressed&2)){
        d.target=hit;d.mx=x;d.my=y;d.last=-1;
        if(hit<0)d.selected=0;
        else if(!(d.selected&(1ull<<hit)))d.selected=1ull<<hit;
        DrawDesk();DeskMenu(0);return;
    }
    if(d.layout.hidden())return;
    if(!d.tracking && (pressed&1)){
        d.down_x=d.mx=x;d.down_y=d.my=y;
        d.tracking=true;d.drag=false;d.anchor=hit;
        d.ctrl=kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL);
        d.prior=d.ctrl?d.selected:0;
        if(hit<0)d.selected=d.prior;
        else if(d.ctrl)d.selected^=1ull<<hit;
        else if(!(d.selected&(1ull<<hit)))d.selected=1ull<<hit;
        DrawDesk();
    }
    if(!d.tracking)return;
    if(kinput_key_pressed(KEY_ESCAPE)){
        kinput_consume_key(KEY_ESCAPE);
        d.tracking=d.drag=false;d.last=-1;
        SetObjectVisible(d.marquee,0);
        DrawDesk();return;
    }
    int dx=x-d.down_x,dy=y-d.down_y,threshold=desk_px(5);
    if(!d.drag && (dx>threshold || dx< -threshold || dy>threshold || dy< -threshold)){
        d.drag=true;d.last=-1;
        if(d.anchor>=0)d.selected|=1ull<<d.anchor;
    }
    if(d.drag && d.anchor<0){
        uint64_t next=d.prior;
        for(int i=0;i<d.count;++i)if(g.intersects(d.cells[i],d.down_x,d.down_y,x,y))next|=1ull<<i;
        if(next!=d.selected){d.selected=next;DrawDesk();}
        if(auto r=kgfx_obj_ref(d.marquee)){
            r->visible=1;r->u.rect.x=dx<0?x:d.down_x;r->u.rect.y=dy<0?y:d.down_y;
            r->u.rect.w=dx<0?-dx:dx;r->u.rect.h=dy<0?-dy:dy;
        }
    }else if(d.drag){
        for(int i=0;i<d.count;++i)if(d.selected&(1ull<<i)){
            if(auto b=kgfx_obj_ref(d.tiles[i].base)){
                b->u.rect.x=g.x(d.cells[i])+desk_px(6)+dx;
                b->u.rect.y=g.y(d.cells[i])+desk_px(6)+dy;
            }
        }
    }
    if(d.drag && d.anchor>=0 && !free && d.selected==(1ull<<d.anchor) &&
       (d.items[d.anchor].kind==Document || d.items[d.anchor].kind==Folder)){
        char path[256];
        if(desk_path(path,desk_dir(false),d.items[d.anchor].name))
            desktop_shell_drop_file(path,x,y,!(m.buttons&1),d.items[d.anchor].kind==Folder);
    }
    if(m.buttons&1)return;
    d.tracking=false;
    SetObjectVisible(d.marquee,0);
    if(picker_only){d.drag=false;d.last=-1;DrawDesk();return;}
    if(d.drag && d.anchor>=0 && free){
        if(hit>=0 && !(d.selected&(1ull<<hit)) &&
           (d.items[hit].kind==Bin || d.items[hit].kind==Folder)){
            DeskTransfer(hit);return;
        }
        if(g.move(d.cells,d.count,d.selected,d.cells[d.anchor],cell))SaveDesk();
    }else if(!d.drag && hit==d.anchor && hit>=0 && !d.ctrl){
        d.selected=1ull<<hit;
        if(d.last==hit && ui_frame_ms-d.last_click<=420){
            d.last=-1;d.target=hit;DrawDesk();DeskOpen(hit);return;
        }
        d.last=hit;d.last_click=ui_frame_ms;
    }else d.last=-1;
    d.drag=false;
    DrawDesk();
}
