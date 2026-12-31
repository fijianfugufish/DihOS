#pragma once
#include "sacx_api.h"

typedef enum sacx_ui_icon {
#define DIHOS_UI_ICON(name) SACX_ICON_##name,
#include "sacx_ui_icons.def"
#undef DIHOS_UI_ICON
    SACX_ICON_COUNT
} sacx_ui_icon;

// The caller owns the resulting image. Keep the text fallback on failure.
static inline int sacx_ui_icon_load(const sacx_api *api,sacx_ui_icon icon,uint32_t *out)
{
    static const char *const paths[]={
#define DIHOS_UI_ICON(name) "0:/OS/System/Images/UI/" #name ".bmp",
#include "sacx_ui_icons.def"
#undef DIHOS_UI_ICON
    };
    uint32_t img=0,w=0,h=0,stride=0,*pixels=NULL;
    if(!out || (unsigned)icon>=SACX_ICON_COUNT ||
       !SACX_API_HAS(api,img_load_bmp) || !SACX_API_HAS(api,img_size) ||
       !SACX_API_HAS(api,img_destroy) || !SACX_API_HAS(api,img_pixels) ||
       !SACX_API_HAS(api,img_touch))return -1;
    if(api->img_load_bmp(paths[icon],&img))return -1;
    if(api->img_size(img,&w,&h) || w!=16 || h!=16 ||
       api->img_pixels(img,&pixels,&stride) || !pixels || stride<w){
        api->img_destroy(img);
        return -1;
    }
    for(unsigned y=0;y<h;y++)for(unsigned x=0;x<w;x++){
        uint32_t *p=pixels+y*stride+x;
        if((*p&0xffffffu)==0xff00ffu)*p=0;
    }
    if(api->img_touch(img)){
        api->img_destroy(img);
        return -1;
    }
    *out=img;
    return 0;
}
