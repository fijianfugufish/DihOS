// Lazy, boot-lifetime cache. Missing files must not cause repeated USB probes.
static const kimg *ui_icon_asset(UiIcon id)
{
    static const char *const paths[]={
        nullptr,
#define DIHOS_UI_ICON(name) "0:/OS/System/Images/UI/" #name ".bmp",
#include "../../sdk/sacx/include/sacx_ui_icons.def"
#undef DIHOS_UI_ICON
    };
    constexpr unsigned count=(unsigned)UiIcon::count;
    static_assert(sizeof(paths)/sizeof(paths[0])==count,"Icon registry mismatch");
    static kimg images[count];
    static bool checked[count];
    unsigned i=(unsigned)id;
    if(!i || i>=count)return nullptr;
    if(!checked[i]){
        checked[i]=true;
        if(dock_icon_size(paths[i],16))
            kimg_load_bmp_flags(&images[i],paths[i],KIMG_BMP_FLAG_MAGENTA_TRANSPARENT);
    }
    return images[i].px && images[i].w==16 && images[i].h==16 ? &images[i] : nullptr;
}

void place_ui_icon(UiIconSlot &slot,UiIcon icon,kgfx_obj_handle root,kgfx_obj_handle label,IconLayout layout)
{
    auto button=kgfx_obj_ref(root);
    auto text=kgfx_obj_ref(label);
    if(!button || !text)return;
    int w=button->u.rect.w,h=button->u.rect.h;
    auto &t=text->u.text;
    bool leading=layout==IconLayout::Leading;
    int pad=kwindow_ui_scale_i32(8),gap=kwindow_ui_scale_i32(6);
    t.align=leading?KTEXT_ALIGN_LEFT:KTEXT_ALIGN_CENTER;
    t.x=leading?pad:w/2;
    text->visible=1;
    auto image=slot.icon==UiIcon::none?nullptr:kgfx_obj_ref(slot.image);
    if(image)image->visible=0;
    if(icon==UiIcon::none)return;
    bool only=layout==IconLayout::Only;
    int width=only?0:(int)ktext_measure_line_px(t.font,t.text,t.scale,t.char_spacing);
    int inset=kwindow_ui_scale_i32(4);
    int target=kwindow_ui_scale_i32(32);
    int side;
    if(only){
        // Match a dock app's usable square. A tight button should lose
        // padding before reducing the artwork below the normal row size.
        int available=w<h?w:h;
        side=available-inset;
        if(side<target)side=available<target?available:target;
        if(side>kwindow_ui_scale_i32(48))side=kwindow_ui_scale_i32(48);
        if(side<16)return;
    }else side=ui_icon_side(target,inset,w-width-gap-2*pad,h);
    if(!side)return;
    auto asset=ui_icon_asset(icon);
    if(!asset)return;
    if(image && slot.icon!=icon){
        kgfx_obj_destroy(slot.image);
        image=nullptr;
    }
    if(!image){
        slot.image=kgfx_obj_add_image(asset->px,16,16,0,0,16);
        slot.icon=icon;
        image=kgfx_obj_ref(slot.image);
        if(!image)return;
        kgfx_obj_set_parent(slot.image,root);
        kgfx_obj_set_clip_to_parent(slot.image,1);
        image->z=1;
    }
    kgfx_image_set_sample_mode(slot.image,side%16?KGFX_IMAGE_SAMPLE_SHARP:KGFX_IMAGE_SAMPLE_NEAREST);
    image->visible=1;
    auto &im=image->u.image;
    im.w=im.h=side;
    im.y=(h-side)/2;
    im.x=only?(w-side)/2:leading?pad:(w-width-gap-side)/2;
    if(only)text->visible=0;
    else t.x=leading?pad+side+gap:(w+side+gap)/2;
}
