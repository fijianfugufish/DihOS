#include <stddef.h>
#include "system/profile_password.h"
// Windows ARM64 fixture only. Production salts come from the kernel entropy service.
static int entropy_failed;
int strcmp(const char *a,const char *b){while(*a && *a==*b){++a;++b;}return *a-*b;}
int memcmp(const void *a,const void *b,size_t n){
    for(size_t i=0;i<n;++i)if(((const uint8_t*)a)[i]!=((const uint8_t*)b)[i])return 1;
    return 0;
}
int dihos_entropy_fill(void *p,size_t n){
    if(entropy_failed)return -1;
    for(size_t i=0;i<n;i++)((uint8_t*)p)[i]=(uint8_t)i;
    return 0;
}
static uint64_t pool[512];
static size_t used;
void *memset(void *p,int c,size_t n){for(size_t i=0;i<n;++i)((uint8_t *)p)[i]=c;return p;}
void *memcpy(void *p,const void *q,size_t n){for(size_t i=0;i<n;++i)((uint8_t *)p)[i]=((const uint8_t *)q)[i];return p;}
void *dihos_tls_calloc(size_t n,size_t size){
    size_t slots=(n*size+7)/8;
    if(used+slots>512)return NULL;
    void *p=pool+used;used+=slots;return memset(p,0,n*size);
}
void dihos_tls_free(void *p){(void)p;}
void mbedtls_platform_zeroize(void *p,size_t n){volatile uint8_t *v=p;while(n--)*v++=0;}
int desktop_test_entry(void){
    // Independent .NET Rfc2898DeriveBytes SHA-256 vector for the same inputs.
    const uint8_t expected[]={122,34,210,121,200,36,227,252,209,172,255,156,29,84,223,66,
        91,255,148,67,181,223,190,220,181,252,223,158,20,153,101,65};
    profile_password p={0};
    const char password[]="profile test 123";
    if(!profile_password_make(&p,password,16))return 1;
    for(unsigned i=0;i<32;++i)if(p.digest[i]!=expected[i])return 2;
    if(!profile_password_check(&p,password,16))return 3;
    if(profile_password_check(&p,"profile test 124",16))return 4;
    entropy_failed=1;
    if(profile_password_make(&p,password,16))return 5;
    return 0;
}
