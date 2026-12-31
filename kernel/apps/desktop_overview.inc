void DesktopShell::CloseDesktop()
{
    unsigned old=kwindow_desktop_current();
    if(kwindow_desktop_close())return;
    for(unsigned i=old;i<kwindow_desktop_count();++i)
        copy_text(view_.names[i],sizeof view_.names[i],view_.names[i+1]);
    view_.names[kwindow_desktop_count()][0]=0;
}

void DesktopShell::OverviewWindows()
{
    auto &v=view_;
    kwindow_handle list[64];
    unsigned n=kwindow_list_open(list,64,1);
    v.count=0;
    for(unsigned i=0;i<n;++i){
        auto h=list[i];
        if(!switch_valid(h))continue;
        if(v.assist && (switch_same(h,v.anchor) || !kwindow_layout_available(h,v.assist,0)))continue;
        v.items[v.count++]=h;
    }
    if(v.selected>=v.count)v.selected=0;
    v.desktop=kwindow_desktop_current();
}

void DesktopShell::CloseOverview()
{
    view_.active=view_.editing=view_.drag=false;
    view_.wait_release=kmouse_buttons()!=0;
    SetObjectVisible(view_.root,0);
    switcher_.resume_until=0;
    desktop_seen_=kwindow_desktop_current();
    dock_poll_=0;
    kgfx_gpu_force_composition_frame();
}


