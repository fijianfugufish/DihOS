#include "system/ui_theme.h"

/* Writers run on the desktop thread. User tasks can read from other cores.
 * Snapshot the small preference table before resolving colour roles. */
ui_effects ui_visuals;
uint32_t ui_frame_ms;
static uint32_t sequence;
static uint32_t base=UI_DEFAULT_ACCENT;
static ui_custom_palette palettes[UI_THEME_RULES+1];
static uint64_t metrics;
static uint64_t overrides[UI_THEME_RULES];

uint32_t ui_theme_key(const char *path)
{
    if (!path || !*path)
        return 0;
    uint32_t hash = 2166136261u;
    if (path[0] == '0' && path[1] == ':')
        path += 2;
    while (*path) {
        uint8_t c = (uint8_t)*path++;
        if (c >= 'A' && c <= 'Z')
            c += 'a' - 'A';
        if (c == '\\')
            c = '/';
        hash = (hash ^ c) * 16777619u;
    }
    return hash ? hash : 1u;
}

uint32_t ui_theme_revision(void)
{
    return __atomic_load_n(&sequence, __ATOMIC_ACQUIRE);
}

void ui_theme_publish(uint8_t accent, uint8_t contrast, const ui_theme_rule *rules)
{
    ui_theme_publish_custom(accent, contrast, rules, 0);
}

void ui_theme_publish_custom(uint8_t accent, uint8_t contrast, const ui_theme_rule *rules,
                             const ui_personalisation *custom)
{
    __atomic_add_fetch(&sequence, 1u, __ATOMIC_ACQ_REL);
    for (unsigned i=0; i<=UI_THEME_RULES; ++i) {
        const ui_custom_palette *p = custom ? &custom->colors[i] : 0;
        __atomic_store_n(&palettes[i].mask, p ? p->mask : 0, __ATOMIC_RELAXED);
        for (unsigned j=0; p && j<UI_THEME_COLORS; ++j)
            if (p->mask & (1u<<j))
                __atomic_store_n(&palettes[i].rgb[j],p->rgb[j],__ATOMIC_RELAXED);
    }
    uint64_t sizes = custom ? custom->border | ((uint64_t)custom->scrollbar<<16) |
                              ((uint64_t)custom->delay<<32) | ((uint64_t)ui_visuals.hover_ms<<48) : (90ull<<48);
    __atomic_store_n(&metrics,sizes,__ATOMIC_RELAXED);
    __atomic_store_n(&base, (accent<=UI_DEFAULT_ACCENT?accent:UI_DEFAULT_ACCENT) |
                             (contrast ? 8u : 0u), __ATOMIC_RELAXED);
    for (unsigned i = 0; i < UI_THEME_RULES; ++i) {
        uint64_t value = rules[i].app | ((uint64_t)rules[i].accent << 32) |
                         ((uint64_t)rules[i].enforce << 40);
        __atomic_store_n(&overrides[i], value, __ATOMIC_RELAXED);
    }
    __atomic_add_fetch(&sequence, 1u, __ATOMIC_RELEASE);
}

void ui_theme_get(uint32_t app, sacx_theme *out)
{
    static const uint32_t accents[] = {0x74aff9, 0x74d6ad, 0xf29d61, 0xbc9cf8, UI_DIHOS_BLUE};
    uint32_t version, options, rule, local, mask, rgb[UI_THEME_COLORS];
    uint64_t sizes;
    for (;;) {
        version = ui_theme_revision();
        if (version & 1u)
            continue;
        options = __atomic_load_n(&base, __ATOMIC_RELAXED);
        rule = local = 0;
        for (unsigned i = 0; app && i < UI_THEME_RULES; ++i) {
            uint64_t item = __atomic_load_n(&overrides[i], __ATOMIC_RELAXED);
            if ((uint32_t)item == app) {
                local = i+1;
                rule = (uint32_t)(item >> 32);
                break;
            }
        }
        sizes = __atomic_load_n(&metrics,__ATOMIC_RELAXED);
        uint32_t own = local ? __atomic_load_n(&palettes[local].mask,__ATOMIC_RELAXED) : 0;
        mask = __atomic_load_n(&palettes[0].mask,__ATOMIC_RELAXED);
        if (rule & 255u) mask &= ~(1u<<6);
        mask |= own;
        for (unsigned bits=mask; bits; bits &= bits-1) {
            unsigned i = (unsigned)__builtin_ctz(bits);
            if (i < UI_THEME_COLORS)
                rgb[i] = __atomic_load_n(&palettes[(own & (1u<<i)) ? local : 0].rgb[i],__ATOMIC_RELAXED);
        }
        __atomic_thread_fence(__ATOMIC_ACQUIRE);
        if (ui_theme_revision() == version)
            break;
    }
    unsigned choice = rule & 255u;
    uint32_t accent = accents[choice && choice <= 4 ? choice - 1u : options & 7u];
    if (mask & (1u<<6)) accent = rgb[6];
    int contrast = options & 8u;
    uint32_t button=contrast ? 0x242932 : 0x2c3340;
    *out = (sacx_theme){
        .version = SACX_THEME_VERSION, .bytes = sizeof(*out), .revision = version,
        .flags = (rule & 256u) ? SACX_THEME_ENFORCE : 0u,
        .background = contrast ? 0x0c0e12 : 0x181c23, .surface = contrast ? 0x171b21 : 0x212630,
        .title = contrast ? 0x111419 : 0x20252e, .border = contrast ? 0x8996aa : 0x485469,
        .text = 0xebeff5, .muted = 0xaebacf, .accent = accent,
        .button = button, .hover = ui_mix(button,accent,16),
        .pressed = ui_mix(0x141820,accent,18), .disabled = 0x252932,
        .selected = ui_mix(0x202633,accent,29),
        .selection = ui_mix(0x161c26,accent,36), .field = contrast ? 0x080a0e : 0x11151c,
        .field_focus = ui_mix(0x11151c,accent,10), .danger = 0xb93e50, .track = 0x191e26, .thumb = 0x63738a,
        .border_width = 1, .padding = 6, .gap = 8, .control_height = 32, .text_scale = 1,
        .scrollbar_width = 10, .tooltip_delay_ms = 550, .hover_ms = 90
    };
    if ((uint16_t)sizes) out->border_width = (uint16_t)sizes;
    if ((uint16_t)(sizes>>16)) out->scrollbar_width = (uint16_t)(sizes>>16);
    if ((uint16_t)(sizes>>32)) out->tooltip_delay_ms = (uint16_t)(sizes>>32);
    out->hover_ms = (uint16_t)(sizes>>48);
    for (unsigned i=0; mask && i<UI_THEME_COLORS; ++i)
        if (mask & (1u<<i)) *ui_theme_color(out,i) = rgb[i];
}
