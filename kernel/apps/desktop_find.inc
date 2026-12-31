void DesktopShell::StartFind()
{
    auto &f=find_;
    f.begin(query_,palette_==Search,dihos_time_monotonic_ms());
    if(palette_==Chooser){FindHandlers();return;}
    if(palette_==History){
        f.revision=kclipboard_revision();
        for(unsigned i=0;i<kclipboard_count();++i){
            const char *text=kclipboard_entry(i);
            if(!*query_ || contains_text(text,query_))f.add(DesktopFind::Clip,i,text,"");
        }
        return;
    }
    if(!*query_){
        for(unsigned i=0;i<recent.count;++i){
            auto &r=recent.entries[i];
            f.add(r.folder?DesktopFind::Directory:DesktopFind::File,0,r.name(),r.path);
        }
    }else{
        char answer[96];
        if(!dihos_search_arithmetic(query_,answer,sizeof answer))
            f.add(DesktopFind::Calculation,0,answer,answer);
    }
    for(unsigned i=0;i<catalog_count_;++i)
        if(!*query_ || settings_match(query_,catalog_[i].name,""))
            f.add(DesktopFind::App,i,catalog_[i].name,"");
    for(auto &p:settings_destinations)
        if(!*query_ || settings_match(query_,p.description,p.keywords))
            f.add(DesktopFind::Page,p.page,p.description,"");
}

void DesktopShell::UpdateFind()
{
    if(palette_==Normal || !kwindow_visible(launcher_)){
        find_.stop();
        return;
    }
    if(palette_==History && find_.revision!=kclipboard_revision()){
        StartFind();RefreshLauncher();
    }
    if(palette_==Search && find_.tick(dihos_time_monotonic_ms()))RefreshLauncher();
}

void DesktopShell::OpenFound(unsigned index)
{
    find_.stop();
    auto &r=find_.rows[index];
    switch(r.kind){
    case DesktopFind::Handler:UseHandler(r.id);break;
    case DesktopFind::App:LaunchEntry(catalog_[r.id]);break;
    case DesktopFind::Page:OpenSettings();ShowPage(r.id);break;
    case DesktopFind::Directory:
    case DesktopFind::File:
        if(r.kind==DesktopFind::File && (kinput_key_down(KEY_LCTRL)||kinput_key_down(KEY_RCTRL))){
            if(!OpenAssociated(r.value,true))ShowDesktopNumber("Open with unavailable",false);
            break;
        }
        if(file_explorer_open_desktop(r.value,r.kind==DesktopFind::Directory))
            ShowDesktopNumber("Item unavailable",false);
        break;
    case DesktopFind::Calculation:
        kclipboard_set_text(r.value,strlen(r.value));
        ShowDesktopNumber("Result copied",false);
        break;
    case DesktopFind::Clip:
        if(find_.revision!=kclipboard_revision() || !kclipboard_choose(r.id))return;
        if((kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)) &&
           (ktextbox_paste_focused() || text_editor_paste_focused()))break;
        ShowDesktopNumber("Copied",false);
        break;
    }
}
