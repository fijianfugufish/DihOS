// Exercise the kernel's real FatFs reader against a synthetic FAT32 chain.
#include "kernel/usb/ff.c"
static FATFS volume;
static FIL file;
static BYTE output[131072];
static DWORD chain[128];
static UINT commands,largest,fail_sector;
void *memset(void *p,int c,size_t n){for(size_t i=0;i<n;++i)((BYTE *)p)[i]=c;return p;}
void *memcpy(void *p,const void *q,size_t n){for(size_t i=0;i<n;++i)((BYTE *)p)[i]=((const BYTE *)q)[i];return p;}
int ff_mutex_take(int v){return 1;}
int ff_mutex_create(int v){return 1;}
void ff_mutex_delete(int v){}
void kbusy_pump(void){}
DWORD get_fattime(void){return 0;}
WCHAR ff_oem2uni(WCHAR c,WORD cp){return c;}
WCHAR ff_uni2oem(DWORD c,WORD cp){return c;}
DWORD ff_wtoupper(DWORD c){return c;}
int memcmp(const void *a,const void *b,size_t n){
    for(size_t i=0;i<n;++i)if(((BYTE *)a)[i]!=((BYTE *)b)[i])return ((BYTE *)a)[i]-((BYTE *)b)[i];
    return 0;
}
char *strchr(const char *s,int c){while(*s && *s!=c)++s;return *s==c?(char *)s:0;}
DSTATUS disk_initialize(BYTE d){return 0;}
DRESULT disk_ioctl(BYTE d,BYTE cmd,void *b){return RES_ERROR;}
void ff_mutex_give(int v){}
DSTATUS disk_status(BYTE d){return 0;}
DRESULT disk_write(BYTE d,const BYTE *p,LBA_t sector,UINT n){return RES_ERROR;}
DRESULT disk_read(BYTE d,BYTE *p,LBA_t sector,UINT n){
    if(sector==1 && n==1){memcpy(p,chain,512);return RES_OK;}
    if(sector<32 || (fail_sector>=sector && fail_sector-sector<n))return RES_ERROR;
    ++commands;if(n>largest)largest=n;
    for(UINT i=0;i<n;++i)memset(p+512*i,sector+i,512);
    return RES_OK;
}
static void start(void){
    memset(&volume,0,sizeof volume);memset(&file,0,sizeof file);
    volume.fs_type=FS_FAT32;volume.csize=8;volume.n_fatent=128;volume.fatbase=1;volume.database=32;
    file.obj.fs=&volume;file.obj.sclust=2;file.obj.objsize=sizeof output;file.flag=FA_READ;
    for(UINT i=2;i<128;++i)chain[i]=i+1;
    commands=largest=fail_sector=0;
}
int desktop_test_entry(void){
    UINT got;
    start();
    if(f_read(&file,output,sizeof output,&got) || got!=sizeof output || commands!=2 || largest!=128)return 1;
    for(UINT i=0;i<got;++i)if(output[i]!=(BYTE)(32+i/512))return 2;
    start();chain[3]=10;file.obj.objsize=16501;
    if(f_read(&file,output,512,&got) || got!=512)return 3;
    if(f_read(&file,output+512,10000,&got) || got!=10000 || file.clust!=10)return 4;
    if(f_read(&file,output+10512,8000,&got) || got!=5989 || file.clust!=12)return 5;
    for(UINT i=0;i<16501;++i)if(output[i]!=(BYTE)(32+i/512+(i>=8192?48:0)))return 6;
    start();fail_sector=60;
    if(f_read(&file,output,65536,&got)!=FR_DISK_ERR || got)return 7;
    return 0;
}
