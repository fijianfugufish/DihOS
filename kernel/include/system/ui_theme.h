#pragma once
#include "../../../sdk/sacx/include/sacx_theme.h"
#include "kwrappers/kui_types.h"
#include "system/ui_effects.h"
#ifdef __cplusplus
extern "C" {
#endif
#define UI_THEME_RULES 16u
#define UI_DIHOS_BLUE 0x6878f5u
#define UI_DEFAULT_ACCENT 4u

static inline uint32_t ui_mix(uint32_t base_color,uint32_t accent,unsigned percent)
{
    uint32_t value=0;
    for(unsigned shift=0;shift<24;shift+=8){
        unsigned a=(base_color>>shift)&255u,b=(accent>>shift)&255u;
        value|=((a*(100-percent)+b*percent+50)/100)<<shift;
    }
    return value;
}
typedef struct ui_theme_rule {
    uint32_t app;
    uint8_t accent; /* zero inherits, 1..4 select a palette */
    uint8_t enforce;
    uint8_t reserved[2];
} ui_theme_rule;

#define UI_THEME_COLORS 18u
typedef struct ui_custom_palette {
    uint32_t mask, rgb[UI_THEME_COLORS];
} ui_custom_palette;

typedef struct ui_personalisation {
    ui_custom_palette colors[UI_THEME_RULES + 1]; /* first palette is global */
    uint16_t bar, gap, width, border, scrollbar, delay;
} ui_personalisation;

static inline uint32_t *ui_theme_color(sacx_theme *t, unsigned i)
{
    switch (i) {
    case 0: return &t->background;
    case 1: return &t->surface;
    case 2: return &t->title;
    case 3: return &t->border;
    case 4: return &t->text;
    case 5: return &t->muted;
    case 6: return &t->accent;
    case 7: return &t->button;
    case 8: return &t->hover;
    case 9: return &t->pressed;
    case 10: return &t->disabled;
    case 11: return &t->selected;
    case 12: return &t->selection;
    case 13: return &t->field;
    case 14: return &t->field_focus;
    case 15: return &t->danger;
    case 16: return &t->track;
    case 17: return &t->thumb;
    default: return &t->accent;
    }
}
void ui_theme_publish_custom(uint8_t accent, uint8_t contrast, const ui_theme_rule *rules,
                             const ui_personalisation *custom);
uint32_t ui_theme_key(const char *path);
void ui_theme_publish(uint8_t accent, uint8_t contrast, const ui_theme_rule *rules);
void ui_theme_get(uint32_t app, sacx_theme *out);
uint32_t ui_theme_revision(void);
static inline kcolor ui_rgb(uint32_t rgb)
{
    kcolor color = {(uint8_t)(rgb >> 16), (uint8_t)(rgb >> 8), (uint8_t)rgb};
    return color;
}
#ifdef __cplusplus
}
#endif
