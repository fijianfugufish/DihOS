#pragma once
#include <stdint.h>

// On enlargement each output pixel covers at most two source texels per axis.
// Only blend at a boundary. Use coverage times alpha to keep keyed magenta out.
static inline uint32_t image_sharp_argb(const uint32_t *src,uint32_t sw,uint32_t sh,
    uint32_t stride,uint32_t dw,uint32_t dh,uint32_t x,uint32_t y)
{
    uint64_t u=(uint64_t)x*sw,v=(uint64_t)y*sh;
    uint32_t sx=u/dw,sy=v/dh;
    const uint32_t *p=src+(uint64_t)sy*stride+sx;
    uint32_t rx=dw-u%dw,ry=dh-v%dh;
    if(rx>=sw && ry>=sh)return *p;
    uint32_t tx=rx>=sw?0:((uint64_t)(sw-rx)*256+sw/2)/sw;
    uint32_t ty=ry>=sh?0:((uint64_t)(sh-ry)*256+sh/2)/sh;
    uint32_t a=0,r=0,g=0,b=0;
    for(unsigned j=0;j<=(ty!=0);j++)for(unsigned i=0;i<=(tx!=0);i++){
        uint32_t c=p[j*stride+i];
        uint32_t weight=(i?tx:256-tx)*(j?ty:256-ty)*(c>>24);
        a+=weight;
        r+=weight*((c>>16)&255);
        g+=weight*((c>>8)&255);
        b+=weight*(c&255);
    }
    if(!a)return 0;
    return (((a+32768)>>16)<<24) | (((r+a/2)/a)<<16) | (((g+a/2)/a)<<8) | ((b+a/2)/a);
}

static inline uint32_t image_step16(uint32_t src,uint32_t dst,int nearest)
{
    // At exact 3x, floor(65536/3)*3 lands one unit before the next texel.
    // Round up only for whole multiples with total drift below one pixel.
    uint64_t span=(uint64_t)src<<16;
    if(nearest && src && dst>src && dst<=65536 && dst%src==0)
        span+=dst-1;
    return (uint32_t)(span/dst);
}
