    uint32_t DesktopShell::DockPin(uint32_t key) const
    {
        for (uint32_t i = 0; i < 16; ++i)
            if (appearance_.pins[i] == key) return i;
        return 16;
    }

    static const kimg *generic_window_icon(bool small)
    {
        if(small){
            if(auto icon=ui_icon_asset(UiIcon::ic_window))return icon;
            return ui_icon_asset(UiIcon::ic_windows);
        }
        static kimg icon={};
        static bool checked=false;
        if(!checked){
            checked=true;
            const char *path="0:/OS/System/Images/Desktop/window.bmp";
            if(dock_icon_size(path,32))
                kimg_load_bmp_flags(&icon,path,KIMG_BMP_FLAG_MAGENTA_TRANSPARENT);
        }
        return icon.px?&icon:nullptr;
    }

#include "desktop_app_icons.inc"

    void DesktopShell::PlaceAppIcon(DesktopControl &row,DesktopEntry *entry,const kimg *asset)
    {
        auto label=kgfx_obj_ref(row.text);
        auto root=kbutton_root(row.button);
        auto box=kgfx_obj_ref(root);
        if(!label || !box)return;
        auto image=kgfx_obj_ref(row.app_image);
        if(image)image->visible=0;
        if(entry){
            LoadDockIcon(*entry);
            asset=&entry->dock_icon;
        }
        if(!asset || !asset->px)return;
        const auto &src=*asset;
        int pad=kwindow_ui_scale_i32(8),gap=kwindow_ui_scale_i32(6);
        int height=box->u.rect.h;
        int room=(int)box->u.rect.w-2*pad-gap-
            (int)ktext_measure_line_px(font_,label->u.text.text,label->u.text.scale,0);
        int side=ui_icon_side(kwindow_ui_scale_i32(32),kwindow_ui_scale_i32(4),room,height);
        if(!side)return;
        if(image && image->u.image.argb!=src.px){
            kgfx_obj_destroy(row.app_image);
            image=nullptr;
        }
        if(!image){
            row.app_image=kgfx_obj_add_image(src.px,src.w,src.h,0,0,src.w);
            image=kgfx_obj_ref(row.app_image);
            if(!image)return;
            kgfx_obj_set_parent(row.app_image,root);
            kgfx_obj_set_clip_to_parent(row.app_image,1);
            image->z=1;
        }
        auto fit=desk_icon_size(src.w,src.h,side);
        kgfx_image_set_sample_mode(row.app_image,fit.w%src.w || fit.h%src.h ?
                                   KGFX_IMAGE_SAMPLE_SHARP:KGFX_IMAGE_SAMPLE_NEAREST);
        image->visible=1;
        image->u.image.w=fit.w;image->u.image.h=fit.h;
        image->u.image.x=pad+(side-(int)fit.w)/2;
        image->u.image.y=(height-(int)fit.h)/2;
        label->u.text.x=pad+side+gap;
    }

    void DesktopShell::DockClick(kbutton_handle button, void *user)
    {
        DesktopShell &s = *static_cast<DesktopShell *>(user);
        if(s.desk_.suppress_click)return;
        for (auto &slot : s.dock_)
        {
            if (slot.control.button.idx != button.idx) continue;
            if (!slot.running && slot.catalog < s.catalog_count_)
                s.LaunchEntry(s.catalog_[slot.catalog]);
            else if (slot.running && kwindow_app_key(slot.target) == slot.key)
            {
                if (slot.minimize && kwindow_focused(slot.target)) kwindow_minimize(slot.target);
                else kwindow_raise(slot.target);
            }
            s.dock_poll_ = 0;
            return;
        }
    }

    void DesktopShell::LayoutDock(bool vertical, uint32_t bar)
    {
        if (!font_) return;
        DockModel model = {};
        for (uint32_t pin : appearance_.pins)
            if (pin)
                for (uint32_t i = 0; i < catalog_count_; ++i)
                    if (catalog_[i].key == pin) { model.pin(pin); break; }

        kwindow_handle windows[kCatalogCapacity];
        uint32_t total = kwindow_list_open(windows, kCatalogCapacity, 1);
        kwindow_handle active = kwindow_front_window();
        // Modal dialogs share their owner's dock entry.
        for (uint32_t depth = 0; depth < total && active.idx >= 0; ++depth)
        {
            const auto parent = kwindow_modal_parent(active);
            if (parent.idx < 0) break;
            active = parent;
        }
        for (uint32_t i = 1; i < total; ++i)
        {
            kwindow_handle item = windows[i];
            uint32_t j = i;
            while (j && windows[j-1].idx > item.idx)
            {
                windows[j] = windows[j-1];
                --j;
            }
            windows[j] = item;
        }
        for (uint32_t i = 0; i < total; ++i)
        {
            kwindow_handle w = windows[i];
            if (w.idx == launcher_.idx || w.idx == quick_.idx || w.idx == notifications_.idx ||
                kwindow_modal_parent(w).idx >= 0) continue;
            model.add(kwindow_app_key(w), i, w.idx == active.idx, !kwindow_minimized(w), appearance_.ungroup);
        }

        const uint32_t length = vertical ? last_screen_h_ : last_screen_w_;
        uint32_t gap = appearance_.custom.gap ? kwindow_ui_scale_u32(appearance_.custom.gap) : kwindow_ui_scale_u32(5)+1;
        if (gap > bar/4) gap = bar/4;
        if (!gap) gap = 1;
        if (length < 10 * gap || bar <= 2 * gap) return;
        const uint32_t cross = bar - 2 * gap;
        const uint32_t preferred = kwindow_ui_scale_u32(vertical ? 45 : 82);
        const uint32_t fixed = preferred < (length-7*gap)/6 ? preferred : (length-7*gap)/6;
        const uint32_t step = fixed + gap;
        const uint32_t space = length - 5*step - 2*gap;
        const uint32_t desired = kwindow_ui_scale_u32(vertical ? 54 : appearance_.custom.width ? appearance_.custom.width : appearance_.dock_mode == 1 ? 78 : 144);
        const uint32_t minimum = kwindow_ui_scale_u32(vertical ? 36 : 68);
        const auto geom = dock_geometry(space, gap, desired, minimum,
            model.count > kDockCapacity ? kDockCapacity : model.count, appearance_.alignment);
        auto place = [&](DesktopControl &c, uint32_t offset, uint32_t size, const char *label) {
            layout_desktop_control(c, font_, vertical ? gap : offset, vertical ? offset : gap,
                                   vertical ? cross : size, vertical ? size : cross, label);
        };
        place(launcher_button_, gap, fixed, "Apps");
        place(windows_button_, length - 4*step, fixed, model.count > geom.visible ? "More..." : "Windows");
        uint32_t pos=0;
        unsigned total_unread=alerts.unread();
        append_text(alert_count_,sizeof alert_count_,&pos,vertical && total_unread?"! ":"Alerts");
        if(total_unread){
            if(!vertical)alert_count_[pos++]=' ';
            append_decimal(alert_count_,sizeof alert_count_,&pos,total_unread);
        }
        alert_count_[pos]=0;
        place(notifications_button_, length - 2*step, fixed, alert_count_);
        place(quick_button_, length - 3*step, fixed, "Controls");
        place(clock_button_, length - step, fixed, clock_label_);
        auto symbol=[&](DesktopControl &c,UiIcon icon,bool keep_label=false){
            if(appearance_.dock_mode==2)icon=UiIcon::none;
            place_ui_icon(c.art,icon,kbutton_root(c.button),c.text,
                keep_label?IconLayout::Center:IconLayout::Only);
        };
        symbol(launcher_button_,UiIcon::ic_apps);
        symbol(quick_button_,UiIcon::ic_controls);
        symbol(windows_button_,model.count>geom.visible?UiIcon::none:UiIcon::ic_windows);
        symbol(notifications_button_,UiIcon::ic_alerts,total_unread!=0);

        const uint32_t scale = kwindow_ui_text_scale(1);
        const uint32_t line = ktext_line_height(font_,scale,0);
        for (uint32_t i = 0; i < kDockCapacity; ++i)
        {
            DockSlot &slot = dock_[i];
            kgfx_obj_handle root = kbutton_root(slot.control.button);
            SetObjectVisible(root, i < geom.visible);
            if (i >= geom.visible) continue;
            const DockGroup &g = model.items[i];
            slot.key = g.key;
            slot.running = g.count != 0;
            slot.minimize = g.count == 1 && g.focused;
            slot.target = g.count ? windows[g.target] : kwindow_handle{-1,0};
            slot.catalog = 0;
            while (slot.catalog < catalog_count_ && catalog_[slot.catalog].key != g.key) ++slot.catalog;
            DesktopEntry *entry = slot.catalog < catalog_count_ ? &catalog_[slot.catalog] : nullptr;
            if (entry && appearance_.dock_mode != 2) LoadDockIcon(*entry);
            const bool icon = entry && entry->dock_icon.px && appearance_.dock_mode != 2;
            if (slot.image.idx >= 0 && (!icon || slot.icon_key != g.key))
            {
                kgfx_obj_destroy(slot.image);
                slot.image.idx = -1;
            }
            if (icon && slot.image.idx < 0)
            {
                const kimg &img = entry->dock_icon;
                slot.image = kgfx_obj_add_image(img.px,img.w,img.h,0,0,img.w);
                slot.icon_key = g.key;
                if (slot.image.idx >= 0)
                {
                    kgfx_obj_set_parent(slot.image,root);
                    kgfx_image_set_sample_mode(slot.image,KGFX_IMAGE_SAMPLE_NEAREST);
                    kgfx_obj_set_clip_to_parent(slot.image,1);
                    kgfx_obj_ref(slot.image)->z = 1;
                }
            }
            const uint32_t w = vertical ? cross : geom.width;
            const uint32_t h = vertical ? geom.width : cross;
            const unsigned count=g.key?alerts.unread(g.key):0;
            if(auto badge=kgfx_obj_ref(slot.badge)){
                unsigned side=line+2;
                badge->visible=count && w>side && h>=side;
                badge->u.rect.x=w>side?w-side-1:0;
                badge->u.rect.y=0;
                badge->u.rect.w=badge->u.rect.h=side;
                if(auto digit=kgfx_obj_ref(slot.number)){
                    digit->u.text.x=side/2;
                    digit->u.text.y=1;
                    slot.digits[0]='0'+count;
                    slot.digits[1]=0;
                    kgfx_text_set(slot.number,slot.digits);
                }
            }
            if (kgfx_obj *mark = kgfx_obj_ref(slot.indicator))
            {
                mark->visible = slot.running;
                mark->fill = g.visible ? active_style_.outline : rgb(150,160,176);
                const uint32_t span = (vertical ? h : w) / (g.focused ? 3 : 6);
                mark->u.rect.w = vertical ? 2 : span;
                mark->u.rect.h = vertical ? span : 2;
                mark->u.rect.x = vertical ? (appearance_.edge == 2 ? w-3 : 1) : (w-span)/2;
                mark->u.rect.y = vertical ? (h-span)/2 : (appearance_.edge == 1 ? 1 : h-3);
            }
            const bool has_icon = slot.image.idx >= 0;
            const bool compact = has_icon && appearance_.dock_mode == 1;
            const bool stack = vertical && !compact && h > line + 12;
            uint32_t side = stack ? h-line-4 : h > 4 ? h-4 : 1;
            uint32_t limit = compact || stack ? (w>4?w-4:1) : w/2;
            if (side > limit) side = limit;
            if (has_icon)
            {
                kgfx_obj *image = kgfx_obj_ref(slot.image);
                const kimg &src = entry->dock_icon;
                auto fit = desk_icon_size(src.w,src.h,side);
                uint32_t iw = fit.w, ih = fit.h;
                kgfx_image_set_sample_mode(slot.image,KGFX_IMAGE_SAMPLE_SHARP);
                kgfx_image_set_size(slot.image,iw,ih);
                image->u.image.x = compact || stack ? (w-iw)/2 : 4+(side-iw)/2;
                image->u.image.y = stack ? 2+(side-ih)/2 : (h-ih)/2;
            }
            const uint32_t inset = has_icon && !stack && !compact ? side+6 : 0;
            const char *name = entry ? entry->name : "";
            if (g.count && (!entry || appearance_.ungroup)) name = kwindow_title(windows[g.first]);
            if (!name || !*name) name = entry ? entry->name : "Window";
            char suffix[16] = {};
            uint32_t n = 0;
            if (g.count > 1)
            {
                if (!compact) append_text(suffix,sizeof(suffix),&n," ");
                append_decimal(suffix,sizeof(suffix),&n,g.count);
            }
            copy_text(slot.label,sizeof(slot.label)-sizeof(suffix), compact ? "" : name);
            n = (uint32_t)strlen(slot.label);
            const unsigned margin=count && !compact && !stack && w>line+2?line+2:0;
            const uint32_t reserved = inset + margin + 8 + ktext_measure_line_px(font_,suffix,scale,0);
            while (n && ktext_measure_line_px(font_,slot.label,scale,0)+reserved > w)
            {
                do { --n; } while (n && ((uint8_t)slot.label[n] & 0xc0) == 0x80);
                slot.label[n] = 0;
            }
            append_text(slot.label,sizeof(slot.label),&n,suffix);
            slot.label[n] = 0;
            place(slot.control, gap+step+geom.start+i*(geom.width+gap),geom.width,slot.label);
            auto dock_style=PopupStyle(g.focused);
            kbutton_set_style(slot.control.button,&dock_style);
            if (kgfx_obj *label = kgfx_obj_ref(slot.control.text))
            {
                label->u.text.x = compact ? (count?8:w-8) : (w+inset-margin)/2;
                if (stack && has_icon) label->u.text.y = h-line-2;
                if (compact) label->u.text.y = 2;
                label->alpha = !g.count ? 150 : g.visible ? 255 : 190;
            }
        }
    }
