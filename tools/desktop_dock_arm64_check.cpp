#include <stdint.h>
#include "kernel/apps/desktop_dock_model.h"
#include "kernel/apps/desktop_behaviour.h"
#define CHECK(x) if(!(x))return __LINE__
extern "C" void *memset(void *p,int c,unsigned long long n){volatile char *q=(volatile char*)p;while(n--)*q++=c;return p;}
extern "C" int desktop_test_entry(){
    for(unsigned edge=0;edge<4;edge++){
        auto quick=panel_area(edge,58,12,1920,1080,400,270);
        auto power=panel_area(edge,58,12,1920,1080,284,318);
        auto confirm=panel_area(edge,58,12,1920,1080,284,128);
        CHECK(quick.x1+400==power.x1+284 && power.x1==confirm.x1);
        CHECK(quick.y1+270==power.y1+318 && power.y1+318==confirm.y1+128);
        CHECK(power.x(-1)==(edge==2?70:12) && power.y(-1)==(edge==1?70:12));
        CHECK(power.x(1920)==power.x1 && power.y(1080)==power.y1);
    }
    CHECK(desktop_options_valid(9) && !desktop_options_valid(10));
    CHECK(!slide_interval(1) && slide_interval(3)==60000 && slide_interval(8)==3600000);
    CHECK(slide_name("Autumn.JpEg") && slide_name("01.PNG") && slide_name("wall.bmp"));
    CHECK(!slide_name("wall.jpg.tmp") && !slide_name("../pic.png") && !slide_name("x"));
    CHECK(!dock_distance(0,10,1079,1920,1080) && !dock_distance(1,100,0,1920,1080));
    CHECK(!dock_distance(2,0,99,1920,1080) && !dock_distance(3,1919,0,1920,1080));
    DockReveal state={};
    CHECK(state.update(0,false,500,50,4,false,false));
    CHECK(state.update(749,true,500,50,4,false,false));
    CHECK(!state.update(750,true,500,50,4,false,false));
    CHECK(!state.update(800,true,1,50,4,true,false));
    CHECK(state.update(801,true,1,50,4,false,false));
    CHECK(state.update(2000,true,35,50,4,false,false));
    CHECK(state.update(3000,true,500,50,4,false,true));
    CHECK(!state.update(4000,true,500,50,4,false,false));
    for(int focus=-1;focus<4;focus++){
        DockModel m={};
        m.pin(8);m.pin(8);m.pin(9);
        for(int i=0;i<4;i++)m.add(8,i,i==focus,i==focus,false);
        CHECK(m.count==2 && m.items[0].target==(focus+1)%4);
        CHECK(m.items[0].visible==(focus>=0) && m.items[0].count==4);
        CHECK(!m.items[1].count && m.items[1].target==-1);
    }
    DockModel m={};
    m.pin(12);m.add(12,0,false,false,true);m.add(12,1,true,true,true);
    m.add(0,2,false,true,false);m.add(0,3,false,true,false);
    CHECK(m.count==4 && !m.items[0].visible && m.items[1].target==1);
    DockModel full={};
    for(int i=1;i<=16;i++)full.pin(i);
    for(int i=0;i<64;i++)full.add(100+i,i,false,true,false);
    CHECK(full.count==80 && full.items[79].target==63);
    for(unsigned space=0;space<=4096;space+=7)
    for(unsigned n=0;n<=80;n++)
    for(unsigned alignment=0;alignment<3;alignment++){
        DockGeometry d=dock_geometry(space,6,144,68,n,alignment);
        CHECK(d.visible<=n);
        if(!d.visible){CHECK(!n || space<68);continue;}
        CHECK(d.width>=68 && d.width<=144);
        unsigned end=d.start+d.visible*d.width+(d.visible-1)*6;
        CHECK(end<=space);
        if(!alignment)CHECK(!d.start);
        if(alignment==2)CHECK(end==space);
    }
    return 0;
}
