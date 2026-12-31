    void DesktopShell::ToggleLauncher(bool windows,Palette palette)
    {
        if (kwindow_has_active_modal(launcher_)) return;
        if (kwindow_visible(launcher_) && windows == show_windows_ && palette==palette_)
        {
            kwindow_set_visible(launcher_, 0u);
            return;
        }
        const kfb *fb = kgfx_info();
        if (!fb || !font_)
            return;

        EnsureCatalog();

        HidePopups();
        if (!windows && palette!=History)
            ScanPrograms("0:/OS/System/Programs/", 1u);

        if (launcher_.idx < 0)
        {
            uint32_t width = kwindow_ui_scale_u32(400u);
            const int32_t query_y = 49;
            const int32_t first_y = query_y + (font_->h > 24 ? font_->h : 24) + 12;
            const int32_t footer_y = first_y + 38 * (int32_t)kLauncherRows + 12;
            const uint32_t popup_height = (uint32_t)footer_y + 42u;
            uint32_t height = kwindow_ui_scale_u32(popup_height);
            const uint32_t padding = kwindow_ui_scale_u32(12u);
            const uint32_t bar = kwindow_ui_scale_u32(58u);
            if (width + padding > fb->width || height + bar + padding > fb->height)
                return;
            kwindow_style style = kwindow_style_default();
            style.body_fill = rgb(23, 27, 34);
            style.body_outline = rgb(92, 105, 126);
            style.titlebar_fill = rgb(29, 34, 43);
            launcher_ = kwindow_create(12, 12, 400, popup_height, 220, font_, "Apps", &style);
            if (launcher_.idx < 0)
                return;
            kwindow_make_popup(launcher_);
            kgfx_obj_handle root = kwindow_root(launcher_);
            auto caption=[&](int y) {
                auto h=kgfx_obj_add_text(font_,"",(int32_t)padding,kwindow_ui_scale_i32(y),2,white,
                    255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_LEFT,1);
                kgfx_obj_set_parent(h,root);
                kgfx_obj_set_clip_to_parent(h,1);
                return h;
            };
            launcher_heading_=caption(15);
            launcher_footer_y_=footer_y;
            launcher_tabs_.create(root,font_,PopupStyle(),LauncherClick,this);
            clip_clear_.create(root,font_,PopupStyle(),LauncherClick,this);
            launcher_list_.create(root);
            auto viewport=launcher_list_.create_viewport(root);
            launcher_footer_=caption(footer_y+7);
            launcher_query_label_ = kgfx_obj_add_text(font_, "", (int32_t)padding,
                kwindow_ui_scale_i32(query_y), 1, rgb(211, 222, 240), 255,
                kwindow_ui_text_scale(1u), 0, 0, KTEXT_ALIGN_LEFT, 1);
            kgfx_obj_set_parent(launcher_query_label_, root);
            kgfx_obj_set_clip_to_parent(launcher_query_label_, 1u);
            for (uint32_t i = 0; i <= kLauncherRows; ++i)
            {
                launcher_rows_[i] = desktop_control(viewport, font_, button_style_, LauncherClick, this);
                layout_desktop_control(launcher_rows_[i], font_, (int32_t)padding,
                    kwindow_ui_scale_i32(first_y + 38 * (int32_t)i), width - 2u * padding,
                    kwindow_ui_scale_u32(36), "");
            }
            add_app_button_ = PanelRow(launcher_, footer_y, "Add SACX app...", LauncherClick);
        }
        LauncherPage(windows,palette);
        PlacePanel(launcher_, !windows);
        kwindow_set_visible(launcher_, 1u);
        kwindow_raise(launcher_);
    }

    void DesktopShell::LauncherPage(bool windows,Palette palette)
    {
        clip_clear_.active=false;
        show_windows_ = windows;
        launcher_list_.reset();
        palette_=palette;
        kgfx_text_set(launcher_heading_,palette==Chooser?choice_title_:palette==History?"Clipboard":palette==Search?"Search":
            windows ? "Open windows" : "Applications");
        SetObjectVisible(launcher_footer_,windows || palette!=Normal);
        SetObjectVisible(kbutton_root(add_app_button_.button), !windows && palette==Normal);
        layout_desktop_control(add_app_button_,font_,kwindow_ui_scale_i32(12),kwindow_ui_scale_i32(launcher_footer_y_),
            kwindow_ui_scale_i32(376),kwindow_ui_scale_i32(32),"Add SACX app...");
        query_[0] = 0;
        selected_ = first_result_ = 0u;
        if(palette_!=Normal)StartFind();
        else find_.stop();
        RefreshLauncher();
    }

    void DesktopShell::ChangeTab(unsigned tab)
    {
        if(kwindow_focused(notifications_)){
            if(tab>=3 || alert_tabs_.selected==tab)return;
            alert_clear_.active=false;
            alert_tabs_.selected=tab;
            alert_page_=alert_row_=0;
            RefreshAlerts();
        }else if(kwindow_focused(launcher_) && palette_!=Chooser && tab<4 && launcher_tabs_.selected!=tab){
            LauncherPage(tab==1,tab==2?Search:tab==3?History:Normal);
        }
    }

    void DesktopShell::ClearHistory(bool clipboard,bool accept)
    {
        auto &prompt=clipboard?clip_clear_:alert_clear_;
        if(clipboard){
            if(prompt.finish(kclipboard_revision(),accept))kclipboard_clear();
            StartFind();RefreshLauncher();
        }else{
            if(prompt.finish(alerts.revision,accept))alerts.clear();
            RefreshAlerts();
        }
    }

    bool DesktopShell::AddApp(DesktopApp app, const char *name, const char *path)
    {
        for (uint32_t i = 0; *path && i < catalog_count_; ++i)
            if (catalog_[i].key == ui_theme_key(path))
                return false;
        if (catalog_count_ == kCatalogCapacity)
            return false;
        DesktopEntry &entry = catalog_[catalog_count_++];
        entry.app = app;
        copy_text(entry.name, sizeof(entry.name), name);
        copy_text(entry.path, sizeof(entry.path), path);
        entry.task = 0u;
        entry.key = ui_theme_key(path[0] ? path : name);
        if(app==DesktopApp::Package){
            embedded_metadata(entry);
            load_metadata(entry);
        }
        return true;
    }

    void DesktopShell::RefreshLauncher()
    {
        if(launcher_.idx<0)return;
        static const char *const tabs[]={"Apps","Windows","Search","Clipboard"};
        launcher_tabs_.layout(font_,9,tabs,show_windows_?1:palette_==Search?2:palette_==History?3:0,
                              PopupStyle(),PopupStyle(true),palette_!=Chooser);
        SetObjectVisible(launcher_heading_,palette_==Chooser);
        clip_clear_.refresh(kclipboard_revision());
        clip_clear_.layout(font_,launcher_footer_y_,"Clear clipboard history",PopupStyle(),PopupStyle(true));
        if(palette_==History){
            SetObjectVisible(launcher_footer_,!clip_clear_.active);
            layout_desktop_control(add_app_button_,font_,kwindow_ui_scale_i32(284),kwindow_ui_scale_i32(launcher_footer_y_),
                kwindow_ui_scale_i32(104),kwindow_ui_scale_i32(32),"Clear all");
            SetObjectVisible(kbutton_root(add_app_button_.button),!clip_clear_.active && kclipboard_count());
        }
        matches_ = 0u;
        if(palette_!=Normal)matches_=find_.count;
        else if (show_windows_)
        {
            uint32_t count = kwindow_list_open(listed_windows_, kCatalogCapacity, 1u);
            for (uint32_t i = 0; i < count; ++i)
            {
                const kwindow_handle window = listed_windows_[i];
                if (window.idx != launcher_.idx && contains_text(kwindow_title(window), query_))
                    listed_windows_[matches_++] = window;
            }
        }
        else
        {
            for (uint32_t i = 0; i < catalog_count_; ++i)
                if (contains_text(catalog_[i].name, query_))
                    results_[matches_++] = i;
        }

        if (selected_ >= matches_)
            selected_ = matches_ ? matches_ - 1u : 0u;
        if (matches_<=kLauncherRows) first_result_=0;
        else if (first_result_>matches_-kLauncherRows) first_result_=matches_-kLauncherRows;
        if (selected_ < first_result_)
            first_result_ = selected_;
        if (selected_ >= first_result_ + kLauncherRows)
            first_result_ = selected_ + 1u - kLauncherRows;

        uint32_t length = 0u;
        append_text(query_label_, sizeof(query_label_), &length,
                    palette_==History || palette_==Chooser?"Filter: ":palette_==Search?"Find: ":
                    show_windows_ ? "Find a window: " : "Search apps: ");
        append_text(query_label_, sizeof(query_label_), &length, query_);
        if (!matches_ && !find_.running)
            append_text(query_label_, sizeof(query_label_), &length, "  (no matches)");
        query_label_[length] = 0;
        kgfx_text_set(launcher_query_label_, query_label_);
        sacx_theme t;
        ui_theme_get(0,&t);
        if (auto h=kgfx_obj_ref(launcher_heading_)) h->fill=ui_rgb(t.text);
        if (auto h=kgfx_obj_ref(launcher_query_label_)) h->fill=ui_rgb(t.muted);
        if(palette_!=Normal){
            const char *status=palette_==Chooser?"Open once":palette_==History?"Shift+Enter to paste":
                matches_ && find_.rows[selected_].kind==DesktopFind::File &&
                !handlers::executable(find_.rows[selected_].value)?"Ctrl+Enter   Open with...":
                find_.running?"Searching Desktop and Documents...":
                find_.limited?"Partial results. Refine search":
                matches_ && find_.rows[selected_].kind==DesktopFind::Calculation?"Enter to copy result":
                "Apps, settings, files and maths";
            kgfx_text_set(launcher_footer_,status);
            if(auto h=kgfx_obj_ref(launcher_footer_))h->fill=ui_rgb(t.muted);
        }else if (show_windows_) {
            length=0;
            if (matches_) {
                append_decimal(launcher_range_,64,&length,first_result_+1);
                append_text(launcher_range_,64,&length," - ");
                append_decimal(launcher_range_,64,&length,
                    matches_>first_result_+kLauncherRows ? first_result_+kLauncherRows : matches_);
                append_text(launcher_range_,64,&length," of ");
                append_decimal(launcher_range_,64,&length,matches_);
                append_text(launcher_range_,64,&length,"    /    Enter to switch");
            } else append_text(launcher_range_,64,&length,*query_ ? "Try a different title" : "No open windows");
            launcher_range_[length]=0;
            kgfx_text_set(launcher_footer_,launcher_range_);
            if (auto h=kgfx_obj_ref(launcher_footer_)) h->fill=ui_rgb(t.muted);
        }

        launcher_list_.colors(ui_rgb(t.track),ui_rgb(launcher_list_.scroll.dragging?t.accent:t.thumb));
        int row_width=launcher_list_.layout(kwindow_ui_scale_i32(12),
            kwindow_ui_scale_i32(61+(font_->h>24?font_->h:24)),kwindow_ui_scale_i32(376),
            kwindow_ui_scale_i32(38*kLauncherRows-2),matches_,kLauncherRows,first_result_);
        for (uint32_t i = 0; i <= kLauncherRows; ++i)
        {
            uint32_t result = launcher_list_.row_index(i);
            DesktopControl &row = launcher_rows_[i];
            if(auto box=kgfx_obj_ref(kbutton_root(row.button))){
                box->u.rect.w=row_width;
                box->u.rect.x=launcher_list_.row_x();
                box->u.rect.y=launcher_list_.row_y(i,kwindow_ui_scale_i32(38));
            }
            SetObjectVisible(kbutton_root(row.button), result < matches_);
            if (result >= matches_)
                continue;
            DesktopEntry *app=nullptr;
            const kimg *asset=nullptr;
            if(palette_==Normal && !show_windows_)app=&catalog_[results_[result]];
            if(palette_==Normal && show_windows_){
                auto owner=listed_windows_[result];
                for(unsigned depth=0;depth<kCatalogCapacity;++depth){
                    auto parent=kwindow_modal_parent(owner);
                    if(parent.idx<0)break;
                    owner=parent;
                }
                const auto key=kwindow_app_key(owner);
                for(unsigned j=0;key && j<catalog_count_;++j){
                    if(catalog_[j].key==key){app=&catalog_[j];break;}
                }
                if(!app)asset=generic_window_icon(true);
            }
            if(palette_==Search){
                const auto &hit=find_.rows[result];
                if(hit.kind==DesktopFind::Page)asset=ui_icon_asset(UiIcon::ic_settings);
                if(hit.kind==DesktopFind::File)asset=ui_icon_asset(UiIcon::ic_file16);
                if(hit.kind==DesktopFind::Directory)asset=ui_icon_asset(UiIcon::ic_folder16);
                if(hit.kind==DesktopFind::App && hit.id<catalog_count_)app=&catalog_[hit.id];
            }
            if(app)LoadDockIcon(*app);
            const bool has_icon=asset || (app && app->dock_icon.px);
            const char *name=palette_!=Normal?find_.rows[result].title:
                show_windows_ ? kwindow_title(listed_windows_[result]) : catalog_[results_[result]].name;
            uint32_t n=0;
            if(palette_==Search)
                append_text(launcher_labels_[i],128,&n,DesktopFind::prefix(find_.rows[result].kind,has_icon));
            if (show_windows_ && kwindow_minimized(listed_windows_[result]))
                append_text(launcher_labels_[i],128,&n,"Minimised   /   ");
            if (show_windows_ && kwindow_topmost(listed_windows_[result]))
                append_text(launcher_labels_[i],128,&n,"On top   /   ");
            append_text(launcher_labels_[i],128,&n,name && *name ? name : "Untitled");
            launcher_labels_[i][n]=0;
            if (auto label=kgfx_obj_ref(row.text)) {
                label->u.text.align=KTEXT_ALIGN_LEFT;
                label->u.text.x=kwindow_ui_scale_i32(12);
                label->fill=ui_rgb(t.text);
                uint32_t width=row_width-kwindow_ui_scale_u32(24);
                if(has_icon){
                    int reserved=kwindow_ui_scale_i32(32)+kwindow_ui_scale_i32(6);
                    if(width>(uint32_t)reserved)width-=reserved;
                }
                if (ktext_measure_line_px(font_,launcher_labels_[i],label->u.text.scale,0)>width) {
                    uint32_t dots=ktext_measure_line_px(font_,"...",label->u.text.scale,0);
                    while (n && (n>124 || ktext_measure_line_px(font_,launcher_labels_[i],label->u.text.scale,0)+dots>width)) {
                        do { --n; } while (n && ((uint8_t)launcher_labels_[i][n]&0xc0)==0x80);
                        launcher_labels_[i][n]=0;
                    }
                    append_text(launcher_labels_[i],128,&n,"...");
                    launcher_labels_[i][n]=0;
                }
            }
            kgfx_text_set(row.text,launcher_labels_[i]);
            PlaceAppIcon(row,app,asset);
            auto style=PopupStyle(result==selected_);
            kbutton_set_style(row.button,&style);
        }
    }

    void DesktopShell::ActivateResult(uint32_t result)
    {
        if (result >= matches_)
            return;
        kwindow_set_visible(launcher_, 0u);
        if(palette_!=Normal){OpenFound(result);return;}
        if (show_windows_)
        {
            kwindow_raise(listed_windows_[result]);
            return;
        }
        LaunchEntry(catalog_[results_[result]]);
    }

    void DesktopShell::LaunchEntry(DesktopEntry &entry)
    {
        switch (entry.app)
        {
        case DesktopApp::Terminal: terminal_activate(); break;
        case DesktopApp::Files: file_explorer_activate(); break;
        case DesktopApp::Notes: text_editor_activate(); break;
        case DesktopApp::Tasks: task_manager_activate(); break;
        case DesktopApp::Settings: OpenSettings(); break;
        case DesktopApp::Package:
            if (entry.task)
            {
                sacx_task_status status = {};
                if (sacx_runtime_task_status(entry.task, &status) == 0 &&
                    (status.state == SACX_TASK_READY || status.state == SACX_TASK_SLEEPING))
                {
                    sacx_runtime_task_focus(entry.task);
                    break;
                }
                sacx_runtime_task_release(entry.task);
            }
            if (sacx_runtime_launch(entry.path, entry.name, nullptr, &entry.task) != 0)
            {
                entry.task = 0u;
                alerts.post(entry.key,entry.name,"Launch failed - retry",AlertLog::Retry,0,entry.path);
            }
            break;
        }
    }

    void DesktopShell::ShowDesktopNumber(const char *prefix,bool number)
    {
        desktop_seen_=kwindow_desktop_current();
        switcher_.resume_until=0;
        dock_poll_=0;
        kgfx_gpu_force_composition_frame();
        const auto fb=kgfx_info();
        if(!fb || !font_)return;
        sacx_theme t;
        ui_theme_get(0,&t);
        int w=kwindow_ui_scale_i32(288),h=kwindow_ui_scale_i32(48);
        if(desktop_hud_.idx<0){
            desktop_hud_=kgfx_obj_add_rect(0,0,w,h,1000006,ui_rgb(t.background),0);
            if(desktop_hud_.idx<0)return;
        }
        if(desktop_label_.idx<0){
            desktop_label_=kgfx_obj_add_text(font_,"",w/2,kwindow_ui_scale_i32(14),1,
                ui_rgb(t.text),255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_CENTER,1);
            if(desktop_label_.idx<0)return;
            kgfx_obj_set_parent(desktop_label_,desktop_hud_);
        }
        uint32_t n=0;
        append_text(desktop_text_,sizeof desktop_text_,&n,prefix);
        if(number){
            append_decimal(desktop_text_,sizeof desktop_text_,&n,desktop_seen_+1);
            append_text(desktop_text_,sizeof desktop_text_,&n," / ");
            append_decimal(desktop_text_,sizeof desktop_text_,&n,kwindow_desktop_count());
            if(view_.names[desktop_seen_][0]){
                append_text(desktop_text_,sizeof desktop_text_,&n,"   ");
                append_text(desktop_text_,sizeof desktop_text_,&n,view_.names[desktop_seen_]);
            }
        }
        desktop_text_[n]=0;
        kgfx_text_set(desktop_label_,desktop_text_);
        if(auto label=kgfx_obj_ref(desktop_label_))label->fill=ui_rgb(t.text);
        if(auto o=kgfx_obj_ref(desktop_hud_)){
            o->u.rect.x=((int)fb->width-w)/2;
            o->u.rect.y=kwindow_ui_scale_i32(16)+(appearance_.edge==1?BarThickness():0);
            o->u.rect.radius=ui_visuals.control_radius;
            o->fill=ui_rgb(t.background);
            o->outline=ui_rgb(t.accent);
            o->outline_width=2;
            o->outline_alpha=255;
            o->visible=1;
            desktop_until_=dihos_time_monotonic_ms()+1100;
        }
    }

    bool DesktopShell::DesktopShortcut()
    {
        const uint8_t keys[]={KEY_D,KEY_T,KEY_F4,KEY_LEFT,KEY_RIGHT,
            KEY_1,KEY_2,KEY_3,KEY_4,KEY_5,KEY_6,KEY_7,KEY_8};
        for(auto key:keys){
            if(!kinput_key_pressed(key))continue;
            kinput_consume_key(key);
            if(kwindow_has_active_modal(launcher_))return true;
            HidePopups();
            unsigned current=kwindow_desktop_current(),count=kwindow_desktop_count();
            const char *message="Desktop ";
            if(key==KEY_T){
                int pinned=kwindow_toggle_topmost(kwindow_front_window());
                message=pinned<0?"No window   ":pinned?"Always on top   ":"Unpinned   ";
            }else if(key==KEY_D){
                if(kwindow_desktop_create())message="Limit reached   ";
            }else if(key==KEY_F4){
                if(count==1)message="Last desktop   ";
                else CloseDesktop();
            }else{
                unsigned target=key==KEY_LEFT?(current+count-1)%count:
                    key==KEY_RIGHT?(current+1)%count:key-KEY_1;
                if(target>=count)message="Unavailable   ";
                else if(kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)){
                    if(kwindow_desktop_move(kwindow_front_window(),target))message="No window   ";
                    else if(target!=current)message="Moved to desktop ";
                }else kwindow_desktop_select(target);
            }
            ShowDesktopNumber(message);
            return true;
        }
        return false;
    }

    void DesktopShell::HandleLauncherInput()
    {
        if (!initialized_)
            return;
        const bool modified=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)||
            kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL)||
            kinput_key_down(KEY_LALT)||kinput_key_down(KEY_RALT)||
            kinput_key_down(KEY_LGUI)||kinput_key_down(KEY_RGUI);
        auto level=brightness_;
        if(level.step(kinput_key_pressed(KEY_F5),kinput_key_pressed(KEY_F6),modified)){
            kinput_consume_key(KEY_F5);
            kinput_consume_key(KEY_F6);
            const auto fb=kgfx_info();
            if(!fb)return;
            if(level.percent<100 && !kgfx_obj_ref(dimmer_))
                dimmer_=kgfx_obj_add_rect(0,0,fb->width,fb->height,1000005,rgb(0,0,0),0);
            if(auto shade=kgfx_obj_ref(dimmer_)){
                shade->u.rect.w=fb->width;
                shade->u.rect.h=fb->height;
                shade->alpha=level.alpha();
                shade->visible=level.percent<100;
            }else if(level.percent<100){
                Status("Brightness unavailable");
                return;
            }
            brightness_=level;
            char label[32];
            uint32_t n=0;
            append_text(label,sizeof label,&n,"Brightness   ");
            append_decimal(label,sizeof label,&n,level.percent);
            append_text(label,sizeof label,&n,"%");
            label[n]=0;
            Status(label);
        }
        if(SwitchInput()){
            if(desk_.ready)SetObjectVisible(desk_.preview,0);
            return;
        }
        // A bare system key opens the launcher on release. Holding it for a
        // shortcut should never open the launcher or swallow the arrow key.
        bool gui=kinput_key_down(KEY_LGUI)||kinput_key_down(KEY_RGUI);
        if(kinput_key_pressed(KEY_LGUI)||kinput_key_pressed(KEY_RGUI))pending_gui=true;
        if(gui){
            for(unsigned key=4; key<224; ++key)if(kinput_key_pressed(key))pending_gui=false;
            if(kinput_key_pressed(KEY_X)){
                kinput_consume_key(KEY_X);
                if(!kwindow_has_active_modal(launcher_) && desk_.ready && !desk_.tracking){
                    HidePopups();
                    session::power_menu();
                }
                return;
            }
            if(kinput_key_pressed(KEY_N)){
                kinput_consume_key(KEY_N);
                if(!kwindow_has_active_modal(launcher_))OpenStatus(true);
                return;
            }
            if(kinput_key_pressed(KEY_SPACE) || kinput_key_pressed(KEY_V)){
                bool history=kinput_key_pressed(KEY_V);
                kinput_consume_key(history?KEY_V:KEY_SPACE);
                ToggleLauncher(false,history?History:Search);
                return;
            }
            if((kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL)) && DesktopShortcut())return;
            if(kinput_key_pressed(KEY_E)){
                kinput_consume_key(KEY_E);
                if(!kwindow_has_active_modal(launcher_)){
                    HidePopups();
                    if(file_explorer_open_desktop("0:/Desktop",1))file_explorer_activate();
                }
                return;
            }
            if(kinput_key_pressed(KEY_D)){
                kinput_consume_key(KEY_D);
                if(!kwindow_has_active_modal(launcher_)){
                    HidePopups();
                    kwindow_toggle_desktop();
                }
                return;
            }
            const uint8_t arrows[]={KEY_LEFT,KEY_RIGHT,KEY_UP,KEY_DOWN};
            const unsigned zones[]={KWIN_LEFT,KWIN_RIGHT,KWIN_MAXIMIZE,KWIN_RESTORE_OR_MINIMIZE};
            for(unsigned i=0;i<4;++i)if(kinput_key_pressed(arrows[i])){
                kinput_consume_key(arrows[i]);
                HidePopups();
                kwindow_snap(kwindow_front_window(),zones[i]);
                return;
            }
        }
        if (PopupInput()) return;
        bool notices=kwindow_focused(notifications_);
        bool launcher=kwindow_focused(launcher_);
        if(notices || (launcher && palette_!=Chooser)){
            auto &prompt=notices?alert_clear_:clip_clear_;
            if(kmouse_buttons() && prompt.active)return;
            if(prompt.active){
                auto before=prompt.dialog.focus;
                auto choice=prompt.dialog.poll();
                if(choice!=KuiDialog::None)ClearHistory(!notices,choice==KuiDialog::Primary);
                else if(before!=prompt.dialog.focus){
                    if(notices)RefreshAlerts();else RefreshLauncher();
                }
                return;
            }
            bool tab=kinput_key_pressed(KEY_TAB);
            if(!kmouse_buttons() && (tab || kinput_key_pressed(KEY_LEFT) || kinput_key_pressed(KEY_RIGHT))){
                bool back=tab?(kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)):kinput_key_pressed(KEY_LEFT);
                kinput_consume_key(tab?KEY_TAB:back?KEY_LEFT:KEY_RIGHT);
                ChangeTab(notices?alert_tabs_.next(back):launcher_tabs_.next(back));
                return;
            }
        }
        if(desk_.ready){
            if(!gui && DeskKeys())return;
            DeskInput();
        }
        if(kwindow_visible(desk_.menu))return;
        const bool alt = kinput_key_down(KEY_LALT) || kinput_key_down(KEY_RALT);
        const bool ctrl = kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL);
        if (alt && ctrl && kinput_key_pressed(KEY_M))
        {
            kwindow_handle front;
            if (kwindow_list_open(&front, 1u, 0u) == 1u && front.idx != launcher_.idx)
                kwindow_minimize(front);
            kinput_consume_key(KEY_M);
            return;
        }
        if ((kinput_key_down(KEY_LGUI) || kinput_key_down(KEY_RGUI)) && kinput_key_pressed(KEY_I)) {
            kinput_consume_key(KEY_I);
            if (!kwindow_has_active_modal(launcher_)) {
                HidePopups();
                OpenSettings();
            }
            return;
        }
        if ((!gui && pending_gui && (kinput_key_released(KEY_LGUI)||kinput_key_released(KEY_RGUI))) ||
            kinput_key_pressed(KEY_APPLICATION))
        {
            pending_gui=false;
            kinput_consume_key(KEY_APPLICATION);
            ToggleLauncher();
            return;
        }
        if(kwindow_focused(settings_) && choice_.count && ChoiceKeys())return;
        if(alt && !ctrl && kwindow_focused(settings_) &&
           (kinput_key_pressed(KEY_LEFT) || kinput_key_pressed(KEY_RIGHT))){
            bool forward=kinput_key_pressed(KEY_RIGHT);
            kinput_consume_key(forward?KEY_RIGHT:KEY_LEFT);
            if(!slider_drag_ && history_.can_move(forward)){
                if(FieldsChanged())PreviewFields();
                if(!FieldsChanged())ShowPage(page_,forward?1:-1);
            }
            return;
        }
        if (!confirm_deadline_ && kwindow_focused(settings_) && kinput_key_pressed(KEY_ESCAPE) && FieldsChanged())
        {
            kinput_consume_key(KEY_ESCAPE);
            field_error_=nullptr;
            LayoutSettings(true);
            return;
        }
        if (confirm_deadline_ && kinput_key_pressed(KEY_ESCAPE))
        {
            kinput_consume_key(KEY_ESCAPE);
            ConfirmLayout(false);
            return;
        }
        if (kinput_key_pressed(KEY_ESCAPE))
        {
            if (kwindow_focused(quick_))
            {
                kinput_consume_key(KEY_ESCAPE);
                kwindow_set_visible(quick_, 0u);
                return;
            }
            if (kwindow_focused(notifications_))
            {
                kinput_consume_key(KEY_ESCAPE);
                kwindow_set_visible(notifications_, 0u);
                return;
            }
        }
        if(kwindow_focused(notifications_)){
            const uint8_t keys[]={KEY_UP,KEY_DOWN,KEY_PAGEUP,KEY_PAGEDOWN,KEY_ENTER,KEY_DELETE,KEY_SPACE};
            for(auto key:keys)if(kinput_key_pressed(key)){
                kinput_consume_key(key);
                if(alert_revision_!=alerts.revision){RefreshAlerts();return;}
                if(!alert_view_.count && !(ctrl && key==KEY_DELETE))return;
                if(key==KEY_SPACE){AlertClick(mark_[alert_row_].button);return;}
                if(key==KEY_ENTER || key==KEY_DELETE){
                    AlertClick(key==KEY_ENTER?notice_rows_[alert_row_].button:
                        ctrl?clear_alerts_.button:dismiss_[alert_row_].button);
                    return;
                }
                unsigned index=alert_page_*kNoticeCount+alert_row_;
                unsigned step=(key==KEY_PAGEUP || key==KEY_PAGEDOWN)?kNoticeCount:1;
                if(key==KEY_UP || key==KEY_PAGEUP)index=index>=step?index-step:0;
                else index=index+step<alert_view_.count?index+step:alert_view_.count-1;
                alert_page_=index/kNoticeCount;
                alert_row_=index%kNoticeCount;
                RefreshAlerts();
                return;
            }
            return;
        }
        if (!kwindow_focused(launcher_))
        {
            HandlePanelNavigation();
            return;
        }
        if (kinput_key_pressed(KEY_ESCAPE))
        {
            kinput_consume_key(KEY_ESCAPE);
            kwindow_set_visible(launcher_, 0u);
            return;
        }
        if(palette_==Chooser && ctrl && kinput_key_pressed(KEY_D)){
            kinput_consume_key(KEY_D);
            if(handlers::allowed(handlers::extension(choice_path_))){
                remember_choice_=!remember_choice_;StartFind();RefreshLauncher();
            }
            return;
        }
        if(palette_==History && kinput_key_pressed(KEY_DELETE)){
            kinput_consume_key(KEY_DELETE);
            if(ctrl && kclipboard_count())clip_clear_.begin(kclipboard_revision());
            else if(selected_<matches_ && find_.revision==kclipboard_revision())
                kclipboard_remove(find_.rows[selected_].id);
            StartFind();RefreshLauncher();return;
        }
        if (kinput_key_pressed(KEY_ENTER) || kinput_key_pressed(KEY_KP_ENTER))
        {
            kinput_consume_key(KEY_ENTER);
            kinput_consume_key(KEY_KP_ENTER);
            ActivateResult(selected_);
            return;
        }
        auto root=kgfx_obj_ref(kwindow_root(launcher_));
        if(root){
            bool was_dragging=launcher_list_.scroll.dragging;
            bool changed=launcher_list_.update(launcher_,root->u.rect.x,root->u.rect.y,1,ui_frame_ms,
                                               ui_visuals.motion_ms && appearance_.prefs.smooth(),
                                               kwindow_ui_scale_i32(38),appearance_.prefs.percent(1));
            if(first_result_!=launcher_list_.scroll.first || was_dragging!=!!launcher_list_.scroll.dragging){
                if(first_result_!=launcher_list_.scroll.first)selected_=first_result_=launcher_list_.scroll.first;
                RefreshLauncher();
            }else if(changed)move_list_rows(launcher_rows_,launcher_list_,kwindow_ui_scale_i32(38));
        }
        if(kinput_key_pressed(KEY_UP) || kinput_key_pressed(KEY_DOWN) ||
           kinput_key_pressed(KEY_PAGEDOWN) || kinput_key_pressed(KEY_PAGEUP))launcher_list_.stop();
        if (matches_ && (kinput_key_pressed(KEY_PAGEDOWN) || kinput_key_pressed(KEY_PAGEUP))) {
            bool next=kinput_key_pressed(KEY_PAGEDOWN);
            kinput_consume_key(next ? KEY_PAGEDOWN : KEY_PAGEUP);
            selected_=next ? (selected_+kLauncherRows<matches_ ? selected_+kLauncherRows : matches_-1) :
                       (selected_>kLauncherRows ? selected_-kLauncherRows : 0);
            RefreshLauncher();
            return;
        }
        if (kinput_key_pressed(KEY_UP))
        {
            kinput_consume_key(KEY_UP);
            if(selected_)--selected_;
            RefreshLauncher();
            return;
        }
        if (kinput_key_pressed(KEY_DOWN))
        {
            kinput_consume_key(KEY_DOWN);
            if(selected_+1u<matches_)++selected_;
            RefreshLauncher();
            return;
        }

        if(ctrl && !alt){
            if(kinput_key_pressed(KEY_V)){
                auto p=kclipboard_entry(0);
                unsigned n=strlen(query_);
                while(p && *p && n+1<sizeof query_){
                    unsigned char c=*p++;
                    if(c>=' ' && c<='~')query_[n++]=c;
                    else if(c=='\n' || c=='\t')query_[n++]=' ';
                }
                query_[n]=0;
                launcher_list_.stop();
                selected_=first_result_=0;
                if(palette_!=Normal)StartFind();
                RefreshLauncher();
            }
            for(uint8_t key=KEY_A;key<=KEY_SLASH;++key)
                if(kinput_key_pressed(key))kinput_consume_key(key);
        }
        if(ctrl || alt)
            return;
        uint32_t length = (uint32_t)strlen(query_);
        uint32_t previous_length = length;
        bool erased=kinput_key_pressed(KEY_BACKSPACE);
        if(erased){kinput_consume_key(KEY_BACKSPACE);if(length)query_[--length]=0;}
        bool shift=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT);
        for (uint8_t key = KEY_A; key <= KEY_SLASH; ++key)
        {
            if (!kinput_key_pressed(key))
                continue;
            char value = kinput_key_ascii(key, shift);
            if(value<' ' || value>'~')continue;
            kinput_consume_key(key);
            if (length+1<sizeof query_)
                query_[length++] = value;
        }
        query_[length] = 0;
        if (length != previous_length || erased)
        {
            launcher_list_.stop();
            first_result_ = selected_ = 0u;
            if(palette_!=Normal)StartFind();
            RefreshLauncher();
        }
    }

    void DesktopShell::LauncherClick(kbutton_handle button, void *user)
    {
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (button.idx == shell.launcher_button_.button.idx || button.idx == shell.windows_button_.button.idx)
        {
            shell.ToggleLauncher(button.idx == shell.windows_button_.button.idx);
            return;
        }
        if (button.idx == shell.add_app_button_.button.idx)
        {
            if(shell.palette_==History){
                if(kclipboard_count())shell.clip_clear_.begin(kclipboard_revision());
                shell.RefreshLauncher();return;
            }
            if(shell.palette_==Chooser){
                shell.remember_choice_=!shell.remember_choice_;
                shell.StartFind();shell.RefreshLauncher();
                return;
            }
            if(file_picker_begin(PICK_OPEN,shell.launcher_,PICK_PACKAGE,"/","",AddPackagePicked,&shell))
                shell.Status("File picker unavailable");
            return;
        }
        if(shell.clip_clear_.active){
            shell.ClearHistory(true,button.idx==shell.clip_clear_.accept.button.idx);
            return;
        }
        int tab=shell.launcher_tabs_.index(button);
        if(tab>=0){shell.ChangeTab(tab);return;}
        for (uint32_t i = 0; i <= kLauncherRows; ++i)
            if (shell.launcher_rows_[i].button.idx == button.idx)
                shell.ActivateResult(shell.launcher_list_.row_index(i));
    }

    kwindow_handle DesktopShell::OpenPanel(const char *title, uint32_t height)
    {
        const kfb *fb = kgfx_info();
        if (!fb || !font_)
            return {-1, 0};
        const uint32_t width = kwindow_ui_scale_u32(400);
        const uint32_t scaled_height = kwindow_ui_scale_u32(height);
        const uint32_t inset = kwindow_ui_scale_u32(12);
        const uint32_t bar = kwindow_ui_scale_u32(58);
        if (width + 2u * inset > fb->width || scaled_height + bar + 2u * inset > fb->height)
            return {-1, 0};

        kwindow_style style = kwindow_style_default();
        style.body_fill = rgb(24, 28, 36);
        style.body_outline = rgb(78, 89, 108);
        style.titlebar_fill = rgb(33, 38, 49);
        style.theme_app = ui_theme_key(title);
        kwindow_handle panel = kwindow_create(12, 12, 400, height, 220, font_, title, &style);
        kwindow_make_popup(panel);
        auto heading=kgfx_obj_add_text(font_,title,kwindow_ui_scale_i32(14),kwindow_ui_scale_i32(15),2,
            white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_LEFT,1);
        kgfx_obj_set_parent(heading,kwindow_root(panel));
        kgfx_obj_set_clip_to_parent(heading,1);
        PlacePanel(panel, false);
        return panel;
    }

    DesktopControl DesktopShell::PanelRow(kwindow_handle window, int32_t y,
                                         const char *label, kbutton_on_click_fn action,UiIcon icon)
    {
        DesktopControl row = desktop_control(kwindow_root(window), font_, PopupStyle(), action, this);
        layout_desktop_control(row, font_, kwindow_ui_scale_i32(12), kwindow_ui_scale_i32(y),
            kwindow_ui_scale_u32(376), kwindow_ui_scale_u32(icon==UiIcon::none?32:36), label);
        if(icon!=UiIcon::none)place_ui_icon(row.art,icon,kbutton_root(row.button),row.text,IconLayout::Leading);
        return row;
    }

    void DesktopShell::EnsureCatalog()
    {
        if (catalog_count_)
            return;
        for(unsigned i=0;i<2;++i)
            if(read_rules(i) && staged.sequence>defaults.sequence)defaults=staged;
        AddApp(DesktopApp::Terminal, "Terminal", "");
        AddApp(DesktopApp::Files, "Files", "");
        AddApp(DesktopApp::Notes, "Notes", "");
        AddApp(DesktopApp::Tasks, "Task Manager", "");
        AddApp(DesktopApp::Settings, "Settings", "");
        LoadAddedApps();
    }

    ui_theme_rule *DesktopShell::ThemeRule(bool create)
    {
        const DesktopEntry &entry = catalog_[theme_index_];
        const uint32_t key = ui_theme_key(entry.path[0] ? entry.path : entry.name);
        ui_theme_rule *available = nullptr;
        for (auto &rule : appearance_.rules)
        {
            if (rule.app == key)
                return &rule;
            if (!rule.app || (!rule.accent && !rule.enforce && !appearance_.custom.colors[1+(&rule-appearance_.rules)].mask))
                available = &rule;
        }
        if (!create || !available)
            return nullptr;
        appearance_.custom.colors[1+(available-appearance_.rules)] = {};
        *available = {};
        available->app = key;
        return available;
    }

    void DesktopShell::OpenStatus(bool notifications)
    {
        kwindow_handle &panel = notifications ? notifications_ : quick_;
        bool close=kwindow_visible(panel);
        HidePopups();
        if (close) return;
        if (panel.idx < 0)
        {
            panel = OpenPanel(notifications ? "Notifications" : "Quick Settings", notifications ? 360 : 274);
            if (panel.idx < 0)
                return;
            if (notifications)
            {
                alert_tabs_.create(kwindow_root(panel),font_,PopupStyle(),StatusClick,this);
                alert_clear_.create(kwindow_root(panel),font_,PopupStyle(),StatusClick,this);
                for(unsigned i=0;i<kNoticeCount;++i){
                    notice_rows_[i]=PanelRow(panel,52+42*i,"",StatusClick);
                    mark_[i]=PanelRow(panel,52+42*i,"",StatusClick);
                    dismiss_[i]=PanelRow(panel,52+42*i,"x",StatusClick);
                }
                newer_=PanelRow(panel,270,"Newer",StatusClick);
                older_=PanelRow(panel,270,"Older",StatusClick);
                read_all_=PanelRow(panel,270,"Mark all read",StatusClick);
                clear_alerts_=PanelRow(panel,270,"Clear all",StatusClick);
            }
            else
            {
                fps_button_ = PanelRow(panel, 54, "Performance overlay", StatusClick,UiIcon::ic_performance);
                quick_network_ = PanelRow(panel, 96, "Network status", StatusClick,UiIcon::ic_network);
                quick_mouse_ = PanelRow(panel, 138, "Mouse & scrolling", StatusClick,UiIcon::ic_mouse);
                settings_button_ = PanelRow(panel, 180, "Open Settings", StatusClick,UiIcon::ic_settings);
                session_button_ = PanelRow(panel, 222, "Profiles & power   Win+X", StatusClick,UiIcon::ic_power);
            }
        }
        if(notifications){alert_clear_.active=false;alert_tabs_.selected=alert_page_=alert_row_=0;RefreshAlerts();}
        else
            kgfx_text_set(fps_button_.text, FpsVisible() ? "Hide performance overlay" : "Show performance overlay");
        PlacePanel(panel, false);
        kwindow_set_visible(panel, 1u);
        kwindow_raise(panel);
    }


    void DesktopShell::ApplyAppearance()
    {
        kmouse_set_sensitivity_pct(appearance_.prefs.speed ? appearance_.prefs.speed : 100);
        kmouse_set_reverse_scroll(appearance_.prefs.reverse);
        clock_minute_=~(uint64_t)0;
        UpdateClock();
        const auto old_effects=ui_visuals;
        ui_visuals=ui_effects_resolve(appearance_.effects);
        if(appearance_.contrast){ui_visuals.opacity=100;ui_visuals.blur=0;}
        ui_visuals.window_radius=kwindow_ui_scale_u32(ui_visuals.window_radius);
        ui_visuals.control_radius=kwindow_ui_scale_u32(ui_visuals.control_radius);
        ui_visuals.shadow=kwindow_ui_scale_u32(ui_visuals.shadow);
        if(old_effects.blur!=ui_visuals.blur || old_effects.opacity!=ui_visuals.opacity){
            kwindow_sync_popup_effects();
            kgfx_gpu_force_composition_frame();
        }
        ui_theme_publish_custom(appearance_.accent, appearance_.contrast, appearance_.rules, &appearance_.custom);
        sacx_theme theme;
        ui_theme_get(0,&theme);
        RefreshWallpaper();
        if(desk_.ready && !desk_.tracking)DrawDesk();
        if(old_effects.window_radius!=ui_visuals.window_radius ||
           old_effects.control_radius!=ui_visuals.control_radius || old_effects.shadow!=ui_visuals.shadow)
            kgfx_gpu_force_composition_frame();
        active_style_.outline = ui_rgb(theme.accent);
        active_style_.fill = rgb((uint8_t)(active_style_.outline.r / 3u),
                                 (uint8_t)(active_style_.outline.g / 3u),
                                 (uint8_t)(active_style_.outline.b / 3u));
        active_style_.hover_fill = rgb((uint8_t)(active_style_.outline.r / 2u),
                                       (uint8_t)(active_style_.outline.g / 2u),
                                       (uint8_t)(active_style_.outline.b / 2u));
        active_style_.pressed_fill = active_style_.hover_fill;
        auto popup_style=PopupStyle();
        auto restyle=[&](DesktopControl &c){ kbutton_set_style(c.button,&popup_style); };
        restyle(launcher_button_);restyle(windows_button_);restyle(clock_button_);
        restyle(quick_button_);restyle(notifications_button_);
        if(launcher_.idx>=0)restyle(add_app_button_);
        if(quick_.idx>=0){
            restyle(fps_button_);restyle(quick_network_);restyle(quick_mouse_);restyle(settings_button_);
            restyle(session_button_);
        }
        if(notifications_.idx>=0)RefreshAlerts();
        if(calendar_.idx>=0){
            restyle(month_back_);restyle(month_next_);restyle(today_);restyle(date_settings_);
        }
        if(picker_.idx>=0)for(auto &choice:snap_choices_)restyle(choice);
        if (kgfx_obj *bar = kgfx_obj_ref(taskbar_))
        {
            bar->fill = ui_rgb(theme.background);
            bar->alpha=(uint8_t)(ui_visuals.opacity*255/100);
            bar->u.rect.blur=ui_visuals.blur && bar->alpha<255;
            bar->outline = ui_rgb(appearance_.contrast ? theme.accent : theme.border);
        }
        dock_poll_ = 0;
        if (kwindow_visible(launcher_))
            RefreshLauncher();
        if (kwindow_visible(settings_)) LayoutSettings(false);
        auto tint_label=[&](DesktopControl &c) {
            if (auto o=kgfx_obj_ref(c.text)) o->fill=ui_rgb(theme.text);
        };
        tint_label(launcher_button_);
        tint_label(windows_button_);
        tint_label(clock_button_);
        tint_label(quick_button_);
        tint_label(notifications_button_);
        for (auto &slot:dock_) tint_label(slot.control);
    }

    bool DesktopShell::ReadAppearance(const char *path, DesktopAppearance &out)
    {
        KFile file;
        if (kfile_open(&file, path, KFILE_READ) != 0)
            return false;
        DesktopAppearance saved = {};
        uint32_t size = 0u;
        const uint64_t file_size = kfile_size(&file);
        const uint32_t old_size = offsetof(DesktopAppearance, wallpaper) + sizeof(saved.wallpaper);
        const int rc = kfile_read(&file, &saved, sizeof(saved), &size);
        kfile_close(&file);
        if (rc != 0 || size != file_size)
            return false;
        if ((saved.version == 3u && size == old_size) ||
            (saved.version == 4u && size == offsetof(DesktopAppearance, dock_mode)) ||
            (saved.version == 5u && size == offsetof(DesktopAppearance, custom)) ||
            (saved.version == 6u && size == offsetof(DesktopAppearance, prefs)) ||
            (saved.version == 7u && size == offsetof(DesktopAppearance, effects))) {
            saved.version = 10u;
            saved.effects=ui_effects_default();
        }
        else if ((saved.version == 8u || saved.version == 9u) && size == sizeof(saved)) {
            if(!ui_effects_upgrade(&saved.effects))return false;
            saved.version=10u;
        }
        else if (saved.version<10u || saved.version>14u || size != sizeof(saved))
            return false;
        if((saved.version==10 && saved.options) || !desktop_options_valid(saved.options))return false;
        // Pre-effects records already received current defaults above.
        if(!ui_effects_migrate(&saved.effects,size<sizeof(saved)?12:saved.version))return false;
        if(saved.version<13 && saved.accent>=4u)return false;
        if(saved.version<14 && saved.prefs.scroll)return false;
        saved.version=14;
        if (!valid_preferences(saved.prefs))
            return false;
        if (!valid_personalisation(saved.custom))
            return false;
        if (saved.dock_mode >= 3 || saved.ungroup > 1 || saved.alignment >= 3)
            return false;
        for (const auto &rule : saved.rules)
            if (rule.accent > 4u || rule.enforce > 1u || rule.reserved[0] || rule.reserved[1])
                return false;
        if (
            saved.accent > UI_DEFAULT_ACCENT || saved.contrast >= 2u || saved.edge >= 4u || saved.bar_size >= 3u ||
            saved.wallpaper_fit >= 3u || saved.wallpaper[sizeof(saved.wallpaper) - 1u] != 0 ||
            (saved.wallpaper[0] && (saved.wallpaper[0] != '0' || saved.wallpaper[1] != ':' ||
                                   saved.wallpaper[2] != '/')))
            return false;
        out = saved;
        return true;
    }

    bool DesktopShell::WriteAppearance(const char *path, const DesktopAppearance &appearance)
    {
        KFile file;
        if (kfile_open(&file, path, KFILE_WRITE | KFILE_CREATE | KFILE_TRUNC) != 0)
            return false;
        uint32_t written = 0;
        int rc = kfile_write(&file, &appearance, sizeof(appearance), &written);
        kfile_close(&file);
        return rc == 0 && written == sizeof(appearance);
    }

    void DesktopShell::LoadAppearance()
    {
        if (!ReadAppearance(desktop_profile_path("0:/OS/System/desktop.cfg"), appearance_))
            ReadAppearance(desktop_profile_path("0:/OS/System/desktop.prev"), appearance_);
    }

    void DesktopShell::SaveAppearance()
    {
        const char *current = desktop_profile_path("0:/OS/System/desktop.cfg");
        const char *backup = desktop_profile_path("0:/OS/System/desktop.prev");
        const char *pending = desktop_profile_path("0:/OS/System/desktop.next");
        bool saved = WriteAppearance(pending, confirm_deadline_ ? previous_appearance_ : appearance_);
        if (saved)
        {
            DesktopAppearance previous = {};
            if (ReadAppearance(current, previous))
            {
                kfile_unlink(backup);
                saved = kfile_rename(current, backup) == 0;
            }
            else
                kfile_unlink(current);
            if (saved)
                saved = kfile_rename(pending, current) == 0;
        }
        kgfx_text_set(feedback_, saved ? "Desktop settings saved" : "Could not save desktop settings");
    }

    void DesktopShell::SettingsClick(kbutton_handle button, void *user)
    {
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (button.idx!=shell.revert_button_.button.idx && button.idx!=shell.preview_.button.idx &&
            button.idx!=shell.mouse_reset_.button.idx && shell.FieldsChanged())
        {
            shell.PreviewFields();
            if (shell.FieldsChanged() || button.idx==shell.save_button_.button.idx ||
                button.idx==shell.keep_button_.button.idx) return;
        }
        if((shell.page_==5 || shell.page_==9 || shell.page_==10) && shell.DockChoice(button))return;
        if(button.idx==shell.startup_button_.button.idx){
            shell.ToggleStartup(startup_id(shell.catalog_[shell.theme_index_]));
            shell.UpdateSettings();
            return;
        }
        if(button.idx==shell.spacing_.button.idx || button.idx==shell.direction_.button.idx){
            shell.DeskLayoutChange(button.idx==shell.spacing_.button.idx);
            shell.LayoutSettings(false);
            return;
        }
        if (button.idx==shell.app_styles_.button.idx) { shell.ShowPage(6); return; }
        if(button.idx==shell.forward_.button.idx){shell.ShowPage(shell.page_,1);return;}
        if (button.idx==shell.back_.button.idx) {
            if(shell.history_.can_move(false)){shell.ShowPage(shell.page_,-1);return;}
            shell.ShowPage(shell.page_==6 ? shell.pick_page_ : shell.page_==10 ? 6 : shell.app_scope_ ? 10 : 0);
            return;
        }
        if (shell.page_==home_page && !shell.HomeResults()) {
            for (unsigned i=0;i<6;++i)
                if (button.idx==shell.home_cards_[i].button.idx) {
                    shell.ShowPage(home_targets[i]);
                    return;
                }
        }
        if (shell.page_==6 || shell.HomeResults())
            for (unsigned i=0;i<=visible_apps;++i)
                if (button.idx==shell.app_rows_[i].button.idx) {
                    shell.ChooseApp(shell.settings_list_.row_index(i));
                    return;
                }
        for (unsigned i=0; i<kPages; ++i)
            if (button.idx==shell.sections_[i].button.idx) {
                shell.pick_page_=0;
                shell.ShowPage(i);
                return;
            }
        if (button.idx==shell.open_files_.button.idx) { file_explorer_activate(); return; }
        if (button.idx==shell.preview_.button.idx) { shell.PreviewFields(); return; }
        if (button.idx==shell.scope_.button.idx)
        {
            if (shell.app_scope_) {
                shell.app_scope_=false;
                shell.history_.push(shell.page_,0,0,false);
                shell.field_error_=nullptr;
                shell.LayoutSettings(true);
            } else {
                shell.pick_page_=shell.page_;
                shell.ShowPage(6);
            }
            return;
        }
        if (button.idx == shell.keep_button_.button.idx || button.idx == shell.revert_button_.button.idx)
        {
            shell.ConfirmLayout(button.idx == shell.keep_button_.button.idx);
            return;
        }
        if (button.idx == shell.save_button_.button.idx)
        {
            if (!shell.confirm_deadline_)
                shell.SaveAppearance();
            return;
        }
        if (button.idx == shell.profiles_button_.button.idx){session::manage();return;}
        if (button.idx == shell.import_button_.button.idx || button.idx == shell.export_button_.button.idx)
        {
            if (shell.confirm_deadline_)
                return;
            const bool importing = button.idx == shell.import_button_.button.idx;
            if(file_picker_begin(importing?PICK_OPEN:PICK_SAVE,shell.settings_,PICK_THEME,"/","Desktop.dihostheme",
                importing ? ImportProfile : ExportProfile, &shell))shell.Status("File picker unavailable");
            return;
        }
        if(button.idx==shell.next_slide_.button.idx){
            shell.AdvanceWallpaper(true);
            return;
        }
        if (button.idx == shell.wallpaper_button_.button.idx)
        {
            if (!shell.confirm_deadline_ &&
                file_picker_begin(PICK_OPEN,shell.settings_,PICK_WALLPAPER,"/","",WallpaperPicked,&shell))
                shell.Status("File picker unavailable");
            return;
        }
        const DesktopAppearance before = shell.appearance_;
        bool refresh_fields=button.idx==shell.mouse_reset_.button.idx ||
            button.idx==shell.smooth_.button.idx || button.idx==shell.reduce_motion_.button.idx ||
            button.idx==shell.corners_.button.idx || button.idx==shell.shadows_.button.idx;
        if (button.idx==shell.reduce_motion_.button.idx)
            shell.appearance_.effects.reduced^=1;
        else if (button.idx==shell.corners_.button.idx)
            ui_effects_toggle(&shell.appearance_.effects,UI_NO_CORNERS);
        else if (button.idx==shell.shadows_.button.idx)
            ui_effects_toggle(&shell.appearance_.effects,UI_NO_SHADOWS);
        else if (button.idx==shell.blur_.button.idx) {
            ui_effects_toggle_blur(&shell.appearance_.effects);
            // Blur is independently reversible. Don't silently time it out
            // while the user opens a panel or commit unrelated previews.
            if(shell.confirm_deadline_ &&
               shell.previous_appearance_.effects.blur!=shell.appearance_.effects.blur)
                ui_effects_toggle_blur(&shell.previous_appearance_.effects);
            shell.ApplyAppearance();
            shell.LayoutSettings(true);
            shell.SaveAppearance();
            shell.UpdateSettings();
            return;
        }
        else if(button.idx==shell.mouse_reset_.button.idx){
            shell.field_error_=nullptr;
            shell.preview_at_=0;
            shell.appearance_.prefs.reset_mouse();
        }
        else if(button.idx==shell.smooth_.button.idx)
            shell.appearance_.prefs.scroll ^= DesktopPreferences::instant;
        else if (button.idx==shell.reverse_.button.idx)
            shell.appearance_.prefs.reverse ^= 1;
        else if (button.idx==shell.format_.button.idx)
            shell.appearance_.prefs.twelve ^= 1;
        else if (button.idx == shell.group_button_.button.idx)
            shell.appearance_.ungroup ^= 1;
        else if (button.idx == shell.pin_button_.button.idx)
        {
            const uint32_t key = shell.catalog_[shell.theme_index_].key;
            uint32_t index = shell.DockPin(key);
            if (index < 16)
                shell.appearance_.pins[index] = 0;
            else
            {
                index = shell.DockPin(0);
                if (index == 16)
                {
                    kgfx_text_set(shell.feedback_, "All 16 pins are in use");
                    return;
                }
                shell.appearance_.pins[index] = key;
            }
        }
        else if (button.idx == shell.policy_button_.button.idx)
        {
            ui_theme_rule *rule = shell.ThemeRule(true);
            if (!rule)
            {
                kgfx_text_set(shell.feedback_, "All 16 app overrides are in use");
                return;
            }
            rule->enforce ^= 1u;
        }
        else if (button.idx == shell.accent_button_.button.idx)
        {
            shell.ShowPage(accent_page);
            return;
        }
        else if (button.idx == shell.contrast_button_.button.idx)
            shell.appearance_.contrast ^= 1u;
        else if(button.idx==shell.hide_dock_.button.idx)
            shell.appearance_.options^=1;
        else if (button.idx == shell.reset_button_.button.idx)
        {
            shell.appearance_ = {};
            shell.appearance_.version = 14u;
            shell.appearance_.accent=UI_DEFAULT_ACCENT;
            shell.appearance_.effects=ui_effects_default();
            ui_effects_toggle_blur(&shell.appearance_.effects);
            shell.appearance_.prefs=before.prefs;
            shell.app_scope_=false;
        }

        if (refresh_fields || button.idx==shell.reverse_.button.idx || button.idx==shell.format_.button.idx ||
            button.idx == shell.reset_button_.button.idx ||
            button.idx == shell.contrast_button_.button.idx || button.idx == shell.policy_button_.button.idx ||
            before.edge != shell.appearance_.edge || before.bar_size != shell.appearance_.bar_size ||
            before.dock_mode != shell.appearance_.dock_mode || before.ungroup != shell.appearance_.ungroup ||
            before.alignment != shell.appearance_.alignment || before.options!=shell.appearance_.options)
        {
            if (!shell.confirm_deadline_)
                shell.previous_appearance_ = before;
            shell.confirm_deadline_ = dihos_time_monotonic_ms() + 15000u;
            shell.Layout();
        }
        shell.ApplyAppearance();
        if(refresh_fields)shell.LayoutSettings(true);
        shell.Layout();
        shell.UpdateSettings();
        kgfx_text_set(shell.save_button_.text, "Save settings");
    }

    void DesktopShell::StatusClick(kbutton_handle button, void *user)
    {
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (button.idx==shell.clock_button_.button.idx) shell.OpenCalendar();
        else if (kwindow_visible(shell.calendar_))
        {
            if (button.idx==shell.date_settings_.button.idx) {
                shell.HidePopups();
                shell.OpenSettings();
                if (kwindow_visible(shell.settings_)) shell.ShowPage(12);
            } else if (button.idx==shell.quick_button_.button.idx) shell.OpenStatus(false);
            else if (button.idx==shell.notifications_button_.button.idx) shell.OpenStatus(true);
            else {
                if (button.idx==shell.month_back_.button.idx && shell.month_shift_>-1200) --shell.month_shift_;
                if (button.idx==shell.month_next_.button.idx && shell.month_shift_<1200) ++shell.month_shift_;
                if (button.idx==shell.today_.button.idx) shell.month_shift_=0;
                shell.UpdateCalendar();
            }
        }
        else if (button.idx == shell.quick_button_.button.idx)
            shell.OpenStatus(false);
        else if (button.idx == shell.notifications_button_.button.idx)
            shell.OpenStatus(true);
        else if(kwindow_visible(shell.notifications_))shell.AlertClick(button);
        else if(button.idx==shell.session_button_.button.idx){
            shell.PowerMenu();
        }
        else if (button.idx == shell.settings_button_.button.idx ||
                 button.idx == shell.quick_network_.button.idx || button.idx == shell.quick_mouse_.button.idx)
        {
            shell.HidePopups();
            shell.OpenSettings();
            if (kwindow_visible(shell.settings_)) {
                if (button.idx==shell.quick_network_.button.idx) shell.ShowPage(13);
                if (button.idx==shell.quick_mouse_.button.idx) shell.ShowPage(11);
            }
        }
        else if (button.idx == shell.fps_button_.button.idx)
        {
            shell.SetFpsVisible(!shell.FpsVisible());
            kgfx_text_set(shell.fps_button_.text, shell.FpsVisible() ?
                          "Hide performance overlay" : "Show performance overlay");
        }
    }


    uint32_t DesktopShell::BarThickness() const
    {
        const uint32_t sizes[] = {58u, 48u, 72u};
        const uint32_t base = appearance_.custom.bar ? appearance_.custom.bar : sizes[appearance_.bar_size];
        const uint32_t logical = base + (appearance_.edge >= 2u ? 28u : 0u);
        const uint32_t scaled = kwindow_ui_scale_u32(logical);
        return scaled < 24u ? 24u : scaled;
    }

    void DesktopShell::PlacePanel(kwindow_handle panel, bool start)
    {
        kgfx_obj *root = kgfx_obj_ref(kwindow_root(panel));
        const kfb *fb = kgfx_info();
        if (!root || !fb || kwindow_fullscreen(panel))
            return;

        const int32_t bar = (int32_t)BarThickness();
        const int32_t pad = kwindow_ui_scale_i32(12);
        auto area=panel_area(appearance_.edge,bar,pad,fb->width,fb->height,root->u.rect.w,root->u.rect.h);
        root->u.rect.x=start || appearance_.edge==2 ? area.x0 : area.x1;
        root->u.rect.y=appearance_.edge==1 ? area.y0 : area.y1;
        // Only Apps follows its button. Windows shares the status popup alignment.
        if (start && panel.idx==launcher_.idx) {
            auto button=kgfx_obj_ref(kbutton_root(launcher_button_.button));
            if (!button) return;
            if (appearance_.edge<2) {
                int x=button->u.rect.x+((int)button->u.rect.w-(int)root->u.rect.w)/2;
                root->u.rect.x=area.x(x);
            } else {
                int y=button->u.rect.y+((int)button->u.rect.h-(int)root->u.rect.h)/2;
                root->u.rect.y=area.y(y);
            }
        }
    }

    void DesktopShell::ConfirmLayout(bool keep)
    {
        if (!confirm_deadline_)
            return;
        choice_={};slider_drag_=0;
        confirm_deadline_ = 0u;
        field_error_ = nullptr;
        if (!keep)
        {
            appearance_ = previous_appearance_;
            ApplyAppearance();
            Layout();
        }
        LayoutSettings(true);
        if (keep) SaveAppearance();
        UpdateSettings();
    }

    void DesktopShell::UpdateSettings()
    {
        if (settings_.idx < 0)
            return;
        const uint64_t now = dihos_time_monotonic_ms();
        if (confirm_deadline_ && (now >= confirm_deadline_ || !kwindow_visible(settings_)))
        {
            ConfirmLayout(false);
            return;
        }
        if (!kwindow_visible(settings_)){choice_={};slider_drag_=0;return;}
        kgfx_obj *root = kgfx_obj_ref(kwindow_root(settings_));
        if (root && (settings_w_!=root->u.rect.w || settings_h_!=root->u.rect.h))
            LayoutSettings(false);
        if (page_==6 || page_==home_page) PollApps();
        if(page_==accent_page)PollAccent();
        if(page_==effects_page || page_==11 || page_==4){
            PollSliders();
            if(slider_drag_)return;
        }
        if(choice_.count && (!kwindow_focused(settings_) || ((kmouse_buttons()&1) && !ChoiceHit()))){
            choice_={};LayoutSettings(false);
        }
        if (page_==home_page && !HomeResults() && now>=home_refresh_) RefreshHome();
        if (page_==8 && now>=device_refresh_) RefreshDevice();
        if ((page_==13 || page_==14) && now>=device_refresh_) RefreshServices();
        if (EditCount() && kwindow_focused(settings_))
        {
            for (unsigned i=0;i<EditCount();++i)
            {
                const char *s=ktextbox_text(edits_[i]);
                if (strcmp(s,observed_[i])) {
                    copy_text(observed_[i],17,s);
                    preview_at_=now+550;
                }
            }
            if (preview_at_ && now>=preview_at_) {
                preview_at_=0;
                if (FieldsChanged()) PreviewFields(true);
                else { field_error_=nullptr; LayoutSettings(false); }
                return;
            }
        }
        SetObjectVisible(kbutton_root(keep_button_.button), !!confirm_deadline_);
        SetObjectVisible(kbutton_root(revert_button_.button), !!confirm_deadline_);
        kbutton_set_enabled(save_button_.button, !confirm_deadline_);
        static const char *base[] = {"Accent: Blue", "Accent: Mint", "Accent: Orange", "Accent: Violet", "Accent: DihOS Blue"};
        kgfx_text_set(accent_button_.text, appearance_.custom.colors[0].mask & (1u<<6) ? "Accent: Custom" : base[appearance_.accent]);
        kgfx_text_set(pin_button_.text, DockPin(catalog_[theme_index_].key) < 16 ? "Unpin from dock" : "Pin to dock");
        kgfx_text_set(startup_button_.text,startup_.find(startup_id(catalog_[theme_index_]))>=0 ?
                      "Open at startup: On":"Open at startup: Off");
        if (confirm_deadline_)
        {
            uint32_t length = 0;
            append_text(keep_label_, sizeof(keep_label_), &length, "Keep changes (");
            append_decimal(keep_label_, sizeof(keep_label_), &length, (confirm_deadline_ - now + 999u) / 1000u);
            append_text(keep_label_, sizeof(keep_label_), &length, "s)");
            keep_label_[length] = 0;
            kgfx_text_set(keep_button_.text, keep_label_);
            preview_time_.paint(confirm_deadline_>now?confirm_deadline_-now:0,15000);
        }
    }


    void DesktopShell::ScanPrograms(const char *directory, uint32_t depth)
    {
        KDir dir;
        if (kdir_open(&dir, directory) != 0)
            return;
        kdirent entry;
        while (catalog_count_ < kCatalogCapacity && kdir_next(&dir, &entry) == 1)
        {
            if (entry.is_dir ? (!depth || entry.name[0] == '.') : !package_name(entry.name))
                continue;
            char path[sizeof(catalog_[0].path)];
            if (strlen(directory) + strlen(entry.name) + 2u > sizeof(path))
                continue;
            uint32_t length = 0;
            append_text(path, sizeof(path), &length, directory);
            append_text(path, sizeof(path), &length, entry.name);
            if (entry.is_dir)
            {
                path[length++] = '/';
                path[length] = 0;
                ScanPrograms(path, depth - 1u);
            }
            else
            {
                path[length] = 0;
                entry.name[strlen(entry.name) - 5u] = 0;
                AddApp(DesktopApp::Package, entry.name, path);
            }
        }
        kdir_close(&dir);
    }

    static const char *package_basename(const char *path)
    {
        const char *name = path;
        for (; *path; ++path)
            if (*path == '/')
                name = path + 1;
        return name;
    }

    void DesktopShell::LoadAddedApps()
    {
        KFile file;
        if (kfile_open(&file, desktop_profile_path("0:/OS/System/launcher.dat"), KFILE_READ) != 0)
            return;
        char path[sizeof(catalog_[0].path)];
        uint32_t bytes = 0;
        while (catalog_count_ < kCatalogCapacity &&
               kfile_read(&file, path, sizeof(path), &bytes) == 0 && bytes == sizeof(path))
        {
            path[sizeof(path) - 1u] = 0;
            const char *name = package_basename(path);
            if (path[0] == '0' && path[1] == ':' && path[2] == '/' && package_name(name))
                AddApp(DesktopApp::Package, name, path);
        }
        kfile_close(&file);
    }

    void DesktopShell::AddPackagePicked(int accepted, const char *path, const char *friendly, void *user)
    {
        (void)friendly;
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (!accepted)
            return;
        const char *name = package_basename(path);
        char stored[sizeof(shell.catalog_[0].path)] = {};
        if (strlen(path) >= sizeof(stored) || !package_name(name))
        {
            kgfx_text_set(shell.add_app_button_.text, "Choose a .sacx file");
            return;
        }
        if (!shell.AddApp(DesktopApp::Package, name, path))
        {
            kgfx_text_set(shell.add_app_button_.text, "App already added or launcher full");
            return;
        }
        copy_text(stored, sizeof(stored), path);
        KFile file;
        uint32_t written = 0u;
        if (kfile_open(&file, desktop_profile_path("0:/OS/System/launcher.dat"), KFILE_WRITE | KFILE_CREATE | KFILE_APPEND) == 0)
        {
            if (kfile_write(&file, stored, sizeof(stored), &written) != 0)
                written = 0u;
            kfile_close(&file);
        }
        kgfx_text_set(shell.add_app_button_.text, written == sizeof(stored) ?
                      "Add SACX app..." : "Added for this session only");
        shell.RefreshLauncher();
    }

    void DesktopShell::UpdateRunningApps()
    {
        const uint64_t time = dihos_time_monotonic_ms();
        if (time < next_task_poll_)
            return;
        next_task_poll_ = time + 250u;
        for (uint32_t i = 0; i < catalog_count_; ++i)
        {
            DesktopEntry &entry = catalog_[i];
            if (!entry.task)
                continue;
            sacx_task_status status = {};
            if (sacx_runtime_task_status(entry.task, &status) != 0)
                entry.task = 0;
            else if (status.state == SACX_TASK_EXITED || status.state == SACX_TASK_FAULTED)
            {
                if (status.state == SACX_TASK_FAULTED || status.exit_status != 0)
                    alerts.post(entry.key,entry.name,"Stopped - reopen",AlertLog::Retry,0,entry.path);
                sacx_runtime_task_release(entry.task);
                entry.task = 0;
            }
        }
    }

    void DesktopShell::UpdateClock()
    {
        uint64_t seconds = 0u;
        if (dihos_time_utc(&seconds) != 0)
            return;
        const uint64_t minute = seconds / 60u;
        if (minute == clock_minute_)
            return;
        clock_minute_ = minute;
        local_clock(clock_label_,seconds,appearance_.prefs);
        kgfx_text_set(clock_button_.text, clock_label_);
        if (kwindow_visible(calendar_)) UpdateCalendar();
    }

    void DesktopShell::ImportProfile(int accepted, const char *path, const char *friendly, void *user)
    {
        (void)friendly;
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (!accepted)
            return;
        DesktopAppearance imported = {};
        if (!ReadAppearance(path, imported))
        {
            kgfx_text_set(shell.feedback_, "Unsupported desktop profile");
            return;
        }
        shell.previous_appearance_ = shell.appearance_;
        imported.prefs=shell.appearance_.prefs;
        shell.appearance_ = imported;
        shell.confirm_deadline_ = dihos_time_monotonic_ms() + 15000u;
        shell.Layout();
        shell.ApplyAppearance();
        shell.Layout();
        shell.UpdateSettings();
        if (imported.wallpaper[0] && strcmp(imported.wallpaper, shell.loaded_wallpaper_path_) != 0)
            kgfx_text_set(shell.wallpaper_button_.text, "Wallpaper missing. Choose another...");
    }

    void DesktopShell::ExportProfile(int accepted, const char *path, const char *friendly, void *user)
    {
        (void)friendly;
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        DesktopAppearance profile=shell.appearance_;
        profile.prefs={};
        if (accepted)
            kgfx_text_set(shell.feedback_, WriteAppearance(path, profile) ?
                          "Desktop profile exported" : "Could not export desktop profile");
    }


    static void release_wallpaper(kimg &img)
    {
        if (img.px)
        {
            const uint64_t bytes = (uint64_t)img.w * img.h * sizeof(uint32_t);
            pmem_free_pages(img.px, (bytes + 4095u) / 4096u);
        }
        kimg_zero(&img);
    }

    bool DesktopShell::RefreshWallpaper()
    {
        unsigned period=appearance_.options>>1;
        bool changed=strcmp(slide_source_,appearance_.wallpaper)!=0;
        if(changed || period!=slide_period_){
            copy_text(slide_source_,sizeof slide_source_,appearance_.wallpaper);
            slide_cursor_[0]=0;
            slide_period_=period;
            slide_due_=period?dihos_time_monotonic_ms()+slide_interval(appearance_.options):0;
        }
        if(period && !changed && loaded_wallpaper_path_[0])return true;
        return SwapWallpaper(appearance_.wallpaper,false);
    }

    bool DesktopShell::SwapWallpaper(const char *path,bool preserve)
    {
        if (strcmp(path, loaded_wallpaper_path_) == 0)
            return true;
        kimg next = {};
        const bool found = !path[0] || kimg_load(&next,path)==0;
        if(!found && preserve)return false;
        const kimg &chosen = next.px ? next : wallpaper_;
        kgfx_obj_handle replacement = {-1};
        if (chosen.px)
        {
            replacement = kgfx_obj_add_image(chosen.px, chosen.w, chosen.h, 0, 0, chosen.w);
            if (replacement.idx < 0)
            {
                release_wallpaper(next);
                return false;
            }
            kgfx_obj_set_parent(replacement, wallpaper_frame_);
            kgfx_obj_set_clip_to_parent(replacement, 1u);
            kgfx_image_set_sample_mode(replacement, KGFX_IMAGE_SAMPLE_BILINEAR);
            kgfx_obj_ref(replacement)->z = 1;
        }
        kgfx_obj_destroy(wallpaper_image_);
        release_wallpaper(custom_wallpaper_);
        custom_wallpaper_ = next;
        wallpaper_image_ = replacement;
        wallpaper_loaded_ = replacement.idx >= 0;
        copy_text(loaded_wallpaper_path_, sizeof(loaded_wallpaper_path_), found ? path : "");
        return found;
    }

    void DesktopShell::WallpaperPicked(int accepted, const char *path, const char *friendly, void *user)
    {
        (void)friendly;
        DesktopShell &shell = *static_cast<DesktopShell *>(user);
        if (!accepted)
            return;
        if (strlen(path) >= sizeof(shell.appearance_.wallpaper))
        {
            kgfx_text_set(shell.wallpaper_button_.text, "Wallpaper path is too long");
            return;
        }
        const DesktopAppearance before = shell.appearance_;
        copy_text(shell.appearance_.wallpaper, sizeof(shell.appearance_.wallpaper), path);
        if (!shell.RefreshWallpaper())
        {
            shell.appearance_ = before;
            shell.RefreshWallpaper();
            kgfx_text_set(shell.wallpaper_button_.text, "Could not open wallpaper. Choose another...");
        }
        else
        {
            shell.previous_appearance_=before;
            shell.confirm_deadline_=dihos_time_monotonic_ms()+15000;
            kgfx_text_set(shell.wallpaper_button_.text, "Choose wallpaper...");
            kgfx_text_set(shell.save_button_.text, "Save settings");
        }
        shell.Layout();
    }


    void DesktopShell::HandlePanelNavigation()
    {
        const DesktopControl *confirm_rows[] = {&keep_button_, &revert_button_};
        const DesktopControl *quick_rows[] = {&fps_button_, &quick_network_, &quick_mouse_, &settings_button_, &session_button_};
        const bool settings = kwindow_focused(settings_);
        if (!settings && !kwindow_focused(quick_))
            return;

        if (settings && (kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL)) && kinput_key_pressed(KEY_F)) {
            kinput_consume_key(KEY_F);
            FocusFinder();
            return;
        }
        if (settings && AppKeys()) return;
        if (settings && page_==6 && confirm_deadline_ && ktextbox_focused(search_)) ktextbox_set_focus(search_,0);
        if (settings && !confirm_deadline_ && kinput_key_pressed(KEY_ESCAPE) &&
            ((page_>=1 && page_<=5) || page_==7 || page_==9 || page_==10 || page_==effects_page || page_==accent_page)) {
            kinput_consume_key(KEY_ESCAPE);
            ShowPage(page_==10 ? 6 : app_scope_ ? 10 : 0);
            return;
        }
        if (settings)
            for (unsigned j=0;j<EditCount();++j)
                if (ktextbox_focused(edits_[j]))
                {
                    if(sliders_[j].w && !slider_drag_ && (kinput_key_pressed(KEY_UP) || kinput_key_pressed(KEY_DOWN))){
                        bool up=kinput_key_pressed(KEY_UP);
                        kinput_consume_key(up?KEY_UP:KEY_DOWN);
                        auto &slider=sliders_[j];
                        const char *text=ktextbox_text(edits_[j]);
                        int v=*text?0:slider.current;
                        while(*text){
                            if(*text<'0' || *text>'9' || v>3000)return;
                            v=v*10+*text++-'0';
                        }
                        int amount=(kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT))?10:1;
                        v+=up?amount:-amount;
                        if(v<slider.range.low)v=slider.range.low;
                        if(v>slider.range.high)v=slider.range.high;
                        char value[16]={};uint32_t n=0;
                        append_decimal(value,sizeof value,&n,v);
                        ktextbox_set_text(edits_[j],value);
                        slider.paint(v);
                        return;
                    }
                    if (kinput_key_pressed(KEY_TAB))
                    {
                        kinput_consume_key(KEY_TAB);
                        bool back=kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT);
                        if ((!back && j+1==EditCount()) || (back && j==0)) ktextbox_set_focus(edits_[j],0);
                        else ktextbox_set_focus(edits_[back ? j-1 : j+1],1);
                    }
                    return;
                }
        const bool confirm = settings && confirm_deadline_;
        const DesktopControl *rows[32];
        if (settings && !confirm)
            for (unsigned i=0;i<nav_count_;++i) rows[i]=navigation_[i];
        else
            for (unsigned i=0;i<(confirm ? 2u : 5u);++i) rows[i]=confirm ? confirm_rows[i] : quick_rows[i];
        const uint32_t count = settings && !confirm ?
            nav_count_ : confirm ? 2u : 5u;
        uint32_t &index = settings ? settings_focus_ : quick_focus_;
        if (index >= count)
            index = 0u;

        const bool tab = kinput_key_pressed(KEY_TAB);
        const bool up = kinput_key_pressed(KEY_UP);
        const bool down = kinput_key_pressed(KEY_DOWN);
        if (tab || up || down)
        {
            const bool reverse = up || (tab && (kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT)));
            if (settings && !confirm && tab && EditCount() &&
                ((!reverse && index==count-2) || (reverse && index==count-1)))
            {
                kinput_consume_key(KEY_TAB);
                ktextbox_set_focus(edits_[reverse ? EditCount()-1 : 0],1);
                index=reverse ? count-1 : count-2;
                return;
            }
            index = (index + (reverse ? count - 1u : 1u)) % count;
            kinput_consume_key(tab ? KEY_TAB : (up ? KEY_UP : KEY_DOWN));
            for (uint32_t i = 0; i < count; ++i)
            {
                if(confirm){
                    auto safe=button_style_;
                    safe.theme_role=KBUTTON_CUSTOM;
                    safe.outline_width=i==index?3:1;
                    safe.outline=i==index?white:rgb(110,121,144);
                    kbutton_set_style(rows[i]->button,&safe);
                    continue;
                }
                auto style=settings?(i==index?active_style_:button_style_):PopupStyle(i==index);
                if(settings)style.theme_app=ui_theme_key("Settings");
                kbutton_set_style(rows[i]->button,&style);
            }
            return;
        }
        if (kinput_key_pressed(KEY_ENTER) || (settings && !confirm && kinput_key_pressed(KEY_SPACE)))
        {
            kinput_consume_key(kinput_key_pressed(KEY_ENTER)?KEY_ENTER:KEY_SPACE);
            if (settings)
                SettingsClick(rows[index]->button, this);
            else
                StatusClick(rows[index]->button, this);
        }
    }
