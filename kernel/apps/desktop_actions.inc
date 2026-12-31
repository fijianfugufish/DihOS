enum DeskCommand {
    D_OPEN=1,D_FILES,D_FOLDER,D_NOTE,D_APPS,D_NEXT,D_PREV,D_RETURN,D_REFRESH,
    D_ARRANGE,D_SETTINGS,D_TRANSFER,D_REMOVE,
    D_DOCK,D_PIN,D_SHOW,D_HIDE,D_TOP,D_RENAME,D_WITH,
    D_VIEW,D_TILES,D_LABELS,D_SMALL,D_NORMAL,D_LARGE,D_FLOW,D_SORT_NAME,D_SORT_TYPE,
    D_STARTUP,D_AUTO,D_RECENT=40,D_FORGET=50,D_STOP=60,
    D_POWER=70,D_LOCK,D_CREATE_PROFILE,D_SIGN_OUT,D_RESTART,D_SHUTDOWN,D_ACCEPT,D_CANCEL,D_PROFILES,D_SWITCH,D_APP=100
};

void DesktopShell::PowerMenu()
{
    auto &d=desk_;
    if(!d.ready || d.tracking)return;
    bool close=kwindow_visible(d.menu) && d.menu_mode==D_POWER;
    HidePopups();
    if(close)return;
    DeskMenu(D_POWER);
    if(!kwindow_visible(d.menu))ShowDesktopNumber("Power menu unavailable",false);
}

void DesktopShell::MenuFocus(int row)
{
    auto &d=desk_;
    d.menu_cursor=row;
    for(int i=0;i<d.menu_count;++i){
        auto style=PopupStyle(i==row);
        kbutton_set_style(d.options[i].button,&style);
    }
}

