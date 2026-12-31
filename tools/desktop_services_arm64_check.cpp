#include <stdint.h>
#include "kwrappers/kui_scroll.h"
#include "kernel/apps/desktop_calendar.h"
#include "kernel/apps/desktop_preferences.h"
#define CHECK(x) if(!(x))return __LINE__
extern "C" int desktop_test_entry(){
    kui_scroll s={};
    kui_scroll_configure(&s,96,6);
    CHECK(kui_scroll_pointer(&s,240,50,1,0,0,-3) && s.first==3);
    CHECK(!kui_scroll_pointer(&s,240,60,0,0,0,1));
    kui_scroll_reveal(&s,95);
    CHECK(s.first==90);
    int32_t top;
    int size=kui_scroll_thumb(&s,240,&top);
    CHECK(top+size==240 && size==16);
    kui_scroll_pointer(&s,240,top+4,1,1,1,0);
    CHECK(s.dragging);
    kui_scroll_pointer(&s,240,-25,0,0,1,0);
    CHECK(!s.first);
    kui_scroll_pointer(&s,240,0,0,0,0,0);
    CHECK(!s.dragging);
    kui_scroll_pointer(&s,240,160,1,1,1,0);
    CHECK(s.first==6);
    kui_scroll_configure(&s,2,6);
    CHECK(s.first==0 && kui_scroll_thumb(&s,240,&top)==240);
    kui_scroll_configure(&s,0,6);
    CHECK(!kui_scroll_limit(&s));
    DesktopPreferences p={};
    CHECK(parse_offset("-03:30",p.offset) && p.offset==-210 && valid_preferences(p));
    CHECK(!parse_offset("14:30",p.offset) && !parse_offset("+1:00",p.offset));
    CHECK(!parse_offset("-12:01",p.offset) && !parse_offset("00:60",p.offset));
    CHECK(parse_offset("+05:45",p.offset) && p.offset==345);
    char buf[12]={};
    p.twelve=1;
    local_clock(buf,18*3600+15*60,p);
    CHECK(buf[0]=='1' && buf[1]=='2' && buf[6]=='A');
    p.speed=500; CHECK(valid_preferences(p));
    p.speed=501; CHECK(!valid_preferences(p));
    p.speed=24; CHECK(!valid_preferences(p));
    p.speed=25; CHECK(valid_preferences(p));
    CHECK(p.smooth() && p.percent(1)==100);
    CHECK(parse_speed("500",p.scroll) && p.percent(1)==500 && p.percent(0)==25);
    p.scroll|=DesktopPreferences::instant;
    CHECK(!p.smooth() && valid_preferences(p) && p.percent(1)==500);
    CHECK(!parse_speed("501",p.scroll) && !parse_speed("24",p.scroll) && !parse_speed("1a",p.scroll));
    p.scroll=501; CHECK(!valid_preferences(p));
    p.reverse=1;p.reset_mouse();
    CHECK(p.smooth() && !p.reverse && p.percent(1)==100 && p.percent(0)==100 && p.offset==345 && p.twelve);
    auto m=calendar_month(0,-60,0);
    CHECK(m.year==1969 && m.month==11 && m.today==31 && m.first==0);
    m=calendar_month(1709164800,0,0);
    CHECK(m.year==2024 && m.month==1 && m.today==29 && m.first==3 && m.days==29);
    m=calendar_month(1709164800,0,1);
    CHECK(m.month==2 && !m.today && m.first==4);
    CHECK(days_in_month(2100,1)==28 && days_in_month(2000,1)==29);
    return 0;
}
