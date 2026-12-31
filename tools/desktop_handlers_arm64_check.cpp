#include "kernel/apps/desktop_handlers.h"
#include "kernel/apps/desktop_settings_search.h"
extern "C" void *memcpy(void *dst,const void *src,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)dst)[i]=((const char*)src)[i];return dst;
}
extern "C" void *memset(void *dst,int c,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)dst)[i]=c;return dst;
}
static unsigned strlen(const char *s){unsigned n=0;while(s[n])++n;return n;}
static void append_text(char *d,unsigned cap,unsigned *n,const char *s){
    while(*s && *n+1<cap)d[(*n)++]=*s++;
}
static void copy_text(char *d,unsigned cap,const char *s){
    unsigned n=0;append_text(d,cap,&n,s);d[n]=0;
}
static const char *package_basename(const char *s){
    const char *p=s;while(*s)if(*s++=='/')p=s;return p;
}
static bool contains_text(const char *s,const char *q){return settings_match(q,s,"");}
enum {KFILE_READ,FA_WRITE,FA_CREATE_ALWAYS,FR_OK,TERMINAL_OPEN_FLAG_NO_WINDOW,kCatalogCapacity=96};
using UINT=unsigned;
struct FIL {unsigned i;};
using KFile=FIL;
static handlers::Table disk[2];
static bool writable=true,partial,missing;
static unsigned launches,notes;
static int kfile_open(KFile *f,const char *s,int){
    f->i=s[strlen(s)-5]=='b';return 0;
}
static int f_open(FIL *f,const char *s,int flags){return kfile_open(f,s,flags)?-1:FR_OK;}
static unsigned kfile_size(KFile *){return sizeof disk[0];}
static int kfile_read(KFile *f,void *out,unsigned n,unsigned *done){
    memcpy(out,&disk[f->i],n);*done=n;return 0;
}
static void kfile_close(KFile *){}
static int f_close(FIL *){return FR_OK;}
static int f_write(FIL *f,const void *data,unsigned n,UINT *done){
    *done=partial?8:n;memcpy(&disk[f->i],data,*done);return FR_OK;
}
static bool kfile_storage_writable(){return writable;}
static int f_stat(const char *,void *){return missing?-1:FR_OK;}
static int text_editor_open_path(const char *,const char *){++notes;return 0;}
static int terminal_open_program_with_arg_ex(const char *p,const char *f,const char *a,const char *b,int){
    if(!handlers::same(p+2,f) || !handlers::same(a+2,b))return -1;
    ++launches;return 0;
}
static bool kwindow_has_active_modal(int){return false;}
static bool kwindow_visible(int){return true;}
static int kbutton_root(int){return 0;}
static void kgfx_text_set(int,const char *){}
static void SetObjectVisible(int,bool){}
struct {void add(const char *,bool,bool){}} static recent;
enum class DesktopApp {Notes,Package};
struct DesktopEntry {DesktopApp app;char name[80],path[256];handlers::Metadata metadata;};
struct DesktopFind {
    enum {Handler};
    unsigned ids[5],count;
    void add(int,unsigned i,const char *,const char *){if(count<5)ids[count++]=i;}
};
struct DesktopShell {
    int launcher_,launcher_footer_;
    struct {int button,text;} add_app_button_;
    bool initialized_,remember_choice_;
    DesktopEntry catalog_[3];
    unsigned catalog_count_;
    char choice_path_[256],choice_title_[96],choice_mode_[64],query_[40];
    DesktopFind find_;
    enum {Chooser};
    void ShowDesktopNumber(const char *,bool){}
    void HidePopups(){}
    void ToggleLauncher(bool,int){find_.count=0;FindHandlers();}
    bool LaunchHandler(DesktopEntry &,const char *);
    bool OpenAssociated(const char *,bool);
    void FindHandlers();
    void UseHandler(unsigned);
};
static const char *desktop_profile_path(const char *path){return path;}
#include "kernel/apps/desktop_handlers.inc"
static DesktopShell shell;
#define CHECK(x) if(!(x))return __LINE__
extern "C" int desktop_test_entry(){
    using namespace handlers;
    auto &s=shell;s.initialized_=true;s.catalog_count_=3;
    auto &editor=s.catalog_[2];editor.app=DesktopApp::Package;
    put(editor.path,"0:/Apps/Editor.sacx");
    s.catalog_[1].app=DesktopApp::Package;put(s.catalog_[1].path,"0:/Apps/Other.sacx");
    char manifest[]="name=Editor\r\nicon=art.bmp\ntypes=abc,xyz";
    CHECK(editor.metadata.parse(manifest) && editor.metadata.supports("ABC"));
    CHECK(!editor.metadata.supports("ab") && !editor.metadata.supports("xyz1"));
    char invalid[]="icon=../escape.bmp";
    Metadata malformed={};CHECK(!malformed.parse(invalid));
    CHECK(!allowed(extension("0:/file.txt/noext")) && !allowed(extension("0:/.profile")));
    CHECK(!s.OpenAssociated("0:/run.SACX",true) && !save_rule("sac","Notes"));
    CHECK(!s.OpenAssociated("0:/.sac",true));
    CHECK(s.OpenAssociated("0:/x.ABC",true) && s.find_.ids[0]==2 && s.find_.ids[1]==0);
    s.UseHandler(2);CHECK(launches==1 && !*defaults.get("abc"));
    s.remember_choice_=true;s.UseHandler(2);
    CHECK(launches==2 && read_rules(1) && same(staged.get("abc"),editor.path));
    CHECK(s.OpenAssociated("0:/other.aBc",false) && launches==3);
    missing=true;CHECK(!s.OpenAssociated("0:/other.abc",false) && launches==3);
    writable=false;CHECK(!save_rule("abc","Notes"));
    writable=true;partial=true;CHECK(!save_rule("abc","Notes") && !read_rules(0));
    CHECK(read_rules(1) && same(defaults.get("abc"),editor.path));
    partial=false;CHECK(save_rule("abc","Notes") && read_rules(0));
    CHECK(s.OpenAssociated("0:/x.abc",false) && notes==1);
    disk[0].rules[0].app[0]='X';CHECK(!read_rules(0) && read_rules(1));
    CHECK(save_rule("abc","") && !*defaults.get("ABC"));
    return 0;
}
