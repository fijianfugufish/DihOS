#pragma once
#include "kwrappers/kinput.h"

typedef struct { int x,y,tracking,fired; } kinput_swipe;

// Contact coordinates use the same units as two-finger scroll (96 per tick).
// Latch through partial lift so a third finger leaving cannot start a scroll.
static inline unsigned kinput_swipe_step(kinput_swipe *s,unsigned fingers,int x,int y,int buttons)
{
    if(!fingers){s->tracking=s->fired=0;return 0;}
    if(buttons || fingers>3){s->fired=1;return 0;}
    if(fingers!=3){if(s->tracking)s->fired=1;return 0;}
    if(s->fired)return 0;
    if(!s->tracking){s->tracking=1;s->x=x;s->y=y;return 0;}
    int dx=x-s->x,dy=y-s->y;
    int ax=dx<0?-dx:dx,ay=dy<0?-dy:dy;
    if(ax>=288 && ax>ay*2){s->fired=1;return dx<0?KSWIPE_LEFT:KSWIPE_RIGHT;}
    if(ay>=288 && ay>ax*2){s->fired=1;return dy<0?KSWIPE_UP:KSWIPE_DOWN;}
    return 0;
}
