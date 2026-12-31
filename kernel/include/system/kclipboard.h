#pragma once

#include <stdint.h>

#ifdef __cplusplus
extern "C"
{
#endif

uint32_t kclipboard_set_text(const char *text, uint32_t len);
uint32_t kclipboard_copy_text(char *out, uint32_t cap);
uint32_t kclipboard_length(void);
uint32_t kclipboard_count(void);
const char *kclipboard_entry(uint32_t index);
int kclipboard_choose(uint32_t index);
void kclipboard_remove(uint32_t index);
void kclipboard_clear(void);
uint32_t kclipboard_revision(void);

#ifdef __cplusplus
}
#endif

