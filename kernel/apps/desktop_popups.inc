    #include "desktop_calendar.h"

    void DesktopShell::HidePopups()
    {
        if (kwindow_visible(launcher_) && !kwindow_has_active_modal(launcher_))
            kwindow_set_visible(launcher_,0);
        pick_target_.idx=-1;
        kwindow_handle panels[]={quick_,notifications_,calendar_,picker_,desk_.menu};
        for (auto panel:panels)
            if (kwindow_visible(panel)) kwindow_set_visible(panel,0);
    }

    void DesktopShell::SnapClick(kbutton_handle button,void *user)
    {
        auto &shell=*static_cast<DesktopShell *>(user);
        if(!kwindow_visible(shell.picker_))return;
        for(unsigned i=0;i<6;++i)if(shell.snap_choices_[i].button.idx==button.idx){
            kwindow_handle target=shell.pick_target_;
            shell.HidePopups();
            if(!kwindow_snap(target,KWIN_LEFT+i))kwindow_raise(target);
            return;
        }
    }

    void DesktopShell::UpdateSnapPicker(const kmouse_state &mouse)
    {
        int32_t x=0,y=0;
        kwindow_handle hover=kwindow_hovered_maximize(&x,&y);
        const uint64_t now=dihos_time_monotonic_ms();
        if(kwindow_visible(picker_)){
            auto o=kgfx_obj_ref(kwindow_root(picker_));
            if(!o || !kwindow_visible(pick_target_) || !kwindow_focused(picker_) ||
               kwindow_has_active_modal(pick_target_)){
                HidePopups();
                return;
            }
            const auto &r=o->u.rect;
            bool inside=mouse.x>=r.x && mouse.x<r.x+(int)r.w &&
                        mouse.y>=r.y && mouse.y<r.y+(int)r.h;
            if(inside || hover.idx==pick_target_.idx)pick_deadline_=now+220;
            else if(now>=pick_deadline_ || mouse.buttons){HidePopups();return;}
            if(inside)for(unsigned i=0;i<6;++i)
                if(kbutton_hovered(snap_choices_[i].button))
                    kwindow_layout_available(pick_target_,KWIN_LEFT+i,1);
            return;
        }
        if(mouse.buttons || hover.idx<0 || kwindow_visible(desk_.menu) || kwindow_visible(launcher_) ||
           kwindow_visible(calendar_) || kwindow_visible(quick_) || kwindow_visible(notifications_)){
            pick_target_.idx=-1;
            return;
        }
        if(hover.idx!=pick_target_.idx || hover.generation!=pick_target_.generation){
            pick_target_=hover;
            pick_deadline_=now+450;
            return;
        }
        if(now<pick_deadline_)return;
        pick_deadline_=now+220;
        if(!kwindow_layout_available(hover,KWIN_LEFT,0) &&
           !kwindow_layout_available(hover,KWIN_RIGHT,0))return;
        auto px=[](int v){return kwindow_ui_scale_i32(v);};
        if(picker_.idx<0){
            picker_=OpenPanel("Snap layout",174);
            if(picker_.idx<0)return;
            const char *names[]={"Left half","Right half","Top left","Top right","Bottom left","Bottom right"};
            for(unsigned i=0;i<6;++i){
                snap_choices_[i]=desktop_control(kwindow_root(picker_),font_,PopupStyle(),SnapClick,this);
                layout_desktop_control(snap_choices_[i],font_,px(12+192*(i%2)),px(46+40*(i/2)),
                                       px(184),px(34),names[i]);
            }
        }
        for(unsigned i=0;i<6;++i)
            kbutton_set_enabled(snap_choices_[i].button,kwindow_layout_available(hover,KWIN_LEFT+i,0));
        auto &r=kgfx_obj_ref(kwindow_root(picker_))->u.rect;
        const kfb *fb=kgfx_info();
        int bar=BarThickness(),pad=px(6);
        int left=pad+(appearance_.edge==2?bar:0),right=(int)fb->width-pad-(appearance_.edge==3?bar:0);
        int bottom=(int)fb->height-pad-(appearance_.edge==0?bar:0);
        int top=pad+(appearance_.edge==1?bar:0);
        x-=(int)r.w/2;
        if(x+(int)r.w>right)x=right-(int)r.w;
        if(y+(int)r.h>bottom)y-=px(40)+(int)r.h;
        r.x=x<left?left:x;
        r.y=y<top?top:y;
        kwindow_set_visible(picker_,1);
        kwindow_raise(picker_);
    }

    bool DesktopShell::PopupInput()
    {
        kmouse_state m={};
        kmouse_get_state(&m);
        bool press=(m.buttons & ~popup_buttons_)!=0;
        popup_buttons_=m.buttons;
        UpdateSnapPicker(m);
        auto panel=kwindow_visible(picker_) ? picker_ :
                   kwindow_visible(calendar_) ? calendar_ :
                   kwindow_visible(notifications_) ? notifications_ :
                   kwindow_visible(quick_) ? quick_ : launcher_;
        if (panel.idx==launcher_.idx && kwindow_has_active_modal(launcher_)) return false;
        if (!kwindow_visible(panel)) return false;
        if (kinput_key_pressed(KEY_ESCAPE)) {
            kinput_consume_key(KEY_ESCAPE);
            if(panel.idx==notifications_.idx && alert_clear_.active){ClearHistory(false,false);return true;}
            if(panel.idx==launcher_.idx && clip_clear_.active){ClearHistory(true,false);return true;}
            HidePopups();
            return true;
        }
        auto inside=[&](kgfx_obj_handle handle) {
            auto o=kgfx_obj_ref(handle);
            return o && m.x>=o->u.rect.x && m.y>=o->u.rect.y &&
                m.x-o->u.rect.x<(int)o->u.rect.w && m.y-o->u.rect.y<(int)o->u.rect.h;
        };
        auto trigger=[&](const DesktopControl &c) {
            auto bar=kgfx_obj_ref(taskbar_);
            auto b=kgfx_obj_ref(kbutton_root(c.button));
            if (!bar || !bar->visible || !b) return false;
            int x=m.x-bar->u.rect.x-b->u.rect.x,y=m.y-bar->u.rect.y-b->u.rect.y;
            return x>=0 && y>=0 && x<(int)b->u.rect.w && y<(int)b->u.rect.h;
        };
        // Dock callbacks run on release. Keep the old panel until the switch.
        bool popup_button=trigger(launcher_button_) || trigger(windows_button_) ||
            trigger(clock_button_) || trigger(quick_button_) || trigger(notifications_button_);
        // Settings was raised on mouse-down. Keep an open panel above it
        // for an immediate on/off comparison when the button is released.
        if(page_==effects_page && kwindow_focused(settings_) && panel.idx!=picker_.idx){
            auto settings=kgfx_obj_ref(kwindow_root(settings_));
            auto button=kgfx_obj_ref(kbutton_root(blur_.button));
            if(settings && button && button->visible){
                int x=m.x-settings->u.rect.x-button->u.rect.x;
                int y=m.y-settings->u.rect.y-button->u.rect.y;
                if(x>=0 && y>=0 && x<(int)button->u.rect.w && y<(int)button->u.rect.h){
                    kwindow_raise(panel);
                    return false;
                }
            }
        }
        if (!kwindow_focused(panel) || (press && !inside(kwindow_root(panel)) && !popup_button)) {
            HidePopups();
            return false;
        }
        if (panel.idx==launcher_.idx && show_windows_ && !(m.buttons&1)) {
            uint64_t now=dihos_time_monotonic_ms();
            if (now>=windows_refresh_) {
                windows_refresh_=now+300;
                RefreshLauncher();
            }
        }
        if (panel.idx==calendar_.idx) {
            int delta=0;
            if (kinput_key_pressed(KEY_LEFT)) { delta=-1; kinput_consume_key(KEY_LEFT); }
            if (kinput_key_pressed(KEY_RIGHT)) { delta=1; kinput_consume_key(KEY_RIGHT); }
            if (inside(kwindow_root(panel)) && m.wheel) delta=m.wheel>0 ? -1 : 1;
            if (delta && month_shift_+delta>=-1200 && month_shift_+delta<=1200) {
                month_shift_+=delta;
                UpdateCalendar();
            }
        }
        return false;
    }

    void DesktopShell::OpenCalendar()
    {
        bool close=kwindow_visible(calendar_);
        HidePopups();
        if (close) return;
        if (calendar_.idx<0) {
            calendar_=OpenPanel("Calendar",414);
            if (calendar_.idx<0) return;
            const auto parent=kwindow_root(calendar_);
            auto px=[](int v){return kwindow_ui_scale_i32(v);};
            auto text=[&](int x,int y,const char *s) {
                auto obj=kgfx_obj_add_text(font_,s,px(x),px(y),3,white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_CENTER,1);
                kgfx_obj_set_parent(obj,parent);
                kgfx_obj_set_clip_to_parent(obj,1);
                return obj;
            };
            auto button=[&](int x,int w,const char *title) {
                auto c=desktop_control(parent,font_,PopupStyle(),StatusClick,this);
                layout_desktop_control(c,font_,px(x),px(46),px(w),px(32),title);
                return c;
            };
            month_back_=button(12,44,"<");
            month_next_=button(344,44,">");
            today_=button(254,80,"Today");
            month_title_=text(155,54,"");
            static const char *week[]={"Mo","Tu","We","Th","Fr","Sa","Su"};
            for (int i=0;i<7;++i) text(44+i*52,96,week[i]);
            for (int i=0;i<42;++i) dates_[i]=text(44+i%7*52,132+i/7*38,"");
            date_settings_=PanelRow(calendar_,366,"Time & date settings",StatusClick);
        }
        month_shift_=0;
        UpdateCalendar();
        PlacePanel(calendar_,false);
        kwindow_set_visible(calendar_,1);
        kwindow_raise(calendar_);
    }

    void DesktopShell::UpdateCalendar()
    {
        static const char *months[]={"January","February","March","April","May","June",
            "July","August","September","October","November","December"};
        uint64_t now=0;
        CalendarMonth month={};
        if (!dihos_time_utc(&now)) month=calendar_month(now,appearance_.prefs.offset,month_shift_);
        uint32_t n=0;
        if (!month.days) append_text(month_text_,48,&n,"Date unavailable");
        else {
            append_text(month_text_,48,&n,months[month.month]);
            append_text(month_text_,48,&n," ");
            append_decimal(month_text_,48,&n,month.year);
        }
        month_text_[n]=0;
        kgfx_text_set(month_title_,month_text_);
        sacx_theme t;
        ui_theme_get(0,&t);
        for (int i=0;i<42;++i) {
            int d=i-month.first+1;
            n=0;
            if (d>0 && d<=month.days) append_decimal(date_text_[i],3,&n,d);
            date_text_[i][n]=0;
            kgfx_text_set(dates_[i],date_text_[i]);
            if (auto obj=kgfx_obj_ref(dates_[i])) obj->fill=ui_rgb(d==month.today ? t.accent : t.text);
        }
    }
