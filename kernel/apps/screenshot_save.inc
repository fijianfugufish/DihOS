#define CAPTURE_DIR "0:/Documents/Screenshots"
static int capture_directory(const char *path)
{
    FILINFO info={0};
    FRESULT result=f_stat(path,&info);
    if(result==FR_OK)return (info.fattrib&AM_DIR)!=0;
    return result==FR_NO_FILE && kfile_mkdir(path)==0;
}

static int capture_save(const kimg *image,char path[96])
{
    if(!kfile_storage_writable() || !capture_directory("0:/Documents") ||
       !capture_directory(CAPTURE_DIR))return -1;
    uint32_t fields[6];
    unsigned count=6;
    if(desktop_shell_local_date(fields)){
        fields[0]=(uint32_t)dihos_time_monotonic_ms();
        count=1;
    }
    const char prefix[]=CAPTURE_DIR "/Screenshot ";
    unsigned n=0;
    while(prefix[n]){path[n]=prefix[n];++n;}
    for(unsigned i=0;i<count;++i){
        if(i)path[n++]=i==3?' ':'-';
        if(i && fields[i]<10)path[n++]='0';
        path[n]=0;
        append_uint(path,96,fields[i]);
        while(path[n])++n;
    }
    for(unsigned i=0;i<100;++i){
        unsigned end=n;
        if(i){
            path[end++]='-';path[end]=0;
            append_uint(path,96,i);
            while(path[end])++end;
        }
        path[end++]='.';path[end++]='p';path[end++]='n';path[end++]='g';path[end]=0;
        int rc=kimg_create_png(image,path);
        if(rc!=1)return rc;
    }
    return -1;
}

static int capture_clamp(int pos,uint32_t length)
{
    if(pos<0 || !length)return 0;
    return (uint32_t)pos<length?pos:(int)length-1;
}
