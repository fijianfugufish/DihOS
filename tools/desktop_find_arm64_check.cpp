#include <stdint.h>
extern "C" void *memcpy(void *d,const void *s,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)d)[i]=((const char*)s)[i];
    return d;
}
extern "C" void *memset(void *d,int c,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)d)[i]=c;
    return d;
}
static unsigned strlen(const char *s){unsigned n=0;while(s[n])++n;return n;}
static void append_text(char *d,unsigned cap,unsigned *n,const char *s){
    while(*s && *n+1<cap)d[(*n)++]=*s++;
}
static void copy_text(char *d,unsigned cap,const char *s){
    unsigned n=0;append_text(d,cap,&n,s);d[n]=0;
}
static bool same(const char *a,const char *b){
    while(*a && *a==*b){++a;++b;}
    return *a==*b;
}
struct KDir {int id,i;};
struct kdirent {char name[256];bool is_dir;};
static int live,reads;
static bool missing;
static int kdir_open(KDir *d,const char *path){
    if(missing)return -1;
    d->id=same(path,"0:/Desktop")?1:same(path,"0:/Desktop/Work")?2:
          same(path,"0:/Documents")?3:0;
    if(!d->id)return -1;
    d->i=0;++live;return 0;
}
static int kdir_next(KDir *d,kdirent *e){
    ++reads;
    if(d->i++>=(d->id==2?160:1))return 0;
    e->is_dir=d->id==1;
    copy_text(e->name,256,e->is_dir?"Work":d->id==3?"Notes.txt":"file.bmp");
    return 1;
}
static void kdir_close(KDir *){--live;}
enum {FR_NO_FILE=1};
static int f_stat(const char*,void*){return 0;}
static int kfile_rename(const char*,const char*){return 0;}
#include "kernel/apps/desktop_settings_search.h"
#include "kernel/apps/desktop_storage.inc"
#include "kernel/apps/desktop_recent.h"
#include "kernel/apps/desktop_find.h"
static DesktopFind f;
static RecentItems recent;
static bool finish(){
    for(int i=0;i<30 && f.running;++i)f.tick(1000);
    return !f.running && !live;
}
extern "C" int desktop_test_entry(){
    const char *fallback[]={"App   ","Settings   ","Folder   ","File   "};
    for(unsigned i=0;i<4;++i){
        auto kind=(DesktopFind::Kind)i;
        f.add(kind,i,"Name","");
        if(!same(f.rows[i].title,"Name") || f.rows[i].id!=i ||
           *DesktopFind::prefix(kind,true) || !same(DesktopFind::prefix(kind,false),fallback[i]))return 10;
    }
    if(!same(DesktopFind::prefix(DesktopFind::Calculation,false),"=   "))return 11;
    f.begin("file",true,0);
    if(f.tick(179) || live || reads)return 1;
    if(!f.tick(180) || live!=2 || reads>10 || !f.running)return 2;
    f.begin("TXT notes",true,200);
    if(live || f.count || !finish() || f.count!=1 || !same(f.rows[0].value,"0:/Documents/Notes.txt"))return 3;
    f.begin("bmp",true,0);
    if(!finish() || f.count!=128 || !f.limited)return 4;
    f.begin("work",true,0);
    if(!finish() || f.count!=1 || f.rows[0].kind!=DesktopFind::Directory)return 5;
    missing=true;f.begin("a",true,0);
    if(!finish() || f.count)return 6;
    f.begin("",true,0);
    if(f.running)return 7;
    recent.add("0:/",true,false);
    if(recent.count)return 8;
    char path[]="0:/a";
    for(char c='a';c<='m';++c){path[3]=c;recent.add(path,false,true);}
    recent.add("0:/B",false,false);
    if(recent.count!=12 || !same(recent.entries[0].name(),"B") || recent.entries[0].note ||
       !same(recent.entries[1].name(),"m") || !same(recent.entries[11].name(),"c"))return 9;
    return 0;
}
