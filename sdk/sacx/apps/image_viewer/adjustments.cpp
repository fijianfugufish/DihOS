#include "editor.h"

static int32_t channel(int64_t v){return v<0?0:v>255?255:(int32_t)v;}
static uint32_t hsv(uint32_t h,uint32_t s,uint32_t v)
{
    h%=360;uint32_t sector=h/60,f=(h%60)*255/60,p=v*(255-s)/255,q=v*(255-s*f/255)/255,t=v*(255-s*(255-f)/255)/255;
    uint32_t r=0,g=0,b=0;
    switch(sector){case 0:r=v;g=t;b=p;break;case 1:r=q;g=v;b=p;break;case 2:r=p;g=v;b=t;break;case 3:r=p;g=q;b=v;break;case 4:r=t;g=p;b=v;break;default:r=v;g=p;b=q;}
    return (r<<16)|(g<<8)|b;
}
uint32_t document_adjust_pixel(const editor_layer *l,uint32_t pixel,uint32_t x,uint32_t y)
{
    int64_t r=(pixel>>16)&255,g=(pixel>>8)&255,b=pixel&255;
    const int32_t *p=l->parameters;
    switch(l->effect_kind)
    {
    case 1: // Exposure in hundredths of a stop, with monotone fixed-point interpolation.
    {
        int32_t exposure=p[0];if(exposure>=3200){r=r?255:0;g=g?255:0;b=b?255:0;break;}if(exposure<=-3200){r=g=b=0;break;}
        int32_t whole=exposure/100,fraction=exposure%100;
        int64_t gain=65536;if(whole>=0)gain<<=whole;else gain>>=-whole;
        gain=fraction>=0?gain*(100+fraction)/100:gain*100/(100-fraction);
        r=r*gain/65536;g=g*gain/65536;b=b*gain/65536;break;
    }
    case 2:
    {
        int32_t max=r>g?r:g;if(b>max)max=b;int32_t min=r<g?r:g;if(b<min)min=b;
        int32_t d=max-min,h=0;if(d){if(max==r)h=60*(g-b)/d;else if(max==g)h=120+60*(b-r)/d;else h=240+60*(r-g)/d;}
        h=(int32_t)(((int64_t)h+p[0])%360);if(h<0)h+=360;return (pixel&0xFF000000)|hsv((uint32_t)h,max?(uint32_t)(d*255/max):0,(uint32_t)max);
    }
    case 3:r+=(int64_t)p[0]*255/100;g+=(int64_t)p[1]*255/100;b+=(int64_t)p[2]*255/100;break;
    case 4:
    {
        int64_t range=(int64_t)p[1]-p[0];if(!range)range=1;
        r=channel((r-p[0])*255/range);g=channel((g-p[0])*255/range);b=channel((b-p[0])*255/range);
        r+=(int64_t)p[2]*r*(255-r)/(100*255);g+=(int64_t)p[2]*g*(255-g)/(100*255);b+=(int64_t)p[2]*b*(255-b)/(100*255);break;
    }
    case 5:
    {
        int64_t *c[3]={&r,&g,&b};
        for(uint32_t k=0;k<3;++k){uint32_t value=(uint32_t)*c[k],segment=value/64;if(segment>3)segment=3;uint32_t start=segment*64,width=segment==3?63:64;*c[k]=p[segment]+((int64_t)p[segment+1]-p[segment])*(value-start)/width;}break;
    }
    case 6:r=255-r;g=255-g;b=255-b;break;
    case 7:
    {
        int64_t *c[3]={&r,&g,&b};uint32_t shift[3]={16,8,0};
        uint32_t xa=x?x-1:x,xb=x+1<g_doc.canvas_w?x+1:x,ya=y?y-1:y,yb=y+1<g_doc.canvas_h?y+1:y;
        uint32_t samples[4]={g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+xa],g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+xb],g_doc.scratch_pixels[(uint64_t)ya*g_doc.scratch_stride+x],g_doc.scratch_pixels[(uint64_t)yb*g_doc.scratch_stride+x]};
        for(uint32_t k=0;k<3;++k){int32_t mean=0;for(uint32_t i=0;i<4;++i)mean+=(samples[i]>>shift[k])&255;mean/=4;*c[k]+=(*c[k]-mean)*p[0]/100;}break;
    }
    case 8:
    {
        uint32_t seed=(x*374761393u+y*668265263u+l->id*2246822519u);seed=(seed^(seed>>13))*1274126177u;
        int64_t n=((int32_t)(seed&255)-128)*(int64_t)p[0]/100;r+=n;g+=n;b+=n;break;
    }
    case 9: // Sepia, with an extrapolatable amount.
    {int64_t rr=(r*393+g*769+b*189)/1000,gg=(r*349+g*686+b*168)/1000,bb=(r*272+g*534+b*131)/1000;r+=(rr-r)*p[0]/100;g+=(gg-g)*p[0]/100;b+=(bb-b)*p[0]/100;break;}
    case 10:
    {int64_t levels=p[0];if(levels<0)levels=-levels;if(levels<2)levels=2;if(levels>256)levels=256;auto poster=[&](int64_t v){return ((v*(levels-1)+127)/255)*255/(levels-1);};r=poster(r);g=poster(g);b=poster(b);break;}
    case 11:{int64_t v=(r*77+g*150+b*29)>>8;r=g=b=v>=p[0]?255:0;break;}
    case 12:if(r>=p[0])r=255-r;if(g>=p[0])g=255-g;if(b>=p[0])b=255-b;break;
    case 13:
    {int64_t value=(r*77+g*150+b*29)>>8;int64_t hue=(value*360/256+p[0])%360;if(hue<0)hue+=360;return (pixel&0xFF000000)|hsv((uint32_t)hue,255,255);}
    case 14:
    {int64_t dx=2*(int64_t)x-(int64_t)g_doc.canvas_w+1,dy=2*(int64_t)y-(int64_t)g_doc.canvas_h+1,den=(int64_t)g_doc.canvas_w*g_doc.canvas_w+(int64_t)g_doc.canvas_h*g_doc.canvas_h;if(!den)den=1;int64_t distance=(dx*dx+dy*dy)*10000/den,factor=10000-(int64_t)p[0]*distance/100;r=r*factor/10000;g=g*factor/10000;b=b*factor/10000;break;}
    case 15:{int64_t gray=(r*77+g*150+b*29)>>8;r+=(gray-r)*p[0]/100;g+=(gray-g)*p[0]/100;b+=(gray-b)*p[0]/100;break;}
    }
    return (pixel&0xFF000000)|((uint32_t)channel(r)<<16)|((uint32_t)channel(g)<<8)|(uint32_t)channel(b);
}
