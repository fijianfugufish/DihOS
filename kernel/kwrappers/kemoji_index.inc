// Plain SFNT bitmap fonts: keep cmap and CBLC resident, seek CBDT on demand.
// Collections and sbix use the original in-memory reader.
static int emoji_read_at(KFile *file,uint32_t offset,uint8_t *out,uint32_t bytes)
{
    uint32_t got=0;
    return !kfile_seek(file,offset) && !kfile_read(file,out,bytes,&got) && got==bytes;
}

static int load_bitmap_index(void)
{
    KFile file;
    if(kfile_open(&file,G_path,KFILE_READ))return -1;
    uint8_t header[12],dir[128*16],maxp[6];
    uint32_t off[4]={0},len[4]={0};
    uint64_t bytes=kfile_size(&file);
    int result=-1;
    if(bytes<12 || bytes>0x7fffffffu || !emoji_read_at(&file,0,header,12))goto done;
    uint32_t n=be16(header+4);
    if(be32(header)==0x74746366u || n>128){result=0;goto done;}
    if(!n || !emoji_read_at(&file,12,dir,n*16))goto done;
    const uint32_t tags[]={0x636d6170,0x43424c43,0x43424454,0x6d617870};
    for(unsigned i=0;i<n;++i){
        const uint8_t *r=dir+i*16;
        if(be32(r)==0x73626978){result=0;goto done;}
        for(unsigned j=0;j<4;++j)if(be32(r)==tags[j]){
            off[j]=be32(r+8);len[j]=be32(r+12);
            if(!range_ok(off[j],len[j],(uint32_t)bytes))goto done;
        }
    }
    if(len[0]<4 || len[1]<8 || len[2]<4 || len[3]<6 || len[0]>4194304 || len[1]>4194304)goto done;
    if(!emoji_read_at(&file,off[3],maxp,6) || !be16(maxp+4))goto done;
    uint32_t pages=(len[0]+len[1]+4095)/4096;
    uint8_t *data=pmem_alloc_pages(pages);
    if(!data)goto done;
    if(!emoji_read_at(&file,off[0],data,len[0]) || !emoji_read_at(&file,off[1],data+len[0],len[1])){
        pmem_free_pages(data,pages);goto done;
    }
    G_font=(kemoji_font_state){.data=data,.size=len[0]+len[1],.glyph_count=be16(maxp+4),
        .cblc=len[0],.cblc_length=len[1],.cbdt=off[2],.cbdt_length=len[2],.stream=1};
    result=1;
done:
    kfile_close(&file);
    return result;
}

static void read_bitmap(kimg *out,uint32_t offset,uint32_t bytes)
{
    if(bytes<9 || bytes>4194304)return;
    KFile file;
    if(kfile_open(&file,G_path,KFILE_READ))return;
    uint32_t pages=(bytes+4095)/4096;
    uint8_t *data=pmem_alloc_pages(pages);
    int ok=data && emoji_read_at(&file,offset,data,bytes);
    kfile_close(&file);
    if(ok){
        uint32_t n=be32(data+5);
        if(n && n<=bytes-9)kimg_load_memory(out,data+9,n);
    }
    if(data)pmem_free_pages(data,pages);
}
