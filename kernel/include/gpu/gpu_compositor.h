#pragma once

#include <stdint.h>

#include "gpu/gpu_render.h"
#include "mesart/mesart_renderer.h"

/* Admits the signed core shader catalogue once storage and the GPU domain are
 * ready. Failure is non-fatal: KGFX remains the complete CPU renderer. */
/* Reserve the private output before gpu_core_init attaches its SMMU domain. */
int gpu_compositor_prepare_target(void);
int gpu_compositor_init(void);
uint8_t gpu_compositor_core_ready(void);
const mesart_renderer_graphics_pipeline *gpu_compositor_core_pipeline(
    gpu_render_pipeline_kind kind);
void gpu_compositor_update(void);
void gpu_compositor_prepare_scene(void);
uint8_t gpu_compositor_frame_busy(void);
uint8_t gpu_compositor_session_ready(void);
void gpu_compositor_show_session(void);
void gpu_compositor_submit_kgfx_frame(void);
uint64_t gpu_compositor_last_frame_us(void);
/* Composition wall time before the DPU latch wait, including CPU overlays
 * and polling/scheduling. This is not a hardware GPU timestamp measurement. */
uint64_t gpu_compositor_last_render_us(void);
uint64_t gpu_compositor_presented_frame_count(void);
uint32_t gpu_compositor_popup_filter_submissions(void);
const char *gpu_compositor_popup_filter_mode(void);
const char *gpu_compositor_popup_probe(void);
int gpu_compositor_set_ripple(uint8_t enabled);
uint8_t gpu_compositor_ripple_enabled(void);
uint8_t gpu_compositor_ripple_available(void);
