#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/system/ui_theme.c"
#include "../kernel/kwrappers/kui.c"
static kgfx_obj objects[1024];static unsigned object_count;
static kgfx_obj_handle roots[256];static unsigned buttons;
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h){return h.idx>=0&&(unsigned)h.idx<object_count&&h.generation==1?&objects[h.idx]:0;}
static kgfx_obj_handle add(int kind){assert(object_count<1024);kgfx_obj_handle h={(int)object_count++,1};objects[h.idx].kind=kind;objects[h.idx].parent_idx=-1;return h;}
kgfx_obj_handle kgfx_obj_add_rect(int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,kcolor c,uint8_t visible)
{kgfx_obj_handle a=add(KGFX_OBJ_RECT);kgfx_obj *o=kgfx_obj_ref(a);o->u.rect=(kgfx_rect_data){x,y,w,h};o->z=z;o->fill=c;o->visible=visible;return a;}
kgfx_obj_handle kgfx_obj_add_circle(int32_t x,int32_t y,uint32_t r,int32_t z,kcolor c,uint8_t v)
{return kgfx_obj_add_rect(x,y,r*2,r*2,z,c,v);}
kgfx_obj_handle kgfx_obj_add_text(const kfont *font,const char *s,int32_t x,int32_t y,int32_t z,kcolor c,uint8_t a,uint32_t scale,int32_t cs,int32_t ls,ktext_align align,uint8_t v)
{(void)a;kgfx_obj_handle h=add(KGFX_OBJ_TEXT);kgfx_obj *o=kgfx_obj_ref(h);o->u.text.font=font;o->u.text.text=s;o->u.text.x=x;o->u.text.y=y;o->u.text.scale=scale;o->u.text.char_spacing=cs;o->u.text.line_spacing=ls;o->u.text.align=align;o->z=z;o->fill=c;o->visible=v;return h;}
int kgfx_obj_destroy(kgfx_obj_handle h){kgfx_obj_ref(h)->visible=0;return 0;}
kbutton_handle kbutton_add_rect(int32_t x,int32_t y,uint32_t w,uint32_t h,int32_t z,const kbutton_style *s,kbutton_on_click_fn fn,void *user)
{(void)fn;(void)user;assert(buttons<256);kbutton_handle b={(int)buttons++};roots[b.idx]=kgfx_obj_add_rect(x,y,w,h,z,s->fill,1);return b;}
int kbutton_destroy(kbutton_handle b){return kgfx_obj_destroy(roots[b.idx]);}
kgfx_obj_handle kbutton_root(kbutton_handle b){return b.idx>=0?roots[b.idx]:(kgfx_obj_handle){-1};}
void kbutton_set_enabled(kbutton_handle b,uint8_t enabled){(void)b;(void)enabled;}
void kbutton_set_style(kbutton_handle b,const kbutton_style *s){(void)b;(void)s;}
void kmouse_get_state(kmouse_state *s){memset(s,0,sizeof(*s));}
uint32_t ktext_scale_from_fp(uint32_t fp){return 0x80000000u|fp;}
uint32_t ktext_line_height(const kfont *f,uint32_t scale,int spacing)
{unsigned t=(scale&0x80000000u)?(((scale&0x7FFFFFFF)*10+512)/1024):10+scale-1;return (f->h*(t?t:1)+5)/10+spacing;}
uint32_t ktext_measure_line_px(const kfont *f,const char *s,uint32_t scale,int spacing)
{return (uint32_t)strlen(s)*(ktext_line_height(f,scale,0)*12/29+spacing);}
static void check_label(kgfx_obj_handle label,kgfx_obj_handle root)
{kgfx_obj *l=kgfx_obj_ref(label),*r=kgfx_obj_ref(root);unsigned height=ktext_line_height(l->u.text.font,l->u.text.scale,0);assert(l->u.text.y>=0&&l->u.text.y+(int)height<=(int)r->u.rect.h);}
int main(void)
{
    kfont font={0};font.h=29;font.w=12;kui_init(&font);
    kgfx_obj_handle parent=kgfx_obj_add_rect(0,0,800,600,0,black,1),root;
    kui_dropdown_handle dropdown;const char *items[]={"Sans","Serif","Mono"};
    assert(!kui_dropdown_create(parent,0,0,130,28,25,items,3,0,0,0,&dropdown,&root));
    kui_dropdown_slot *slot=&G_dropdowns[dropdown.idx];kgfx_obj *r=kgfx_obj_ref(root);
    r->u.rect=(kgfx_rect_data){220,180,180,39};kui_update_all();kui_dropdown_set_open(slot,1);
    kgfx_obj *panel=kgfx_obj_ref(slot->panel);assert(panel->u.rect.x==220&&panel->u.rect.y==219&&panel->u.rect.w==180&&panel->u.rect.h==117);
    check_label(slot->label,slot->root);for(unsigned i=0;i<3;++i){assert(kgfx_obj_ref(kbutton_root(slot->item_buttons[i]))->u.rect.y==(int)(i*39));check_label(slot->item_labels[i],kbutton_root(slot->item_buttons[i]));}
    r->u.rect.y=540;kui_update_all();assert(panel->u.rect.y==423);
    r->visible=0;kui_update_all();assert(!slot->open&&!panel->visible);
    r->visible=1;r->u.rect.w=240;r->u.rect.y=100;kui_update_all();kui_dropdown_set_open(slot,1);assert(panel->u.rect.w==240&&panel->u.rect.y==139);
    assert(!kui_dropdown_destroy(dropdown));
    puts("PASS: production dropdown follows moved/resized roots, centres real-height text, opens above the lower edge, closes when hidden");return 0;
}
