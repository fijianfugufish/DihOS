// ARM64 Windows fixture. No mounted drive or VM required.
#include "kernel/apps/desktop_grid.h"
#include "kernel/apps/desktop_startup.h"
#include "kernel/kwrappers/image_step.h"
struct kimg {uint32_t w,h,*px;};
#include "kernel/apps/desktop_symbols.inc"
static int same(const char *a,const char *b)
{
    while(*a && *a==*b){++a;++b;}
    return *a==*b;
}
enum {FR_OK,FR_NO_FILE};
static int at_bin,duplicate,renames;
static int f_stat(const char *,void *){return duplicate?FR_OK:FR_NO_FILE;}
static int kfile_rename(const char *src,const char *dst)
{
    const char *normal="0:/Desktop/New note.txt",*bin="0:/Recycle Bin/New note.txt";
    if(!same(src,at_bin?bin:normal) || !same(dst,at_bin?normal:bin))return -1;
    at_bin^=1;++renames;return 0;
}
#include "kernel/apps/desktop_storage.inc"

extern "C" void *memset(void *p,int v,unsigned long long n)
{
    for(unsigned long long i=0;i<n;++i)((unsigned char *)p)[i]=(unsigned char)v;
    return p;
}
extern "C" int desktop_test_entry()
{
    for(unsigned factor=1;factor<=12;++factor){
        auto fit=desk_icon_size(32,16,32*factor);
        if(fit.w!=32*factor || fit.h!=16*factor)return 31;
        unsigned step=image_step16(32,fit.w,1);
        for(unsigned x=0;x<fit.w;++x)if((x*step>>16)!=x/factor)return 32;
    }
    if(desk_icon_size(32,16,24).h!=12 || image_step16(32,96,0)!=21845)return 33;
    if(desk_icon_size(32,16,47).w!=47 || desk_icon_size(32,16,47).h!=24)return 36;
    const unsigned pixels[]={0xffff0000,0xff0000ff,0,0x00ff00ff,0x00ff00ff,0};
    if(image_sharp_argb(pixels,2,2,3,3,3,1,0)!=0xff800080 ||
       image_sharp_argb(pixels,2,2,3,3,3,0,1)!=0x80ff0000 ||
       image_sharp_argb(pixels,2,2,3,3,3,1,1)!=0x80800080)return 37;
    for(unsigned n=2;n<=96;n++)for(unsigned i=0;i<n;i++){
        auto c=image_sharp_argb(pixels,2,2,3,n,n,i,0);
        if(c!=(2*i+1==n?0xff800080u:2*i+1<n?pixels[0]:pixels[1]))return 38;
    }
    DeskLayout config={};config.version=2;config.across=7;config.checksum=config.sum();
    if(!config.valid() || !config.hidden() || config.labels())return 34;
    config.version=1;config.checksum=config.sum();if(config.valid())return 35;
    struct SortItem {int kind;const char *name;};
    SortItem items[]={{0,"Bin"},{3,"apple"},{2,"Zoo"},{1,"App"},{3,"APPLE"}};
    int order[5];
    desk_sort(items,order,5,false);
    if(order[0] || order[3]!=1 || order[1]!=2 || order[4]!=3 || order[2]!=4)return 36;
    desk_sort(items,order,5,true);
    if(order[0] || order[3]!=1 || order[2]!=2 || order[1]!=3 || order[4]!=4)return 37;
    if(!desk_bin_root("0:/Recycle Bin") || !desk_bin_root("0:/recycle bin/") ||
       desk_bin_root("0:/Recycle Bin/Folder") || desk_bin_root("0:/Recycle Bin 2") ||
       desk_bin_root("0:/Desktop") || desk_bin_root(nullptr))return 23;
    for(unsigned kind=0;kind<9;++kind){
        auto img=desk_symbol(kind);
        if(img.w!=64 || img.h!=64 || img.px!=desk_symbol(kind).px || img.px[0])return 21;
        unsigned coverage=0,edges=0;
        for(unsigned i=0;i<4096;++i){
            unsigned a=img.px[i]>>24;
            if(a==255)++coverage;
            else if(a)++edges;
        }
        if(coverage<900 || !edges)return 22;
    }
    DeskLayout l={};l.version=1;
    if(!l.toggle(81) || l.shortcut(81)<0 || !l.toggle(81) || l.shortcut(81)>=0 || renames)return 1;
    for(unsigned i=1;i<=24;++i)if(!l.toggle(i))return 2;
    if(l.toggle(25) || l.toggle(0))return 3;
    DeskGrid g={60,12,120,98,6,4,false};
    int sparse[]={10,0,7,2,18};
    if(g.navigate(sparse,5,-1,1,0)!=1 || g.navigate(sparse,5,1,0,1)!=3 ||
       g.navigate(sparse,5,3,1,0)!=0 || g.navigate(sparse,5,0,1,0)!=4 ||
       g.navigate(sparse,5,4,1,0)!=4 || g.navigate(sparse,5,4,-1,0)!=0)return 38;
    StartupList apps={};
    apps.version=1;apps.sequence=1;
    if(apps.toggle("") || !apps.toggle("Files") || !apps.toggle("0:/A/Demo.sacx") ||
       !apps.toggle("0:/B/Demo.sacx") || apps.find("Demo.sacx")>=0)return 39;
    apps.checksum=apps.sum();
    if(!apps.valid(1) || apps.valid(0))return 40;
    if(!apps.toggle("0:/A/Demo.sacx") || apps.find("0:/B/Demo.sacx")!=1 || apps.valid(1))return 41;
    if(!apps.toggle("Terminal") || !apps.toggle("Notes") || !apps.toggle("Settings") ||
       !apps.toggle("Task Manager") || apps.toggle("Extra"))return 42;
    apps.entries[1]=apps.entries[0];apps.checksum=apps.sum();
    if(apps.valid(1))return 43;
    apps.entries[1].id[255]='x';apps.checksum=apps.sum();
    if(apps.valid(1))return 44;
    apps.count=100;apps.checksum=apps.sum();
    if(apps.valid(1))return 45;
    if(g.at(59,12)!=-1 || g.at(60,11)!=-1 || g.at(60,12)!=0 ||
       g.at(780,12)!=-1 || g.at(60,404)!=-1)return 4;
    uint32_t keys[]={90,80,70,60};
    int cells[4];
    l.places[0]={80,0,0};l.places[1]={70,0,0};l.places[2]={60,14,18};
    l.arrange(g,keys,cells,4);
    if(cells[0]!=1 || cells[1]!=0 || cells[2]!=2 || cells[3]!=3)return 5;
    if(!g.intersects(0,90,66,65,17) || g.intersects(4,90,66,65,17))return 6;
    if(!g.move(cells,4,3,0,4) || cells[0]!=5 || cells[1]!=4)return 7;
    if(g.move(cells,4,3,4,2) || cells[0]!=5 || cells[1]!=4)return 8;
    if(g.move(cells,4,3,5,0) || cells[0]!=5 || cells[1]!=4)return 9;
    for(int i=0;i<4;++i)l.places[i]={keys[i],(uint16_t)g.col(cells[i]),(uint16_t)g.row(cells[i])};
    l.checksum=l.sum();
    if(!l.valid())return 10;
    g.across=true;
    l.arrange(g,keys,cells,4);
    if(cells[0]!=7 || cells[1]!=1 || cells[2]!=12 || cells[3]!=18)return 11;
    l.spacing^=1;
    if(l.valid())return 12;
    uint32_t pins[16]={81,82,0,83};
    if(!desk_reorder(pins,81,83) || pins[3]!=81 || pins[0]!=82 || pins[2]!=83)return 13;
    if(desk_reorder(pins,81,0) || desk_reorder(pins,89,81))return 14;
    if(!desk_move_file(false,desk_dir(true),"New note.txt") || !at_bin)return 15;
    duplicate=1;
    if(desk_move_file(true,desk_dir(false),"New note.txt") || renames!=1)return 16;
    duplicate=0;
    if(!desk_move_file(true,desk_dir(false),"New note.txt") || at_bin || renames!=2)return 17;
    const char *invalid[]={"","..",".","../abc","a/b","a\\b","x:abc","a.","a "};
    for(auto name:invalid)if(desk_leaf(name))return 18;
    char out[256],long_dir[256];
    for(int i=0;i<255;++i)long_dir[i]='a';
    long_dir[255]=0;
    if(desk_path(out,long_dir,"test"))return 19;
    for(int cols=1;cols<=12;++cols)for(int rows=1;rows<=12;++rows)
        for(int across=0;across<2;++across){
            g.cols=cols;g.rows=rows;g.across=across;
            for(int i=0;i<cols*rows;++i)if(g.at(g.x(i),g.y(i))!=i)return 20;
        }
    return 0;
}
