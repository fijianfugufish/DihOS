#include <assert.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/kwrappers/ktext.c"
static unsigned char pixels[64][64];
void kgfx_put_px_blend(int x,int y,kcolor color,uint8_t alpha)
{(void)color;assert(x>=0&&x<64&&y>=0&&y<64);pixels[y][x]=alpha;}
void *pmem_alloc_pages(uint64_t pages){return calloc((size_t)pages,4096);}
void pmem_free_pages(void *p,uint64_t pages){(void)pages;free(p);}
int kfile_open(KFile *f,const char *p,uint32_t flags){(void)f;(void)p;(void)flags;return -1;}
int kfile_read(KFile *f,void *p,uint32_t n,uint32_t *read){(void)f;(void)p;(void)n;*read=0;return -1;}
uint64_t kfile_size(KFile *f){(void)f;return 0;}
void kfile_close(KFile *f){(void)f;}
int kemoji_font_set_path(const char *p,uint32_t face){(void)p;(void)face;return -1;}
uint32_t kemoji_font_advance(uint32_t cp,uint32_t height){(void)cp;(void)height;return 0;}
void kemoji_font_draw(uint32_t cp,int x,int y,uint32_t height,uint8_t alpha){(void)cp;(void)x;(void)y;(void)height;(void)alpha;}
int main(void)
{
    // A one-pixel stem between blank columns, with corners fixing the bounds.
    const uint8_t glyph[]={0xA8,0x20,0x20,0x20,0x20},left[]={0},widths[]={5};
    kfont f={0};f.glyphs=glyph;f.glyph_count=1;f.bytes_per_glyph=5;f.w=f.h=5;f.tight_left=left;f.tight_width=widths;
    draw_glyph_tight_scaled(&f,0,0,0,ktext_scale_from_fp(819),white,255);
    assert(pixels[2][1]>0&&pixels[2][2]>0);unsigned partial=0,total=0;
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x){total+=pixels[y][x];partial+=pixels[y][x]>0&&pixels[y][x]<255;}
    assert(partial>0&&total>1126&&total<1158);
    memset(pixels,0,sizeof(pixels));draw_glyph_tight_scaled(&f,0,0,0,4,white,255);
    partial=0;for(unsigned y=0;y<7;++y)for(unsigned x=0;x<7;++x)partial+=pixels[y][x]>0&&pixels[y][x]<255;assert(partial>0);
    memset(pixels,0,sizeof(pixels));draw_glyph_tight_scaled(&f,0,0,0,1,white,255);
    total=0;for(unsigned y=0;y<5;++y)for(unsigned x=0;x<5;++x){assert(pixels[y][x]==0||pixels[y][x]==255);total+=pixels[y][x];}assert(total==7*255);
    memset(pixels,0,sizeof(pixels));draw_glyph_tight_scaled(&f,0,0,0,ktext_scale_from_fp(819),white,128);
    for(unsigned y=0;y<4;++y)for(unsigned x=0;x<4;++x)assert(pixels[y][x]<=128);
    puts("PASS: production fractional glyph coverage preserves thin stems, antialiases up/down scaling, keeps integer text sharp, respects alpha");return 0;
}
