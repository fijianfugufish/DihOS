// ARM64 software effects tests with an in-memory RGB framebuffer.
#include "system/ui_effects.h"
#include "kwrappers/kgfx.h"
typedef struct {int x0,y0,x1,y1,enabled;} kgfx_clip_rect;
static kgfx_clip_rect g_bb_clip;
static uint8_t *BB_ptr;
static unsigned BB_stride;
static int g_gpu_ui_capture,g_layer_alpha;
static kgfx_clip_rect fb_clip_rect(void){return (kgfx_clip_rect){0,0,128,128,1};}
static int clip_intersect(kgfx_clip_rect *a,const kgfx_clip_rect *b){
    if(!b->enabled)return 1;
    if(a->x0<b->x0)a->x0=b->x0;
    if(a->y0<b->y0)a->y0=b->y0;
    if(a->x1>b->x1)a->x1=b->x1;
    if(a->y1>b->y1)a->y1=b->y1;
    return a->x0<a->x1 && a->y0<a->y1;
}
static uint32_t pack_rgb(uint8_t r,uint8_t g,uint8_t b){return (r<<16)|(g<<8)|b;}
static void unpack_rgb(uint32_t p,uint8_t *r,uint8_t *g,uint8_t *b){*r=p>>16;*g=p>>8;*b=p;}
static void bb_hspan_blend(int y,int x,int end,uint8_t r,uint8_t g,uint8_t b,uint8_t a){
    for(;x<=end;x++){
        uint32_t *p=(uint32_t*)(BB_ptr+y*BB_stride)+x;
        uint8_t dr,dg,db;
        unpack_rgb(*p,&dr,&dg,&db);
        *p=pack_rgb((r*a+dr*(255-a))/255,(g*a+dg*(255-a))/255,(b*a+db*(255-a))/255);
    }
}
static void bb_rect_clip(int x,int y,int w,int h,kcolor c,uint8_t a){
    for(int i=0;i<h;i++)bb_hspan_blend(y+i,x,x+w-1,c.r,c.g,c.b,a);
}
#include "kernel/kwrappers/kgfx_effects.inc"
#define CHECK(x) do { if (!(x)) return __LINE__; } while(0)
static uint32_t pixels[128][128];
static kgfx_obj shape;
int desktop_test_entry(void)
{
    ui_effects v=ui_effects_default();
    CHECK(ui_effects_valid(&v));
    CHECK(!ui_effects_resolve(v).window_radius && !ui_effects_resolve(v).control_radius);
    CHECK(ui_effects_resolve(v).shadow==10);
    CHECK(!v.blur && v.opacity==100);
    ui_effects_toggle_blur(&v);
    CHECK(v.blur && v.opacity==55);
    v.opacity=48;
    ui_effects_toggle_blur(&v);
    CHECK(!v.blur && v.opacity==100);
    v.opacity=91;
    ui_effects_toggle_blur(&v);
    CHECK(v.blur && v.opacity==48 && v.alternate_opacity==91);
    for(unsigned i=0;i<2;++i){
        ui_effects old={10,5,10,70,90,145,0,0,i,0};
        CHECK(ui_effects_upgrade(&old) && old.opacity==(i?55:100));
        ui_effects_toggle_blur(&old);
        CHECK(old.opacity==(i?100:55));
        old.opacity=83;old.alternate_opacity=0;
        CHECK(ui_effects_upgrade(&old) && old.opacity==83);
    }
    v.reduced=1;
    CHECK(!ui_effects_resolve(v).motion_ms && ui_effects_resolve(v).shadow);
    v=ui_effects_default();
    ui_effects_toggle(&v,UI_NO_CORNERS);
    CHECK(ui_effects_resolve(v).window_radius==10 && ui_effects_resolve(v).control_radius==5);
    ui_effects_toggle_blur(&v);
    v.shadow=17;v.control_radius=8;
    ui_effects_toggle(&v,UI_NO_CORNERS);
    CHECK(!ui_effects_resolve(v).control_radius && ui_effects_resolve(v).shadow==17);
    CHECK(ui_effects_migrate(&v,12) && v.disabled==1 && !v.reduced);
    ui_effects_toggle(&v,UI_NO_SHADOWS);
    CHECK(!ui_effects_resolve(v).shadow && ui_effects_resolve(v).blur && ui_effects_resolve(v).motion_ms);
    ui_effects_toggle(&v,UI_NO_CORNERS);
    CHECK(ui_effects_resolve(v).control_radius==8 && !ui_effects_resolve(v).shadow);
    CHECK(!ui_effects_migrate(&v,11));
    ui_effects_toggle(&v,UI_NO_SHADOWS);
    CHECK(ui_effects_resolve(v).shadow==17);
    v.disabled=1;
    CHECK(ui_effects_migrate(&v,11) && v.disabled==3 && v.reduced && !v.blur && v.opacity==100);
    v.window_radius=v.control_radius=v.shadow=0;
    ui_effects_toggle(&v,UI_NO_CORNERS);ui_effects_toggle(&v,UI_NO_SHADOWS);
    CHECK(!v.disabled && v.control_radius && v.shadow);
    v.window_radius=21;
    CHECK(!ui_effects_valid(&v));
    for(unsigned i=1;i<=450;i++) CHECK(ui_transition(i,450)>=ui_transition(i-1,450));
    CHECK(ui_transition(0,0)==256 && ui_transition(50,100)==128);
    BB_ptr=(uint8_t*)pixels;
    BB_stride=sizeof pixels[0];
    for(int y=0;y<128;y++)for(int x=0;x<128;x++)pixels[y][x]=0xffffff;
    shape.u.rect.w=shape.u.rect.h=80;
    shape.u.rect.radius=12;
    shape.alpha=255;
    shape.fill=(kcolor){16,32,48};
    fx_draw_rect(&shape,24,24);
    CHECK(pixels[24][24]==0xffffff && pixels[103][103]==0xffffff);
    CHECK(pixels[24][60]==0x102030 && pixels[64][64]==0x102030);
    shape.u.rect.shadow=10;
    fx_draw_rect(&shape,24,24);
    CHECK(pixels[60][13]==0xffffff && pixels[60][22]<pixels[60][16] && pixels[60][16]<0xffffff);
    pixels[0][0]=0;
    g_bb_clip=(kgfx_clip_rect){0,0,1,1,1};
    fx_backdrop(-5,-5,140,140);
    CHECK(!pixels[0][0] && pixels[0][1]==0xffffff);
    g_bb_clip=fb_clip_rect();
    fx_backdrop(-5,-5,140,140);
    CHECK(pixels[0][0]>0 && pixels[0][0]<0xffffff && pixels[127][127]==0xffffff);
    return 0;
}
