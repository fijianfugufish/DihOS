#include "kernel/apps/desktop_alerts.h"
#include "kernel/apps/desktop_drop.h"
extern "C" void *memcpy(void *d,const void *s,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)d)[i]=((const char*)s)[i];
    return d;
}
extern "C" void *memset(void *d,int c,unsigned long long n){
    for(unsigned i=0;i<n;++i)((char*)d)[i]=c;
    return d;
}
static AlertLog logbook;
extern "C" int desktop_test_entry(){
    auto &a=logbook;
    if(!a.post(0,"a","b",AlertLog::Retry) || !a.post(1,"a","",AlertLog::Retry))return 1;
    for(unsigned i=1;i<=22;++i)a.post(i,"App","hello",AlertLog::FocusTask,i);
    if(a.count!=20 || a.unread()!=20 || a.unread(2) || a.items[19].task!=3)return 2;
    for(unsigned i=1;i<=8;++i)a.post(22,"App","a\nb",AlertLog::FocusTask,i);
    if(a.unread(22)!=5 || a.items[4].task!=4 || a.items[0].message[1]!=' ')return 3;
    a.remove(1);
    if(a.unread()!=19 || a.unread(22)!=4 || a.items[1].task!=6)return 4;
    unsigned revision=a.revision;
    a.readAll();
    if(a.unread() || a.count!=19 || a.revision==revision)return 5;
    char path[]="0:/Desktop";
    a.post(23,"Notes","Saved",AlertLog::OpenFolder,0,path);
    path[3]='X';
    if(a.unread()!=1 || a.items[0].path[3]!='D')return 6;
    AlertView view={};
    view.rebuild(a,1);
    if(view.count!=1 || view.rows[0]!=0)return 10;
    view.rebuild(a,2);
    if(view.count!=19 || view.rows[3]!=4)return 11;
    a.toggle(view.rows[3]);view.rebuild(a,1);
    if(view.count!=2 || view.rows[1]!=4 || !a.items[4].unread)return 12;
    a.remove(view.rows[1]);view.rebuild(a,0);
    if(view.count!=19 || a.unread()!=1 || view.rows[18]!=18)return 13;
    a.clear();
    if(a.unread() || a.count || a.items[0].path[0])return 7;
    if(!notes_drop_path("0:/Docs/a.TxT") || !notes_drop_path("0:/a.sac") ||
       notes_drop_path("0:/a.sacx") || notes_drop_path("0:/a.txt/b") ||
       notes_drop_path("0:/a.txt.png") || notes_drop_path("0:/a.tx"))return 8;
    if(!notes_drop_inside(10,10,10,10,5,5) || notes_drop_inside(15,12,10,10,5,5) ||
       notes_drop_inside(12,15,10,10,5,5))return 9;
    return 0;
}
