#pragma once
#include <stdint.h>

// Desktop-thread preferences. Zero radius, spread or duration disables that effect.
typedef struct ui_effects {
    uint16_t window_radius, control_radius, shadow, opacity, hover_ms, motion_ms;
    uint8_t reduced, disabled, blur, alternate_opacity;
} ui_effects;
enum { UI_NO_CORNERS=1, UI_NO_SHADOWS=2 };

static inline ui_effects ui_effects_default(void)
{
    ui_effects v={10,5,10,100,90,145,0,UI_NO_CORNERS,0,55};
    return v;
}

static inline int ui_effects_valid(const ui_effects *v)
{
    return v->window_radius<=20 && v->control_radius<=12 && v->shadow<=20 &&
           v->opacity>=40 && v->opacity<=100 && v->hover_ms<=400 && v->motion_ms<=450 &&
           v->reduced<=1 && v->disabled<=3 && v->blur<=1 &&
           v->alternate_opacity>=40 && v->alternate_opacity<=100;
}

static inline void ui_effects_toggle_blur(ui_effects *v)
{
    uint8_t previous=(uint8_t)v->opacity;
    v->opacity=v->alternate_opacity;
    v->alternate_opacity=previous;
    v->blur^=1;
}

static inline int ui_effects_upgrade(ui_effects *v)
{
    if(v->alternate_opacity || v->opacity<70 || v->opacity>100 || v->blur>1)return 0;
    // Versions 8 and 9 shared one opacity. Replace the old automatic tints,
    // retaining custom levels for the mode the user saved.
    if(v->opacity==70 || v->opacity==95)v->opacity=v->blur?55:100;
    v->alternate_opacity=v->blur?100:55;
    return ui_effects_valid(v);
}

static inline int ui_effects_migrate(ui_effects *v,unsigned version)
{
    if(!ui_effects_valid(v))return 0;
    if(version<12 && v->disabled){
        if(v->disabled!=1)return 0;
        v->disabled=UI_NO_CORNERS|UI_NO_SHADOWS;
        v->reduced=1;
        if(v->blur)ui_effects_toggle_blur(v);
        v->opacity=100;
    }
    return 1;
}

static inline void ui_effects_toggle(ui_effects *v,unsigned bit)
{
    ui_effects defaults=ui_effects_default();
    if(bit==UI_NO_SHADOWS && !v->shadow){
        v->shadow=defaults.shadow;
        v->disabled&=~UI_NO_SHADOWS;
    }else if(bit==UI_NO_CORNERS && !v->window_radius && !v->control_radius){
        v->window_radius=defaults.window_radius;
        v->control_radius=defaults.control_radius;
        v->disabled&=~UI_NO_CORNERS;
    }else v->disabled^=bit;
}

static inline ui_effects ui_effects_resolve(ui_effects v)
{
    if(v.disabled&UI_NO_CORNERS)v.window_radius=v.control_radius=0;
    if(v.disabled&UI_NO_SHADOWS)v.shadow=0;
    if(v.reduced)v.hover_ms=v.motion_ms=0;
    return v;
}

// Smoothstep in 8-bit fixed point, safe across a wrapping millisecond clock.
static inline unsigned ui_transition(uint32_t elapsed,uint32_t duration)
{
    if (!duration || elapsed>=duration) return 256;
    unsigned t=elapsed*256/duration;
    return (t*t*(768-2*t)+32768)>>16;
}

#ifdef __cplusplus
extern "C" {
#endif
extern ui_effects ui_visuals;
extern uint32_t ui_frame_ms;
#ifdef __cplusplus
}
#endif
