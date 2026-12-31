    unsigned DesktopShell::EditCount() const
    {
        if (page_==accent_page) return 4;
        if (page_==effects_page) return 6;
        return page_==11 ? 2 : page_==12 ? 1 : page_>=1 && page_<=4 ? 6 : 0;
    }

    void DesktopShell::ShowPage(unsigned page,int travel)
    {
        if (page>=kPages) return;
        if(auto visit=history_.current();visit && (page_==home_page || page_==6)){
            copy_text(visit->query,sizeof visit->query,ktextbox_text(ListBox()));
            visit->first=settings_list_.scroll.first;
            visit->offset=settings_list_.offset;
            visit->cursor=app_cursor_;
        }
        auto restore=travel?history_.move(travel>0):nullptr;
        if(travel && !restore)return;
        if(restore)page=restore->page;
        choice_={};
        slider_drag_=0;
        slider_down_=!!(kmouse_buttons()&1);
        settings_list_.reset();
        if (page!=6) pick_page_=0;
        if (page==home_page && page_==home_page) ktextbox_clear(finder_);
        if (page==home_page && page_!=home_page) {
            saved_first_=settings_list_.scroll.first;
            saved_cursor_=app_cursor_;
            ktextbox_clear(finder_);
            settings_list_.scroll.first=app_cursor_=0;
            filter_[0]=0;
        } else if (page_==home_page && page!=home_page) {
            copy_text(filter_,sizeof(filter_),ktextbox_text(search_));
            settings_list_.scroll.first=saved_first_;
            app_cursor_=saved_cursor_;
        }
        if (page>=1 && page<=3) app_scope_=page_==10 || (page_==6 && app_scope_);
        else app_scope_=false;
        page_=page;
        if(restore){
            app_scope_=restore->scoped;
            pick_page_=restore->pick;
            if(page==10 || app_scope_)theme_index_=restore->app;
            if(page==6 || page==home_page)ktextbox_set_text(ListBox(),restore->query);
        }else history_.push(page,(page==10 || app_scope_)?theme_index_:0,pick_page_,app_scope_);
        accent_pad_.drag=0;
        accent_pad_.down=(kmouse_buttons()&1)!=0;
        if (page_==6 || page_==home_page) FilterApps();
        if(restore && (page==6 || page==home_page)){
            kui_scroll_set(&settings_list_.scroll,restore->first);
            if(settings_list_.scroll.first<kui_scroll_limit(&settings_list_.scroll))
                settings_list_.offset=restore->offset;
            app_cursor_=restore->cursor<settings_list_.scroll.count?restore->cursor:0;
        }
        field_error_=nullptr;
        LayoutSettings(true);
        if (page_==6) ktextbox_set_focus(search_,1);
        settings_focus_=0;
        for (unsigned i=0;i<nav_count_;++i)
            if (navigation_[i]==&sections_[page]) settings_focus_=i;
        UpdateSettings();
    }

    void DesktopShell::FilterApps()
    {
        const char *query=ktextbox_text(ListBox());
        if (strcmp(filter_,query)) {
            settings_list_.stop();
            copy_text(filter_,sizeof(filter_),query);
            settings_list_.scroll.first=app_cursor_=0;
        }
        unsigned count=0;
        if (page_==home_page) {
            for (unsigned i=0;i<settings_destinations_count;++i) {
                const auto &item=settings_destinations[i];
                if (settings_match(filter_,item.description,item.keywords) ||
                    settings_match(filter_,setting_pages[item.page],item.keywords))
                    filtered_[count++]=SettingsResult::page(item);
            }
            for (unsigned i=0;i<catalog_count_;++i)
                if (settings_match(filter_,catalog_[i].name,"") ||
                    (settings_match(filter_,catalog_[i].name,"app") && !settings_match(filter_,"app","")))
                    filtered_[count++]=SettingsResult::app(catalog_[i].name,i);
        } else {
            for (unsigned i=0;i<catalog_count_;++i)
                if (contains_text(catalog_[i].name,filter_)) filtered_[count++]=SettingsResult::app(catalog_[i].name,i);
        }
        kui_scroll_configure(&settings_list_.scroll,count,visible_apps);
        if (app_cursor_>=count) app_cursor_=count ? count-1 : 0;
    }

    void DesktopShell::ChooseApp(unsigned result)
    {
        if (result>=settings_list_.scroll.count) return;
        app_cursor_=result;
        const SettingsResult &item=filtered_[result];
        if (!item.is_app) {
            ShowPage(item.target);
            return;
        }
        if (item.target>=catalog_count_) return;
        theme_index_=item.target;
        app_scope_=true;
        ShowPage(pick_page_ ? pick_page_ : 10);
    }

    void DesktopShell::LayoutApps()
    {
        const auto &s=settings_list_.scroll;
        sacx_theme t;
        ui_theme_get(ui_theme_key("Settings"),&t);
        const int height=(visible_apps-1)*app_step_+app_height_;
        settings_list_.colors(ui_rgb(t.track),ui_rgb(s.dragging?t.accent:t.thumb));
        const int row_width=settings_list_.layout(app_left_,app_top_,app_width_,height,s.count,
            visible_apps,s.first,app_track_width_);
        uint32_t n=0;
        if (!s.count) append_text(range_,sizeof(range_),&n,page_==home_page ? "No matching settings or apps" : "No matching applications");
        else {
            append_decimal(range_,sizeof(range_),&n,s.first+1);
            append_text(range_,sizeof(range_),&n," - ");
            append_decimal(range_,sizeof(range_),&n,s.count-s.first>visible_apps ? s.first+visible_apps : s.count);
            append_text(range_,sizeof(range_),&n," of ");
            append_decimal(range_,sizeof(range_),&n,s.count);
        }
        range_[n]=0;
        kgfx_text_set(feedback_,range_);
        for (unsigned i=0;i<=visible_apps;++i) {
            unsigned index=settings_list_.row_index(i);
            auto &c=app_rows_[i];
            SetObjectVisible(kbutton_root(c.button),index<s.count);
            if (index>=s.count) continue;
            const SettingsResult &item=filtered_[index];
            const bool pinned=item.is_app && item.target<catalog_count_ &&
                catalog_[item.target].key && DockPin(catalog_[item.target].key)<16;
            item.label(app_names_[i],pinned);
            layout_desktop_control(c,font_,settings_list_.row_x(),settings_list_.row_y(i,app_step_),
                row_width,app_height_,app_names_[i]);
            kbutton_style style=index==app_cursor_ ? active_style_ : button_style_;
            style.theme_app=ui_theme_key("Settings");
            kbutton_set_style(c.button,&style);
            if (auto o=kgfx_obj_ref(c.text)) {
                o->fill=ui_rgb(t.text);
                o->u.text.align=KTEXT_ALIGN_LEFT;
                o->u.text.x=kwindow_ui_scale_i32(12);
            }
            PlaceAppIcon(c,item.is_app && item.target<catalog_count_?&catalog_[item.target]:nullptr);
        }
    }

    void DesktopShell::PollApps()
    {
        bool dirty=strcmp(filter_,ktextbox_text(ListBox()))!=0;
        if (dirty) {
            FilterApps();
            if (page_==home_page) { LayoutSettings(false); return; }
        }
        if (page_==home_page && !HomeResults()) return;
        auto root=kgfx_obj_ref(kwindow_root(settings_));
        if (!root) return;
        bool dragging=settings_list_.scroll.dragging;
        unsigned first=settings_list_.scroll.first;
        if (settings_list_.update(settings_,root->u.rect.x,root->u.rect.y,1,ui_frame_ms,
                                  ui_visuals.motion_ms && appearance_.prefs.smooth(),app_step_,appearance_.prefs.percent(1))) {
            if(!dirty && first==settings_list_.scroll.first && dragging==!!settings_list_.scroll.dragging){
                move_list_rows(app_rows_,settings_list_,app_step_);
                return;
            }
            if (app_cursor_<settings_list_.scroll.first) app_cursor_=settings_list_.scroll.first;
            if (app_cursor_>=settings_list_.scroll.first+visible_apps) app_cursor_=settings_list_.scroll.first+visible_apps-1;
            dirty=true;
        }
        if (dirty || dragging!=!!settings_list_.scroll.dragging) LayoutApps();
    }

    bool DesktopShell::AppKeys()
    {
        if (page_!=6 && page_!=home_page) return false;
        const auto box=ListBox();
        if (page_==home_page && !HomeResults() && !ktextbox_focused(box)) return false;
        if (confirm_deadline_ && !ktextbox_focused(box)) return false;
        if (kinput_key_pressed(KEY_ESCAPE)) {
            kinput_consume_key(KEY_ESCAPE);
            if (*ktextbox_text(box)) {
                ktextbox_clear(box); FilterApps(); LayoutSettings(false);
            } else if (page_==home_page) ktextbox_set_focus(box,0);
            else { unsigned target=pick_page_; app_scope_=false; ShowPage(target); }
            return true;
        }
        if (!ktextbox_focused(box) && (kinput_key_pressed(KEY_TAB) ||
            (settings_focus_<nav_count_ && navigation_[settings_focus_]!=&sections_[page_]))) return false;
        if (kinput_key_pressed(KEY_ENTER) || kinput_key_pressed(KEY_KP_ENTER)) {
            kinput_consume_key(KEY_ENTER); kinput_consume_key(KEY_KP_ENTER);
            FilterApps();
            ChooseApp(app_cursor_);
            return true;
        }
        const uint8_t keys[]={KEY_UP,KEY_DOWN,KEY_PAGEUP,KEY_PAGEDOWN,KEY_HOME,KEY_END};
        for (uint8_t key:keys) if (kinput_key_pressed(key)) {
            if (ktextbox_focused(box) && (key==KEY_HOME || key==KEY_END)) return true;
            kinput_consume_key(key);
            int end=(int)settings_list_.scroll.count-1;
            if (end<0) return true;
            int next=(int)app_cursor_;
            if (key==KEY_HOME || key==KEY_END) next=key==KEY_HOME ? 0 : end;
            else next+=(key==KEY_UP || key==KEY_PAGEUP ? -1 : 1)*
                (key==KEY_PAGEUP || key==KEY_PAGEDOWN ? (int)visible_apps : 1);
            app_cursor_=next<0 ? 0 : next>end ? end : next;
            settings_list_.stop();
            kui_scroll_reveal(&settings_list_.scroll,app_cursor_);
            LayoutApps();
            return true;
        }
        if (kinput_key_pressed(KEY_TAB)) {
            kinput_consume_key(KEY_TAB);
            ktextbox_set_focus(box,!ktextbox_focused(box));
            return true;
        }
        return ktextbox_focused(box);
    }
