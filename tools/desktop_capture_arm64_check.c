// Run the capture path and PNG encoder against an in-memory FatFs stand-in.
#include "kernel/apps/screenshot_service.c"
#include "kernel/kwrappers/kimg_write.c"
static int writable=1,opens,failed,removed,clock_missing,closed;
static uint8_t output[512];
static unsigned used;
static uint32_t pixels[]={0xff123456,0xff334455,0xffffffff,0xff000000};
static char path[96];
static kimg image={2,2,pixels};
static int escape,buttons;
int kinput_key_pressed(uint8_t k){return k==KEY_ESCAPE && escape;}
int kinput_key_down(uint8_t k){(void)k;return 0;}
void kinput_consume_key(uint8_t k){if(k==KEY_ESCAPE)escape=0;}
uint8_t kmouse_buttons(void){return buttons;}
int32_t kmouse_x(void){return 0;}
int32_t kmouse_y(void){return 0;}
int kmouse_set_cursor(kmouse_cursor c){(void)c;return 0;}
const kfb *kgfx_info(void){return 0;}
kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h){(void)h;return 0;}
int kgfx_obj_destroy(kgfx_obj_handle h){(void)h;return 0;}
void desktop_shell_capture_result(const char *s,const char *p){(void)s;(void)p;}
int kfile_open(KFile *f,const char *p,uint32_t flags){(void)f;(void)p;(void)flags;return -1;}
void kfile_close(KFile *f){(void)f;}
int memcmp(const void *a,const void *b,size_t n){
    const unsigned char *x=a,*y=b;
    while(n--){if(*x!=*y)return *x-*y;++x;++y;}
    return 0;
}
void *memset(void *p,int c,size_t n){volatile char *d=p;while(n--)*d++=c;return p;}
void *memcpy(void *p,const void *src,size_t n){
    volatile char *d=p;const char *s=src;while(n--)*d++=*s++;return p;
}
void *pmem_alloc_pages(uint64_t n){(void)n;return 0;}
void pmem_free_pages(void *p,uint64_t n){(void)p;(void)n;}
void kbusy_begin(void){}
void kbusy_end(void){}
void kbusy_pump(void){}
int kfile_storage_writable(void){return writable;}
int kfile_mkdir(const char *p){(void)p;return 0;}
int desktop_shell_local_date(uint32_t fields[6]){
    fields[0]=2026;fields[1]=2;fields[2]=3;fields[3]=13;fields[4]=1;fields[5]=50;
    return clock_missing;
}
uint64_t dihos_time_monotonic_ms(void){return 1234;}
FRESULT f_stat(const TCHAR *p,FILINFO *info){(void)p;(void)info;return FR_NO_FILE;}
FRESULT f_open(FIL *f,const TCHAR *p,BYTE mode){
    (void)f;(void)p;
    if(mode!=(FA_CREATE_NEW|FA_WRITE))return FR_DENIED;
    used=0;return ++opens==1?FR_EXIST:FR_OK;
}
FRESULT f_close(FIL *f){(void)f;++closed;return FR_OK;}
FRESULT f_unlink(const TCHAR *p){(void)p;++removed;return FR_OK;}
int kfile_write(KFile *f,const void *p,uint32_t n,uint32_t *written){
    (void)f;if(failed || used+n>sizeof output)return -1;
    memcpy(output+used,p,n);used+=n;*written=n;return 0;
}
static int same_path(const char *p){
    unsigned i=0;while(path[i] && p[i]==path[i])++i;return !p[i] && !path[i];
}
int desktop_test_entry(void){
    if(capture_save(&image,path) || opens!=2 || closed!=1 || removed ||
       !same_path("0:/Documents/Screenshots/Screenshot 2026-02-03 13-01-50-1.png"))return 1;
    if(used!=91 || output[0]!=137 || output[1]!='P' || output[19]!=2 || output[23]!=2 ||
       output[49]!=0x12 || output[50]!=0x34 || output[51]!=0x56 || output[52]!=255 ||
       output[used-8]!='I' || output[used-5]!='D')return 2;
    writable=0;
    if(!capture_save(&image,path) || opens!=2)return 3;
    writable=1;failed=1;
    if(!capture_save(&image,path) || removed!=1 || closed!=2)return 4;
    failed=0;clock_missing=1;
    if(capture_save(&image,path) || !same_path("0:/Documents/Screenshots/Screenshot 1234.png"))return 5;
    G.frozen=image;G.start_x=20;G.current_x=-5;G.start_y=1;G.current_y=0;
    int x,y;unsigned w,h;
    selection_rect(&x,&y,&w,&h);
    if(x || y || w!=2 || h!=2)return 6;
    screenshot_service_init(0);
    G.active=1;escape=1;
    if(!screenshot_service_update() || G.active || escape || opens!=4)return 7;
    G.active=1;buttons=2;
    if(!screenshot_service_update() || G.active || !G.wait_release)return 8;
    buttons=0;
    if(!screenshot_service_update() || G.wait_release || opens!=4)return 9;
    return 0;
}
