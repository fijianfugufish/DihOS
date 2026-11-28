#pragma once
#include <stdint.h>

#define KTEXT_CARET_BLINK_MS 500u
#define KTEXT_REPEAT_DELAY_MS 500u
#define KTEXT_REPEAT_INTERVAL_MS 40u

/* Elapsed wall time, independent of render/poll frequency. */
static inline uint8_t ktext_caret_phase(uint64_t now, uint64_t reset)
{
    return (uint8_t)(((now - reset) / KTEXT_CARET_BLINK_MS) & 1u);
}

static inline uint8_t ktext_repeat_trigger(uint8_t usage, uint8_t pressed,
    uint8_t down, uint64_t now, uint8_t *active, uint64_t *next)
{
    if (pressed) {
        *active = usage;
        *next = now + KTEXT_REPEAT_DELAY_MS;
        return 1u;
    }
    if (*active != usage) return 0u;
    if (!down) { *active = 0u; *next = 0u; return 0u; }
    if (now < *next) return 0u;
    /* Skip missed repeats after a stall instead of producing a burst. */
    *next = now + KTEXT_REPEAT_INTERVAL_MS;
    return 1u;
}
