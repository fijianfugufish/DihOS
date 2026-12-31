#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "gpu/gpu_core.h"
#include "gpu/adreno_x1_85_3d.h"
#include "gpu/gpu_render.h"
#define GPU_CORE_MESART_UNIFORM_POOL_IOVA 0x44100000ull
#include "../kernel/gpu/gpu_core_resources.h"
static gpu_buffer g_mesart_uniform_pool;

void asm_dma_clean_range(const void *p,uint64_t n){(void)p;(void)n;}
#include "../kernel/gpu/gpu_core_uniforms.inc"
int main(void)
{
    g_mesart_uniform_pool=(gpu_buffer){.cpu=calloc(1,GPU_CORE_MESART_UNIFORM_POOL_BYTES),
        .iova=GPU_CORE_MESART_UNIFORM_POOL_IOVA,.size_bytes=GPU_CORE_MESART_UNIFORM_POOL_BYTES};
    assert(g_mesart_uniform_pool.cpu);
    mesart_renderer_graphics_pipeline p={.fragment_texture_count=1,
        .reflection={.fragment_app_ubo_count=1}};
    adreno_x1_85_3d_draw d={0};
    const float tint[4]={1,0.5f,0.25f,1};
    /* Reproduce the old admitted profile: it must reject a supplied vec4. */
    assert(gpu_core_mesart_configure_default_uniforms(&p,&d,1,1,0,0,0,tint,1)==-1);
    p.fragment_uniform_vec4s=1;
    assert(!gpu_core_mesart_configure_default_uniforms(&p,&d,1,1,0,0,0,tint,1));
    assert(!memcmp(d.fragment_default_ubo_values,tint,sizeof(tint)));
    /* Ordinary composition supplies no tint and must still get white. */
    assert(!gpu_core_mesart_configure_default_uniforms(&p,&d,1,1,1,0,0,0,0));
    const float white[4]={1,1,1,1};
    assert(!memcmp(d.fragment_default_ubo_values,white,sizeof(white)));
    p.fragment_texture_count=0;
    assert(!gpu_core_mesart_configure_default_uniforms(&p,&d,1,1,2,0,0,tint,1));
    assert(!memcmp(d.fragment_default_ubo_values,tint,sizeof(tint)));
    assert(gpu_core_mesart_configure_default_uniforms(&p,&d,1,1,2,0,0,tint,2)==-1);
    free(g_mesart_uniform_pool.cpu);
    puts("PASS: production Adreno uniform admission rejects zero allowance, accepts tint/solid colour, preserves white composition default and rejects excess uniforms");
}
