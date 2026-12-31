static const char *package_basename(const char *path);
static handlers::Table defaults,staged;
static const char *const rule_files[]={"0:/OS/System/handlers-a.cfg","0:/OS/System/handlers-b.cfg"};

static bool read_rules(unsigned slot)
{
    KFile f;
    if(kfile_open(&f,desktop_profile_path(rule_files[slot]),KFILE_READ))return false;
    unsigned n=0;
    bool ok=kfile_size(&f)==sizeof staged && !kfile_read(&f,&staged,sizeof staged,&n);
    kfile_close(&f);
    return ok && n==sizeof staged && staged.valid(slot);
}

static bool save_rule(const char *ext,const char *app)
{
    if(!kfile_storage_writable())return false;
    staged=defaults;
    if(!staged.set(ext,app))return false;
    unsigned slot=staged.sequence&1,expected=staged.checksum;
    FIL f;
    if(f_open(&f,desktop_profile_path(rule_files[slot]),FA_WRITE|FA_CREATE_ALWAYS)!=FR_OK)return false;
    UINT written=0;
    bool ok=f_write(&f,&staged,sizeof staged,&written)==FR_OK && written==sizeof staged;
    if(f_close(&f)!=FR_OK || !ok || !read_rules(slot) || expected!=staged.checksum)return false;
    defaults=staged;
    return true;
}

static void load_metadata(DesktopEntry &entry)
{
    char path[272]={},buffer[513];
    unsigned n=0;
    append_text(path,sizeof path,&n,entry.path);
    append_text(path,sizeof path,&n,".ini");
    KFile file;
    if(kfile_open(&file,path,KFILE_READ))return;
    auto length=kfile_size(&file);
    n=0;
    bool ok=length && length<sizeof buffer && !kfile_read(&file,buffer,length,&n);
    kfile_close(&file);
    if(!ok || n!=length)return;
    buffer[n]=0;
    handlers::Metadata m={};
    if(strlen(buffer)!=n || !m.parse(buffer))return;
    entry.metadata=m;
    if(*m.name)copy_text(entry.name,sizeof entry.name,m.name);
}

static const char *handler_id(const DesktopEntry &entry)
{
    return entry.app==DesktopApp::Notes?"Notes":entry.path;
}

bool DesktopShell::LaunchHandler(DesktopEntry &entry,const char *path)
{
    if(entry.app==DesktopApp::Notes)return !text_editor_open_path(path,path+2);
    if(entry.app!=DesktopApp::Package || f_stat(entry.path,nullptr)!=FR_OK)return false;
    if(terminal_open_program_with_arg_ex(entry.path,entry.path+2,path,path+2,TERMINAL_OPEN_FLAG_NO_WINDOW))
        return false;
    recent.add(path,false,false);
    return true;
}

bool DesktopShell::OpenAssociated(const char *path,bool choose)
{
    if(!initialized_ || !path || path[0]!='0' || path[1]!=':' || path[2]!='/' ||
       strlen(path)>=sizeof choice_path_ || handlers::executable(path))return false;
    auto saved=defaults.get(handlers::extension(path));
    if(!choose){
        if(!*saved)return false;
        for(unsigned i=0;i<catalog_count_;++i)
            if(handlers::same(handler_id(catalog_[i]),saved) && LaunchHandler(catalog_[i],path))return true;
        ShowDesktopNumber("Default app unavailable",false);
        return false;
    }
    if(kwindow_has_active_modal(launcher_))return false;
    copy_text(choice_path_,sizeof choice_path_,path);
    copy_text(choice_title_,sizeof choice_title_,"Open with   ");
    unsigned n=strlen(choice_title_);
    copy_text(choice_title_+n,sizeof choice_title_-n,package_basename(path));
    remember_choice_=false;
    HidePopups();
    ToggleLauncher(false,Chooser);
    return kwindow_visible(launcher_);
}

void DesktopShell::FindHandlers()
{
    auto ext=handlers::extension(choice_path_);
    auto saved=defaults.get(ext);
    bool can_save=handlers::allowed(ext);
    bool seeing_default=false;
    const char *images[]={"png","bmp","jpg","jpeg","gif","svg","webp","dihc","dimg"};
    bool image=false;
    for(auto type:images)if(handlers::same(type,ext))image=true;
    for(unsigned pass=0;pass<4;++pass)for(unsigned i=0;i<catalog_count_;++i){
        auto &entry=catalog_[i];
        if(entry.app!=DesktopApp::Notes && entry.app!=DesktopApp::Package)continue;
        bool current=*saved && handlers::same(saved,handler_id(entry));
        seeing_default|=current;
        auto file=package_basename(entry.path);
        bool recommended=entry.metadata.supports(ext) || (image &&
            (handlers::same(file,"dihcasso.sacx") || handlers::same(file,"image_viewer.sacx")));
        bool fallback=!image && entry.app==DesktopApp::Notes;
        if(pass!=(current?0u:recommended?1u:fallback?2u:3u) ||
           (*query_ && !settings_match(query_,entry.name,file)))continue;
        char label[128]={};unsigned n=0;
        append_text(label,sizeof label,&n,entry.name);
        if(current)append_text(label,sizeof label,&n,"   (default)");
        else if(recommended)append_text(label,sizeof label,&n,"   (suggested)");
        if(entry.app==DesktopApp::Package){
            append_text(label,sizeof label,&n,"   /   ");
            append_text(label,sizeof label,&n,file);
        }
        find_.add(DesktopFind::Handler,i,label,"");
    }
    if(*saved && (!*query_ || contains_text("Reset default",query_)))
        find_.add(DesktopFind::Handler,kCatalogCapacity,seeing_default?"Reset default":"Remove missing default","");
    const char *mode=remember_choice_?"[x] Always use for .":"[ ] Always use for .";
    copy_text(choice_mode_,sizeof choice_mode_,mode);
    unsigned n=strlen(choice_mode_);
    copy_text(choice_mode_+n,sizeof choice_mode_-n,ext);
    SetObjectVisible(kbutton_root(add_app_button_.button),can_save);
    SetObjectVisible(launcher_footer_,!can_save);
    kgfx_text_set(add_app_button_.text,choice_mode_);
}

void DesktopShell::UseHandler(unsigned id)
{
    auto ext=handlers::extension(choice_path_);
    if(id==kCatalogCapacity){
        ShowDesktopNumber(save_rule(ext,"")?"Default reset":"Could not reset default",false);
        return;
    }
    if(id>=catalog_count_ || !LaunchHandler(catalog_[id],choice_path_)){
        ShowDesktopNumber("Unable to open file",false);
        return;
    }
    if(remember_choice_)ShowDesktopNumber(save_rule(ext,handler_id(catalog_[id]))?
        "Default saved":"Default not saved",false);
}
