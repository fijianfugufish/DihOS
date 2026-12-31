#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdint.h>
#define KGFX_COUNTER_OVERRIDE 1
static uint64_t kgfx_counter_now(void) { static uint64_t t; return ++t; }
static uint64_t kgfx_counter_frequency(void) { return 1000000; }
#include "../kernel/kwrappers/kgfx.c"

static uint64_t flushed_bytes, allocations, text_draws;
void *pmem_alloc_pages(uint64_t pages) { ++allocations;void *p=calloc((size_t)pages,4096);assert(p);return p; }
void pmem_free_pages(void *p,uint64_t pages) { (void)pages;free(p); }
void asm_dma_clean_range_raw(const void *p,uint64_t n) { (void)p;flushed_bytes+=n; }
void asm_dma_clean_range(const void *p,uint64_t n) { (void)p;(void)n; }
void asm_dma_invalidate_range(const void *p,uint64_t n) { (void)p;(void)n; }
void asm_mmio_barrier(void) {}
void smp_get_snapshot(smp_snapshot *s) { memset(s,0,sizeof(*s)); }
static gpu_render_target test_surfaces[GPU_RENDER_MAX_SURFACES];
static uint16_t test_surface_generations[GPU_RENDER_MAX_SURFACES];
static uint8_t test_gpu_ui_enabled,test_gpu_ui_corrupt;
static uint32_t test_gpu_ui_submissions;
static int test_surface_fail_after=-1;
static unsigned test_surface_creations;
void gpu_render_query_status(gpu_render_status *s) { *s=(gpu_render_status){.capabilities=test_gpu_ui_enabled?GPU_RENDER_CAP_UI_GEOMETRY:0u}; }
int gpu_render_submit_ui(const gpu_render_target *target,const gpu_render_ui_draw *draws,uint32_t count,uint64_t *fence) {
    assert(count&&count<=GPU_RENDER_MAX_BATCH_DRAWS);++test_gpu_ui_submissions;
    for(unsigned d=0;d<count;++d) {
        const gpu_render_ui_draw *draw=&draws[d];assert(draw->vertex_count<=GPU_RENDER_MAX_UI_VERTICES);
        for(unsigned v=0;v<draw->vertex_count;v+=6) {
            const gpu_render_ui_vertex *a=&draw->vertices[v],*b=&draw->vertices[v+4];
            for(int y=(int)a->y;y<(int)b->y;++y)for(int x=(int)a->x;x<(int)b->x;++x) {
                assert(x>=0&&y>=0&&(unsigned)x<target->width&&(unsigned)y<target->height);
                uint32_t source;
                if(draw->pipeline==GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED) {
                    float u=a->u+(b->u-a->u)*((float)x+0.5f-a->x)/(b->x-a->x);
                    float t=a->v+(b->v-a->v)*((float)y+0.5f-a->y)/(b->y-a->y);
                    unsigned sx=(unsigned)(u*draw->texture.width),sy=(unsigned)(t*draw->texture.height);
                    assert(sx<draw->texture.width&&sy<draw->texture.height);
                    source=((const uint32_t *)draw->texture.cpu_pixels)[sy*(draw->texture.stride_bytes/4)+sx];
                } else source=((uint32_t)(draw->colour[3]*255+0.5f)<<24)|((uint32_t)(draw->colour[0]*255+0.5f)<<16)|
                    ((uint32_t)(draw->colour[1]*255+0.5f)<<8)|(uint32_t)(draw->colour[2]*255+0.5f);
                uint32_t *p=(uint32_t *)((uint8_t *)target->cpu_pixels+(uint64_t)y*target->stride_bytes)+x;
                if(!draw->alpha_blend){*p=source;continue;}
                unsigned alpha=source>>24;
                uint32_t result=(alpha+((*p>>24)*(255-alpha)+127)/255)<<24;
                for(unsigned shift=0;shift<24;shift+=8) {
                    unsigned channel=(((source>>shift)&255)*alpha+((*p>>shift)&255)*(255-alpha)+127)/255;
                    result|=channel<<shift;
                }*p=result;
            }
        }
    }
    if(test_gpu_ui_corrupt)((uint32_t *)target->cpu_pixels)[0]^=1u;
    *fence=test_gpu_ui_submissions;return 0;
}
static int test_surface_create(const gpu_render_surface_desc *d,uint64_t reserve,gpu_render_surface_handle *h) {
    if(test_surface_fail_after==0)return -1;
    if(test_surface_fail_after>0)--test_surface_fail_after;
    for(unsigned i=0;i<GPU_RENDER_MAX_SURFACES;++i)if(!test_surfaces[i].cpu_pixels){
        uint64_t bytes=reserve?reserve:(uint64_t)d->width*d->height*4;
        assert(bytes>=(uint64_t)d->width*d->height*4);
        ++test_surface_creations;*h=(gpu_render_surface_handle){i,++test_surface_generations[i]};
        test_surfaces[i]=(gpu_render_target){.surface=*h,.cpu_pixels=calloc(1,(size_t)bytes),
            .cpu_bytes=bytes,.width=d->width,.height=d->height,
            .stride_bytes=d->width*4,.format=d->format};return test_surfaces[i].cpu_pixels?0:-1;
    }return -1;
}
int gpu_render_surface_create(const gpu_render_surface_desc *d,gpu_render_surface_handle *h)
{ return test_surface_create(d,0,h); }
int gpu_render_surface_create_reserved(const gpu_render_surface_desc *d,uint64_t n,gpu_render_surface_handle *h)
{ return test_surface_create(d,n,h); }
int gpu_render_surface_reconfigure(gpu_render_surface_handle h,const gpu_render_surface_desc *d)
{
    gpu_render_target *t=&test_surfaces[h.slot];assert(t->surface.generation==h.generation);
    if((uint64_t)d->width*d->height*4>t->cpu_bytes)return -1;
    t->width=d->width;t->height=d->height;t->stride_bytes=d->width*4;return 0;
}
int gpu_render_surface_target(gpu_render_surface_handle h,gpu_render_target *t) { assert(h.slot<GPU_RENDER_MAX_SURFACES&&test_surfaces[h.slot].surface.generation==h.generation);*t=test_surfaces[h.slot];return 0; }
int gpu_render_surface_texture(gpu_render_surface_handle h,gpu_render_sample_mode m,gpu_render_texture *t) {
    gpu_render_target s;gpu_render_surface_target(h,&s);*t=(gpu_render_texture){.surface=h,.cpu_pixels=s.cpu_pixels,
        .cpu_bytes=s.cpu_bytes,.width=s.width,.height=s.height,.stride_bytes=s.stride_bytes,.format=s.format,.sample_mode=m};return 0;
}
int gpu_render_surface_release(gpu_render_surface_handle h) { assert(h.slot<GPU_RENDER_MAX_SURFACES);free(test_surfaces[h.slot].cpu_pixels);test_surfaces[h.slot]=(gpu_render_target){0};return 0; }
uint32_t ktext_measure_line_px(const kfont *f,const char *s,uint32_t scale,int spacing) { (void)f;(void)spacing;return (uint32_t)strlen(s)*6*scale; }
uint32_t ktext_scale_mul_px(uint32_t p,uint32_t scale) { return p*scale; }
uint32_t ktext_line_height(const kfont *f,uint32_t scale,int spacing) { (void)f;return 8*scale+spacing; }
void ktext_draw_str_align_outline(const kfont *f,int x,int y,const char *s,kcolor c,uint8_t a,uint32_t scale,int cs,int ls,ktext_align align,uint32_t ow,kcolor oc,uint8_t oa)
{ (void)f;(void)x;(void)y;(void)s;(void)c;(void)a;(void)scale;(void)cs;(void)ls;(void)align;(void)ow;(void)oc;(void)oa;++text_draws;assert(G_argb_target);G_argb_target[0]=0xff000000u|(uint8_t)s[0]; }

