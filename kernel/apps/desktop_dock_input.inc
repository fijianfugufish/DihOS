bool DesktopShell::DockInput(const kmouse_state &m,int pressed)
{
    auto &d=desk_;
    auto bar=kgfx_obj_ref(taskbar_);
    DockSlot *over=nullptr;
    const char *tip=nullptr;
    uint32_t tip_id=0;
    bool blocked=kwindow_visible(d.menu) || kwindow_visible(launcher_) ||
        kwindow_visible(calendar_) || kwindow_visible(quick_) || kwindow_visible(notifications_) ||
        kwindow_visible(picker_) || switcher_.active;
    if(bar && bar->visible && !blocked){
        auto hint=[&](const DesktopControl &c,const char *label,unsigned id){
            auto b=kgfx_obj_ref(kbutton_root(c.button));
            auto text=kgfx_obj_ref(c.text);
            if(!b || !b->visible || !text || text->visible)return;
            int x=m.x-bar->u.rect.x-b->u.rect.x,y=m.y-bar->u.rect.y-b->u.rect.y;
            if(x>=0 && y>=0 && x<(int)b->u.rect.w && y<(int)b->u.rect.h){
                tip=label;tip_id=id;
            }
        };
        hint(launcher_button_,"Apps",1);
        hint(windows_button_,"Windows",2);
        hint(quick_button_,"Controls",3);
        hint(notifications_button_,"Notifications",4);
        for(auto &slot:dock_){
            auto b=kgfx_obj_ref(kbutton_root(slot.control.button));
            if(!b || !b->visible)continue;
            int x=m.x-bar->u.rect.x-b->u.rect.x,y=m.y-bar->u.rect.y-b->u.rect.y;
            if(x>=0 && y>=0 && x<(int)b->u.rect.w && y<(int)b->u.rect.h){
                over=&slot;break;
            }
        }
    }
    if(over && !over->running && over->catalog<catalog_count_){
        tip=catalog_[over->catalog].name;tip_id=5+over->catalog;
    }
    sacx_theme theme;ui_theme_get(0,&theme);
    bool ready=sacx_ui_hover_ready(&d.tooltip,m.buttons?0:tip_id,ui_frame_ms,theme.tooltip_delay_ms);
    if((!over || !over->running || m.buttons) && !ready){
        SetObjectVisible(d.preview,0);d.preview_window.idx=-1;
    }
    if(pressed&1)d.drag_pin=over && DockPin(over->key)<16?over->key:0;
    if(d.drag_pin && !(m.buttons&1)){
        uint32_t from=d.drag_pin;d.drag_pin=0;
        if(over && from!=over->key && !confirm_deadline_ &&
           desk_reorder(appearance_.pins,from,over->key)){
            d.suppress_click=true;dock_poll_=0;SaveAppearance();
            return true;
        }
    }
    if(!over && !ready)return false;
    if(over && (pressed&2)){
        d.mx=m.x;d.my=m.y;
        d.dock_window=over->target;d.dock_key=over->key;d.dock_app=over->catalog;
        DeskMenu(D_DOCK);return true;
    }
    if(m.buttons || (!ready && !over->running))return true;
    uint64_t now=dihos_time_monotonic_ms();
    if(ready){
        d.preview_window.idx=-1;d.preview_version=0;
    }else if(!switch_same(over->target,d.preview_window)){
        SetObjectVisible(d.preview,0);
        d.preview_window=over->target;d.preview_version=0;d.due=now+theme.tooltip_delay_ms;
    }
    if(!ready && now<d.due)return true;
    d.due=now+150;
    int w=desk_px(204),gap=desk_px(10);
    if(d.preview.idx<0){
        d.preview=kgfx_obj_add_rect(0,0,w,1,1000001,rgb(30,34,42),0);
        if(d.preview.idx<0)return true;
        d.preview_image=kgfx_obj_add_image(d.preview_pixels,180,108,desk_px(12),gap,180);
        kgfx_image_set_size(d.preview_image,desk_px(180),desk_px(108));
        kgfx_image_set_opaque_hint(d.preview_image,1);
        kgfx_obj_set_parent(d.preview_image,d.preview);
        d.preview_title=kgfx_obj_add_text(font_,"",w/2,0,2,white,255,kwindow_ui_text_scale(1),
            0,0,KTEXT_ALIGN_CENTER,1);
        kgfx_obj_set_parent(d.preview_title,d.preview);
        kgfx_obj_set_clip_to_parent(d.preview_title,1);
    }
    if(!ready){
        auto target=switch_dialog(over->target);
        int rc=kgfx_window_thumbnail(kwindow_root(target),d.preview_pixels,180,108,&d.preview_version);
        if(rc>0)kgfx_image_touch(d.preview_image);
        if(rc<0)d.preview_version=0;
        tip=kwindow_title(target);
    }
    bool picture=d.preview_version && d.preview_image.idx>=0;
    SetObjectVisible(d.preview_image,picture);
    int h=desk_px(picture?154:42);
    copy_text(d.title,sizeof d.title,tip);
    int line=ktext_line_height(font_,kwindow_ui_text_scale(1),0);
    if(!picture){
        h=line+2*gap;
        w=ktext_measure_line_px(font_,d.title,kwindow_ui_text_scale(1),0)+2*gap;
        if(w>d.screen_w-2*gap)w=d.screen_w-2*gap;
    }
    kgfx_text_set(d.preview_title,d.title);
    if(auto t=kgfx_obj_ref(d.preview_title)){
        t->u.text.x=w/2;t->u.text.y=picture?desk_px(126):gap;t->fill=ui_rgb(theme.text);
    }
    if(auto r=kgfx_obj_ref(d.preview)){
        int x=m.x-w/2,y=m.y-h/2;
        if(d.edge<2)y=d.edge?d.bar+gap:d.screen_h-d.bar-gap-h;
        else x=d.edge==2?d.bar+gap:d.screen_w-d.bar-gap-w;
        if(x+w+gap>d.screen_w)x=d.screen_w-w-gap;
        if(y+h+gap>d.screen_h)y=d.screen_h-h-gap;
        r->u.rect.x=x<gap?gap:x;r->u.rect.y=y<gap?gap:y;
        r->u.rect.w=w;r->u.rect.h=h;r->u.rect.radius=ui_visuals.window_radius;r->visible=1;
        r->fill=ui_rgb(theme.surface);
        r->outline_width=1;r->outline=ui_rgb(theme.border);r->outline_alpha=205;
    }
    return true;
}
