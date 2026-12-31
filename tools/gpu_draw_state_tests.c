#define _CRT_SECURE_NO_WARNINGS
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/gpu/adreno_x1_85_3d.c"

static uint32_t registers[0x40000], writes[0x40000];
static uint32_t payload, next_register;
static uint8_t register_packet;
static void record(uint32_t reg,uint32_t value)
{ assert(reg<0x40000);registers[reg]=value;++writes[reg]; }
int gpu_ring_emit(gpu_command_ring *ring,uint32_t word)
{
    ++ring->write_dwords;
    if(payload) {
        if(register_packet)record(next_register++,word);
        --payload;return 0;
    }
    if((word>>28)==4) {
        register_packet=1;payload=word&0x7fu;next_register=(word>>8)&0x3ffffu;
    } else {
        assert((word>>28)==7);register_packet=0;payload=word&0x3fffu;
    }
    assert(payload);return 0;
}
int adreno_x1_85_emit_context_regs(gpu_command_ring *r,const adreno_x1_85_context_reg *v,uint32_t n)
{ (void)r;assert(!payload);for(uint32_t i=0;i<n;++i)record(v[i].dword_offset,v[i].value);return 0; }
int adreno_x1_85_emit_non_context_regs(gpu_command_ring *r,const adreno_x1_85_context_reg *v,uint32_t n)
{ return adreno_x1_85_emit_context_regs(r,v,n); }
int adreno_x1_85_emit_cp_constants(gpu_command_ring *r,adreno_x1_85_constant_stage s,uint32_t d,const uint32_t *v,uint32_t n)
{ (void)r;(void)s;(void)d;(void)v;(void)n;return 0; }
int adreno_x1_85_emit_cp_constant_ubo(gpu_command_ring *r,adreno_x1_85_constant_stage s,uint32_t i,uint64_t a,uint32_t n)
{ (void)r;(void)s;(void)i;(void)a;(void)n;return 0; }
int adreno_x1_85_emit_cp_memory_probe(gpu_command_ring *r,uint64_t a,uint32_t v)
{ (void)r;(void)a;(void)v;return 0; }

static uint32_t blend_channel(uint32_t src,uint32_t dst,uint32_t alpha)
{
    /* Interpret the final hardware state, including the last type-4 write. */
    if(!(registers[0x8820]&1u))return src;
    uint32_t factors=registers[0x8821];
    assert(((factors&31u)==6u || (factors&31u)==1u) && ((factors>>8)&31u)==7u);
    assert((registers[0xa989]&1u) && (registers[0x8865]&1u));
    return (src*((factors&31u)==1u ? 255u : alpha)+dst*(255u-alpha)+127u)/255u;
}
int main(void)
{
    mesart_renderer_graphics_pipeline p={.ready=1,.pipeline_reflection_ready=1,
        .vertex_code_gpu_va=0x100000,.fragment_code_gpu_va=0x200000,
        .fragment_texture_count=1,.fragment_uniform_vec4s=1,
        .vertex_constant_data_ubo_index=MESART_IR3_BLOB_NO_UBO,
        .fragment_constant_data_ubo_index=MESART_IR3_BLOB_NO_UBO};
    FILE *f=fopen("OS/MesaRuntime/pipelines/compositor_textured.mpip","rb");assert(f);
    assert(fread(&p.reflection,1,sizeof(p.reflection),f)==sizeof(p.reflection));fclose(f);
    uint32_t uniforms[16]={0x3f800000,0x3f800000,0x3f800000,0x3f800000};
    gpu_render_target target={.width=64,.height=64,.stride_bytes=256,
        .cpu_bytes=16384,.format=GPU_RENDER_FORMAT_BGRX8888};
    adreno_x1_85_3d_draw d={.pipeline=&p,.target=&target,.target_gpu_va=0x300000,
        .vertex_buffer_gpu_va=0x400000,.vertex_buffer_bytes=96,.vertex_buffer_stride=16,
        .vertex_count=6,.ui_geometry=1,.alpha_blend=1,.scissor={0,0,64,64},
        .fragment_default_ubo_gpu_va=0x500000,.fragment_default_ubo_bytes=64,
        .fragment_default_ubo_values=uniforms,.fragment_sampler_descriptor_gpu_va=0x600000,
        .fragment_texture_descriptor_gpu_va=0x600040,.fragment_texture_pixels_gpu_va=0x700000};
    assert(!adreno_x1_85_3d_validate_draw(&d));
    const uint8_t modes[]={1,0,2,1,2,0,1};
    for(unsigned i=0;i<sizeof(modes);++i) {
        memset(registers,0,sizeof(registers));memset(writes,0,sizeof(writes));
        payload=0;gpu_command_ring ring={0};d.alpha_blend=modes[i];
        assert(!adreno_x1_85_3d_emit_draw_state(&ring,&d));assert(!payload);
        assert(writes[0x8820]>=2 && writes[0x8821]>=2);
        assert((registers[0x8820]&3u)==(modes[i]?3u:0u));
        if(modes[i]==2u) {
            assert(registers[0x8821]==0x07010701u);
            assert(blend_channel(0,150,0)==150);
            assert(blend_channel(0,255,84)==171);
            assert(blend_channel(127,0,127)==127);
            assert(blend_channel(127,255,127)==255);
        } else if(modes[i]) {
            /* Transparent glyph texels must preserve the logged titlebar RGB. */
            assert(blend_channel(0,0x1a,0)==0x1a);
            assert(blend_channel(0,0x23,0)==0x23);
            assert(blend_channel(0,0x30,0)==0x30);
            assert(blend_channel(255,0x23,255)==255);
            assert(blend_channel(255,0,127)==127);
        } else {
            assert(registers[0x8821]==0x00010001u);
            assert(blend_channel(0,0x23,0)==0);
            assert(!(registers[0xa989]&1u) && !(registers[0x8865]&1u));
        }
    }
    f=fopen("OS/MesaRuntime/pipelines/popup_filter.mpip","rb");assert(f);
    assert(fread(&p.reflection,1,sizeof(p.reflection),f)==sizeof(p.reflection));fclose(f);
    d.alpha_blend=0;
    assert(!adreno_x1_85_3d_validate_draw(&d));
    gpu_command_ring filter_ring={0};
    assert(!adreno_x1_85_3d_emit_draw_state(&filter_ring,&d) && !payload);
    assert(registers[0x8821]==0x00010001u);
    puts("PASS: Adreno replace, popup filter, straight alpha and premultiplied window blending (register model)");
    return 0;
}
