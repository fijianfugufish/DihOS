#include "editor.h"

// This rasterizer reads only DihOS's bundled fonts, never arbitrary project
// font bytes. Font choices are stored in the project as stable face indices.
static double font_abs(double x){return x<0?-x:x;}
static double font_sqrt(double x){if(x<=0)return 0;double r=x>1?x:1;for(int i=0;i<40;++i)r=(r+x/r)*0.5;return r;}
static int font_floor(double x){int n=(int)x;return x<n?n-1:n;}
static int font_ceil(double x){int n=(int)x;return x>n?n+1:n;}
static double font_mod(double x,double y){return x-(int64_t)(x/y)*y;}
static double font_cos(double x){x=font_mod(x,6.283185307179586);if(x>3.141592653589793)x-=6.283185307179586;if(x< -3.141592653589793)x+=6.283185307179586;double term=1,sum=1;for(int i=1;i<=12;++i){term*= -x*x/((2*i-1)*(2*i));sum+=term;}return sum;}
static double font_acos(double x){double lo=0,hi=3.141592653589793;for(int i=0;i<40;++i){double mid=(lo+hi)*0.5;if(font_cos(mid)>x)lo=mid;else hi=mid;}return (lo+hi)*0.5;}
static double font_pow(double x,double y)
{
    if(x<=0)return 0;double z=(x-1)/(x+1),term=z,log=0;for(int i=1;i<200;i+=2){log+=term/i;term*=z*z;}
    double a=2*log*y,result=1,t=1;for(int i=1;i<80;++i){t*=a/i;result+=t;}return result;
}
static uint32_t font_length(const char *s){uint32_t n=0;while(s[n])++n;return n;}
extern "C" void *memcpy(void *,const void *,__SIZE_TYPE__);
extern "C" void *memset(void *,int,__SIZE_TYPE__);
#define STB_TRUETYPE_IMPLEMENTATION
#define STBTT_STATIC
#define STBTT_ifloor(x) font_floor(x)
#define STBTT_iceil(x) font_ceil(x)
#define STBTT_sqrt(x) font_sqrt(x)
#define STBTT_pow(x,y) font_pow(x,y)
#define STBTT_fmod(x,y) font_mod(x,y)
#define STBTT_cos(x) font_cos(x)
#define STBTT_acos(x) font_acos(x)
#define STBTT_fabs(x) font_abs(x)
#define STBTT_malloc(n,u) editor_alloc((uint32_t)(n))
#define STBTT_free(p,u) editor_free(p)
#define STBTT_assert(x) ((void)0)
#define STBTT_strlen(s) font_length(s)
#define STBTT_memcpy memcpy
#define STBTT_memset memset
#include "../../../../third_party/mesa/src/imgui/imstb_truetype.h"

struct text_face {uint8_t *data;stbtt_fontinfo info;bool attempted;};
static text_face faces[3];
static text_face *get_face(uint32_t index)
{
    if(index>2)index=0;text_face *f=&faces[index];if(f->attempted)return f->data?f:0;f->attempted=true;
    const char *paths[3]={"0:/OS/System/Fonts/Web/Sans.ttf","0:/OS/System/Fonts/Web/Serif.ttf","0:/OS/System/Fonts/Web/Mono.ttf"};
    uint32_t file=0,read=0;if(g_api->file_open(paths[index],SACX_FILE_READ,&file))return 0;
    uint64_t size=g_api->file_size(file);if(size<64||size>8*1024*1024){g_api->file_close(file);return 0;}
    f->data=(uint8_t *)editor_alloc((uint32_t)size);
    int rc=!f->data?-1:g_api->file_read(file,f->data,(uint32_t)size,&read);g_api->file_close(file);
    if(rc||read!=size||!stbtt_InitFont(&f->info,f->data,0)){editor_free(f->data);f->data=0;return 0;}return f;
}
static uint32_t next_codepoint(const char **cursor)
{
    const uint8_t *p=(const uint8_t *)*cursor;uint32_t code=*p++;if(code<128){*cursor=(const char *)p;return code;}
    uint32_t count=code>=0xF0?3:code>=0xE0?2:code>=0xC0?1:0;code&=count==3?7:count==2?15:31;
    for(uint32_t i=0;i<count;++i){if((*p&0xC0)!=0x80){*cursor=(const char *)p;return 0xFFFD;}code=(code<<6)|(*p++&63);}*cursor=(const char *)p;return count?code:0xFFFD;
}
int document_draw_text(const editor_layer *layer)
{
    text_face *face=get_face(layer->font_face);if(!face)return -1;
    uint32_t size=layer->font_size?layer->font_size:24;if(size<6)size=6;if(size>256)size=256;
    float scale=stbtt_ScaleForPixelHeight(&face->info,(float)size);int ascent=0,descent=0,gap=0;
    stbtt_GetFontVMetrics(&face->info,&ascent,&descent,&gap);
    int32_t baseline=layer->y0+(int32_t)(ascent*scale),line_height=(int32_t)((ascent-descent+gap)*scale);if(line_height<1)line_height=size;
    const char *text=layer->text;
    while(*text)
    {
        const char *end=text;while(*end&&*end!='\n')++end;
        float width=0;for(const char *p=text;p<end;){uint32_t code=next_codepoint(&p);int advance=0,bearing=0;stbtt_GetCodepointHMetrics(&face->info,(int)code,&advance,&bearing);width+=advance*scale;}
        float pen=(float)layer->x0;int32_t bounds=layer->x1-layer->x0+1;
        if(layer->text_align==1)pen+=(bounds-width)/2;else if(layer->text_align==2)pen+=bounds-width;
        for(const char *p=text;p<end;)
        {
            uint32_t code=next_codepoint(&p);int w=0,h=0,ox=0,oy=0,advance=0,bearing=0;
            uint8_t *bitmap=stbtt_GetCodepointBitmap(&face->info,scale,scale,(int)code,&w,&h,&ox,&oy);
            if(bitmap)
            {
                for(int y=0;y<h;++y)for(int x=0;x<w;++x)
                {
                    int32_t dx=(int32_t)pen+ox+x,dy=baseline+oy+y;if(dx<0||dy<0||dx>=(int32_t)g_doc.canvas_w||dy>=(int32_t)g_doc.canvas_h)continue;
                    uint32_t alpha=(uint32_t)bitmap[y*w+x]*layer->opacity/255;alpha=alpha*document_render_coverage(dx,dy)/255;
                    if(alpha&&(layer->color>>24))document_record_visible(dx,dy);
                    uint32_t *pixel=&g_doc.preview_pixels[(uint64_t)dy*g_doc.preview_stride+dx];*pixel=editor_blend(*pixel,layer->color,(uint8_t)alpha,layer->blend_mode);
                }
                stbtt_FreeBitmap(bitmap,0);
            }
            stbtt_GetCodepointHMetrics(&face->info,(int)code,&advance,&bearing);pen+=advance*scale;
            if(p<end){const char *next=p;uint32_t second=next_codepoint(&next);pen+=stbtt_GetCodepointKernAdvance(&face->info,(int)code,(int)second)*scale;}
        }
        baseline+=line_height;text=*end?end+1:end;
    }
    return 0;
}
