#pragma once
#include <stdint.h>

/* Optional copy-out ABI. Colours are 0x00RRGGBB. Dimensions are logical px.
 * Poll revision on update and repaint UI only. Never recolour document pixels. */
/* Protect data colours under system enforcement. Locks survive style changes.
 * A locked disabled button retains its normal fill. Pass 0 to unlock. */
#define SACX_LOCK_FILL 1u
#define SACX_LOCK_HOVER 2u
#define SACX_LOCK_PRESSED 4u
#define SACX_LOCK_DISABLED 8u
#define SACX_LOCK_OUTLINE 16u
#define SACX_LOCK_FILLS 15u
#define SACX_LOCK_ALL 31u
#define SACX_THEME_VERSION 1u
#define SACX_THEME_ENFORCE 1u
typedef struct sacx_theme {
    uint32_t version, bytes, revision, flags;
    uint32_t background, surface, title, border, text, muted, accent;
    uint32_t button, hover, pressed, disabled, selected, selection;
    uint32_t field, field_focus, danger, track, thumb;
    uint16_t border_width, padding, gap, control_height;
    uint16_t text_scale, scrollbar_width, tooltip_delay_ms, hover_ms;
} sacx_theme;
