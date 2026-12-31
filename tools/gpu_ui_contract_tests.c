#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include "../kernel/gpu/gpu_render.c"
static unsigned submitted,freed;
static int release_busy;
int gpu_buffer_alloc(gpu_buffer *b,uint64_t size,uint32_t flags)
{*b=(gpu_buffer){.cpu=calloc(1,(size_t)size),.size_bytes=size,.phys=0x100000,.flags=flags};return b->cpu?0:-1;}
void gpu_buffer_release(gpu_buffer *b){if(b->cpu){free(b->cpu);++freed;}*b=(gpu_buffer){0};}
static int submit(const gpu_render_submission *s,uint64_t *f){(void)s;*f=1;return 0;}
static int submit_ui(const gpu_render_target *t,const gpu_render_ui_draw *d,uint32_t n,uint64_t *f)
{assert(t&&d&&n==1u);++submitted;*f=7u;return 0;}
static int release(gpu_render_surface_handle h)
{if(release_busy)return -1;g_surfaces[h.slot].storage.iova=0u;return 0;}
int main(void)
{
    gpu_render_init();gpu_render_surface_handle handle;
    assert(!gpu_render_surface_create(&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_BGRX8888},&handle));
    gpu_render_target target;assert(!gpu_render_surface_target(handle,&target));
    gpu_render_ui_vertex vertices[6]={{0,0,0,0},{20,0,0,0},{0,20,0,0},{20,0,0,0},{20,20,0,0},{0,20,0,0}};
    gpu_render_ui_draw draw={.pipeline=GPU_RENDER_PIPELINE_COMPOSITOR_SOLID,.vertices=vertices,
        .vertex_count=6u,.scissor={0,0,64,64},.colour={1,0,0,1}};uint64_t fence=99u;
    assert(gpu_render_submit_ui(&target,&draw,1u,&fence)==GPU_RENDER_DISPATCH_CPU_FALLBACK&&!fence);
    gpu_render_backend_ops backend={.info={.name="test",.abi_version=GPU_RENDER_ABI_VERSION,
        .capabilities=GPU_RENDER_CAP_UI_GEOMETRY|GPU_RENDER_CAP_COLOR_TARGET|GPU_RENDER_CAP_AUTO_TRIANGLES|
            GPU_RENDER_CAP_UNIFORM_VEC4},.submit=submit,.submit_ui=submit_ui,.release_surface=release};
    assert(!gpu_render_register_backend(&backend));assert(!gpu_render_submit_ui(&target,&draw,1u,&fence)&&fence==7u&&submitted==1u);
    draw.alpha_blend=1u;assert(gpu_render_submit_ui(&target,&draw,1u,&fence)==GPU_RENDER_DISPATCH_CPU_FALLBACK);draw.alpha_blend=0u;
    draw.vertex_count=4u;assert(gpu_render_submit_ui(&target,&draw,1u,&fence)<0&&!fence);draw.vertex_count=6u;
    union {uint32_t bits;float value;} nan={.bits=0x7fc00000u};vertices[0].x=nan.value;
    assert(gpu_render_submit_ui(&target,&draw,1u,&fence)<0);vertices[0].x=0.0f;
    draw.scissor.x=64u;assert(gpu_render_submit_ui(&target,&draw,1u,&fence)<0);draw.scissor.x=0u;
    draw.colour[0]=1.1f;assert(gpu_render_submit_ui(&target,&draw,1u,&fence)<0);
    assert(submitted==1u);
    draw.pipeline=GPU_RENDER_PIPELINE_POPUP_FILTER;
    draw.colour[0]=0.125f;
    uint32_t pixels[64*64]={0};
    draw.texture=(gpu_render_texture){.cpu_pixels=pixels,.cpu_bytes=sizeof(pixels),
        .width=64,.height=64,.stride_bytes=256,.format=GPU_RENDER_FORMAT_BGRX8888,
        .sample_mode=GPU_RENDER_SAMPLE_BILINEAR};
    assert(gpu_render_submit_ui(&target,&draw,1,&fence)==GPU_RENDER_DISPATCH_CPU_FALLBACK);
    draw.texture.sample_mode=GPU_RENDER_SAMPLE_NEAREST;
    assert(gpu_render_submit_ui(&target,&draw,1,&fence)<0);
    draw.texture.sample_mode=GPU_RENDER_SAMPLE_BILINEAR;
    draw.alpha_blend=1;
    assert(gpu_render_submit_ui(&target,&draw,1,&fence)<0);
    draw.alpha_blend=0;
    gpu_render_ui_draw mixed[]={draw,draw};
    assert(gpu_render_submit_ui(&target,mixed,2,&fence)<0);
    gpu_render_unregister_backend();
    backend.info.capabilities|=GPU_RENDER_CAP_TEXTURE_2D;
    assert(!gpu_render_register_backend(&backend));
    assert(!gpu_render_submit_ui(&target,&draw,1,&fence) && submitted==2 && fence==7);
    g_surfaces[handle.slot].storage.iova=0x70000000u;release_busy=1;
    assert(gpu_render_surface_release(handle)<0&&!freed&&!gpu_render_surface_target(handle,&target));
    release_busy=0;assert(!gpu_render_surface_release(handle)&&freed==1u);
    assert(gpu_render_surface_target(handle,&target)<0);gpu_render_unregister_backend();
    assert(gpu_render_surface_create_reserved(&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_BGRX8888},1,&handle)<0);
    assert(!gpu_render_surface_create_reserved(&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_BGRX8888},256*256*4,&handle));
    assert(!gpu_render_surface_target(handle,&target));
    gpu_buffer *backing;assert(!gpu_render_backend_surface_backing(&target,&backing));
    backing->iova=0x80000000;void *stable_cpu=backing->cpu;uint64_t stable_phys=backing->phys;
    for(unsigned size=80;size<=256;size+=16) {
        assert(!gpu_render_surface_reconfigure(handle,&(gpu_render_surface_desc){size,size,GPU_RENDER_FORMAT_BGRX8888}));
        gpu_render_target resized;assert(!gpu_render_surface_target(handle,&resized));
        assert(!gpu_render_backend_surface_backing(&resized,&backing));
        assert(resized.cpu_pixels==stable_cpu && backing->phys==stable_phys && backing->iova==0x80000000);
        assert(resized.stride_bytes==size*4 && resized.cpu_bytes==256*256*4);
    }
    assert(gpu_render_backend_surface_backing(&target,&backing)<0); /* old view rejected */
    assert(gpu_render_surface_reconfigure(handle,&(gpu_render_surface_desc){257,256,GPU_RENDER_FORMAT_BGRX8888})<0);
    assert(gpu_render_surface_reconfigure(handle,&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_ARGB8888})<0);
    assert(!gpu_render_surface_target(handle,&target) && target.width==256);
    g_surfaces[handle.slot].storage.iova=0;assert(!gpu_render_surface_release(handle));
    assert(gpu_render_surface_reconfigure(handle,&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_BGRX8888})<0);
    puts("PASS: UI geometry rejection, capability/fence contracts, release ownership and reserved resizing with stable CPU/physical/GPU addresses and stale-view rejection");
    return 0;
}
