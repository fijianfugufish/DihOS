#include "kernel/apps/picker_paths.hpp"

static bool same(const char *a,const char *b){
    if(!a || !b)return false;
    while(*a && *a==*b){++a;++b;}
    return *a==*b;
}
#define CHECK(x) if(!(x))return __LINE__
extern "C" int desktop_test_entry(){
    CHECK(picker_accepts(PICK_ANY,"untitled"));
    CHECK(picker_accepts(PICK_PACKAGE,"Programs",true));
    CHECK(picker_accepts(PICK_PACKAGE,"a.SacX"));
    CHECK(!picker_accepts(PICK_PACKAGE,"a.sacx.txt"));
    CHECK(!picker_accepts(PICK_PACKAGE,"a.sacx/file"));
    CHECK(picker_accepts(PICK_THEME,"Desktop.DihOSTheme"));
    CHECK(!picker_accepts(PICK_THEME,"Desktop.dihos"));
    CHECK(picker_accepts(PICK_WALLPAPER,"0:/Desktop/a.BMP"));
    CHECK(picker_accepts(PICK_WALLPAPER,"a.jpg") && picker_accepts(PICK_WALLPAPER,"pic.JPEG"));
    CHECK(picker_accepts(PICK_WALLPAPER,"test.png") && !picker_accepts(PICK_WALLPAPER,"test.sacx"));
    char dir[32];
    CHECK(same(picker_split("0:/a.txt",dir,2),"a.txt") && same(dir,"/"));
    CHECK(same(picker_split("0:/My Docs/Files/a.txt",dir,sizeof dir),"a.txt") && same(dir,"/My Docs/Files"));
    CHECK(!picker_split("0:/Desktop/a.txt",dir,8));
    CHECK(!picker_split("0:/Desktop/",dir,sizeof dir));
    CHECK(!picker_split("0:/a/../b",dir,sizeof dir));
    CHECK(!picker_split("0:/a//b",dir,sizeof dir));
    CHECK(!picker_split("0:/a/.",dir,sizeof dir));
    CHECK(!picker_split("1:/b",dir,sizeof dir));
    CHECK(!picker_split(nullptr,dir,sizeof dir));
    return 0;
}
