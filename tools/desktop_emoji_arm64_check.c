#include "kernel/kwrappers/kemoji_font.c"
static unsigned char disk[1024],pages[2][4096];
static uint32_t offset,bytes,allocs,panic,pixel;
static void put32(unsigned n,unsigned x){
    for(int i=3;i>=0;--i){disk[n+i]=x;x>>=8;}
}
void *memset(void *p,int c,size_t n){for(size_t i=0;i<n;++i)((uint8_t *)p)[i]=c;return p;}
void *memcpy(void *p,const void *q,size_t n){for(size_t i=0;i<n;++i)((uint8_t *)p)[i]=((const uint8_t *)q)[i];return p;}
void *pmem_alloc_pages(uint64_t n){return n==1 && allocs<2?pages[allocs++]:0;}
void pmem_free_pages(void *p,uint64_t n){}
int kfile_open(KFile *f,const char *s,uint32_t flags){offset=0;return 0;}
void kfile_close(KFile *f){}
uint64_t kfile_size(KFile *f){return 256391076;}
int kfile_seek(KFile *f,uint64_t n){offset=n;return 0;}
int kfile_read(KFile *f,void *p,uint32_t n,uint32_t *got){
    if(offset>=sizeof disk || n>sizeof disk-offset)return -1;
    memcpy(p,disk+offset,n);bytes+=n;offset+=n;*got=n;return 0;
}
uint32_t asm_aa64_panic_active(void){return panic;}
uint64_t dihos_time_monotonic_ms(void){return 0;}
void terminal_print(const char *s){}
void terminal_print_inline_hex64(uint64_t n){}
void terminal_warn(const char *s){}
void terminal_success(const char *s){}
void kgfx_put_px_blend(int x,int y,kcolor c,uint8_t a){}
int kimg_load_memory(kimg *out,const void *data,uint32_t n){
    if(n!=4 || be32(data)!=0x89504e47)return -1;
    out->px=&pixel;out->w=out->h=1;return 0;
}
int desktop_test_entry(void){
    uint32_t tags[]={0x636d6170,0x43424c43,0x43424454,0x6d617870};
    uint32_t sizes[]={40,80,255332252,6};
    disk[5]=4;
    for(unsigned i=0;i<4;++i){
        put32(12+16*i,tags[i]);put32(20+16*i,128+128*i);put32(24+16*i,sizes[i]);
    }
    disk[517]=2;
    disk[131]=1;put32(136,12);disk[141]=12;put32(152,1);
    put32(156,0x1f940);put32(160,0x1f940);put32(164,1);
    put32(260,1);put32(264,56);put32(272,1);
    put32(312,0x00010001);put32(316,8);put32(320,0x00010011);put32(324,4);put32(332,13);
    put32(393,4);put32(397,0x89504e47);
    if(kemoji_font_has_glyph(0x1f940) || bytes)return 1;
    kemoji_enable_demand_load();panic=1;
    if(kemoji_font_has_glyph(0x1f940) || bytes)return 2;
    panic=0;
    if(!kemoji_font_has_glyph(0x1f940) || bytes!=215 || allocs!=2)return 3;
    if(!kemoji_font_has_glyph(0x1f940) || bytes!=215)return 4;
    panic=1;
    if(!kemoji_font_has_glyph(0x1f940) || kemoji_font_has_glyph(0x1f941) || bytes!=215)return 5;
    return 0;
}
