// Desktop reads only the requested item. No execution or extraction during discovery.
static unsigned embedded_read(const char *path,const char *name,void *out,unsigned cap)
{
    KFile file;
    if(!*path || kfile_open(&file,path,KFILE_READ))return 0;
    auto read=[&](unsigned pos,void *dest,unsigned n){
        unsigned got=0;
        return !kfile_seek(&file,pos) && !kfile_read(&file,dest,n,&got) && n==got;
    };
    sacx_resources::Index index;
    unsigned size=0;
    if(index.load(kfile_size(&file),read)){
        auto item=index.find(name);
        if(item && item->length<=cap && read(index.start+item->offset,out,item->length) &&
           sacx_resources::checksum(out,item->length)==item->crc)size=item->length;
    }
    kfile_close(&file);
    return size;
}

static void embedded_metadata(DesktopEntry &entry)
{
    char text[513];
    unsigned n=embedded_read(entry.path,"app.ini",text,512);
    text[n]=0;
    handlers::Metadata meta={};
    if(n && strlen(text)==n && meta.parse(text)){
        entry.metadata=meta;
        if(*meta.name)copy_text(entry.name,sizeof entry.name,meta.name);
    }
}

static bool embedded_icon(DesktopEntry &entry)
{
    if(!*entry.path)return false;
    const char *name=*entry.metadata.icon?entry.metadata.icon:"icon.bmp";
    constexpr unsigned pages=65;
    auto data=(uint8_t*)pmem_alloc_pages(pages);
    if(!data)return false;
    unsigned n=embedded_read(entry.path,name,data,pages*4096);
    bool ok=sacx_resources::decode_icon(data,n,[&](unsigned w,unsigned h){
        auto pixels=(uint32_t*)pmem_alloc_pages((w*h*4+4095)/4096);
        if(pixels)entry.icon={w,h,pixels};
        return pixels;
    });
    pmem_free_pages(data,pages);
    return ok;
}
