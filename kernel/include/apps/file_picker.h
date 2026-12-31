#pragma once
#include "kwrappers/kwindow.h"

#ifdef __cplusplus
extern "C" {
#endif

typedef enum { PICK_OPEN, PICK_SAVE } picker_mode;
typedef enum { PICK_ANY, PICK_WALLPAPER, PICK_THEME, PICK_PACKAGE } picker_filter;
typedef void (*picker_callback)(int accepted,const char *raw,const char *friendly,void *user);

// Paths are borrowed for the duration of the call. The provider owns
// navigation, modal focus, and overwrite confirmation until the callback.
int file_picker_begin(picker_mode mode,kwindow_handle owner,picker_filter filter,
                      const char *directory,const char *name,picker_callback callback,void *user);
int file_picker_active(void);
int file_picker_drop(const char *raw,int x,int y,int released,int directory);

#ifdef __cplusplus
}
#endif
