static const char *const startup_paths[]={"0:/OS/System/startup-a.cfg","0:/OS/System/startup-b.cfg"};
static const char *startup_id(const DesktopEntry &e){return e.path[0]?e.path:e.name;}

int DesktopShell::StartupIndex(const char *id) const
{
    for(unsigned i=0;i<catalog_count_;++i)if(!strcmp(startup_id(catalog_[i]),id))return i;
    return -1;
}

void DesktopShell::LoadStartup()
{
    startup_={};
    startup_count_=startup_next_=0;
    startup_due_=0;
    for(unsigned i=0;i<2;++i){
        KFile f;
        if(kfile_open(&f,desktop_profile_path(startup_paths[i]),KFILE_READ))continue;
        auto &s=startup_stage_;
        uint32_t n=0;
        bool ok=kfile_size(&f)==sizeof s && !kfile_read(&f,&s,sizeof s,&n);
        kfile_close(&f);
        if(ok && n==sizeof s && s.valid(i) && s.sequence>startup_.sequence)startup_=s;
    }
    for(unsigned i=0;i<startup_.count;++i){
        startup_queue_[startup_count_++]=StartupIndex(startup_.entries[i].id);
    }
}

void DesktopShell::RunStartup(uint64_t now)
{
    if(kinput_key_down(KEY_LSHIFT) || kinput_key_down(KEY_RSHIFT)){
        startup_next_=startup_count_;
        ShowDesktopNumber("Startup skipped",false);
        return;
    }
    if(!startup_due_){
        startup_due_=now+3500;
        ShowDesktopNumber("Hold Shift to skip startup",false);
        desktop_until_=startup_due_;
        return;
    }
    if(now<startup_due_ || kmouse_buttons() || file_explorer_dialog_active() ||
       switcher_.active || confirm_deadline_ || kwindow_visible(desk_.menu) ||
       kwindow_visible(launcher_) || kwindow_visible(quick_) || kwindow_visible(calendar_) ||
       kwindow_visible(notifications_) || kwindow_visible(picker_) || kwindow_has_active_modal(launcher_))return;
    int index=startup_queue_[startup_next_++];
    startup_due_=now+500;
    if(index<0 || (unsigned)index>=catalog_count_){
        ShowDesktopNumber("Startup app missing",false);return;
    }
    auto &app=catalog_[index];
    if(startup_.find(startup_id(app))<0)return;
    if(app.path[0] && f_stat(app.path,nullptr)!=FR_OK){
        ShowDesktopNumber("Startup app missing",false);
        return;
    }
    LaunchEntry(app);
}

void DesktopShell::ToggleStartup(const char *id)
{
    auto &s=startup_stage_;
    s=startup_;
    if(!s.toggle(id)){ShowDesktopNumber("Startup list full",false);return;}
    s.version=1;
    ++s.sequence;
    s.checksum=s.sum();
    KFile f;
    if(s.sequence && kfile_storage_writable() &&
       !kfile_open(&f,desktop_profile_path(startup_paths[s.sequence&1]),KFILE_WRITE|KFILE_CREATE|KFILE_TRUNC)){
        uint32_t n=0;
        bool ok=!kfile_write(&f,&s,sizeof s,&n);
        if(f_close(&f.fil)==FR_OK && ok && n==sizeof s){
            bool added=s.count>startup_.count;
            startup_=s;
            ShowDesktopNumber(added?"Added to startup":"Removed from startup",false);
            return;
        }
    }
    ShowDesktopNumber("Startup not saved",false);
}
