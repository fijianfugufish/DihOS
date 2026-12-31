static const char *desk_dir(bool bin){return bin?"0:/Recycle Bin":"0:/Desktop";}

static inline bool desk_bin_root(const char *raw)
{
    const char *bin=desk_dir(true);
    if(!raw)return false;
    while(*bin){
        char a=*raw++,b=*bin++;
        if(a>='A' && a<='Z')a+='a'-'A';
        if(b>='A' && b<='Z')b+='a'-'A';
        if(a!=b)return false;
    }
    return !*raw || (*raw=='/' && !raw[1]);
}

static inline bool desk_leaf(const char *name){
    if(!name || !name[0])return false;
    unsigned n=0;
    for(;name[n];++n){
        char c=name[n];
        if(n>=238 || c=='/' || c=='\\' || c==':' || (unsigned char)c<32)return false;
    }
    return name[n-1]!='.' && name[n-1]!=' ';
}

static bool desk_path(char *out,const char *dir,const char *name)
{
    if(!desk_leaf(name))return false;
    int n=0;
    for(;*dir;++dir){
        if(n>=253)return false;
        out[n++]=*dir;
    }
    out[n++]='/';
    for(;*name;++name){
        if(n>=255)return false;
        out[n++]=*name;
    }
    out[n]=0;
    return true;
}

static bool desk_move_file(bool bin,const char *dest,const char *name)
{
    char src[256],out[256];
    // FatFs rename also refuses an existing destination. Never replace a duplicate.
    return desk_path(src,desk_dir(bin),name) && desk_path(out,dest,name) &&
           f_stat(out,nullptr)==FR_NO_FILE && !kfile_rename(src,out);
}
