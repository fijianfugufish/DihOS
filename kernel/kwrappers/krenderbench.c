#include "kwrappers/krenderbench.h"
#include "kwrappers/kwindow.h"
#include "system/ksystem_font.h"
#include "system/dihos_time.h"
#include "gpu/gpu_compositor.h"

#define BENCH_BUTTONS 500u
#define BENCH_BUCKETS 512u
#define BENCH_BUCKET_US 250u
static struct {
    kwindow_handle window;
    kfont font;
    kbutton_handle buttons[BENCH_BUTTONS];
    kgfx_obj_handle labels[BENCH_BUTTONS];
    char numbers[BENCH_BUTTONS][4];
    krenderbench_report report;
    uint64_t started, next_animation, previous_pixels, previous_present;
    uint64_t previous_gpu_jobs;
    uint32_t animated_index;
    uint64_t scene_histogram[BENCH_BUCKETS], present_histogram[BENCH_BUCKETS];
    uint64_t gpu_histogram[BENCH_BUCKETS];
} B;

static void clicked(kbutton_handle button, void *user)
{
    (void)button; (void)user; ++B.report.clicks;
}

static void sample(uint64_t *histogram, uint64_t us)
{
    uint64_t bucket = us / BENCH_BUCKET_US;
    if (bucket >= BENCH_BUCKETS) bucket = BENCH_BUCKETS - 1u;
    ++histogram[bucket];
}

static uint64_t percentile(const uint64_t *histogram, uint64_t samples)
{
    if (!samples) return 0u;
    uint64_t threshold = samples - samples / 20u;
    for (uint32_t i = 0u; i < BENCH_BUCKETS; ++i) {
        if (histogram[i] >= threshold) return (uint64_t)(i + 1u) * BENCH_BUCKET_US;
        threshold -= histogram[i];
    }
    return (uint64_t)BENCH_BUCKETS * BENCH_BUCKET_US;
}

void krenderbench_stop(void)
{
    if (!B.report.active) return;
    B.report.elapsed_ms = dihos_time_monotonic_ms() - B.started;
    for (uint32_t i = 0u; i < B.report.buttons; ++i) {
        if (B.labels[i].idx >= 0) (void)kgfx_obj_destroy(B.labels[i]);
        if (B.buttons[i].idx >= 0) (void)kbutton_destroy(B.buttons[i]);
    }
    (void)kwindow_destroy(B.window);
    B.report.active = 0u;
}

