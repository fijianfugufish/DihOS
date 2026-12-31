#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct krenderbench_report {
    uint32_t active, buttons, width, height, animate;
    uint64_t clicks, elapsed_ms, scene_samples, scene_p95_us;
    uint64_t present_samples, present_p95_us, present_over_budget;
    uint64_t gpu_samples, gpu_p95_us, gpu_over_budget;
} krenderbench_report;
int krenderbench_start(uint32_t buttons, uint32_t width, uint32_t height);
void krenderbench_stop(void);
void krenderbench_animate(uint8_t enabled);
void krenderbench_update(void);
void krenderbench_read(krenderbench_report *out);
#ifdef __cplusplus
}
#endif
