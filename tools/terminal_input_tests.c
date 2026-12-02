#include "../kernel/kwrappers/ktextbox.c"
#include "kwrappers/string.h"

static void decorate(const char *text, uint8_t *styles, char *suffix, uint32_t cap, void *user)
{
    (void)user;
    for (uint32_t i = 0; text[i]; ++i) styles[i] = 1;
    if (cap >= sizeof("es ") && strcmp(text, "fil") == 0) strcpy(suffix, "es ");
}

int terminal_input_checks(void)
{
    ktextbox_slot *slot = &G_boxes[0];
    static kfont font;
    font.w = 8;
    font.fixed_advance = 1;
    slot->used = slot->enabled = slot->focused = 1;
    slot->font = &font;
    slot->decorate = decorate;
    slot->caret = slot->len = 3;
    strcpy(slot->text, "fil");
    strcpy(slot->display, "fil");
    ktextbox_decorate_display(slot, 0u, 180u);
    if (!strstr(slot->decorated, KTEXT_INLINE_COLOR("82DCCC") "fil") ||
        !strstr(slot->decorated, KTEXT_INLINE_COLOR("84909D") "es ") ||
        ktext_measure_line_px(&font, slot->decorated, 1u, 1) !=
            ktext_measure_line_px(&font, "files ", 1u, 1) ||
        strcmp(ktextbox_text((ktextbox_handle){0}), "fil")) return 1;
    slot->caret = 1;
    ktextbox_decorate_display(slot, 0u, 180u);
    if (slot->suggestion[0] || strstr(slot->decorated, "84909D")) return 2;
    slot->caret = slot->len;
    slot->dismissed = 1;
    slot->dismissed_hash = slot->decoration_hash;
    ktextbox_decorate_display(slot, 0u, 180u);
    if (slot->suggestion[0]) return 3;
    strcpy(slot->text, "fi");
    strcpy(slot->display, "fi");
    slot->caret = slot->len = 2;
    ktextbox_decorate_display(slot, 0u, 180u);
    if (slot->dismissed) return 4;
    return 0;
}
