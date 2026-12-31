#pragma once
#include <stdint.h>

static inline int32_t sacx_ui_map(int32_t pos, int32_t span, int32_t low, int32_t high)
{
    if (span <= 0 || pos <= 0) return low;
    if (pos >= span) return high;
    return (int32_t)(low + ((int64_t)high - low) * pos / span);
}

static inline int32_t sacx_ui_fit(int32_t start, int32_t size, int32_t limit)
{
    if (start < 0 || size >= limit) return 0;
    return start > limit - size ? limit - size : start;
}

static inline int32_t sacx_ui_scroll_width(uint32_t width)
{
    return width < 3 ? 3 : width > 12 ? 12 : (int32_t)width;
}
