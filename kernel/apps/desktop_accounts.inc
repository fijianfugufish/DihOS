// Profile databases are separate from exported themes. Keep the legacy files
// untouched during migration. A malformed database never selects a guest.
static const char *const database="0:/OS/System/accounts.cfg";
static const char *const backup="0:/OS/System/accounts.prev";
static const char *const staging="0:/OS/System/accounts.next";
static Accounts accounts;
static DesktopProfiles &users=accounts.list;
static unsigned current;
static LoginAttempts attempts[4];

template<class T> static int read_record(const char *path,T &record){
    KFile f;
    if(kfile_open(&f,path,KFILE_READ))return kfile_last_result()==FR_NO_FILE?0:-1;
    uint32_t n=0;
    bool ok=kfile_size(&f)==sizeof record && !kfile_read(&f,&record,sizeof record,&n);
    kfile_close(&f);
    return ok && n==sizeof record?1:-1;
}

static bool load_accounts(){
    Accounts next={};
    int result=read_record(database,next);
    if(result){
        if(result<0 || !next.valid())return false;
        accounts=next;return true;
    }
    // Power lost between moving the previous file and committing the next.
    result=read_record(backup,next);
    if(result){
        if(result<0 || !next.valid() || kfile_rename(backup,database))return false;
        accounts=next;return true;
    }
    DesktopProfiles legacy={};
    legacy.count=1;copy_text(legacy.names[0],17,"Default");
    const char *paths[]={"0:/OS/System/profiles-a.cfg","0:/OS/System/profiles-b.cfg"};
    bool damaged=false;
    for(unsigned i=0;i<2;++i){
        DesktopProfiles p={};
        int rc=read_record(paths[i],p);
        if(!rc)continue;
        if(rc<0 || !p.valid(i)){damaged=true;continue;}
        if(p.sequence>legacy.sequence)legacy=p;
    }
    if(damaged && !legacy.sequence)return false;
    accounts={};accounts.migrate(legacy);
    return true;
}

static bool save_accounts(Accounts &next){
    next.seal();
    if(!next.valid() || !kfile_storage_writable())return false;
    KFile f;
    if(kfile_open(&f,staging,KFILE_WRITE|KFILE_CREATE|KFILE_TRUNC))return false;
    uint32_t n=0;
    bool ok=!kfile_write(&f,&next,sizeof next,&n);
    if(f_close(&f.fil)!=FR_OK || !ok || n!=sizeof next)return false;
    Accounts check={};
    if(read_record(staging,check)!=1 || !check.valid() || check.checksum!=next.checksum)return false;
    bool previous=accounts.magic!=0;
    if(previous){
        if(kfile_unlink(backup) && kfile_last_result()!=FR_NO_FILE)return false;
        if(kfile_rename(database,backup))return false;
    }
    if(kfile_rename(staging,database)){
        if(previous)kfile_rename(backup,database);
        return false;
    }
    accounts=next;
    if(previous)kfile_unlink(backup);
    return true;
}

static const char *profile_path(const char *path){
    unsigned id=accounts.id[current];
    if(!id)return path;
    // IDs are never reused. Removing a profile leaves its files archived.
    static char paths[24][96];
    static unsigned count;
    const char *folder="0:/OS/System/";
    if(!strncmp(path,"0:/Documents/Terminal/",sizeof("0:/Documents/Terminal/")-1))
        folder="0:/Documents/Terminal/";
    unsigned base=strlen(folder);
    if(strncmp(path,folder,base) || strlen(path+base)>48)return "";
    char prefix[40];
    copy_text(prefix,sizeof prefix,folder);
    prefix[base]='p';
    uint32_t pos=base+1;
    append_decimal(prefix,sizeof prefix,&pos,id);
    prefix[pos++]='-';prefix[pos]=0;
    for(unsigned i=0;i<count;++i)
        if(!strncmp(paths[i],prefix,pos) && !strcmp(paths[i]+pos,path+base))return paths[i];
    if(count==24)return "";
    char *p=paths[count++];
    copy_text(p,96,prefix);copy_text(p+pos,96-pos,path+base);
    return p;
}