bool DesktopShell::OverviewFrame()
{
    if(!initialized_ || !font_)return false;
    auto &v=view_;
    kmouse_state m={};kmouse_get_state(&m);
    bool down=m.buttons&1;
    bool gui=kinput_key_down(KEY_LGUI)||kinput_key_down(KEY_RGUI);
    bool toggle=gui && kinput_key_pressed(KEY_TAB);
    unsigned swipe=kinput_take_swipe();
    kwindow_handle anchor;
    unsigned assist=kwindow_take_assist(&anchor);
    if(v.wait_release){
        v.wait_release=m.buttons!=0;
        return true;
    }
    bool opening=!v.active;
    if(opening){
        if(!toggle && !swipe && !assist)return false;
        if(m.buttons || switcher_.active || desk_.tracking || kwindow_has_active_modal(launcher_))return false;
        pending_gui=false;
        HidePopups();
        if(swipe==KSWIPE_DOWN){kwindow_toggle_desktop();return true;}
        if(swipe==KSWIPE_LEFT || swipe==KSWIPE_RIGHT){
            unsigned count=kwindow_desktop_count();
            kwindow_desktop_select((kwindow_desktop_current()+(swipe==KSWIPE_LEFT?1:count-1))%count);
            ShowDesktopNumber("Desktop ");
            return true;
        }
        v.assist=toggle || swipe?0:assist;
        v.anchor=anchor;
        v.selected=0;
        v.refresh=0;
        v.down=v.editing=v.drag=false;
        v.pressed=-1;
        OverviewWindows();
        if(v.assist && !v.count)return false;
        v.active=true;
        desktop_until_=0;
        SetObjectVisible(desktop_hud_,0);
        if(desk_.ready)SetObjectVisible(desk_.preview,0);
        kgfx_gpu_force_composition_frame();
    }else if(v.desktop!=kwindow_desktop_current() ||
             (v.assist && kwindow_snapped(v.anchor)!=(v.assist==KWIN_LEFT?KWIN_RIGHT:KWIN_LEFT))){
        CloseOverview();return true;
    }
    kmouse_switch_cursor(KMOUSE_CURSOR_ARROW);
    bool escape=kinput_key_pressed(KEY_ESCAPE);
    bool enter=kinput_key_pressed(KEY_ENTER);
    bool shift=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT);
    if(v.editing){
        if(escape || enter){
            if(enter)copy_text(v.names[v.desktop],sizeof v.names[0],v.edit);
            v.editing=false;
        }else{
            unsigned len=0;
            while(v.edit[len])++len;
            if(kinput_key_pressed(KEY_BACKSPACE) && len)v.edit[--len]=0;
            for(unsigned key=KEY_A;key<=KEY_SLASH && len+1<sizeof v.edit;++key){
                if(!kinput_key_pressed(key))continue;
                char c=kinput_key_ascii(key,shift);
                if(c>=32 && c<127){v.edit[len++]=c;v.edit[len]=0;}
            }
        }
        v.down=down;
        DrawOverview(m);return true;
    }
    if(!opening && (escape || toggle || swipe==KSWIPE_DOWN || (m.buttons&2))){
        CloseOverview();return true;
    }
    if(opening){DrawOverview(m);return true;}

    auto hit=[&](kgfx_obj_handle h){
        auto o=kgfx_obj_ref(h);
        if(!o || !o->visible)return false;
        auto &r=o->u.rect;
        return m.x>=r.x && m.y>=r.y && m.x-r.x<(int)r.w && m.y-r.y<(int)r.h;
    };
    int hover=-1,action=-1;
    for(int i=0;i<14;i++)if(hit(v.tiles[i].frame))hover=i;
    for(int j=0;j<6;j++)if(hit(v.cards[j].frame))hover=14+j;
    if(down && !v.down){
        v.pressed=hover;v.x=m.x;v.y=m.y;
        if(hover>=14){
            unsigned i=v.selected/6*6+hover-14;
            if(i<v.count){v.selected=i;v.held=v.items[i];}
        }
    }
    if(v.pressed>=14 && !v.assist){
        int dx=m.x-v.x,dy=m.y-v.y,threshold=kwindow_ui_scale_i32(6);
        if(dx>threshold || dx<-threshold || dy>threshold || dy<-threshold)v.drag=true;
    }
    if(!down && v.down){
        if(v.drag){
            if(hover>=0 && hover<8 && switch_valid(v.held) && !kwindow_desktop_move(v.held,hover)){
                v.selected=0;
                OverviewWindows();
            }
        }else if(hover==v.pressed && hover>=0){
            if(hover>=14)enter=true;
            else action=hover;
        }
        v.pressed=-1;v.drag=false;
    }
    v.down=down;
    if(!down && !v.assist){
        if(kinput_key_pressed(KEY_F2))action=9;
        if(kinput_key_pressed(KEY_DELETE))action=10;
        if(kinput_key_pressed(KEY_N))action=8;
        for(unsigned i=0;i<kwindow_desktop_count();i++)if(kinput_key_pressed(KEY_1+i))action=i;
        if(swipe==KSWIPE_LEFT || swipe==KSWIPE_RIGHT){
            unsigned count=kwindow_desktop_count();
            action=(v.desktop+(swipe==KSWIPE_LEFT?1:count-1))%count;
        }
    }
    if(action==13){CloseOverview();return true;}
    if(action==9){v.editing=true;v.edit[0]=0;}
    else if(action>=0 && action<=10){
        if(action==8)kwindow_desktop_create();
        else if(action==10)CloseDesktop();
        else kwindow_desktop_select(action);
        v.selected=0;OverviewWindows();
    }else if(v.count && !down){
        int step=0;
        if(kinput_key_pressed(KEY_TAB))step=shift?-1:1;
        if(kinput_key_pressed(KEY_LEFT))step=-1;
        if(kinput_key_pressed(KEY_RIGHT))step=1;
        if(kinput_key_pressed(KEY_UP))step=-3;
        if(kinput_key_pressed(KEY_DOWN))step=3;
        if(step)v.selected=((int)v.selected+step+3*(int)v.count)%(int)v.count;
        unsigned pages=(v.count+5)/6;
        if(action==11 || m.wheel>0)v.selected=((v.selected/6+pages-1)%pages)*6;
        if(action==12 || m.wheel<0)v.selected=((v.selected/6+1)%pages)*6;
        if(enter){
            auto h=v.items[v.selected];
            if(switch_valid(h)){
                if(v.assist){
                    if(kwindow_layout_available(h,v.assist,0)){
                        kwindow_raise(h);
                        kwindow_snap(h,v.assist);
                        kwindow_handle unused;kwindow_take_assist(&unused);
                    }
                }else{
                    kwindow_raise(h);
                    if(kwindow_has_active_modal(h))kwindow_raise(switch_dialog(h));
                }
                CloseOverview();return true;
            }
        }
    }else if(enter && !down){CloseOverview();return true;}
    if(!down){
        for(unsigned i=0;i<v.count;i++)if(!switch_valid(v.items[i])){
            OverviewWindows();break;
        }
        if(v.assist && !v.count){CloseOverview();return true;}
    }
    DrawOverview(m);
    return true;
}
