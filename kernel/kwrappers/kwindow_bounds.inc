// Opt-in native app placement, independent of desktop.cfg and theme imports.
#include "kwrappers/kfile.h"
#include "apps/desktop_shell_api.h"

typedef struct {
    uint32_t app;
    int32_t x,y;
    uint32_t w,h;
} window_placement;
typedef struct {
    uint32_t version,sequence;
    window_placement entries[16];
    uint32_t checksum;
} placement_file;
static placement_file placements;
static uint8_t placement_dirty;
static uint32_t placement_due;
static const char *const placement_paths[]={
    "0:/OS/System/windows-a.cfg","0:/OS/System/windows-b.cfg"
};

static uint32_t placement_checksum(const placement_file *data)
{
    const uint8_t *bytes=(const uint8_t *)data;
    uint32_t sum=2166136261u;
    for(unsigned i=0;i<sizeof(*data)-sizeof(data->checksum);++i)
        sum=(sum^bytes[i])*16777619u;
    return sum;
}

void kwindow_load_bounds(void)
{
    placements=(placement_file){.version=1};
    placement_dirty=0;
    for(unsigned i=0;i<2;++i){
        KFile file;
        placement_file data;
        uint32_t n=0;
        if(kfile_open(&file,desktop_profile_path(placement_paths[i]),KFILE_READ))continue;
        int ok=kfile_size(&file)==sizeof data && !kfile_read(&file,&data,sizeof data,&n);
        kfile_close(&file);
        if(ok && n==sizeof data && data.version==1 && (data.sequence&1)==i &&
           data.sequence>placements.sequence && data.checksum==placement_checksum(&data))
            placements=data;
    }
}

void kwindow_flush_bounds(void)
{
    if(!placement_dirty || (int32_t)(ui_frame_ms-placement_due)<0)return;
    placement_due=ui_frame_ms+5000;
    if(!kfile_storage_writable())return;
    KFile file;
    placement_file next=placements;
    ++next.sequence;
    next.checksum=placement_checksum(&next);
    if(kfile_open(&file,desktop_profile_path(placement_paths[next.sequence&1]),KFILE_WRITE|KFILE_CREATE|KFILE_TRUNC))return;
    uint32_t n=0;
    int ok=!kfile_write(&file,&next,sizeof next,&n);
    kfile_close(&file);
    if(ok && n==sizeof next){
        placements=next;
        placement_dirty=0;
    }
}

static void remember_window(kwindow_slot *slot,const kgfx_obj *root)
{
    if(!root || !slot->visible || !slot->style.remember_bounds || !slot->style.theme_app ||
       slot->popup || slot->modal_parent_idx>=0 || slot->fullscreen || slot->snap)return;
    const kgfx_rect_data *r=&root->u.rect;
    for(unsigned i=0;i<16;++i){
        window_placement *p=&placements.entries[i];
        if(p->app && p->app!=slot->style.theme_app)continue;
        if(p->app && p->x==r->x && p->y==r->y && p->w==r->w && p->h==r->h)return;
        *p=(window_placement){slot->style.theme_app,r->x,r->y,r->w,r->h};
        placement_dirty=1;
        placement_due=ui_frame_ms+650;
        return;
    }
}

static void restore_window(const kwindow_style *style,int32_t *x,int32_t *y,uint32_t *w,uint32_t *h)
{
    if(!style->remember_bounds || !style->theme_app)return;
    for(unsigned i=0;i<16;++i){
        const window_placement *p=&placements.entries[i];
        if(p->app!=style->theme_app)continue;
        if(!p->w || !p->h || p->w>32768 || p->h>32768)return;
        *x=p->x;*y=p->y;*w=p->w;*h=p->h;
        // Keep additional instances accessible without moving existing windows.
        for(unsigned j=0;j<KWINDOW_MAX;++j){
            kwindow_slot *other=&G_windows[j];
            if(!other->used || !on_desktop(other) || !other->style.remember_bounds ||
               other->style.theme_app!=p->app || (!other->visible && !other->minimized))continue;
            if(*x<32768 && *y<32768){*x+=24;*y+=24;}
        }
        return;
    }
}
