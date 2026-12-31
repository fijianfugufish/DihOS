bool DesktopShell::DeskKeys()
{
    auto &d=desk_;
    if(d.tracking || kmouse_buttons() || kinput_key_down(KEY_LALT) || kinput_key_down(KEY_RALT))return false;
    auto take=[](uint8_t key){
        if(!kinput_key_pressed(key))return false;
        kinput_consume_key(key);
        return true;
    };
    bool shift=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT);
    bool ctrl=kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL);
    if(kwindow_visible(d.menu)){
        if(!kwindow_focused(d.menu) || !d.menu_count)return false;
        auto &at=d.menu_cursor;
        if(d.menu_mode==D_POWER){
            const uint8_t keys[]={KEY_L,KEY_M,KEY_N,KEY_S,KEY_R,KEY_P,KEY_U};
            for(unsigned i=0;i<sizeof(keys);++i)if(take(keys[i])){
                DeskAction(d.commands[i]);return true;
            }
        }
        if(d.menu_mode>=D_SIGN_OUT && d.menu_mode<=D_SHUTDOWN){
            if(take(KEY_LEFT)){DeskMenu(D_POWER);return true;}
            if(take(KEY_F12)){DeskAction(D_ACCEPT);return true;}
        }
        if((d.menu_mode==D_APPS || d.menu_mode==D_VIEW || d.menu_mode==D_STARTUP) &&
           (take(KEY_LEFT) || take(KEY_ESCAPE))){
            DeskAction(D_RETURN);return true;
        }
        if(!ctrl && (d.menu_mode==0 || d.menu_mode==D_DOCK || d.menu_mode==D_VIEW ||
                     d.menu_mode==D_APPS || d.menu_mode==D_STARTUP)){
            for(int i=0;i<d.menu_count;i++){
                if((d.commands[i]==D_RENAME && take(KEY_F2)) || (d.commands[i]==D_REFRESH && take(KEY_F5))){
                    DeskAction(d.commands[i]);return true;
                }
            }
            for(unsigned key=KEY_A;key<=KEY_0;++key)if(take(key)){
                const char *labels[9];
                for(int i=0;i<d.menu_count;++i)labels[i]=d.labels[i];
                MenuFocus(sacx_ui_menu_find(&d.search,labels,d.menu_count,at,
                    kinput_key_ascii(key,shift),ui_frame_ms));
                return true;
            }
        }
        if(take(KEY_HOME))at=0;
        else if(take(KEY_END))at=d.menu_count-1;
        else if(take(KEY_UP) || (shift && take(KEY_TAB)))at=at<=0?d.menu_count-1:at-1;
        else if(take(KEY_DOWN) || take(KEY_TAB))at=(at+1)%d.menu_count;
        else if(take(KEY_ENTER) || take(KEY_KP_ENTER) || take(KEY_SPACE)){
            if(at>=0)DeskAction(d.commands[at]);
            return true;
        }else if(take(KEY_RIGHT)){
            if(at>=0 && (d.commands[at]==D_VIEW || d.commands[at]==D_STARTUP || d.commands[at]==D_APPS))
                DeskAction(d.commands[at]);
            return true;
        }else return false;
        d.search={};
        MenuFocus(at);
        return true;
    }
    if(kwindow_front_window().idx>=0 || file_explorer_dialog_active() || kwindow_has_active_modal(launcher_) ||
       kwindow_visible(launcher_) || kwindow_visible(quick_) || kwindow_visible(calendar_) ||
       kwindow_visible(notifications_) || kwindow_visible(picker_))return false;
    auto &g=d.grid;
    int cur=d.cursor;
    if(cur<0 || cur>=d.count || !(d.selected&(1ull<<cur))){
        cur=-1;
        for(int i=0;i<d.count;++i)if(d.selected&(1ull<<i)){cur=i;break;}
    }
    if(take(KEY_APPLICATION) || (shift && take(KEY_F10))){
        d.target=d.layout.hidden()?-1:cur;
        d.mx=d.target<0?g.left:g.x(d.cells[cur])+g.width/2;
        d.my=d.target<0?g.top:g.y(d.cells[cur])+g.height/2;
        DeskMenu(0);return true;
    }
    if(take(KEY_F5)){ScanDesk();return true;}
    if(!d.count || d.layout.hidden())return false;
    if(ctrl && take(KEY_A)){
        d.selected=(1ull<<d.count)-1;
        d.cursor=g.navigate(d.cells,d.count,-1,0,0);
    }else if(d.selected && take(KEY_ESCAPE)){
        d.selected=0;d.cursor=-1;
    }else if(cur>=0 && (take(KEY_ENTER) || take(KEY_KP_ENTER))){
        DeskOpen(cur);return true;
    }else if(cur>=0 && take(KEY_F2)){
        if((d.items[cur].kind==Document || d.items[cur].kind==Folder) && d.selected==(1ull<<cur)){
            d.target=cur;DeskAction(D_RENAME);
        }
        return true;
    }else{
        int dx=take(KEY_LEFT)?-1:take(KEY_RIGHT)?1:0;
        int dy=dx?0:take(KEY_UP)?-1:take(KEY_DOWN)?1:0;
        int next=-1;
        if(dx || dy){
            if(ctrl && cur>=0){
                int from=d.cells[cur],to=g.index(g.col(from)+dx,g.row(from)+dy);
                if(g.move(d.cells,d.count,d.selected,from,to)){SaveDesk();DrawDesk();}
                else ShowDesktopNumber("No space",false);
                return true;
            }
            next=g.navigate(d.cells,d.count,cur,dx,dy);
        }else if(take(KEY_HOME))next=g.navigate(d.cells,d.count,-1,0,0);
        else if(take(KEY_END)){
            next=0;
            for(int i=1;i<d.count;++i)if(d.cells[i]>d.cells[next])next=i;
        }else return false;
        d.cursor=next;
        d.selected=(shift?d.selected:0)|(1ull<<next);
    }
    d.last=-1;
    DrawDesk();
    return true;
}
