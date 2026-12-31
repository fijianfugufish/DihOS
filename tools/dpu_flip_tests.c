#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/gpu/qcom_dpu_present.c"

/* Discovery is outside this register/lifetime model. */
int mmio_map_device_identity(uint64_t p,uint64_t n){(void)p;(void)n;return -1;}
int gpu_mmio_map_window(gpu_mmio_window *w,uint64_t p,uint64_t n){(void)w;(void)p;(void)n;return -1;}
void gpu_mmio_unmap_window(gpu_mmio_window *w){(void)w;}
int gpu_smmuv2_probe(const gpu_mmio_window *w,gpu_smmuv2_caps *c){(void)w;(void)c;return -1;}
int gpu_smmuv2_find_stream_binding(const gpu_mmio_window *w,const gpu_smmuv2_caps *c,uint32_t i,gpu_smmuv2_stream_binding *o){(void)w;(void)c;(void)i;(void)o;return -1;}
int gpu_smmuv2_read_context_state(const gpu_mmio_window *w,const gpu_smmuv2_caps *c,uint32_t i,gpu_smmuv2_context_state *o){(void)w;(void)c;(void)i;(void)o;return -1;}
int gpu_smmuv2_read_context_fault(const gpu_mmio_window *w,const gpu_smmuv2_caps *c,uint32_t i,gpu_smmuv2_context_fault *o){(void)w;(void)c;(void)i;(void)o;return -1;}
void terminal_print(const char *s){(void)s;}
void terminal_warn(const char *s){(void)s;}
void terminal_success(const char *s){(void)s;}
void terminal_print_inline_hex64(uint64_t v){(void)v;}
void terminal_print_inline_hex32(uint32_t v){(void)v;}
void terminal_print_inline_hex8(uint32_t v){(void)v;}
void terminal_flush_log(void){}

int main(void)
{
    uint32_t pipes[2][64]={{0}},ctl[128]={0};
    G_dpu_present=(qcom_dpu_present_state){
        .pipe={(volatile uint8_t *)pipes[0],(volatile uint8_t *)pipes[1]},
        .ctl=(volatile uint8_t *)ctl,.takeover_ready=1,.gop_address=0x100000};
    assert(!qcom_dpu_present_flip_complete());
    assert(qcom_dpu_present_flip(0x200000)==0);
    assert(pipes[0][SSPP_SRC0_ADDR/4]==0x200000);
    assert(pipes[1][SSPP_SRC0_ADDR/4]==0x200000);
    assert(!qcom_dpu_present_flip_complete());
    /* Fast GPU finishes the next frame before the display has latched. */
    assert(qcom_dpu_present_flip(0x300000)==-3);
    assert(pipes[0][SSPP_SRC0_ADDR/4]==0x200000);
    ctl[CTL_FLUSH/4]=2;assert(!qcom_dpu_present_flip_complete());
    ctl[CTL_FLUSH/4]=1;assert(!qcom_dpu_present_flip_complete());
    ctl[CTL_FLUSH/4]=0;assert(qcom_dpu_present_flip_complete());
    assert(qcom_dpu_present_flip(0x300000)==0);
    assert(!qcom_dpu_present_flip_complete());
    ctl[CTL_FLUSH/4]=0;assert(qcom_dpu_present_flip_complete());
    qcom_dpu_present_restore_gop();
    assert(pipes[0][SSPP_SRC0_ADDR/4]==0x100000);
    assert(pipes[1][SSPP_SRC0_ADDR/4]==0x100000);
    assert(!qcom_dpu_present_flip_complete());
    puts("PASS: production DPU flip model: shadow writes do not retire scanout, both pipe flushes required, pending flips blocked, GOP restored");
}
