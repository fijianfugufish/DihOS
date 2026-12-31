// Run production popup geometry against a small bilinear texture model.
#include "kwrappers/kgfx.h"
#include "asm/asm.h"
void asm_dma_invalidate_range(const void *p,uint64_t bytes){(void)p;(void)bytes;}
void *memset(void *p,int c,unsigned long long n){
    volatile unsigned char *s=p;
    while(n--)*s++=(unsigned char)c;
    return p;
}
#define CHECK(x) do{if(!(x))return __LINE__;}while(0)
static struct {
    unsigned inflight_target_index;
    unsigned filter_available;
    gpu_render_texture composition_texture[1],frame_source;
    gpu_render_target composition_target[1];
} G_compositor;
#include "kernel/gpu/gpu_popup_blur.inc"
static uint32_t scene[128*128],small[64*32],panel[80*80];
static float sample(const gpu_render_texture *t,int x,int y)
{
    if(x<0)x=0;
    if(y<0)y=0;
    if(x>=(int)t->width)x=t->width-1;
    if(y>=(int)t->height)y=t->height-1;
    return ((const uint32_t*)t->cpu_pixels)[y*t->width+x]&255;
}
int gpu_render_submit_ui(const gpu_render_target *target,const gpu_render_ui_draw *draws,
                         uint32_t count,uint64_t *fence)
{
    CHECK(G_compositor.filter_available ? count==1 : count==4 || count==5);
    for(unsigned i=0;i<count;i++){
        const gpu_render_ui_draw *d=draws+i;
        const gpu_render_texture *t=&d->texture;
        CHECK(t->cpu_pixels!=target->cpu_pixels && d->vertex_count<=GPU_RENDER_MAX_UI_VERTICES);
        int filter=d->pipeline==GPU_RENDER_PIPELINE_POPUP_FILTER;
        CHECK(filter==(G_compositor.filter_available && !t->window_alpha));
        CHECK(d->alpha_blend==(i!=0 || t->window_alpha));
        if(!t->window_alpha)CHECK(t->sample_mode==GPU_RENDER_SAMPLE_BILINEAR);
        for(unsigned j=0;j<d->vertex_count;j+=6){
            const gpu_render_ui_vertex *a=&d->vertices[j],*b=a+4;
            CHECK(a->x>=0 && b->x<=target->width && a->y>=0 && b->y<=target->height);
            CHECK(a->u>=0 && b->u<=1 && a->v>=0 && b->v<=1);
            for(unsigned y=a->y;y<b->y;++y)for(unsigned x=a->x;x<b->x;++x){
                float u=(a->u+(b->u-a->u)*(x+.5f-a->x)/(b->x-a->x))*t->width;
                float v=(a->v+(b->v-a->v)*(y+.5f-a->y)/(b->y-a->y))*t->height;
                uint32_t *p=(uint32_t*)target->cpu_pixels+y*target->width+x;
                if(t->window_alpha){
                    uint32_t rgba=panel[(unsigned)v*80+(unsigned)u];
                    *p=(rgba&255)+(*p*(255-(rgba>>24))+127)/255;
                    continue;
                }
                float value=0;
                for(int k=0;k<(filter?4:1);++k){
                    float tx=u,ty=v;
                    if(filter){
                        tx=backdrop_clamp(u+((k&1)?1:-1)*d->colour[0]*t->width,0,d->colour[2]*t->width);
                        ty=backdrop_clamp(v+((k&2)?1:-1)*d->colour[1]*t->height,0,d->colour[3]*t->height);
                    }
                    tx-=.5f;ty-=.5f;
                    int sx=tx<0?-1:(int)tx,sy=ty<0?-1:(int)ty;
                    float fx=tx-sx,fy=ty-sy;
                    value+=(sample(t,sx,sy)*(1-fx)+sample(t,sx+1,sy)*fx)*(1-fy)+
                        (sample(t,sx,sy+1)*(1-fx)+sample(t,sx+1,sy+1)*fx)*fy;
                }
                *p=(uint32_t)((filter?value*.25f:value*d->colour[3]+*p*(1-d->colour[3]))+.5f);
            }
        }
    }
    *fence=1;
    return 0;
}
static int check_filter(unsigned filter)
{
    G_compositor.filter_available=filter;
    G_compositor.frame_source=G_compositor.composition_texture[0]=(gpu_render_texture){
        .width=128,.height=128,.cpu_pixels=scene};
    G_compositor.composition_target[0]=(gpu_render_target){.width=128,.height=128,.stride_bytes=512,.cpu_pixels=scene};
    backdrop.target=(gpu_render_target){.width=64,.height=32,.cpu_pixels=small};
    backdrop.texture=(gpu_render_texture){.width=64,.height=32,.cpu_pixels=small};
    for(unsigned i=0;i<128*128;i++)scene[i]=(i&1)?255:0;
    panel[40*80+40]=0xffffffff;
    kgfx_composition_layer layer={.blur=1,.pad=8,.radius=10,
        .destination_rect={24,24,80,80},.source_rect={0,0,80,80},
        .texture={.width=80,.height=80,.stride_bytes=320,.window_alpha=1,.cpu_pixels=panel}};
    unsigned n=1;
    gpu_render_rect d={1,1,3,3};
    backdrop_plan(&layer,&n,&d);
    CHECK(!backdrop.pending && n==1);
    d=(gpu_render_rect){64,64,1,1};
    layer.blur=0;
    backdrop_plan(&layer,&n,&d);
    CHECK(!backdrop.pending && n==1 && d.width==1);
    layer.blur=1;
    backdrop_plan(&layer,&n,&d);
    CHECK(backdrop.pending && n==0 && d.width==96 && d.height==96);
    if(filter)backdrop_probe(0);
    CHECK(!backdrop_submit(0) && !backdrop_submit(1));
    if(filter){
        backdrop_probe(1);
        CHECK(!backdrop_submit(2));
        backdrop_probe(2);
        CHECK(backdrop.changed==24 && !backdrop.translucent);
    }
    CHECK(scene[64*128+64]==255);
    CHECK(scene[64*128+63]>=126 && scene[64*128+63]<=129);
    CHECK(scene[64*128+62]>=126 && scene[64*128+62]<=129);
    CHECK(scene[32*128+32]==0 && scene[64*128+31]==255);
    // A 55% dark tint should soften stripes without flattening broad areas.
    for(unsigned i=0;i<128*128;++i)scene[i]=(i%128<64)?0:255;
    for(unsigned i=0;i<80*80;++i)panel[i]=0x8c000000;
    panel[40*80+40]=0xffffffff;
    n=1;
    d=layer.destination_rect;
    backdrop_plan(&layer,&n,&d);
    if(filter)backdrop_probe(0);
    CHECK(!backdrop_submit(0) && !backdrop_submit(1));
    if(filter){
        backdrop_probe(1);
        CHECK(!backdrop_submit(2));
        backdrop_probe(2);
        CHECK(backdrop.translucent==24 && backdrop.matched==24);
        scene[40*128+35]=255;
        backdrop_probe(2);
        CHECK(backdrop.matched==23);
    }
    CHECK(scene[64*128+42]==0 && scene[64*128+88]==115);
    CHECK(scene[64*128+63]>0 && scene[64*128+63]<115 && scene[64*128+64]==255);
    for(unsigned i=0;i<80*80;++i)panel[i]=0;
    // A cropped, shadowless panel can touch any edge. Poison unused
    // scratch texels so even a partial bilinear contribution is visible.
    layer.pad=layer.radius=0;
    for(unsigned corner=0;corner<4;++corner){
        unsigned x=(corner&1)?51:0,y=(corner&2)?53:0;
        layer.destination_rect=(gpu_render_rect){x,y,77,75};
        layer.source_rect=(gpu_render_rect){x?0:3,y?0:5,77,75};
        for(unsigned i=0;i<128*128;++i)scene[i]=80;
        for(unsigned i=0;i<64*32;++i)small[i]=255;
        panel[40*80+40]=0;
        n=1;
        d=layer.destination_rect;
        backdrop_plan(&layer,&n,&d);
        CHECK(backdrop.pending && !n);
        CHECK(!backdrop_submit(0));
        CHECK(!backdrop_submit(1));
        if(filter)CHECK(!backdrop_submit(2));
        for(unsigned i=0;i<128*128;++i)CHECK(scene[i]==80);
    }
    return 0;
}
static kgfx_obj windows[4];
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h){return &windows[h.idx];}
int desktop_test_entry(void)
{
    kgfx_obj_handle roots[]={{0,1},{1,1},{2,1},{3,1}},out[2];
    unsigned count=4;
    for(unsigned i=0;i<4;++i){
        windows[i].kind=KGFX_OBJ_RECT;
        windows[i].z=(int[]){9,1,6,3}[i];
        windows[i].alpha=178;
        windows[i].u.rect.blur=i!=1;
    }
    windows[3].alpha=255;
    CHECK(backdrop_foreground(roots,&count,out,2)==2);
    CHECK(count==2 && roots[0].idx==1 && roots[1].idx==3);
    CHECK(out[0].idx==2 && out[1].idx==0);
    CHECK(!backdrop_foreground(roots,&count,out,2) && count==2);
    windows[3].alpha=178;
    windows[1].z=10;
    CHECK(!backdrop_foreground(roots,&count,out,2) && count==2);
    windows[1].z=1;
    CHECK(backdrop_foreground(roots,&count,out,2)==1 && out[0].idx==3 && count==1);
    int rc=check_filter(0);
    return rc?rc:check_filter(1);
}
