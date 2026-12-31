#pragma once

#include <stdint.h>

/* Optional presentation clock and audited split-pipe physical flips for
 * X1E80100 DPU 9.2. UEFI/GOP remains the fallback. */
int qcom_dpu_present_init(uint32_t width, uint32_t height,
                          uint64_t gop_phys, uint32_t gop_pitch,
                          uint64_t candidate_phys);
uint8_t qcom_dpu_present_ready(void);
uint8_t qcom_dpu_present_frame_boundary(void);
uint8_t qcom_dpu_present_takeover_ready(void);
int qcom_dpu_present_flip(uint64_t scanout_phys);
/* Nonblocking: 1 after the queued address update has latched, 0 while pending. */
uint8_t qcom_dpu_present_flip_complete(void);
void qcom_dpu_present_restore_gop(void);
