void DesktopShell::UpdateDockReveal(uint64_t now)
{
    auto bar=kgfx_obj_ref(taskbar_);
    if(!bar)return;
    int distance=dock_distance(appearance_.edge,kmouse_x(),kmouse_y(),last_screen_w_,last_screen_h_);
    bool popup=kwindow_visible(launcher_) || kwindow_visible(calendar_) ||
        kwindow_visible(quick_) || kwindow_visible(notifications_) ||
        (kwindow_visible(desk_.menu) && (desk_.menu_mode==D_DOCK || desk_.menu_mode==D_POWER ||
            (desk_.menu_mode>=D_SIGN_OUT && desk_.menu_mode<=D_SHUTDOWN)));
    bool show=reveal_.update(now,appearance_.options&1,distance,BarThickness(),
        2+desk_px(2),kmouse_buttons()!=0,popup);
    if(show==!!bar->visible)return;
    bar->visible=show;
    if(!show && desk_.ready)SetObjectVisible(desk_.preview,0);
    kgfx_gpu_force_composition_frame();
}

void DesktopShell::AdvanceWallpaper(bool manual)
{
    const unsigned interval=slide_interval(appearance_.options);
    slide_due_=interval?dihos_time_monotonic_ms()+interval:0;
    char folder[256]={};
    copy_text(folder,sizeof folder,appearance_.wallpaper[0]?appearance_.wallpaper:
              "0:/OS/System/Images/Wallpapers/");
    unsigned dir_len=strlen(folder);
    while(dir_len && folder[dir_len-1]!='/')--dir_len;
    if(dir_len<3)return;
    folder[dir_len]=0;
    KDir dir;
    char first[256]={},after[256]={};
    const char *cursor=slide_cursor_[0]?slide_cursor_:loaded_wallpaper_path_;
    if(!kdir_open(&dir,folder)){
        kdirent e;
        while(kdir_next(&dir,&e)==1){
            if(e.is_dir || !e.size || !slide_name(e.name) || dir_len+strlen(e.name)>=256)continue;
            char path[256];
            copy_text(path,sizeof path,folder);
            copy_text(path+dir_len,sizeof path-dir_len,e.name);
            if(!strcmp(path,loaded_wallpaper_path_))continue;
            if(!first[0] || strcmp(path,first)<0)copy_text(first,sizeof first,path);
            if(strcmp(path,cursor)>0 && (!after[0] || strcmp(path,after)<0))copy_text(after,sizeof after,path);
        }
        kdir_close(&dir);
    }
    const char *next=after[0]?after:first;
    if(!next[0]){
        if(manual)kgfx_text_set(feedback_,"No other wallpapers in this folder");
        return;
    }
    copy_text(slide_cursor_,sizeof slide_cursor_,next);
    if(!SwapWallpaper(next,true)){
        if(manual)kgfx_text_set(feedback_,"Could not load wallpaper");
        return;
    }
    if(!interval){
        if(!confirm_deadline_)previous_appearance_=appearance_;
        copy_text(appearance_.wallpaper,sizeof appearance_.wallpaper,next);
        copy_text(slide_source_,sizeof slide_source_,next);
        confirm_deadline_=dihos_time_monotonic_ms()+15000;
        LayoutSettings(false);
    }
    Layout();
    kgfx_gpu_force_composition_frame();
}
