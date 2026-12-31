    void DesktopShell::FocusFinder()
    {
        if (FieldsChanged()) {
            PreviewFields();
            if (FieldsChanged()) return;
        }
        if (page_!=home_page) ShowPage(home_page);
        ktextbox_set_focus(finder_,1);
        ktextbox_select(finder_,0,(uint32_t)strlen(ktextbox_text(finder_)));
    }

    void DesktopShell::LayoutHome(int left,int top,int width,int step,int pad,const sacx_theme &t)
    {
        const int w=(width-pad)/2, h=step*2-pad/2;
        const char *titles[]={"DIHOS   /   ARM64","Network","Storage","Personalisation","Applications","Time & date"};
        const UiIcon icons[]={UiIcon::ic_device,UiIcon::ic_network,UiIcon::ic_storage,
            UiIcon::ic_personalisation,UiIcon::ic_apps,UiIcon::ic_clock};
        for (unsigned i=0;i<6;++i) {
            auto &card=home_cards_[i];
            layout_desktop_control(card,font_,left+(int)(i%2)*(w+pad),top+(int)(i/2)*2*step,w,h,titles[i]);
            SetObjectVisible(kbutton_root(card.button),1);
            navigation_[nav_count_++]=&card;
            auto style=button_style_;
            style.theme_app=ui_theme_key("Settings");
            kbutton_set_style(card.button,&style);
            place_ui_icon(card.art,icons[i],kbutton_root(card.button),card.text,IconLayout::Leading);
            if (auto title=kgfx_obj_ref(card.text)) {
                title->u.text.align=KTEXT_ALIGN_LEFT;
                title->u.text.y=h/6;
                auto image=card.art.icon==UiIcon::none?nullptr:kgfx_obj_ref(card.art.image);
                if(image && image->visible){
                    int line=ktext_line_height(font_,title->u.text.scale,0);
                    int side=(int)image->u.image.h;
                    if(side>h/2-2)side=h/2-2;
                    image->u.image.w=image->u.image.h=side;
                    image->u.image.y=(h/2-side)/2;
                    title->u.text.y=(h/2-line)/2;
                }else title->u.text.x=pad;
                title->fill=ui_rgb(i==0 ? t.accent : t.text);
            }
            if (auto detail=kgfx_obj_ref(home_details_[i])) {
                detail->u.text.x=pad; detail->u.text.y=h/2;
                detail->fill=ui_rgb(t.muted);
                kgfx_text_set(home_details_[i],home_values_[i]);
            }
            if (i==0 || i==2) {
                unsigned m=i/2;
                home_usage_[m].layout(pad,h-pad/2,w-2*pad,kwindow_ui_scale_u32(3),t);
            }
        }
        RefreshHome();
    }

    void DesktopShell::RefreshHome()
    {
        home_refresh_=dihos_time_monotonic_ms()+1500;
        auto usage=[&](unsigned row,uint64_t total,uint64_t available,bool known,const char *unit) {
            char *out=home_values_[row];
            uint32_t n=0;
            known=known && total && available<=total;
            if (known) {
                append_decimal(out,96,&n,(total-available)/1048576);
                append_text(out,96,&n," / ");
            }
            if (total) {
                append_decimal(out,96,&n,total/1048576);
                append_text(out,96,&n,unit);
                if (known) append_text(out,96,&n," used");
                out[n]=0;
            } else copy_text(out,96,"Unavailable");
            home_usage_[row/2].paint(known?total-available:0,known?total:0);
        };
        pmem_stats memory={};
        pmem_get_stats(&memory);
        usage(0,memory.total_pages*memory.page_size,memory.free_pages*memory.page_size,true," MiB RAM");
        knet_link_status link={};
        knet_link_get_status(&link);
        uint32_t n=0;
        append_text(home_values_[1],96,&n,link.online ? "Connected" : "Disconnected");
        if (link.driver[0]) {
            append_text(home_values_[1],96,&n,"   /   ");
            append_text(home_values_[1],96,&n,link.driver);
        }
        home_values_[1][n]=0;
        kfile_volume_info volume={};
        kfile_volume_snapshot(&volume);
        usage(2,volume.capacity,volume.available,volume.free_known," MiB");
        copy_text(home_values_[3],96,"Colours, wallpaper and dock");
        unsigned pinned=0;
        for (unsigned i=0;i<catalog_count_;++i)
            if (DockPin(catalog_[i].key)<16) ++pinned;
        n=0;
        append_decimal(home_values_[4],96,&n,catalog_count_);
        append_text(home_values_[4],96,&n," apps   /   ");
        append_decimal(home_values_[4],96,&n,pinned);
        append_text(home_values_[4],96,&n," pinned");
        home_values_[4][n]=0;
        n=0;
        append_text(home_values_[5],96,&n,clock_label_);
        int offset=appearance_.prefs.offset;
        append_text(home_values_[5],96,&n,offset<0 ? "   UTC-" : "   UTC+");
        if (offset<0) offset=-offset;
        format_hm(home_values_[5]+n,offset/60,offset%60);
    }
