#pragma once
#include "kwrappers/kgfx.h"

// Shared by built-in apps on the desktop thread. Each control owns one slot.
enum class UiIcon {
    none,
#define DIHOS_UI_ICON(name) ic_##name,
#include "../../sdk/sacx/include/sacx_ui_icons.def"
#undef DIHOS_UI_ICON
    count
};
struct UiIconSlot {
    kgfx_obj_handle image;
    UiIcon icon;
};
enum class IconLayout { Center, Leading, Only };
// Use the 16px artwork at twice its native size at the design resolution.
// Fit the row before giving up any of its label or padding.
static inline int ui_icon_side(int target,int inset,int room,int height)
{
    int side=target<16?16:target;
    if(side>room)side=room;
    if(side>height-inset)side=height-inset;
    return side<16?0:side;
}
void place_ui_icon(UiIconSlot &slot,UiIcon icon,kgfx_obj_handle root,kgfx_obj_handle label,
                   IconLayout layout=IconLayout::Center);
