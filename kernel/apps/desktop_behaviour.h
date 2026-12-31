#pragma once
#include <stdint.h>

// Profile v11 uses the former reserved byte. Bit zero is dock auto-hide.
static inline bool desktop_options_valid(unsigned v){return (v>>1)<=4;}
static inline unsigned slide_interval(unsigned v){
    const unsigned periods[]={0,60000,300000,900000,3600000};
    return desktop_options_valid(v)?periods[v>>1]:0;
}

struct DockReveal {
    uint64_t hide_after;
    bool visible;
    bool update(uint64_t now,bool enabled,int distance,int thickness,int strip,
                bool held,bool popup){
        if(!enabled || popup || (!held && distance>=0 && distance<strip) ||
           (visible && (held || (distance>=0 && distance<thickness)))){
            visible=true;
            hide_after=now+750;
        }else if(now>=hide_after)visible=false;
        return visible;
    }
};

static inline int dock_distance(int edge,int x,int y,int w,int h){
    return edge==0?h-1-y:edge==1?y:edge==2?x:w-1-x;
}

static inline bool slide_name(const char *s){
    const char *ext=nullptr;
    for(;*s;++s){
        if(*s=='/' || *s=='\\' || *s==':')return false;
        if(*s=='.')ext=s+1;
    }
    if(!ext)return false;
    const char *formats[]={"bmp","jpg","jpeg","png"};
    for(auto f:formats){
        auto p=ext;
        while(*p && *f){
            char c=*p;
            if(c>='A' && c<='Z')c+='a'-'A';
            if(c!=*f)break;
            ++p;++f;
        }
        if(!*p && !*f)return true;
    }
    return false;
}
