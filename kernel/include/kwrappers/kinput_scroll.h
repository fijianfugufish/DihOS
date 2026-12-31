#pragma once
#include <stdint.h>

// The native touchpad has 96 units per tick in contact mode and 6 in
// relative mode. Retain the old whole-tick stream for existing clients.
static inline void kinput_scroll_add(int32_t dy,int32_t step,int32_t *carry,
                                     int32_t *ticks,int32_t *adjust96)
{
    if(step<=0)return;
    int32_t total=*carry+dy;
    int32_t whole=total/step;
    *carry=total%step;
    *ticks+=whole;
    *adjust96+=dy*(96/step)-whole*96;
}

static inline int32_t kinput_drag_fraction(int32_t remainder,uint32_t sensitivity)
{
    int32_t gain=sensitivity<100?100:(int32_t)sensitivity;
    return remainder*gain*256/10000;
}