void DesktopShell::DeskMenu(int mode)
{
    auto &d=desk_;
    bool confirm=mode>=D_SIGN_OUT && mode<=D_SHUTDOWN;
    int extra=confirm?38:0;
    d.search={};
    if(d.menu.idx<0){
        auto style=kwindow_style_default();
        d.menu=kwindow_create(0,0,284,350,230,font_,"Desktop",&style);
        if(d.menu.idx<0)return;
        kwindow_make_popup(d.menu);
        for(int i=0;i<9;i++){
            auto &option=d.options[i];
            option=desktop_control(kwindow_root(d.menu),font_,PopupStyle(),DeskClick,this);
            d.hints[i]=kgfx_obj_add_text(font_,"",0,0,2,white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_RIGHT,0);
            kgfx_obj_set_parent(d.hints[i],kbutton_root(option.button));
        }
        d.warning=kgfx_obj_add_text(font_,"Unsaved changes will be lost.",desk_px(15),desk_px(14),2,
            white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_LEFT,0);
        kgfx_obj_set_parent(d.warning,kwindow_root(d.menu));
    }
    auto root=kgfx_obj_ref(kwindow_root(d.menu));
    if(!root)return;
    int count=0;
    sacx_theme theme;ui_theme_get(0,&theme);
    SetObjectVisible(d.warning,confirm);
    if(auto warning=kgfx_obj_ref(d.warning))warning->fill=ui_rgb(theme.text);
    auto add=[&](int cmd,const char *label,const char *hint=nullptr){
        if(count>=9)return;
        int i=count++;
        d.commands[i]=cmd;
        copy_text(d.labels[i],sizeof d.labels[i],label);
        auto &o=d.options[i];
        auto style=PopupStyle();
        kbutton_set_style(o.button,&style);
        layout_desktop_control(o,font_,desk_px(7),desk_px(7+extra+38*i),desk_px(270),desk_px(36),d.labels[i]);
        SetObjectVisible(kbutton_root(o.button),1);
        if(auto text=kgfx_obj_ref(o.text)){
            UiIcon icon=UiIcon::none;
            switch(cmd){
            case D_LOCK:icon=UiIcon::ic_lock;break;
            case D_SWITCH:case D_PROFILES:icon=UiIcon::ic_profiles;break;
            case D_CREATE_PROFILE:icon=UiIcon::ic_new_profile;break;
            case D_SIGN_OUT:icon=UiIcon::ic_sign_out;break;
            case D_RESTART:icon=UiIcon::ic_restart;break;
            case D_SHUTDOWN:icon=UiIcon::ic_shutdown;break;
            case D_OPEN:icon=UiIcon::ic_open;break;
            case D_FILES:icon=UiIcon::ic_open;break;
            case D_FOLDER:icon=UiIcon::ic_new_folder;break;
            case D_NOTE:icon=UiIcon::ic_new_file;break;
            case D_APPS:icon=UiIcon::ic_apps;break;
            case D_VIEW:icon=UiIcon::ic_view;break;
            case D_STARTUP:icon=UiIcon::ic_startup;break;
            case D_ARRANGE:icon=UiIcon::ic_align;break;
            case D_SETTINGS:icon=UiIcon::ic_personalisation;break;
            case D_REFRESH:icon=UiIcon::ic_refresh;break;
            case D_TRANSFER:icon=UiIcon::ic_trash;break;
            case D_RENAME:icon=UiIcon::ic_rename;break;
            case D_PIN:icon=UiIcon::ic_pin;break;
            case D_RETURN:icon=UiIcon::ic_back;break;
            case D_PREV:icon=UiIcon::ic_back;break;
            case D_NEXT:icon=UiIcon::ic_forward;break;
            case D_CANCEL:icon=UiIcon::ic_dismiss;break;
            }
            place_ui_icon(o.art,icon,kbutton_root(o.button),o.text,IconLayout::Leading);
            if(auto h=kgfx_obj_ref(d.hints[i])){
                h->visible=0;
                if(hint){
                    int end=desk_px(260);
                    int needed=ktext_measure_line_px(font_,hint,text->u.text.scale,0)+desk_px(8);
                    int used=text->u.text.x+ktext_measure_line_px(font_,label,text->u.text.scale,0);
                    h->visible=used+needed<=end;
                    h->u.text.x=end;h->u.text.y=text->u.text.y;
                    h->fill=ui_rgb(theme.muted);
                    kgfx_text_set(d.hints[i],hint);
                }
            }
            text->fill=ui_rgb(theme.text);
        }
    };
    if(mode==D_POWER){
        add(D_LOCK,"Lock desktop","L");
        add(D_PROFILES,"Manage profiles","M");
        add(D_CREATE_PROFILE,"New profile...","N");
        add(D_SIGN_OUT,"Sign out and restart...","S");
        add(D_RESTART,"Restart...","R");
        add(D_SHUTDOWN,"Shut down...","P");
        add(D_SWITCH,"Switch user...","U");
        add(D_CANCEL,"Cancel","Esc");
    }else if(mode>=D_SIGN_OUT && mode<=D_SHUTDOWN){
        add(D_CANCEL,"Cancel","Esc");
        add(D_ACCEPT,mode==D_SHUTDOWN?"Close apps and shut down":
            mode==D_SIGN_OUT?"Sign out and restart":"Close apps and restart","F12");
    }else if(mode==D_DOCK){
        if(d.dock_window.idx>=0){
            add(D_SHOW,"Show window");
            if(!kwindow_minimized(d.dock_window)){
                add(D_HIDE,"Minimise");
                add(D_TOP,kwindow_topmost(d.dock_window)?"Disable always on top":"Always on top");
            }
        }
        if(d.dock_app<catalog_count_){
            add(D_PIN,DockPin(d.dock_key)<16?"Unpin from dock":"Pin to dock");
            add(D_APP+d.dock_app,d.layout.shortcut(d.dock_key)>=0?"Remove desktop shortcut":"Add desktop shortcut");
            auto app=catalog_[d.dock_app].app;
            if(app==DesktopApp::Files || app==DesktopApp::Notes){
                unsigned rows=0;
                for(unsigned i=0;i<recent.count && rows<3;++i){
                    auto &r=recent.entries[i];
                    if(app==DesktopApp::Notes && !r.note)continue;
                    d.recent_rows[rows]=r;
                    char text[96]={};uint32_t n=0;
                    append_text(text,sizeof text,&n,r.folder?"Folder   ":"File   ");
                    append_text(text,sizeof text,&n,r.name());
                    add(D_RECENT+rows++,text);
                }
                if(rows)add(D_FORGET,"Clear all recent items");
            }
        }
    }else if(mode==D_STARTUP){
        for(unsigned i=0;i<startup_.count;++i){
            const char *id=startup_.entries[i].id;
            int index=StartupIndex(id);
            char line[96]={};uint32_t n=0;
            append_text(line,sizeof line,&n,index<0?"Remove missing  ":"Remove  ");
            append_text(line,sizeof line,&n,index<0?package_basename(id):catalog_[index].name);
            add(D_STOP+i,line);
        }
        add(D_SETTINGS,"App settings");
        add(D_RETURN,"< Back");
    }else if(mode==D_VIEW){
        add(D_TILES,d.layout.hidden()?"Show desktop icons":"Hide desktop icons");
        add(D_LABELS,d.layout.labels()?"Hide labels":"Show labels");
        add(D_SMALL,d.layout.spacing==0?"* Compact":"Compact");
        add(D_NORMAL,d.layout.spacing==1?"* Standard":"Standard");
        add(D_LARGE,d.layout.spacing==2?"* Spacious":"Spacious");
        add(D_FLOW,d.grid.across?"Arrange by column":"Arrange by row");
        add(D_SORT_NAME,"Sort by name");
        add(D_SORT_TYPE,"Sort by type");
        add(D_RETURN,"< Back");
    }else if(mode==D_APPS){
        for(int i=d.page*6;i<(d.page+1)*6 && i<(int)catalog_count_;++i){
            char label[96]={};uint32_t n=0;
            append_text(label,sizeof label,&n,d.layout.shortcut(catalog_[i].key)>=0?"Remove   ":"Add   ");
            append_text(label,sizeof label,&n,catalog_[i].name);
            add(D_APP+i,label);
        }
        if(d.page)add(D_PREV,"< Previous");
        if((d.page+1)*6<(int)catalog_count_)add(D_NEXT,"Next >");
        add(D_RETURN,"< Back");
    }else if(d.target>=0){
        auto &item=d.items[d.target];
        add(D_OPEN,item.kind==Bin?"Open Recycle Bin":"Open");
        if(item.kind==Document && !handlers::executable(item.name))add(D_WITH,"Open with...");
        if(item.kind==Shortcut){
            add(D_AUTO,startup_.find(startup_id(catalog_[item.app]))>=0?"Remove from startup":"Add to startup");
            add(D_REMOVE,"Remove shortcut");
        }
        if(item.kind==Document || item.kind==Folder){
            if(d.selected==(1ull<<d.target))add(D_RENAME,"Rename...","F2");
            add(D_TRANSFER,"Move selection to bin");
        }
        if(item.kind!=Bin)add(D_FILES,"Show folder in Files");
    }else{
        add(D_FOLDER,"New folder");
        add(D_NOTE,"New text file");
        add(D_APPS,"App shortcuts",">");
        add(D_VIEW,"View",">");
        add(D_STARTUP,"Startup apps",">");
        add(D_ARRANGE,"Align icons");
        add(D_SETTINGS,"Personalisation");
        add(D_FILES,"Open in Files");
        add(D_REFRESH,"Refresh","Shift+F5");
    }
    d.menu_count=count;d.menu_cursor=-1;d.menu_mode=mode;
    for(int i=count;i<9;++i){
        d.commands[i]=0;SetObjectVisible(kbutton_root(d.options[i].button),0);
    }
    int w=desk_px(284),h=desk_px(14+extra+38*count);
    root->u.rect.w=w;root->u.rect.h=h;
    if(mode==D_POWER || (mode>=D_SIGN_OUT && mode<=D_SHUTDOWN))
        PlacePanel(d.menu,false);
    else{
        auto area=panel_area(d.edge,d.bar,desk_px(4),d.screen_w,d.screen_h,w,h);
        root->u.rect.x=area.x(d.mx);root->u.rect.y=area.y(d.my);
    }
    kwindow_set_visible(d.menu,1);kwindow_raise(d.menu);
}

