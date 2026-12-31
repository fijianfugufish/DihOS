#include <stdint.h>
#include <stddef.h>
extern "C" void *memset(void *p,int c,size_t n){
    auto dst=(volatile unsigned char*)p;
    while(n--)*dst++=(unsigned char)c;
    return p;
}
static size_t strlen(const char *s){size_t n=0;while(s[n])++n;return n;}
static bool equal(const char *a,const char *b){
    if(!a || !b)return false;
    while(*a && *a==*b){++a;++b;}
    return *a==*b;
}
static void append_text(char *dst,unsigned cap,unsigned *n,const char *s){
    while(*s && *n+1<cap)dst[(*n)++]=*s++;
    dst[*n]=0;
}
static void copy_text(char *dst,unsigned cap,const char *s){unsigned n=0;append_text(dst,cap,&n,s);}
static const char *package_basename(const char *path){
    const char *base=path;
    for(;*path;++path)if(*path=='/')base=path+1;
    return base;
}
static bool package_name(const char *s){return strlen(s)>5 && equal(s+strlen(s)-5,".sacx");}
struct Image {unsigned px;};
struct DesktopEntry {
    bool icon_checked;
    unsigned app;
    char path[256];
    struct {char icon[32];} metadata;
    Image icon,dock_icon;
};
struct DesktopShell {static void LoadDockIcon(DesktopEntry &);};
static const char *files[3];
static unsigned probes;
static int load_first_bmp(Image *img,const char *a,const char *b,const char *c){
    ++probes;
    const char *paths[]={a,b,c};
    for(auto p:paths)for(unsigned i=0;i<3;i++)if(equal(p,files[i])){img->px=i+1;return 0;}
    return -1;
}
static bool embedded_icon(DesktopEntry &){return false;}
static Image generic[2];
static const Image *generic_window_icon(bool small){
    return generic[small].px?&generic[small]:nullptr;
}
#include "kernel/apps/desktop_app_icons.inc"
extern "C" int desktop_test_entry(){
    files[0]="0:/OS/System/Images/Desktop/settings.bmp";
    files[1]="0:/OS/System/Images/Taskbar/settings16.bmp";
    files[2]="0:/OS/System/Images/Taskbar/settings.bmp";
    auto check=[](unsigned desktop,unsigned small){
        DesktopEntry e={};
        e.app=4;
        probes=0;
        DesktopShell::LoadDockIcon(e);
        DesktopShell::LoadDockIcon(e);
        return probes==2 && e.icon.px==desktop && e.dock_icon.px==small;
    };
    if(!check(1,2))return 1;
    files[1]=nullptr;
    if(!check(1,3))return 2;
    files[0]=nullptr;
    if(!check(3,3))return 3;
    files[2]=nullptr;
    if(!check(0,0))return 4;
    generic[1].px=4;
    if(!check(0,4))return 7;
    generic[0].px=5;
    if(!check(5,4))return 8;
    files[0]="0:/OS/System/Images/Apps/settings.bmp";
    if(!check(1,1))return 5;
    DesktopEntry pkg={};
    copy_text(pkg.path,sizeof pkg.path,"0:/Tools/paint.sacx");
    files[1]="0:/Tools/icon.bmp";
    files[2]="0:/OS/System/Images/Taskbar/paint16.bmp";
    DesktopShell::LoadDockIcon(pkg);
    return pkg.icon.px==2 && pkg.dock_icon.px==3 ? 0 : 6;
}