static void run_resolution(uint32_t w,uint32_t h)
{
    uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi));assert(!kgfx_scene_init());kgfx_set_coherent_cpu_present(1);
    uint32_t pixels[16*16];for (uint32_t i=0;i<256;++i) pixels[i]=0xff203040u+(i%16)*0x10000u;
    kgfx_obj_handle image=kgfx_obj_add_image(pixels,16,16,0,0,16);
    kgfx_obj *wallpaper=kgfx_obj_ref(image);wallpaper->u.image.w=w;wallpaper->u.image.h=h;
    kgfx_image_set_sample_mode(image,KGFX_IMAGE_SAMPLE_BILINEAR);
    kgfx_obj_handle cursor=kgfx_obj_add_rect(10,10,8,8,100,white,1);
    kgfx_window_layers_disable();kgfx_render_all(black);
    assert(g_rendered_frame_count==1 && g_have_prev_frame && flushed_bytes>=(uint64_t)w*h*4);
    gpu_render_rect initial_damage[24];assert(kgfx_cpu_present_damage(initial_damage,24));
    assert(g_image_cache[image.idx].valid);
    uint32_t expected=g_image_cache[image.idx].pixels[10*w+10];
    uint32_t *cached=g_image_cache[image.idx].pixels;
    flushed_bytes=0;
    for (uint32_t i=0;i<20;++i) { kgfx_window_layers_disable();kgfx_render_all(black); }
    assert(g_rendered_frame_count==1 && flushed_bytes==0); /* no full repaint each frame */
    kgfx_obj *pointer=kgfx_obj_ref(cursor);pointer->u.rect.x=500;pointer->u.rect.y=300;
    kgfx_window_layers_disable();kgfx_render_all(black);
    assert(g_rendered_frame_count==2 && flushed_bytes>0 && flushed_bytes<65536);
    assert(screen[10*w+10]==expected && (screen[300*w+500]&0xffffff)==0xffffff);
    assert(g_image_cache[image.idx].pixels==cached); /* wallpaper is not rescaled */
    gpu_render_rect damage[24];assert(kgfx_cpu_present_damage(damage,24)>=2);
    /* An actual transition away from GPU layers still requires one full redraw. */
    kgfx_window_layers_prepare(0,0,1);kgfx_window_layers_disable();assert(!g_have_prev_frame);
    flushed_bytes=0;kgfx_render_all(black);assert(flushed_bytes>=(uint64_t)w*h*4);
    flushed_bytes=0;kgfx_window_layers_disable();kgfx_render_all(black);assert(!flushed_bytes);
    kgfx_image_cache_invalidate_all();kgfx_text_cache_invalidate_all();free(BB_ptr);BB_ptr=0;free(screen);
}
static void test_text_cache_reuse(void)
{
    kfont font={0};font.h=8;
    kgfx_obj object={0};object.kind=KGFX_OBJ_TEXT;object.alpha=255;
    object.u.text.font=&font;object.u.text.scale=1;object.fill=white;
    char line[64]="scroll 0000";object.u.text.text=line;
    uint64_t before=allocations;
    kgfx_text_cache *cache=kgfx_text_cache_ensure(0,&object);
    assert(cache && cache->valid && allocations==before+1);
    uint32_t *storage=cache->pixels;
    for (uint32_t i=0;i<2000;++i) {
        snprintf(line,sizeof(line),"scroll %04u",i);
        object.u.text.x=(int32_t)(i%400);object.u.text.y=(int32_t)(i%200);
        cache=kgfx_text_cache_ensure(0,&object);
        assert(cache && cache->valid && cache->pixels==storage && allocations==before+1);
        assert(cache->pixels[0]==(0xff000000u|'s'));
    }
    uint64_t draws=text_draws;object.u.text.x+=100;
    assert(kgfx_text_cache_ensure(0,&object)==cache && text_draws==draws);
    object.u.text.scale=4;cache=kgfx_text_cache_ensure(0,&object);
    assert(cache && cache->valid && allocations==before+2);
    kgfx_text_cache_invalidate_all();
}
static void test_pending_image_damage(void)
{
    const uint32_t w=320,h=240;uint32_t *screen=calloc((size_t)w*h,4),*host=calloc((size_t)w*h,4);assert(screen&&host);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};assert(!kgfx_init(&bi)&&!kgfx_scene_init());kgfx_set_coherent_cpu_present(1);
    uint32_t a[32*32],b[32*32];for(unsigned i=0;i<1024;++i)a[i]=b[i]=0xff204060;
    kgfx_obj_handle first=kgfx_obj_add_image(a,32,32,20,20,32),second=kgfx_obj_add_image(b,32,32,200,150,32);kgfx_render_all(black);
    gpu_render_rect damage[24];assert(kgfx_cpu_present_damage(damage,24));memcpy(host,screen,(size_t)w*h*4);
    // Undo changes the image in place. Multiple renderer calls can occur
    // before Hyper-V polls the damage queue, including unchanged idle calls.
    for(unsigned i=0;i<1024;++i)a[i]=0xffdc3210;kgfx_image_touch(first);kgfx_render_all(black);
    for(unsigned i=0;i<3;++i)kgfx_render_all(black);
    uint32_t count=kgfx_cpu_present_damage(damage,24);assert(count>0);
    for(unsigned i=0;i<count;++i)for(unsigned y=damage[i].y;y<damage[i].y+damage[i].height;++y)memcpy(host+y*w+damage[i].x,screen+y*w+damage[i].x,(size_t)damage[i].width*4);
    assert((host[25*w+25]&0xffffff)==0xdc3210&&host[25*w+25]==screen[25*w+25]&&kgfx_cpu_present_damage(damage,24)==0);
    for(unsigned i=0;i<1024;++i)a[i]=0xff112233;kgfx_image_touch(first);kgfx_render_all(black);
    for(unsigned i=0;i<1024;++i)b[i]=0xffabcdef;kgfx_image_touch(second);kgfx_render_all(black);kgfx_render_all(black);
    assert(kgfx_cpu_present_damage(damage,1)==1);assert(kgfx_cpu_present_damage(damage,24)>0);assert(kgfx_cpu_present_damage(damage,24)==0);
    kgfx_image_cache_invalidate_all();kgfx_text_cache_invalidate_all();free(BB_ptr);BB_ptr=0;free(screen);free(host);
    puts("PASS: in-place image edits reach host damage after idle/multiple renders, pending rectangles drain once and partial reads preserve the rest");
}
static void test_retained_window_damage(void)
{
    const unsigned w=1920,h=1080;uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());
    kgfx_obj_handle root=kgfx_obj_add_rect(80,60,800,600,10,white,1);
    kgfx_obj_handle button=kgfx_obj_add_rect(20,20,30,20,1,red,1);kgfx_obj_set_parent(button,root);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    kgfx_window_layer_state *layer=&g_window_layers[0];
    assert(layer->target.width==832&&layer->target.height==640);
    flushed_bytes=0;kgfx_obj_ref(button)->fill=blue;kgfx_render_all(black);
    assert(flushed_bytes>0&&flushed_bytes<=(uint64_t)64*64*4);
    uint32_t stride=layer->target.stride_bytes/4;
    assert(((uint32_t*)layer->target.cpu_pixels)[25*stride+25]==kgfx_pack(blue));
    unsigned char *expected=malloc((size_t)layer->target.cpu_bytes);assert(expected);
    memcpy(expected,layer->target.cpu_pixels,(size_t)layer->target.cpu_bytes);
    layer->compositable=0;kgfx_render_all(black);
    assert(!memcmp(expected,layer->target.cpu_pixels,(size_t)layer->target.cpu_bytes));free(expected);
    flushed_bytes=0;kgfx_obj_ref(root)->u.rect.x+=20;kgfx_render_all(black);assert(!flushed_bytes);
    kgfx_obj_ref(root)->u.rect.w=1000;kgfx_render_all(black);assert(layer->target.width==1024);
    kgfx_window_layers_prepare(&root,1,0);kgfx_obj_ref(button)->fill=red;
    flushed_bytes=0;kgfx_render_all(black);assert(!flushed_bytes);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    stride=layer->target.stride_bytes/4;assert(((uint32_t*)layer->target.cpu_pixels)[25*stride+25]==kgfx_pack(red));
    kgfx_window_layers_prepare(&root,1,0);kgfx_obj_ref(root)->u.rect.w=1010;kgfx_obj_ref(root)->u.rect.h=610;
    kgfx_render_all(black);assert(layer->destination.width==1000&&layer->destination.height==600);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    assert(layer->destination.width==1010&&layer->destination.height==610);
    assert(!kgfx_obj_destroy(button));kgfx_render_all(black);
    assert(((uint32_t*)layer->target.cpu_pixels)[25*stride+25]==kgfx_pack(white));
    kgfx_window_layer_release(layer);kgfx_window_layers_disable();free(BB_ptr);BB_ptr=0;free(screen);
    puts("PASS: window-sized storage, tile repaint pixel parity, drag without raster, resize, deferred updates and object removal");
}
static void test_region_image_damage(void)
{
    const unsigned w=640,h=480;uint32_t *screen=calloc((size_t)w*h,4),*pixels=calloc((size_t)w*h,4);assert(screen&&pixels);
    for(unsigned i=0;i<w*h;++i)pixels[i]=0xff204060;
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());kgfx_set_coherent_cpu_present(1);
    kgfx_obj_handle image=kgfx_obj_add_image(pixels,w,h,0,0,w);kgfx_render_all(black);
    pixels[20*w+20]=0xffabcdef;kgfx_image_touch_region(image,20,20,1,1);
    pixels[21*w+22]=0xff123456;kgfx_image_touch_region(image,22,21,1,1);
    flushed_bytes=0;kgfx_render_all(black);assert(flushed_bytes&&flushed_bytes<=(uint64_t)64*64*4);
    assert((screen[20*w+20]&0xffffff)==0xabcdef&&(screen[21*w+22]&0xffffff)==0x123456);
    pixels[400*w+500]=0xff112233;kgfx_image_touch(image);
    pixels[20*w+20]=0xff445566;kgfx_image_touch_region(image,20,20,1,1);
    kgfx_render_all(black);assert((screen[400*w+500]&0xffffff)==0x112233);
    free(BB_ptr);BB_ptr=0;free(screen);free(pixels);
    puts("PASS: image regions coalesce and full publication cannot be hidden by a later region hint");
}
static void test_gpu_window_job(void)
{
    const unsigned w=640,h=480;uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());
    kgfx_obj_handle root=kgfx_obj_add_rect(0,0,320,240,10,white,1);
    kgfx_obj_handle child=kgfx_obj_add_rect(20,20,50,30,1,red,1);kgfx_obj_set_parent(child,root);
    kgfx_obj_ref(child)->alpha=127;
    uint32_t image[4]={0xffff0000,0x8000ff00,0xff0000ff,0x00000000};
    kgfx_obj_handle bitmap=kgfx_obj_add_image(image,2,2,100,100,2);kgfx_obj_set_parent(bitmap,root);
    kgfx_image_set_size(bitmap,21,19);
    kgfx_obj_handle smooth=kgfx_obj_add_image(image,2,2,140,140,2);kgfx_obj_set_parent(smooth,root);
    kgfx_image_set_size(smooth,27,29);kgfx_image_set_sample_mode(smooth,KGFX_IMAGE_SAMPLE_BILINEAR);
    kfont font={.h=8};kgfx_obj_handle label=kgfx_obj_add_text(&font,"GPU labels",25,190,4,white,255,1,0,0,KTEXT_ALIGN_LEFT,1);
    kgfx_obj_set_parent(label,root);
    kgfx_obj_handle circle=kgfx_obj_add_circle(150,80,12,2,blue,1);kgfx_obj_set_parent(circle,root);
    for(unsigned i=0;i<2500;++i){
        kgfx_obj_handle tile=kgfx_obj_add_rect(80+(i%50)*4,10+(i/50)*4,3,3,3,i%2?blue:red,1);
        kgfx_obj_set_parent(tile,root);
    }
    test_gpu_ui_enabled=1;g_gpu_present_enabled=1;kgfx_gpu_ui_enable(1);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);assert(kgfx_gpu_ui_busy());
    assert(U.draw_count<=16u); /* 2,500 mixed-colour objects share atlas batches. */
    unsigned guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert(!kgfx_gpu_ui_busy()&&kgfx_gpu_ui_status()==2&&test_gpu_ui_submissions>1);
    kgfx_window_layer_state *layer=&g_window_layers[0];uint32_t stride=layer->target.stride_bytes/4;
    assert((((uint32_t*)layer->target.cpu_pixels)[25*stride+25]&0xffffff)==0xff8080);
    uint64_t painted_before_raise=g_metrics.layer_paint_pixels;
    g_gpu_frame_dirty=0;g_gpu_frame_damage=(gpu_render_rect){0};kgfx_obj_ref(root)->z+=10;
    kgfx_render_all(black);
    assert(g_gpu_frame_dirty&&g_gpu_frame_damage.width>=layer->destination.width&&g_gpu_frame_damage.height>=layer->destination.height);
    assert(g_metrics.layer_paint_pixels==painted_before_raise);
    puts("PASS: raising a retained window damages composition immediately without repainting its cached contents");
    kgfx_obj_handle foreground=kgfx_obj_add_rect(0,400,640,80,100,blue,1);
    kgfx_obj_ref(foreground)->alpha=128;
    kgfx_obj_handle cursor=kgfx_obj_add_rect(10,410,8,8,200,white,1);
    kgfx_gpu_foreground_set(&foreground,1u);kgfx_gpu_overlay_set(cursor);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    gpu_render_surface_handle composed;gpu_render_target output;
    assert(!gpu_render_surface_create(&(gpu_render_surface_desc){w,h,GPU_RENDER_FORMAT_BGRX8888},&composed));
    assert(!gpu_render_surface_target(composed,&output));
    for(unsigned i=0;i<w*h;++i)((uint32_t *)output.cpu_pixels)[i]=0x102030;
    assert(kgfx_gpu_overlay_submit(&output,&(gpu_render_rect){0,0,w,h}));
    assert(((uint32_t *)output.cpu_pixels)[410*w+10]==0x102030);
    guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert(!kgfx_gpu_ui_busy()&&kgfx_gpu_ui_status()==2);
    assert((((uint32_t *)output.cpu_pixels)[410*w+10]&0xffffff)==0xffffff);
    assert((((uint32_t *)output.cpu_pixels)[405*w+5]&0xffffff)==0x081098);
    kgfx_obj_handle hud=kgfx_obj_add_text(&font,"FPS 60",20,10,10000,white,255,
                                         1,0,0,KTEXT_ALIGN_LEFT,1);
    kgfx_obj_handle foreground_roots[]={foreground,hud};
    kgfx_gpu_foreground_set(foreground_roots,2u);
    kgfx_render_all(black);
    const gpu_render_rect hud_damage={20,10,36,8};
    unsigned jobs_before_hud=test_gpu_ui_submissions;
    uint64_t uploads_before_hud=g_metrics.gpu_upload_bytes;
    assert(kgfx_gpu_overlay_submit(&output,&hud_damage));
    guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert((((uint32_t *)output.cpu_pixels)[10*w+20]&0xffffff)=='F');
    assert(((uint32_t *)output.cpu_pixels)[10*w+19]==0x102030);
    assert(!kgfx_gpu_ui_busy() && test_gpu_ui_submissions>jobs_before_hud);
    assert(g_metrics.gpu_upload_bytes>uploads_before_hud);
    assert(kgfx_gpu_overlay_submit(&output,&(gpu_render_rect){0,400,30,20}));
    guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert(!kgfx_gpu_ui_busy()&&kgfx_gpu_ui_status()==2);
    assert(test_gpu_ui_submissions>jobs_before_hud);
    assert(!kgfx_obj_destroy(hud));
    puts("PASS: FPS label uses GPU foreground rendering");
    assert(!gpu_render_surface_release(composed));
    kgfx_gpu_foreground_set(0,0u);kgfx_gpu_overlay_set((kgfx_obj_handle){-1});
    assert(!kgfx_obj_destroy(cursor)&&!kgfx_obj_destroy(foreground));
    /* Cross growth buckets repeatedly without freeing/remapping backing.
     * Retired jobs/presentation are required before view changes. */
    void *stable_pixels=layer->target.cpu_pixels;
    gpu_render_surface_handle stable_surface=layer->surface;
    for(unsigned size=384;size<=640;size+=64) {
        kgfx_gpu_ui_frame_submitted();
        kgfx_obj_ref(root)->u.rect.w=size;kgfx_obj_ref(root)->u.rect.h=400;
        kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
        assert(kgfx_gpu_ui_busy());
        assert(layer->target.cpu_pixels==stable_pixels && layer->surface.slot==stable_surface.slot &&
            layer->surface.generation==stable_surface.generation);
        guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
        assert(kgfx_gpu_ui_status()==2);
        stride=layer->target.stride_bytes/4;
        assert((((uint32_t*)stable_pixels)[399*stride+size-1]&0xffffff)==0xffffff);
    }
    kgfx_gpu_ui_frame_submitted();
    /* Exceeding reserved capacity uses the CPU base instead of remapping. */
    kgfx_obj_ref(root)->u.rect.w=1024;kgfx_obj_ref(root)->u.rect.h=800;
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    assert(!kgfx_gpu_ui_busy() && !layer->compositable && layer->target.cpu_pixels==stable_pixels);
    kgfx_obj_ref(root)->u.rect.w=640;kgfx_obj_ref(root)->u.rect.h=400;
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert(layer->compositable && kgfx_gpu_ui_status()==2 && layer->target.cpu_pixels==stable_pixels);
    kgfx_gpu_ui_frame_submitted();
    /* Force a fresh verification and corrupt the emulated device output:
       the complete CPU reference must be restored before composition. */
    layer->gpu_verified_features=0;kgfx_obj_ref(child)->fill=blue;test_gpu_ui_corrupt=1;
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);assert(kgfx_gpu_ui_busy());
    guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
    assert(kgfx_gpu_ui_status()==3);
    kgfx_gpu_ui_diagnostic diagnostic;
    kgfx_gpu_ui_diagnostic_read(&diagnostic);
    assert(diagnostic.parity && !diagnostic.foreground && diagnostic.x==0 && diagnostic.y==0);
    assert((diagnostic.actual^diagnostic.expected)==1u);
    kgfx_render_metrics_reset();
    kgfx_gpu_ui_diagnostic retained;
    kgfx_gpu_ui_diagnostic_read(&retained);
    assert(retained.parity && retained.actual==diagnostic.actual && retained.expected==diagnostic.expected);
    assert((((uint32_t*)layer->target.cpu_pixels)[25*stride+25]&0xffffff)==0x8080ff);
    test_gpu_ui_corrupt=test_gpu_ui_enabled=g_gpu_present_enabled=0;
    kgfx_window_layer_release(layer);kgfx_window_layers_disable();free(BB_ptr);BB_ptr=0;free(screen);
    puts("PASS: GPU command capture/chunking, pixel parity, stable-backing resize, oversized CPU fallback/resume, fence lifetime and corrupted-output recovery (software backend)");
}
static void test_gpu_present_fairness(void)
{
    const unsigned w=640,h=480;uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());
    kgfx_obj_handle roots[2]={kgfx_obj_add_rect(0,0,200,200,10,red,1),kgfx_obj_add_rect(220,0,200,200,11,blue,1)};
    test_gpu_ui_enabled=g_gpu_present_enabled=1u;kgfx_gpu_ui_enable(1u);kgfx_gpu_ui_frame_submitted();
    int previous=-1;
    for(unsigned frame=0;frame<4;++frame) {
        kgfx_obj_ref(roots[0])->fill=(kcolor){(uint8_t)(frame+1),20,30};
        kgfx_obj_ref(roots[1])->fill=(kcolor){40,(uint8_t)(frame+1),60};
        kgfx_window_layers_prepare(roots,2,1);kgfx_render_all(black);assert(kgfx_gpu_ui_busy());
        int current=U.layer->root.idx;assert(previous<0||current!=previous);previous=current;
        unsigned guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
        assert(!kgfx_gpu_ui_busy()&&kgfx_gpu_ui_needs_present());
        kgfx_obj_ref(roots[0])->fill.r+=20;kgfx_obj_ref(roots[1])->fill.g+=20;
        kgfx_window_layers_prepare(roots,2,!kgfx_gpu_ui_needs_present());kgfx_render_all(black);
        assert(!kgfx_gpu_ui_busy()); /* publish the completed scene before more painting */
        kgfx_gpu_ui_frame_submitted();
    }
    test_gpu_ui_enabled=g_gpu_present_enabled=0;
    for(unsigned i=0;i<2;++i)assert(!kgfx_window_layer_release(&g_window_layers[i]));
    kgfx_window_layers_disable();free(BB_ptr);BB_ptr=0;free(screen);
    puts("PASS: continuous changes cannot starve presentation or another retained window");
}
static void test_decorated_window(void)
{
    const unsigned w=640,h=480;
    uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());
    kgfx_obj_handle root=kgfx_obj_add_rect(50,50,320,240,10,white,1);
    kgfx_obj *o=kgfx_obj_ref(root);
    o->u.rect.radius=10;o->u.rect.shadow=10;o->outline_width=1;o->outline_alpha=255;
    kgfx_obj_handle child=kgfx_obj_add_rect(80,90,60,35,1,red,1);
    kgfx_obj_set_parent(child,root);kgfx_obj_ref(child)->u.rect.radius=5;
    test_gpu_ui_enabled=g_gpu_present_enabled=1;
    kgfx_gpu_ui_enable(1);kgfx_gpu_ui_frame_submitted();
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    assert(kgfx_gpu_ui_busy() && U.reference && (U.features&64));
    for(unsigned i=0;i<100&&kgfx_gpu_ui_busy();++i)kgfx_gpu_ui_update(0,0);
    assert(kgfx_gpu_ui_status()==2 && !kgfx_gpu_ui_busy());
    kgfx_window_layer_state *layer=&g_window_layers[0];
    assert(layer->texture.window_alpha && layer->painted_pad==11);
    uint32_t *p=layer->target.cpu_pixels,stride=layer->target.stride_bytes/4;
    assert(!p[0] && (p[11*stride+11]>>24)<255 && p[90*stride+120]==0xffffffffu);
    assert((p[90*stride+9]>>24)>0 && (p[90*stride+9]>>24)<255);
    uint64_t before=g_metrics.layer_paint_pixels;
    unsigned jobs=test_gpu_ui_submissions;
    for(unsigned i=1;i<=60;i++){
        o->u.rect.x=50+i;o->u.rect.visual_y=10-i/6;o->u.rect.reveal=i<60?i*4:0;
        kgfx_gpu_ui_frame_submitted();kgfx_render_all(black);
        assert(!kgfx_gpu_ui_busy() && layer->destination.x==39+i);
        assert(layer->destination.height==(i<60?11+(240*i*4+255)/256:262));
    }
    assert(g_metrics.layer_paint_pixels==before && jobs==test_gpu_ui_submissions);
    kgfx_obj_handle pointer=kgfx_obj_add_rect(5,5,8,8,99,white,1);
    kgfx_gpu_overlay_set(pointer);
    g_gpu_base_dirty=g_gpu_frame_dirty=0;
    kgfx_render_all(black);
    assert(g_gpu_frame_dirty && !g_gpu_base_dirty);
    g_gpu_frame_dirty=0;kgfx_obj_ref(pointer)->u.rect.x=250;
    kgfx_render_all(black);
    assert(g_gpu_frame_dirty && !g_gpu_base_dirty && g_metrics.layer_paint_pixels==before);
    kgfx_gpu_overlay_set((kgfx_obj_handle){-1});
    assert(!kgfx_obj_destroy(pointer));
    kgfx_obj_ref(child)->fill=blue;
    kgfx_render_all(black);assert(kgfx_gpu_ui_busy());
    for(unsigned i=0;i<100&&kgfx_gpu_ui_busy();++i)kgfx_gpu_ui_update(0,0);
    assert(kgfx_gpu_ui_status()==2 && p[110*stride+115]==0xff0000ff);
    assert(g_metrics.layer_paint_pixels-before<342*262);
    kgfx_gpu_ui_enable(0);o->alpha=200;
    kgfx_render_all(black);
    assert(!kgfx_gpu_ui_busy() && p[90*stride+120]==0xc8c8c8c8);
    kgfx_gpu_ui_enable(1);layer->gpu_verified_features=0;
    o->alpha=201;kgfx_render_all(black);assert(kgfx_gpu_ui_busy());
    for(unsigned i=0;i<100&&kgfx_gpu_ui_busy();++i)kgfx_gpu_ui_update(0,0);
    assert(kgfx_gpu_ui_status()==2 && p[90*stride+120]==0xc9c9c9c9);
    uint32_t thumb[80*60];
    uint64_t version=0;
    assert(kgfx_window_thumbnail(root,thumb,80,60,&version)==1);
    assert(thumb[26*80+26]==0xff0000ff && thumb[5*80+5]==0xffc9c9c9);
    assert(!kgfx_window_thumbnail(root,thumb,80,60,&version));
    kgfx_gpu_ui_frame_submitted();
    o->alpha=140;o->u.rect.blur=1;
    kgfx_obj_ref(child)->alpha=62;
    kgfx_gpu_backdrop_enable(1);
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    assert(kgfx_gpu_ui_busy() && !kgfx_window_thumbnail(root,thumb,80,60,&version));
    for(unsigned i=0;i<100&&kgfx_gpu_ui_busy();++i)kgfx_gpu_ui_update(0,0);
    assert(p[90*stride+120]==0x8c8c8c8c && (p[110*stride+120]>>24)==168);
    assert(kgfx_window_thumbnail(root,thumb,80,60,&version)==1);
    assert(thumb[5*80+5]==0xff8c8c8c);
    kgfx_composition_layer queued;
    o->alpha=255;o->u.rect.blur=0;
    assert(kgfx_window_layers_snapshot(&queued,1)==1 && queued.blur && !queued.revealing);
    kgfx_gpu_ui_frame_submitted();
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    for(unsigned i=0;i<100&&kgfx_gpu_ui_busy();++i)kgfx_gpu_ui_update(0,0);
    assert(kgfx_window_layers_snapshot(&queued,1)==1 && !queued.blur);
    assert((p[90*stride+120]>>24)==255);
    kgfx_gpu_backdrop_enable(0);
    puts("PASS: cached preview refresh, GPU busy exclusion and translucent popup rows");
    test_gpu_ui_enabled=g_gpu_present_enabled=0;
    assert(!kgfx_window_layer_release(layer));
    kgfx_window_layers_disable();free(BB_ptr);BB_ptr=0;free(screen);
    puts("PASS: GPU rounded window, translucent popup, shadow, partial repaint, CPU fallback and 60 moves with zero raster jobs");
}
static void test_boot_ui_pool(void)
{
    for(unsigned i=0;i<GPU_RENDER_MAX_SURFACES;++i)
        if(test_surfaces[i].cpu_pixels)assert(!gpu_render_surface_release(test_surfaces[i].surface));
    memset(&U,0,sizeof(U));U.status=1;
    memset(g_window_layers,0,sizeof(g_window_layers));
    const unsigned w=640,h=480;uint32_t *screen=calloc((size_t)w*h,4);assert(screen);
    boot_info bi={0};bi.fb=(boot_fb){.fb_base=(uintptr_t)screen,.width=w,.height=h,.pitch=w*4,.pixel_format=1};
    assert(!kgfx_init(&bi)&&!kgfx_scene_init());
    kgfx_obj_handle root=kgfx_obj_add_rect(0,0,320,240,10,white,1);
    test_surface_fail_after=2;
    assert(kgfx_gpu_ui_prepare_resources()<0 && U.resources_sealed && !U.resources_ready);
    kgfx_gpu_ui_enable(1);assert(kgfx_gpu_ui_status()==0);
    for(unsigned i=0;i<GPU_RENDER_MAX_SURFACES;++i)assert(!test_surfaces[i].cpu_pixels);
    unsigned failed_count=test_surface_creations;
    test_gpu_ui_enabled=g_gpu_present_enabled=1;
    kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
    assert(!kgfx_gpu_ui_busy() && test_surface_creations==failed_count);
    /* Fresh-boot retry in the model, after proving failure stays sealed. */
    test_gpu_ui_enabled=g_gpu_present_enabled=0;test_surface_fail_after=-1;
    U.resources_sealed=0;U.status=1;
    assert(!kgfx_gpu_ui_prepare_resources() && U.resources_ready);
    unsigned count=test_surface_creations;
    assert(!kgfx_gpu_ui_prepare_resources() && test_surface_creations==count);
    uint32_t *image=malloc(1024u*1023u*4u);assert(image);
    for(unsigned i=0;i<1024u*1023u;++i)image[i]=0xff204060;
    /* Fill all four atlases, including ones that were formerly allocated
     * only after a resize. The pool must not grow at runtime. */
    for(unsigned a=0;a<KGFX_UI_ATLASES;++a) {
        kgfx_obj_handle object=kgfx_obj_add_image(image,1024,1023,10000,10000,1024);
        kgfx_obj_ref(object)->visible=0;g_gpu_ui_object=(uint16_t)object.idx;
        assert(kgfx_gpu_ui_texture(image,1024,1023,1024,255,0));
    }
    assert(test_surface_creations==count);
    U.evict=1;test_gpu_ui_enabled=g_gpu_present_enabled=1;
    void *backing=g_window_layers[0].target.cpu_pixels;
    for(unsigned size=320;size<=640;size+=64) {
        kgfx_gpu_ui_frame_submitted();kgfx_obj_ref(root)->u.rect.w=size;
        kgfx_window_layers_prepare(&root,1,1);kgfx_render_all(black);
        unsigned guard=0;while(kgfx_gpu_ui_busy()&&guard++<100)kgfx_gpu_ui_update(0,0);
        assert(kgfx_gpu_ui_status()==2 && test_surface_creations==count);
        assert(g_window_layers[0].target.cpu_pixels==backing);
    }
    test_gpu_ui_enabled=g_gpu_present_enabled=0;
    for(unsigned i=0;i<GPU_RENDER_MAX_SURFACES;++i)
        if(test_surfaces[i].cpu_pixels)assert(!gpu_render_surface_release(test_surfaces[i].surface));
    free(image);free(BB_ptr);BB_ptr=0;free(screen);
    puts("PASS: UI boot-pool rollback, sealed failure fallback, all-atlas pressure/eviction and repeated resize without runtime surface creation");
}
int main(void)
{
    run_resolution(1920,1080);flushed_bytes=0;run_resolution(640,480);
    test_text_cache_reuse();
    test_pending_image_damage();
    test_retained_window_damage();
    test_region_image_damage();
    test_gpu_window_job();
    test_gpu_present_fairness();
    test_decorated_window();
    test_boot_ui_pool();
    puts("PASS: 2000 text-cache mutations reuse allocation; position-only change reuses raster; cache growth; production CPU renderer at 1080p/640x480: idle frames do no repaint, cursor updates stay below 64 KiB, old pixels restore, wallpaper cache persists, GPU-to-CPU transition redraws once");
    return 0;
}