void DesktopShell::DeskClick(kbutton_handle button,void *user)
{
    auto &shell=*static_cast<DesktopShell *>(user);
    auto &d=shell.desk_;
    if(!kwindow_visible(d.menu))return;
    for(int i=0;i<9;++i)if(button.idx==d.options[i].button.idx && d.commands[i]){
        shell.DeskAction(d.commands[i]);
        return;
    }
}

void DesktopShell::DeskOpen(int index)
{
    auto &d=desk_;
    if(index<0 || index>=d.count)return;
    auto &item=d.items[index];
    if(item.kind==Bin){
        if(kfile_storage_writable() && f_stat(desk_dir(true),nullptr)==FR_NO_FILE)
            kfile_mkdir(desk_dir(true));
        if(file_explorer_open_desktop(desk_dir(true),1))
            ShowDesktopNumber("Recycle Bin unavailable",false);
        return;
    }
    if(item.kind==Shortcut){LaunchEntry(catalog_[item.app]);return;}
    char path[256];
    if(!desk_path(path,desk_dir(false),item.name) ||
        file_explorer_open_desktop(path,item.kind==Folder))ShowDesktopNumber("Unable to open item",false);
}

void DesktopShell::DeskTransfer(int target)
{
    auto &d=desk_;
    if(!kfile_storage_writable()){ShowDesktopNumber("Read-only storage",false);return;}
    char dest[256];
    if(target>=0 && d.items[target].kind==Folder){
        if(!desk_path(dest,desk_dir(false),d.items[target].name))return;
    }else {
        copy_text(dest,sizeof dest,desk_dir(true));
        if(f_stat(dest,nullptr)==FR_NO_FILE)kfile_mkdir(dest);
    }
    bool failed=false,moved=false;
    for(int i=0;i<d.count;++i)if(d.selected&(1ull<<i)){
        auto &item=d.items[i];
        if(item.kind==Shortcut && target>=0 && d.items[target].kind==Bin){
            if(d.layout.shortcut(d.ids[i])>=0)d.layout.toggle(d.ids[i]);
            continue;
        }
        if(item.kind!=Document && item.kind!=Folder)continue;
        if(i==target || !desk_move_file(false,dest,item.name))failed=true;
        else moved=true;
    }
    if(moved)alerts.post(ui_theme_key("Files"),"Files",desk_bin_root(dest)?
        "Moved to Recycle Bin":"Items moved",AlertLog::OpenFolder,0,dest);
    if(desk_bin_root(dest))file_explorer_bin_changed();
    ScanDesk();
    SaveDesk();
    if(failed)ShowDesktopNumber("Some items not moved",false);
}

