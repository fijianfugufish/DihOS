#include <stdint.h>
#include "kernel/apps/desktop_settings_search.h"
#include "kwrappers/kui_scroll.h"
#include "kernel/apps/desktop_history.h"
#include <stddef.h>
extern "C" void *memcpy(void *dst,const void *src,size_t n){
    for(size_t i=0;i<n;i++)((volatile char*)dst)[i]=((const char*)src)[i];
    return dst;
}
extern "C" void *memset(void *dst,int c,size_t n){
    for(size_t i=0;i<n;i++)((volatile char*)dst)[i]=(char)c;
    return dst;
}
static SettingsHistory history;
#define CHECK(x) if(!(x)) return __LINE__
static bool equal(const char *a,const char *b){
    while (*a && *a==*b) { ++a; ++b; }
    return *a==*b;
}
static int match(const char *q){
    for (auto &d:settings_destinations)
        if (settings_match(q,d.description,d.keywords)) return d.page;
    return -1;
}
extern "C" int desktop_test_entry(){
    history.push(15,0,0,false);
    history.current()->query[0]='z';
    history.push(10,7,0,false);
    history.push(1,7,0,true);
    CHECK(history.move(false)->app==7 && history.move(false)->query[0]=='z');
    CHECK(!history.move(false) && history.move(true)->page==10);
    history.push(2,7,0,true);
    CHECK(!history.move(true) && history.current()->scoped);
    for(unsigned i=0;i<30;i++)history.push(i,0,0,false);
    CHECK(history.count==24 && history.current()->page==29 && history.visits[0].page==6);
    history.push(29,0,0,false);
    CHECK(history.move(false)->page==28);
    char label[100];
    for (const auto &d:settings_destinations) {
        auto result=SettingsResult::page(d);
        result.label(label,true);
        CHECK(!result.is_app && result.target==d.page && label[0] && equal(label,d.description));
    }
    auto resultApp=SettingsResult::app("Dihcasso",3);
    resultApp.label(label,true);
    CHECK(resultApp.is_app && resultApp.target==3 && equal(label,"Dihcasso   (pinned)"));
    resultApp.label(label,false);
    CHECK(equal(label,"Dihcasso"));
    CHECK(match("rounded corners")==16);
    CHECK(match("pointer speed")==11);
    CHECK(match("   WIDTH Dock  ")==4);
    CHECK(match("taskbar icons")==5);
    CHECK(match("free space")==14);
    CHECK(match("Wi-Fi")==13);
    CHECK(match("utc offset")==12);
    CHECK(match("memory")==8);
    CHECK(match("   ")==-1);
    CHECK(match("zzzz")==-1);
    CHECK(settings_match("DIHca","Dihcasso","app"));
    CHECK(!settings_match("DIHca","Files","app"));
    CHECK(match("accent colour")==17 && match("rgb")==17);
    CHECK(match("app overrides")==6);
    CHECK(match("screen resolution")==8);
    CHECK(match("button colors")==2);
    for(auto &d:settings_destinations) CHECK(d.page<18 && d.page!=10 && d.page!=15);
    for(auto target:home_targets) CHECK(target<15 && target!=10);
    kui_scroll app={}; kui_scroll_configure(&app,96,6);
    kui_scroll_reveal(&app,95); CHECK(app.first==90);
    unsigned first=app.first;
    kui_scroll_configure(&app,0,6); CHECK(!app.first);
    kui_scroll_configure(&app,96,6); kui_scroll_set(&app,first); CHECK(app.first==90);
    return 0;
}