int krenderbench_start(uint32_t count, uint32_t width, uint32_t height)
{
    const kfb *fb = kgfx_info();
    if ((count != 10u && count != 100u && count != 500u) || !fb ||
        width < 240u || height < 180u || width > fb->width || height > fb->height)
        return -1;
    krenderbench_stop();
    B.report = (krenderbench_report){.active=1u,.buttons=count,.width=width,.height=height,.animate=1u};
    for (uint32_t i=0u;i<BENCH_BUTTONS;++i) { B.buttons[i].idx=-1;B.labels[i].idx=-1; }
    for (uint32_t i=0u;i<BENCH_BUCKETS;++i) { B.scene_histogram[i]=0u;B.present_histogram[i]=0u;B.gpu_histogram[i]=0u; }
    if (ksystem_font_init_fallback(&B.font) != 0) { B.report.active=0u;return -1; }
    kwindow_style style=kwindow_style_default();
    B.window=kwindow_create(0,0,width,height,50,&B.font,"Renderer benchmark",&style);
    if (B.window.idx<0) { B.report.active=0u;return -1; }
    kwindow_set_close_deferred(B.window,1u);
    kgfx_obj_handle root=kwindow_root(B.window);
    uint32_t columns=count==10u?5u:count==100u?10u:20u;
    uint32_t rows=(count+columns-1u)/columns;
    uint32_t cell_w=(width-16u)/columns,cell_h=(height-style.titlebar_height-16u)/rows;
    kbutton_style button_style=kbutton_style_default();button_style.outline_width=1u;
    for(uint32_t i=0u;i<count;++i) {
        B.buttons[i]=kbutton_add_rect(8+(i%columns)*cell_w,
            style.titlebar_height+8+(i/columns)*cell_h,cell_w-2u,cell_h>2u?cell_h-2u:1u,
            1,&button_style,clicked,0);
        if(B.buttons[i].idx<0) { krenderbench_stop();return -1; }
        kgfx_obj_handle button=kbutton_root(B.buttons[i]);
        kgfx_obj_set_parent(button,root);kgfx_obj_set_clip_to_parent(button,1u);
        uint32_t number=i+1u;unsigned pos=0u;
        if(number>=100u)B.numbers[i][pos++]=(char)('0'+number/100u);
        if(number>=10u)B.numbers[i][pos++]=(char)('0'+(number/10u)%10u);
        B.numbers[i][pos++]=(char)('0'+number%10u);B.numbers[i][pos]=0;
        B.labels[i]=kgfx_obj_add_text(&B.font,B.numbers[i],3,2,1,white,255u,1u,0,0,KTEXT_ALIGN_LEFT,1u);
        if(B.labels[i].idx<0) { krenderbench_stop();return -1; }
        kgfx_obj_set_parent(B.labels[i],button);kgfx_obj_set_clip_to_parent(B.labels[i],1u);
    }
    B.started=dihos_time_monotonic_ms();B.next_animation=B.started+1000u;B.animated_index=0u;
    B.previous_pixels=0u;B.previous_present=gpu_compositor_presented_frame_count();
    B.previous_gpu_jobs=0u;
    kgfx_render_metrics_reset();kwindow_raise(B.window);return 0;
}

void krenderbench_animate(uint8_t enabled) { B.report.animate=enabled!=0; }

void krenderbench_update(void)
{
    if (!B.report.active) return;
    if (kwindow_close_requested(B.window)) { krenderbench_stop();return; }
    uint64_t now=dihos_time_monotonic_ms();
    kgfx_render_metrics metrics;kgfx_render_metrics_read(&metrics);
    if(now-B.started>=1000u && metrics.layer_paint_pixels!=B.previous_pixels) {
        sample(B.scene_histogram,metrics.last_total_us);++B.report.scene_samples;
    }
    B.previous_pixels=metrics.layer_paint_pixels;
    if(now-B.started>=1000u && metrics.gpu_completed_jobs!=B.previous_gpu_jobs) {
        sample(B.gpu_histogram,metrics.gpu_last_job_us);++B.report.gpu_samples;
        if(metrics.gpu_last_job_us>16667u)++B.report.gpu_over_budget;
    }
    B.previous_gpu_jobs=metrics.gpu_completed_jobs;
    uint64_t presented=gpu_compositor_presented_frame_count();
    if(now-B.started>=1000u && presented!=B.previous_present) {
        uint64_t us=gpu_compositor_last_frame_us();sample(B.present_histogram,us);
        ++B.report.present_samples;if(us>16667u)++B.report.present_over_budget;
    }
    B.previous_present=presented;
    if(B.report.animate && now>=B.next_animation) {
        B.next_animation=now+16u;
        kgfx_obj *old=kgfx_obj_ref(kbutton_root(B.buttons[B.animated_index]));
        if(old)old->fill=dim_gray;
        B.animated_index=(B.animated_index+1u)%B.report.buttons;
        kgfx_obj *next=kgfx_obj_ref(kbutton_root(B.buttons[B.animated_index]));
        if(next)next->fill=steel_blue;
    }
}

void krenderbench_read(krenderbench_report *out)
{
    if(!out)return;*out=B.report;
    if(out->active)out->elapsed_ms=dihos_time_monotonic_ms()-B.started;
    out->scene_p95_us=percentile(B.scene_histogram,out->scene_samples);
    out->present_p95_us=percentile(B.present_histogram,out->present_samples);
    out->gpu_p95_us=percentile(B.gpu_histogram,out->gpu_samples);
}
