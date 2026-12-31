    static uint16_t *effect_field(ui_effects &v,unsigned i)
    {
        switch (i) {
        case 0: return &v.window_radius;
        case 1: return &v.control_radius;
        case 2: return &v.shadow;
        case 3: return &v.opacity;
        case 4: return &v.hover_ms;
        default: return &v.motion_ms;
        }
    }

    void DesktopShell::PreviewEffects()
    {
        ui_effects next=appearance_.effects,defaults=ui_effects_default();
        if(next.blur)ui_effects_toggle_blur(&defaults);
        if (!FieldsChanged()) { field_error_=nullptr; LayoutSettings(false); return; }
        for (unsigned i=0;i<6;++i) {
            const char *s=ktextbox_text(edits_[i]);
            unsigned v=*s ? 0 : *effect_field(defaults,i);
            for (;*s;++s) {
                if (*s<'0' || *s>'9' || v>450) { v=9999; break; }
                v=v*10+(*s-'0');
            }
            *effect_field(next,i)=(uint16_t)v;
        }
        if (!ui_effects_valid(&next)) {
            field_error_="Whole numbers only, within the listed ranges";
            LayoutSettings(false);
            return;
        }
        if (!confirm_deadline_) previous_appearance_=appearance_;
        confirm_deadline_=dihos_time_monotonic_ms()+15000;
        field_error_=nullptr;
        appearance_.effects=next;
        for (unsigned i=0;i<6;++i) {
            copy_text(applied_[i],17,ktextbox_text(edits_[i]));
            copy_text(observed_[i],17,applied_[i]);
        }
        ApplyAppearance();
        UpdateSettings();
    }

    static const char *const setting_pages[] = {
        "Personalisation", "Window colours", "Button colours", "Fields & menus",
        "Dimensions", "Dock", "Applications", "Profiles", "Device info",
        "Wallpaper & style", "App settings", "Mouse & scrolling", "Time & date", "Network", "Storage", "Home", "Visual effects", "Accent colour"
    };

    void DesktopShell::OpenSettings()
    {
        EnsureCatalog();
        ScanPrograms("0:/OS/System/Programs/",1);
        if (!font_) return;
        if (settings_.idx < 0)
        {
            kwindow_style style=kwindow_style_default();
            style.theme_app=ui_theme_key("Settings");
            style.min_width=kwindow_ui_scale_u32(600);
            style.min_height=kwindow_ui_scale_u32(490);
            style.remember_bounds=1;
            settings_=kwindow_create(180,100,1040,700,220,font_,"Settings",&style);
            if (settings_.idx<0) return;
            const auto root=kwindow_root(settings_);
            accent_image_.idx=-1;
            auto text=[&]() {
                auto t=kgfx_obj_add_text(font_,"",0,0,3,white,255,kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_LEFT,1);
                kgfx_obj_set_parent(t,root);
                kgfx_obj_set_clip_to_parent(t,1);
                return t;
            };
            rail_=kgfx_obj_add_rect(0,0,1,1,1,black,1);
            kgfx_obj_set_parent(rail_,root);
            kgfx_obj_set_clip_to_parent(rail_,1);
            heading_=text();
            subtitle_=text();
            feedback_=text();
            kbutton_style standard=button_style_;
            standard.theme_app=style.theme_app;
            for (auto &c:sections_) c=desktop_control(root,font_,standard,SettingsClick,this);
            DesktopControl *controls[]={&accent_button_,&contrast_button_,&edge_button_,&size_button_,&reset_button_,
                &save_button_,&import_button_,&export_button_,&profiles_button_,&wallpaper_button_,&fit_button_,&hide_dock_,&rotate_,&next_slide_,
                &override_button_,&policy_button_,&mode_button_,&align_button_,&pin_button_,&group_button_,&startup_button_,
                &scope_,&preview_,&back_,&smooth_,&mouse_reset_,&reverse_,&format_,&open_files_,&app_styles_,&reduce_motion_,&corners_,&shadows_,&blur_,&spacing_,&direction_};
            for (auto c:controls) *c=desktop_control(root,font_,standard,SettingsClick,this);
            forward_=desktop_control(root,font_,standard,SettingsClick,this);
            for(auto &c:options_)c=desktop_control(root,font_,standard,SettingsClick,this);
            DesktopControl *toggles[]={&corners_,&shadows_,&reduce_motion_,&blur_,
                                       &hide_dock_,&group_button_,&reverse_,&format_,&contrast_button_,&policy_button_,&smooth_};
            for(unsigned i=0;i<11;i++)marks_[i].create(kbutton_root(toggles[i]->button));
            for(auto &slider:sliders_)slider.create(root);
            // Keep recovery usable even if the trial palette has no contrast.
            kbutton_style safe=button_style_;
            safe.theme_role=KBUTTON_CUSTOM;
            keep_button_=desktop_control(root,font_,safe,SettingsClick,this);
            preview_time_.create(kbutton_root(keep_button_.button));
            revert_button_=desktop_control(root,font_,safe,SettingsClick,this);
            ktextbox_style input=ktextbox_style_default();
            input.inherit_theme=1;
            input.theme_app=style.theme_app;
            input.text_scale=kwindow_ui_text_scale(1);
            finder_=ktextbox_add_rect(0,0,1,1,4,font_,&input,nullptr,nullptr);
            ktextbox_set_max_len(finder_,sizeof(filter_)-1);
            kgfx_obj_set_parent(ktextbox_root(finder_),root);
            kgfx_obj_set_clip_to_parent(ktextbox_root(finder_),1);
            for (unsigned i=0;i<6;++i) {
                home_cards_[i]=desktop_control(root,font_,standard,SettingsClick,this);
                auto card=kbutton_root(home_cards_[i].button);
                home_details_[i]=text();
                kgfx_obj_set_parent(home_details_[i],card);
                if (i==0 || i==2) {
                    unsigned m=i/2;
                    home_usage_[m].create(card);
                }
            }
            search_=ktextbox_add_rect(0,0,1,1,4,font_,&input,nullptr,nullptr);
            ktextbox_set_max_len(search_,sizeof(filter_)-1);
            kgfx_obj_set_parent(ktextbox_root(search_),root);
            kgfx_obj_set_clip_to_parent(ktextbox_root(search_),1);
            settings_list_.create(root);
            auto viewport=settings_list_.create_viewport(root);
            for (auto &c:app_rows_) c=desktop_control(viewport,font_,standard,SettingsClick,this);
            for (unsigned i=0;i<6;++i)
            {
                rows_[i]=text();
                chips_[i]=kgfx_obj_add_rect(0,0,1,1,3,black,0);
                kgfx_obj_set_parent(chips_[i],root);
                kgfx_obj_set_clip_to_parent(chips_[i],1);
                edits_[i]=ktextbox_add_rect(0,0,1,1,4,font_,&input,SubmitField,this);
                kgfx_obj_set_parent(ktextbox_root(edits_[i]),root);
                kgfx_obj_set_clip_to_parent(ktextbox_root(edits_[i]),1);
                ktextbox_set_max_len(edits_[i],16);
            }
        }
        bool reopen=!kwindow_visible(settings_) && !kwindow_minimized(settings_);
        kwindow_set_visible(settings_,1);
        kwindow_raise(settings_);
        if (reopen || !settings_w_) {
            history_.index=history_.count=0;
            ktextbox_clear(finder_);
            ShowPage(home_page);
        } else UpdateSettings();
    }

    void DesktopShell::LayoutSettings(bool refill)
    {
        kgfx_obj *root=kgfx_obj_ref(kwindow_root(settings_));
        if (!root) return;
        if (refill) preview_at_=0;
        settings_w_=root->u.rect.w;
        settings_h_=root->u.rect.h;
        sacx_theme t;
        const uint32_t key=ui_theme_key("Settings");
        ui_theme_get(key,&t);
        auto px=[](int n){return (int)kwindow_ui_scale_u32(n);};
        int pad=px(16), top=px(58), rail=(int)settings_w_/4;
        int left=rail+pad, width=(int)settings_w_-left-pad;
        int height=(int)settings_h_-top-pad;
        if (width<px(380)) width=px(380);
        if (height<px(410)) height=px(410);
        int step=height/11, bh=step*4/5, half=(width-pad)/2;
        auto label=[&](kgfx_obj_handle obj,int x,int y,const char *str,uint32_t color) {
            if (auto o=kgfx_obj_ref(obj)) {
                o->u.text.x=x; o->u.text.y=y; o->fill=ui_rgb(color);
                kgfx_text_set(obj,str);
            }
        };
        if (auto o=kgfx_obj_ref(rail_)) {
            o->u.rect.x=px(4); o->u.rect.y=top-px(8);
            o->u.rect.w=rail-px(4); o->u.rect.h=height+px(8);
            o->fill=ui_rgb(t.surface);
        }
        nav_count_=0;
        const unsigned parent=page_==10 || (app_scope_ && page_>=1 && page_<=3) ? 6 :
            (page_<=5 || page_==9 || page_==effects_page || page_==accent_page) ? 0 : page_;
        auto place=[&](DesktopControl &c,int x,int y,int w,const char *str) {
            layout_desktop_control(c,font_,x,y,w,bh,str);
            static constexpr UiIcon pages[]={
                UiIcon::ic_personalisation,UiIcon::ic_window_colours,UiIcon::ic_button_colours,
                UiIcon::ic_fields,UiIcon::ic_dimensions,UiIcon::ic_dock,UiIcon::ic_apps,
                UiIcon::ic_profiles,UiIcon::ic_device,UiIcon::ic_wallpaper,UiIcon::ic_settings,
                UiIcon::ic_mouse,UiIcon::ic_clock,UiIcon::ic_network,UiIcon::ic_storage,
                UiIcon::ic_home,UiIcon::ic_effects,UiIcon::ic_personalisation
            };
            static_assert(sizeof(pages)/sizeof(*pages)==kPages,"Missing Settings page icon");
            UiIcon icon=UiIcon::none;
            for(unsigned i=0;i<sizeof(pages)/sizeof(*pages);i++)
                if(&c==&sections_[i])icon=pages[i];
            if(&c==&profiles_button_)icon=UiIcon::ic_profiles;
            if(&c==&save_button_)icon=UiIcon::ic_save;
            if(&c==&open_files_)icon=UiIcon::ic_open;
            if(&c==&startup_button_)icon=UiIcon::ic_startup;
            if(icon!=UiIcon::none)place_ui_icon(c.art,icon,kbutton_root(c.button),c.text,
                x==pad ? IconLayout::Leading : IconLayout::Center);
            SetObjectVisible(kbutton_root(c.button),1);
            if (&c==&keep_button_ || &c==&revert_button_) return;
            navigation_[nav_count_++]=&c;
            kbutton_style style=(&c==&sections_[parent] || &c==&sections_[page_]) ? active_style_ : button_style_;
            style.theme_app=key;
            kbutton_set_style(c.button,&style);
            if (auto obj=kgfx_obj_ref(c.text)) obj->fill=ui_rgb(t.text);
        };
        for (auto &c:sections_) SetObjectVisible(kbutton_root(c.button),0);
        static const unsigned primary[]={home_page,0,6,7,11,12,13,14,8};
        unsigned rail_row=0;
        for (unsigned i:primary)
            place(sections_[i],pad,top+rail_row++*step,rail-2*pad,setting_pages[i]);
        DesktopControl *optional[]={&accent_button_,&contrast_button_,&edge_button_,&size_button_,&reset_button_,
            &import_button_,&export_button_,&profiles_button_,&wallpaper_button_,&fit_button_,&override_button_,&hide_dock_,&rotate_,&next_slide_,
            &policy_button_,&mode_button_,&align_button_,&pin_button_,&group_button_,&startup_button_,&scope_,&preview_,&back_,&smooth_,&mouse_reset_,&reverse_,&format_,&open_files_,&app_styles_,&reduce_motion_,&corners_,&shadows_,&blur_,&spacing_,&direction_};
        for (auto c:optional) SetObjectVisible(kbutton_root(c->button),0);
        for(auto &c:options_)SetObjectVisible(kbutton_root(c.button),0);
        for(auto &slider:sliders_)slider.hide();
        auto toggle=[&](DesktopControl &c,unsigned i,int x,int y,int w,const char *name,bool on){
            place(c,x,y,w,name);
            marks_[i].layout(c.text,t,w,bh,on,i>=5 && i<=7);
            kbutton_bind_label(c.button,c.text,ui_rgb(t.text));
        };
        auto row=[&](DesktopControl &c,int n,const char *str) { place(c,left,top+step*n,width,str); };
        SetObjectVisible(kbutton_root(forward_.button),0);
        if (history_.can_move(false) || parent!=page_ || (page_==6 && pick_page_))
            place(back_,left+width-2*bh-pad/2,top,bh,"<");
        if(history_.can_move(true))place(forward_,left+width-bh,top,bh,">");
        label(heading_,left,top,setting_pages[page_],t.text);
        const bool home=page_==home_page;
        bool list=page_==6;
        SetObjectVisible(ktextbox_root(finder_),home);
        ktextbox_set_enabled(finder_,home);
        for (auto &c:home_cards_) SetObjectVisible(kbutton_root(c.button),0);
        SetObjectVisible(ktextbox_root(search_),list);
        ktextbox_set_enabled(search_,list);
        for (auto &c:app_rows_) SetObjectVisible(kbutton_root(c.button),0);
        SetObjectVisible(settings_list_.track,0);
        if (!list && !home) settings_list_.reset();
        if (auto o=kgfx_obj_ref(heading_)) o->u.text.scale=kwindow_ui_text_scale(2);
        const bool color=page_>=1 && page_<=3;
        const bool info=page_==8 || page_==13 || page_==14;
        // Captions identify a destination or input. Detail pages start with controls.
        const char *context=home ? "Search settings and apps (Ctrl+F)" :
            list ? (pick_page_ ? "Choose an app" : "Search apps") :
            page_==10 ? catalog_[theme_index_].name : nullptr;
        SetObjectVisible(subtitle_,context!=nullptr);
        if(context)label(subtitle_,left,top+step,context,t.muted);
        const int header_top=top;
        if(!context)top-=step*3/4;
        auto dropdown=[&](DesktopControl &control,unsigned field,int line){
            bool open=choice_.count && choice_field_==field;
            row(control,line,DockLabel(field));
            kbutton_bind_label(control.button,control.text,ui_rgb(t.text));
            if(!open)return false;
            for(unsigned j=0;j<choice_.count;j++){
                auto &item=options_[j];
                place(item,left+pad,top+(line+1+j)*step,width-2*pad,DockOption(field,j));
                auto style=j==choice_.cursor?active_style_:button_style_;
                style.theme_app=key;
                kbutton_set_style(item.button,&style);
                kbutton_bind_label(item.button,item.text,ui_rgb(t.text));
            }
            return true;
        };
        SetObjectVisible(accent_image_,page_==accent_page);
        switch(page_) {
        case accent_page: {
            if(accent_image_.idx<0){
                accent_image_=kgfx_obj_add_image(&accent_pad_.pixels[0][0],AccentPad::Width,AccentPad::Height,
                                                  0,0,AccentPad::Width);
                kgfx_obj_set_parent(accent_image_,kwindow_root(settings_));
                kgfx_obj_set_clip_to_parent(accent_image_,1);
                kgfx_image_set_sample_mode(accent_image_,KGFX_IMAGE_SAMPLE_BILINEAR);
            }
            if(refill){
                sacx_theme current;
                ui_theme_get(0,&current);
                accent_pad_.colour.set(current.accent);
                accent_pad_.paint();
                kgfx_image_touch(accent_image_);
            }
            if(auto panel=kgfx_obj_ref(accent_image_)){
                auto &im=panel->u.image;
                im.x=left;im.y=top+2*step;im.w=half;im.h=6*step;panel->z=3;
            }
            place(preview_,left+half+pad,top+7*step,half,"Preview colour");
            break;
        }
        case 0: {
            const unsigned sub[]={9,1,2,3,4};
            unsigned pos=2;
            for (unsigned i:sub) row(sections_[i],pos++,setting_pages[i]);
            place(sections_[5],left,top+7*step,half,"Dock");
            place(sections_[effects_page],left+half+pad,top+7*step,half,"Visual effects");
            place(sections_[accent_page],left,top+8*step,half,"Accent colour");
            place(app_styles_,left+half+pad,top+8*step,half,"App overrides");
            place(spacing_,left,top+9*step,half,desk_.layout.spacing==0?"Icons: Compact":
                desk_.layout.spacing==1?"Icons: Standard":"Icons: Spacious");
            place(direction_,left+half+pad,top+9*step,half,(desk_.layout.across&DeskLayout::Rows)?"Arrange by row":"Arrange by column");
            break;
        }
        case effects_page: {
            const auto &e=appearance_.effects;
            auto resolved=ui_effects_resolve(e);
            toggle(corners_,0,left,top+2*step,half,"Round corners",resolved.window_radius || resolved.control_radius);
            toggle(shadows_,1,left+half+pad,top+2*step,half,"Shadows",resolved.shadow);
            toggle(reduce_motion_,2,left,top+3*step,half,"Reduce motion",e.reduced);
            toggle(blur_,3,left+half+pad,top+3*step,half,"Glass blur",e.blur);
            break;
        }
        case 9:
            if(choice_.count){
                dropdown(choice_field_==4?fit_button_:rotate_,choice_field_,2);
                break;
            }
            row(accent_button_,2,"Accent");
            toggle(contrast_button_,8,left,top+3*step,width,"High contrast",appearance_.contrast);
            row(wallpaper_button_,4,"Choose wallpaper...");
            dropdown(fit_button_,4,5);
            dropdown(rotate_,5,6);
            row(next_slide_,7,"Next wallpaper");
            row(reset_button_,8,"Reset desktop, dock and app styles to Graphite");
            break;
        case 1: case 2: case 3: {
            uint32_t n=0;
            append_text(scope_label_,sizeof(scope_label_),&n,app_scope_ ? "Editing: " : "System / choose app");
            if (app_scope_) append_text(scope_label_,sizeof(scope_label_),&n,catalog_[theme_index_].name);
            scope_label_[n]=0;
            place(scope_,left,top+step*2,half,scope_label_);
            place(preview_,left+half+pad,top+step*2,half,"Preview colours");
            break;
        }
        case 4:
            row(preview_,2,"Preview dimensions");
            break;
        case 5: {
            DesktopControl *fields[]={&edge_button_,&size_button_,&mode_button_,&align_button_};
            for(unsigned i=0;i<4;i++){
                if(dropdown(*fields[i],i,2+i))break;
            }
            if(!choice_.count){
                toggle(group_button_,5,left,top+6*step,width,"Group windows",!appearance_.ungroup);
                toggle(hide_dock_,4,left,top+7*step,width,"Auto-hide dock",appearance_.options&1);
            }
            break;
        }
        case home_page:
            ktextbox_set_bounds(finder_,left,top+2*step,width,bh);
            if (!HomeResults()) {
                LayoutHome(left,top+step*3,width,step,pad,t);
                break;
            }
            [[fallthrough]];
        case 6:
            app_left_=left; app_top_=top+3*step; app_width_=width; app_step_=step;
            app_height_=bh; app_track_width_=px(t.scrollbar_width+4);
            if (!home) ktextbox_set_bounds(search_,left,top+2*step,width,bh);
            LayoutApps();
            break;
        case 10: {
            row(pin_button_,2,"Pin");
            if(dropdown(override_button_,6,3))break;
            auto rule=ThemeRule(false);
            toggle(policy_button_,9,left,top+4*step,width,"Enforce my theme",rule && rule->enforce);
            for (unsigned i=1;i<=3;++i) row(sections_[i],4+i,setting_pages[i]);
            row(startup_button_,8,"Open at startup");
            break;
        }
        case 11:
            toggle(reverse_,6,left,top+5*step,width,"Reverse scrolling",appearance_.prefs.reverse);
            toggle(smooth_,10,left,top+6*step,width,"Scroll animation",appearance_.prefs.smooth());
            row(preview_,7,"Preview speeds");
            row(mouse_reset_,8,"Reset mouse settings");
            break;
        case 12:
            toggle(format_,7,left,top+5*step,width,"12-hour clock",appearance_.prefs.twelve);
            row(preview_,7,"Preview time offset");
            break;
        case 13:
            RefreshServices();
            break;
        case 14:
            RefreshServices();
            row(open_files_,8,"Open Files");
            break;
        case 7:
            row(profiles_button_,2,"Manage profiles and passwords");
            row(import_button_,4,"Import theme...");
            row(export_button_,5,"Export theme...");
            break;
        case 8:
            RefreshDevice();
            break;
        }
        static const char *names[]={"Background","Surface","Title bar","Border","Text","Muted text",
            "Accent","Button","Hover","Pressed","Disabled","Selected",
            "Selection","Text field","Focused field","Danger","Track","Thumb"};
        static const char *units[]={"Dock height (44-96 px)","Dock gap (2-10 px)","Item width (68-240 px)",
            "Window border (1-4 px)","Scrollbar (3-12 px)","Tooltip delay (100-3000 ms)"};
        sacx_theme sample;
        ui_theme_get(app_scope_ ? catalog_[theme_index_].key : 0,&sample);
        ui_theme_rule *rule=app_scope_ ? ThemeRule(false) : nullptr;
        const auto *palette=!app_scope_ ? &appearance_.custom.colors[0] :
            rule ? &appearance_.custom.colors[1+(rule-appearance_.rules)] : nullptr;
        for (unsigned i=0;i<6;++i)
        {
            int y=top+(3+i)*step;
            if(page_==effects_page)y+=step-i*step/12;
            bool editable=i<EditCount();
            SetObjectVisible(rows_[i],editable || info);
            SetObjectVisible(chips_[i],color || (page_==accent_page && !i));
            SetObjectVisible(ktextbox_root(edits_[i]),editable);
            ktextbox_set_enabled(edits_[i],editable);
            if (info) label(rows_[i],left,y,row_text_[i],t.text);
            if (!editable) continue;
            if(page_!=accent_page)ktextbox_set_bounds(edits_[i],left+width*2/3,y,width-width*2/3,bh);
            char value[16]={};
            uint32_t n=0;
            if(page_==accent_page){
                static const char *const channels[]={"Hex","Red","Green","Blue"};
                uint32_t picked=accent_pad_.colour.rgb;
                copy_text(row_text_[i],96,channels[i]);
                int start=left+half+pad,offset=half/3;
                ktextbox_set_bounds(edits_[i],start+offset,y,half-offset,bh);
                if(!i){
                    setting_hex(value,picked);
                    if(auto chip=kgfx_obj_ref(chips_[0])){
                        chip->fill=ui_rgb(picked);chip->outline=ui_rgb(t.border);chip->outline_width=1;
                        chip->u.rect.x=start;chip->u.rect.y=top+2*step;
                        chip->u.rect.w=half;chip->u.rect.h=bh;
                    }
                }else append_decimal(value,sizeof value,&n,(picked>>(8*(3-i)))&255);
            }else if (page_==effects_page) {
                const char *labels[]={"Window radius (px)","Control radius (px)",
                    "Shadow spread (px)","Opacity (40-100%)",
                    "Button fade (ms)","Window motion (ms)"};
                copy_text(row_text_[i],96,labels[i]);
                append_decimal(value,sizeof(value),&n,*effect_field(appearance_.effects,i));
            } else if (page_==11) {
                copy_text(row_text_[i],96,i?"Scroll speed (%)":"Pointer speed (%)");
                append_decimal(value,sizeof(value),&n,appearance_.prefs.percent(i));
            } else if (page_==12) {
                copy_text(row_text_[i],96,"UTC offset (+HH:MM)");
                int m=appearance_.prefs.offset;
                value[0]=m<0?'-':'+';
                if (m<0) m=-m;
                format_hm(value+1,m/60,m%60);
            } else if (color) {
                unsigned index=(page_-1)*6+i;
                uint32_t actual=*ui_theme_color(&sample,index);
                append_text(row_text_[i],sizeof(row_text_[i]),&n,names[index]);
                append_text(row_text_[i],sizeof(row_text_[i]),&n,"   ");
                setting_hex(row_text_[i]+n,actual);
                if (palette && (palette->mask & (1u<<index))) setting_hex(value,palette->rgb[index]);
                if (auto o=kgfx_obj_ref(chips_[i])) {
                    o->fill=ui_rgb(actual); o->outline=ui_rgb(t.border); o->outline_width=1;
                    o->u.rect.x=left+width*2/3-bh-pad; o->u.rect.y=y;
                    o->u.rect.w=o->u.rect.h=bh;
                }
            } else {
                copy_text(row_text_[i],sizeof(row_text_[i]),units[i]);
                uint16_t v=*setting_metric(appearance_.custom,i);
                if (v) append_decimal(value,sizeof(value),&n,v);
            }
            if(page_==effects_page || page_==11 || page_==4){
                static const int limits[]={20,12,20,100,400,450};
                int edit=px(76);
                int measured=(int)ktext_measure_line_px(font_,row_text_[i],kwindow_ui_text_scale(1),0);
                int start=width*2/5;
                if(start<measured+pad)start=measured+pad;
                int v=page_==11?appearance_.prefs.percent(i):*effect_field(appearance_.effects,i);
                if(page_==4){
                    const int heights[]={58,48,72};
                    const int defaults[]={heights[appearance_.bar_size],6,appearance_.dock_mode==1?78:144,
                                          t.border_width,t.scrollbar_width,t.tooltip_delay_ms};
                    v=*setting_metric(appearance_.custom,i);
                    if(!v)v=defaults[i];
                }
                sliders_[i].layout(left+start,y,width-start-edit-pad,bh,t,
                    page_==4?setting_min[i]:page_==11?25:i==3?40:0,
                    page_==4?setting_max[i]:page_==11?500:limits[i],v);
                ktextbox_set_bounds(edits_[i],left+width-edit,y,edit,bh);
            }
            label(rows_[i],page_==accent_page?left+half+pad:left,
                  y+(bh-(int)ktext_line_height(font_,kwindow_ui_text_scale(1),0))/2,row_text_[i],t.text);
            if (refill) {
                ktextbox_set_text(edits_[i],value);
                copy_text(applied_[i],17,value);
                copy_text(observed_[i],17,value);
            }
        }
        top=header_top;
        label(feedback_,left,top+9*step,field_error_ ? field_error_ :
            (list || HomeResults()) ? range_ : confirm_deadline_ ? "Preview active    /    Esc to revert" :
            page_==effects_page && appearance_.contrast ? "High contrast keeps panels opaque." : "",
            field_error_ ? t.danger : t.muted);
        place(keep_button_,left,top+10*step,half,"Keep");
        preview_time_.layout(px(5),bh-px(5),half-2*px(5),px(3),t);
        place(revert_button_,left+half+pad,top+10*step,half,"Revert");
        if(!confirm_deadline_){
            auto safe=button_style_;
            safe.theme_role=KBUTTON_CUSTOM;
            kbutton_set_style(keep_button_.button,&safe);
            kbutton_set_style(revert_button_.button,&safe);
        }
        SetObjectVisible(kbutton_root(keep_button_.button),!!confirm_deadline_);
        SetObjectVisible(kbutton_root(revert_button_.button),!!confirm_deadline_);
        place(save_button_,pad,top+10*step,rail-2*pad,"Save settings");
    }

    void DesktopShell::SubmitField(ktextbox_handle, const char *, void *user)
    {
        static_cast<DesktopShell *>(user)->PreviewFields();
    }

    bool DesktopShell::FieldsChanged() const
    {
        if (EditCount())
            for (unsigned i=0;i<EditCount();++i)
                if (strcmp(applied_[i],ktextbox_text(edits_[i]))) return true;
        return false;
    }

    void DesktopShell::PreviewFields(bool automatic)
    {
        preview_at_=0;
        if(page_==accent_page){ReadAccent();return;}
        if (page_==effects_page) { PreviewEffects(); return; }
        if (page_==11 || page_==12) { PreviewSystem(); return; }
        if (page_<1 || page_>4) return;
        if (!FieldsChanged()) {
            field_error_=nullptr;
            LayoutSettings(false);
            return;
        }
        bool color=page_!=4, any=false;
        uint32_t numbers[6]={};
        for (unsigned i=0;i<6;++i) {
            const char *s=ktextbox_text(edits_[i]);
            if (!parse_setting(s,color,i,numbers[i])) {
                field_error_=color ? "Invalid colour. Use six hex digits or leave blank." :
                                     "Value must be a whole number in the range shown.";
                LayoutSettings(false);
                if (!automatic) ktextbox_set_focus(edits_[i],1);
                return;
            }
            any |= !!*s;
        }
        DesktopAppearance before=appearance_;
        ui_custom_palette *p=&appearance_.custom.colors[0];
        if (color && app_scope_) {
            ui_theme_rule *rule=ThemeRule(any);
            if (!rule) {
                field_error_=any ? "App override limit reached (16)    /    Esc to discard" : "This app already uses the default colours.";
                LayoutSettings(false);
                return;
            }
            p=&appearance_.custom.colors[1+(rule-appearance_.rules)];
        }
        for (unsigned i=0;i<6;++i) {
            if (color) {
                unsigned index=(page_-1)*6+i;
                if (*ktextbox_text(edits_[i])) p->mask |= 1u<<index;
                else p->mask &= ~(1u<<index);
                p->rgb[index]=numbers[i];
            } else *setting_metric(appearance_.custom,i)=(uint16_t)numbers[i];
        }
        if (!confirm_deadline_) previous_appearance_=before;
        confirm_deadline_=dihos_time_monotonic_ms()+15000;
        field_error_=nullptr;
        ApplyAppearance();
        Layout();
        for (unsigned i=0;i<6;++i) {
            copy_text(applied_[i],17,ktextbox_text(edits_[i]));
            copy_text(observed_[i],17,applied_[i]);
        }
        LayoutSettings(false);
        UpdateSettings();
    }

    void DesktopShell::RefreshDevice()
    {
        uint64_t now=dihos_time_monotonic_ms();
        device_refresh_=now+1000;
        const kfb *fb=kgfx_info();
        pmem_stats stats={};
        pmem_get_stats(&stats);
        static cpu_info_snapshot cpu;
        cpu_info_get(&cpu);
        copy_text(row_text_[0],96,"DIHOS    /    ARM64");
        auto line=[&](unsigned i,const char *name,uint64_t value,const char *suffix) {
            uint32_t n=0;
            append_text(row_text_[i],96,&n,name);
            append_decimal(row_text_[i],96,&n,value);
            append_text(row_text_[i],96,&n,suffix);
            row_text_[i][n]=0;
            return n;
        };
        if (cpu.acpi_madt_found) line(1,"Enabled CPU cores    ",cpu.enabled_count,"");
        else copy_text(row_text_[1],96,"CPU core count unavailable");
        line(2,"Managed memory    ",stats.total_pages*stats.page_size/1048576," MiB");
        line(3,"Free memory    ",stats.free_pages*stats.page_size/1048576," MiB");
        if (fb) {
            uint32_t n=line(4,"Display    ",fb->width," x ");
            append_decimal(row_text_[4],96,&n,fb->height);
            row_text_[4][n]=0;
        }
        uint32_t n=line(5,"Uptime    ",now/60000," min ");
        append_decimal(row_text_[5],96,&n,(now/1000)%60);
        append_text(row_text_[5],96,&n," s");
        row_text_[5][n]=0;
    }
