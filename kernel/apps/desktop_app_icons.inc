    void DesktopShell::LoadDockIcon(DesktopEntry &entry)
    {
        if (entry.icon_checked) return;
        entry.icon_checked = true;
        static const char *names[] = {"terminal", "file_explorer", "text_editor", "task_manager", "settings"};
        const char *name = entry.path[0] ? package_basename(entry.path) : names[(unsigned)entry.app];
        char stem[256];
        copy_text(stem, sizeof(stem), name);
        if (package_name(stem)) stem[strlen(stem)-5] = 0;
        char desktop[320]={},small[320]={},legacy[320]={},fallback[320]={},bundled[320]={};
        auto path = [&](char *dst, const char *prefix,const char *suffix=".bmp") {
            uint32_t n = 0;
            append_text(dst, 320, &n, prefix);
            append_text(dst, 320, &n, stem);
            append_text(dst, 320, &n, suffix);
        };
        path(desktop,"0:/OS/System/Images/Desktop/");
        path(small,"0:/OS/System/Images/Taskbar/","16.bmp");
        path(legacy,"0:/OS/System/Images/Taskbar/");
        path(fallback, "0:/OS/System/Images/Apps/");
        if (entry.path[0])
        {
            uint32_t n = (uint32_t)(name - entry.path);
            for (uint32_t i = 0; i < n; ++i) bundled[i] = entry.path[i];
            const char *icon=entry.metadata.icon[0]?entry.metadata.icon:"icon.bmp";
            if(n+strlen(icon)<sizeof bundled)append_text(bundled,sizeof bundled,&n,icon);
            else bundled[0]=0;
        }
        // Cache both versions once. The shared fallback borrows boot-lifetime pixels.
        load_first_bmp(&entry.dock_icon,small,legacy,nullptr);
        if(load_first_bmp(&entry.icon,desktop,fallback,bundled[0]?bundled:nullptr) &&
           !embedded_icon(entry))entry.icon=entry.dock_icon;
        if(!entry.dock_icon.px)entry.dock_icon=entry.icon;
        // Keep generic artwork size-specific. A small window is never a desktop icon.
        if(!entry.icon.px && !entry.dock_icon.px){
            if(auto icon=generic_window_icon(false))entry.icon=*icon;
            if(auto icon=generic_window_icon(true))entry.dock_icon=*icon;
        }
    }
