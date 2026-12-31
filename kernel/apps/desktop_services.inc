    void DesktopShell::PreviewSystem()
    {
        if (!FieldsChanged()) {
            field_error_=nullptr;
            LayoutSettings(false);
            return;
        }
        const char *value=ktextbox_text(edits_[0]);
        DesktopPreferences next=appearance_.prefs;
        field_error_=nullptr;
        if (page_==11) {
            uint16_t scroll=0;
            if(!parse_speed(value,next.speed))field_error_="Pointer speed must be 25-500%";
            else if(!parse_speed(ktextbox_text(edits_[1]),scroll))field_error_="Scroll speed must be 25-500%";
            else next.scroll=(next.scroll & DesktopPreferences::instant)|scroll;
        } else if (!parse_offset(value,next.offset))
            field_error_="UTC offset must be between -12:00 and +14:00";
        if (field_error_) {
            LayoutSettings(false);
            return;
        }
        if (!confirm_deadline_) previous_appearance_=appearance_;
        confirm_deadline_=dihos_time_monotonic_ms()+15000;
        appearance_.prefs=next;
        for(unsigned i=0;i<EditCount();++i){
            copy_text(applied_[i],17,ktextbox_text(edits_[i]));
            copy_text(observed_[i],17,applied_[i]);
        }
        ApplyAppearance();
        UpdateSettings();
    }

    void DesktopShell::RefreshServices()
    {
        device_refresh_=dihos_time_monotonic_ms()+1000;
        for (auto &line:row_text_) line[0]=0;
        auto number=[&](unsigned i,const char *prefix,uint64_t value,const char *suffix) {
            uint32_t n=0;
            append_text(row_text_[i],96,&n,prefix);
            append_decimal(row_text_[i],96,&n,value);
            append_text(row_text_[i],96,&n,suffix);
            row_text_[i][n]=0;
        };
        if (page_==13) {
            knet_link_status link={};
            knet_link_get_status(&link);
            copy_text(row_text_[0],96,link.online ? "Link connected" : "Link disconnected");
            copy_text(row_text_[1],96,link.driver[0] ? link.driver : "No adapter reported");
            copy_text(row_text_[2],70,link.detail);
            if (link.mtu) number(3,"MTU    ",link.mtu," bytes");
            if (link.online) {
                uint32_t n=0;
                append_text(row_text_[4],96,&n,"MAC address    ");
                for (unsigned j=0;j<6;++j) {
                    if (j) row_text_[4][n++]=':';
                    row_text_[4][n++]="0123456789ABCDEF"[link.mac[j]>>4];
                    row_text_[4][n++]="0123456789ABCDEF"[link.mac[j]&15];
                }
                row_text_[4][n]=0;
            }
        } else if (page_==14) {
            kfile_volume_info vol={};
            if (kfile_volume_snapshot(&vol)) {
                copy_text(row_text_[0],96,"System volume unavailable");
                return;
            }
            static const char *types[]={"Unknown","FAT12","FAT16","FAT32","exFAT"};
            copy_text(row_text_[0],96,types[vol.type<=FS_EXFAT ? vol.type : 0]);
            number(1,"Data capacity    ",vol.capacity/1048576," MiB");
            if (vol.free_known) number(2,"Available    ",vol.available/1048576," MiB");
            else copy_text(row_text_[2],96,"Available space not reported");
            number(3,"Allocation unit    ",vol.cluster_bytes," bytes");
            copy_text(row_text_[4],96,kfile_storage_writable() ? "Write support enabled" : "Read only");
        }
    }
