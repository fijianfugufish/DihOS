void DesktopShell::RefreshAlerts()
{
    alert_revision_=alerts.revision;
    dock_poll_=0;
    if(notifications_.idx<0)return;
    alert_clear_.refresh(alerts.revision);
    static const char *const tabs[]={"All","Unread","Read"};
    unsigned tab=alert_tabs_.selected;
    alert_tabs_.layout(font_,48,tabs,tab,PopupStyle(),PopupStyle(true));
    alert_view_.rebuild(alerts,tab);
    unsigned count=alert_view_.count;
    while(alert_page_ && alert_page_*kNoticeCount>=count)--alert_page_;
    while(alert_row_ && alert_page_*kNoticeCount+alert_row_>=count)--alert_row_;
    sacx_theme theme;ui_theme_get(0,&theme);
    auto place=[&](DesktopControl &c,int x,int y,int w,const char *label,bool visible,bool highlight=false){
        auto style=PopupStyle(highlight);
        kbutton_set_style(c.button,&style);
        layout_desktop_control(c,font_,kwindow_ui_scale_i32(x),kwindow_ui_scale_i32(y),
            kwindow_ui_scale_u32(w),kwindow_ui_scale_u32(32),label);
        SetObjectVisible(kbutton_root(c.button),visible);
        if(visible)kbutton_bind_label(c.button,c.text,ui_rgb(theme.text));
    };
    for(unsigned i=0;i<kNoticeCount;++i){
        unsigned index=alert_page_*kNoticeCount+i;
        bool used=index<count;
        const auto *entry=used?&alerts.items[alert_view_.rows[index]]:nullptr;
        char *text=notice_text_[i];
        unsigned n=0;
        if(used){
            const auto &item=*entry;
            if(item.unread)append_text(text,128,&n,"* ");
            append_text(text,128,&n,item.source);
            append_text(text,128,&n,"   ");
            append_text(text,128,&n,item.message);
        }else if(!count && !i)append_text(text,128,&n,tab==1?"No unread notifications":tab==2?"No read notifications":"No notifications");
        text[n]=0;
        unsigned max_width=kwindow_ui_scale_u32(used?240:362);
        unsigned scale=kwindow_ui_text_scale(1);
        if(ktext_measure_line_px(font_,text,scale,0)>max_width){
            unsigned tail=ktext_measure_line_px(font_,"...",scale,0);
            while(n && ktext_measure_line_px(font_,text,scale,0)+tail>max_width){
                do{--n;}while(n && ((unsigned char)text[n]&0xc0)==0x80);
                text[n]=0;
            }
            append_text(text,128,&n,"...");
            text[n]=0;
        }
        place(notice_rows_[i],12,92+i*42,used?254:376,text,used || (!count && !i),
              used && alert_row_==i);
        place(mark_[i],272,92+i*42,78,entry && entry->unread?"Read":"Unread",used);
        place(dismiss_[i],356,92+i*42,32,"x",used);
        auto &close=dismiss_[i];
        if(used)place_ui_icon(close.art,UiIcon::ic_dismiss,kbutton_root(close.button),close.text,IconLayout::Only);
    }
    bool normal=!alert_clear_.active;
    place(newer_,12,310,68,"Newer",normal && alert_page_>0);
    place(older_,86,310,68,"Older",normal && (alert_page_+1)*kNoticeCount<count);
    place(read_all_,160,310,128,"Mark all read",normal && alerts.unread()!=0);
    place(clear_alerts_,294,310,94,"Clear all",normal && alerts.count!=0);
    alert_clear_.layout(font_,310,"Clear all notifications",PopupStyle(),PopupStyle(true));
}

void DesktopShell::AlertClick(kbutton_handle button)
{
    // Never activate a row that changed while the pointer was held.
    if(alert_revision_!=alerts.revision){RefreshAlerts();return;}
    if(alert_clear_.active){
        ClearHistory(false,button.idx==alert_clear_.accept.button.idx);
        return;
    }
    int tab=alert_tabs_.index(button);
    if(tab>=0){ChangeTab(tab);return;}
    if(button.idx==clear_alerts_.button.idx && alerts.count)alert_clear_.begin(alerts.revision);
    else if(button.idx==read_all_.button.idx)alerts.readAll();
    else if(button.idx==older_.button.idx){++alert_page_;alert_row_=0;}
    else if(button.idx==newer_.button.idx && alert_page_){--alert_page_;alert_row_=0;}
    else for(unsigned i=0;i<kNoticeCount;++i){
        unsigned position=alert_page_*kNoticeCount+i;
        if(position>=alert_view_.count)break;
        unsigned index=alert_view_.rows[position];
        if(button.idx==mark_[i].button.idx){alerts.toggle(index);break;}
        if(button.idx==dismiss_[i].button.idx){alerts.remove(index);break;}
        if(button.idx!=notice_rows_[i].button.idx)continue;
        auto item=alerts.items[index];
        alerts.remove(index);
        HidePopups();
        if(item.action==AlertLog::OpenFolder || item.action==AlertLog::OpenCapture){
            bool folder=item.action==AlertLog::OpenFolder;
            if(file_explorer_open_desktop(item.path,folder))
                ShowDesktopNumber(folder?"Folder unavailable":"Capture unavailable",false);
        }else if(item.action==AlertLog::FocusTask){
            if(sacx_runtime_task_focus(item.task)<0)ShowDesktopNumber("App unavailable",false);
        }else{
            for(unsigned j=0;j<catalog_count_;++j)
                if(catalog_[j].key==item.key && !strcmp(catalog_[j].path,item.path)){
                    LaunchEntry(catalog_[j]);
                    RefreshAlerts();
                    return;
                }
            ShowDesktopNumber("App unavailable",false);
        }
        break;
    }
    RefreshAlerts();
}