void DesktopShell::DeskLayoutChange(bool spacing)
{
    auto &d=desk_;
    if(spacing)d.layout.spacing=(d.layout.spacing+1)%3;
    else {
        d.layout.across^=1;
        for(auto &p:d.layout.places)p={};
    }
    ScanDesk();SaveDesk();
}

void DesktopShell::DeskAction(int command)
{
    auto &d=desk_;
    if(command==D_APPS || command==D_NEXT || command==D_PREV){
        d.page=command==D_APPS?0:d.page+(command==D_NEXT?1:-1);
        DeskMenu(D_APPS);return;
    }
    if(command==D_VIEW || command==D_STARTUP){DeskMenu(command);return;}
    if(command>=D_SIGN_OUT && command<=D_SHUTDOWN){
        d.power_confirm_after=dihos_time_monotonic_ms()+500;
        DeskMenu(command);
        return;
    }
    if(command==D_RETURN){
        int parent=d.menu_mode;
        DeskMenu(0);
        for(int i=0;i<d.menu_count;++i)if(d.commands[i]==parent)MenuFocus(i);
        return;
    }
    if(command==D_ACCEPT && dihos_time_monotonic_ms()<d.power_confirm_after)return;
    HidePopups();
    if(command==D_CANCEL)return;
    if(command==D_LOCK){session::lock();return;}
    if(command==D_PROFILES){session::manage();return;}
    if(command==D_SWITCH){session::switch_user();return;}
    if(command==D_CREATE_PROFILE){session::new_profile();return;}
    if(command==D_ACCEPT){
        if(d.menu_mode>=D_SIGN_OUT && d.menu_mode<=D_SHUTDOWN)
            session::review_power(d.menu_mode!=D_SHUTDOWN,d.menu_mode==D_SIGN_OUT);
        return;
    }
    if(command==D_SETTINGS && d.menu_mode==D_STARTUP){OpenSettings();if(kwindow_visible(settings_))ShowPage(6);return;}
    if(command>=D_STOP && command<D_STOP+(int)startup_.count){
        ToggleStartup(startup_.entries[command-D_STOP].id);return;
    }
    if(command==D_AUTO && d.target>=0 && d.target<d.count && d.items[d.target].kind==Shortcut){
        ToggleStartup(startup_id(catalog_[d.items[d.target].app]));return;
    }
    if(command==D_FLOW){DeskLayoutChange(false);return;}
    if(command==D_SORT_NAME || command==D_SORT_TYPE){
        desk_sort(d.items,d.cells,d.count,command==D_SORT_TYPE);
        d.last=d.hover=-1;
        DrawDesk();SaveDesk();return;
    }
    if(command>=D_TILES && command<=D_LARGE){
        if(command==D_TILES)d.layout.across^=DeskLayout::HideIcons;
        else if(command==D_LABELS)d.layout.across^=DeskLayout::HideLabels;
        else d.layout.spacing=command-D_SMALL;
        ScanDesk();SaveDesk();return;
    }
    if(command==D_FORGET){recent.count=0;return;}
    if(command>=D_RECENT && command<D_RECENT+3){
        const auto &r=d.recent_rows[command-D_RECENT];
        if(file_explorer_open_desktop(r.path,r.folder))ShowDesktopNumber("Item unavailable",false);
        return;
    }
    if(command==D_PIN){
        if(confirm_deadline_){ShowDesktopNumber("Finish preview first",false);return;}
        unsigned i=DockPin(d.dock_key);
        if(i<16)appearance_.pins[i]=0;
        else if((i=DockPin(0))<16)appearance_.pins[i]=d.dock_key;
        else {ShowDesktopNumber("Dock full",false);return;}
        SaveAppearance();dock_poll_=0;return;
    }
    if(command==D_SHOW || command==D_HIDE || command==D_TOP){
        if(kwindow_app_key(d.dock_window)!=d.dock_key)return;
        if(command==D_HIDE)kwindow_minimize(d.dock_window);
        else if(command==D_TOP)kwindow_toggle_topmost(d.dock_window);
        else kwindow_raise(switch_dialog(d.dock_window));
        dock_poll_=0;return;
    }
    if(command==D_OPEN){DeskOpen(d.target);return;}
    if(command==D_WITH){
        char path[256];
        if(d.target<0 || d.target>=d.count || !desk_path(path,desk_dir(false),d.items[d.target].name) ||
           !OpenAssociated(path,true))ShowDesktopNumber("Open with unavailable",false);
        return;
    }
    if(command==D_RENAME){
        if(file_explorer_rename_desktop(d.items[d.target].name))
            ShowDesktopNumber("Rename unavailable",false);
        return;
    }
    if(command==D_FILES){
        if(file_explorer_open_desktop(desk_dir(false),1))ShowDesktopNumber("Folder unavailable",false);
        return;
    }
    if(command==D_SETTINGS){OpenSettings();ShowPage(0);return;}
    if(command==D_REFRESH){ScanDesk();return;}
    if(command==D_TRANSFER){DeskTransfer(-1);return;}
    if(command==D_FOLDER || command==D_NOTE){
        bool created=false;
        if(kfile_storage_writable()){
            if(f_stat(desk_dir(false),nullptr)==FR_NO_FILE)kfile_mkdir(desk_dir(false));
            for(unsigned i=1;i<=99;++i){
                char name[48]={},path[256];uint32_t n=0;
                append_text(name,sizeof name,&n,command==D_FOLDER?"New folder":"New note");
                if(i>1){append_text(name,sizeof name,&n," ");append_decimal(name,sizeof name,&n,i);}
                if(command==D_NOTE)append_text(name,sizeof name,&n,".txt");
                if(!desk_path(path,desk_dir(false),name))break;
                if(f_stat(path,nullptr)==FR_OK)continue;
                if(command==D_FOLDER)created=kfile_mkdir(path)==0;
                else{
                    KFile f;
                    if(f_open(&f.fil,path,FA_CREATE_NEW|FA_WRITE)==FR_OK)
                        created=f_close(&f.fil)==FR_OK;
                }
                break;
            }
        }
        ScanDesk();
        if(!created)ShowDesktopNumber("Creation failed",false);
        return;
    }
    if(command==D_ARRANGE){for(auto &p:d.layout.places)p={};}
    else if(command==D_REMOVE || (command>=D_APP && command<D_APP+(int)catalog_count_)){
        uint32_t key=command==D_REMOVE?d.ids[d.target]:catalog_[command-D_APP].key;
        if(!d.layout.toggle(key)){ShowDesktopNumber("Shortcut limit reached",false);return;}
    }else return;
    ScanDesk();SaveDesk();
}
#include "desktop_keys.inc"
#include "desktop_dock_input.inc"
#include "desktop_pointer.inc"
