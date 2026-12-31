#include "kernel/apps/desktop_brightness.h"
extern "C" int desktop_test_entry(){
    DesktopBrightness b;
    if(b.percent!=100 || b.alpha())return 1;
    if(b.step(true,false,true) || b.step(true,true,false) || b.step(false,false,false))return 2;
    if(!b.step(true,false,false) || b.percent!=95 || b.alpha()!=13)return 3;
    for(int i=0;i<30;++i)b.step(true,false,false);
    if(b.percent!=10 || b.alpha()!=230)return 4;
    for(int i=0;i<30;++i)b.step(false,true,false);
    return b.percent==100 && !b.alpha()?0:5;
}
