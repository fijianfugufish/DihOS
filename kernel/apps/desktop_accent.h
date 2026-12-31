#pragma once
#include <stdint.h>

// Hue spans six sectors of 256 steps. Preserve hue when dragging to grey.
struct AccentColour {
    unsigned hue,saturation,value;
    uint32_t rgb;
    static uint32_t convert(unsigned h,unsigned s,unsigned v){
        unsigned sector=h/256,f=h%256;
        unsigned lo=(v*(255-s)+127)/255;
        unsigned mid=lo+((v-lo)*(sector&1?256-f:f)+128)/256;
        switch(sector){
            case 0:return (v<<16)|(mid<<8)|lo;
            case 1:return (mid<<16)|(v<<8)|lo;
            case 2:return (lo<<16)|(v<<8)|mid;
            case 3:return (lo<<16)|(mid<<8)|v;
            case 4:return (mid<<16)|(lo<<8)|v;
            default:return (v<<16)|(lo<<8)|mid;
        }
    }
    void set(uint32_t color){
        rgb=color;
        int r=color>>16,g=(color>>8)&255,b=color&255;
        int hi=r>g?r:g,lo=r<g?r:g;
        if(b>hi)hi=b;
        if(b<lo)lo=b;
        int d=hi-lo;
        value=hi;
        saturation=hi?(255*d+hi/2)/hi:0;
        if(d){
            int h=hi==r?256*(g-b)/d:hi==g?512+256*(b-r)/d:1024+256*(r-g)/d;
            hue=(h+1536)%1536;
        }
    }
    static bool channel(const char *s,unsigned &result){
        if(!s || !*s)return false;
        result=0;
        for(unsigned i=0;s[i];i++){
            if(i>=3 || s[i]<'0' || s[i]>'9')return false;
            result=result*10+s[i]-'0';
        }
        return result<=255;
    }
};

static constexpr uint32_t accent_samples[]={
    UI_DIHOS_BLUE,0x45d5df,0x32b5a6,0x65cd74,0xeac653,0xef6262,0xb47ada,0xbec4ce
};

struct AccentPad {
    enum { Width=256,Height=200 };
    AccentColour colour;
    uint32_t pixels[Height][Width];
    unsigned drag;
    bool down;
    static unsigned region(int x,int y){
        if(x<0 || x>=Width || y<0 || y>=Height)return 0;
        if(y<144)return 1;
        if(y>=152 && y<168)return 2;
        return y>=176 && x%32<30?3:0;
    }
    void pick(int x,int y){
        if(x<0)x=0;
        if(x>255)x=255;
        if(drag==3){colour.set(accent_samples[x/32]);return;}
        if(drag==1){
            colour.saturation=x;
            colour.value=y<0?255:y>143?0:255-(y*255+71)/143;
        }else if(drag==2)colour.hue=x*6;
        colour.rgb=AccentColour::convert(colour.hue,colour.saturation,colour.value);
    }
    void paint(){
        int cx=colour.saturation,cy=((255-colour.value)*143+127)/255;
        for(int y=0;y<Height;y++)for(int x=0;x<Width;x++){
            unsigned area=region(x,y);
            uint32_t pixel=0;
            if(area==1){
                pixel=0xff000000|AccentColour::convert(colour.hue,x,255-(y*255+71)/143);
                int d=(x-cx)*(x-cx)+(y-cy)*(y-cy);
                if(d>=9 && d<=36)pixel=d<20?0xffffffff:0xff000000;
            }else if(area==2){
                pixel=0xff000000|AccentColour::convert(x*6,255,255);
                int d=x-(int)(colour.hue/6);
                if(d>=-2 && d<=2)pixel=d*d==4?0xff000000:0xffffffff;
            }else if(area==3){
                pixel=0xff000000|accent_samples[x/32];
                if(colour.rgb==accent_samples[x/32] && (y==176 || y==199 || x%32==0 || x%32==29))
                    pixel=0xffffffff;
            }
            pixels[y][x]=pixel;
        }
    }
};
