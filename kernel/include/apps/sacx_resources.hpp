#pragma once
#include "apps/sacx_format.h"

namespace sacx_resources {
constexpr uint32_t flag=1, max_items=32, max_bytes=8u<<20;
struct Header {uint32_t magic,count,bytes,index_crc;};
struct Entry {char name[64];uint32_t offset,length,crc;};
static_assert(sizeof(Entry)==76 && sizeof(Header)==16);

inline uint32_t checksum(const void *buffer,uint32_t length){
    auto p=(const uint8_t*)buffer;
    uint32_t crc=~0u;
    while(length--){
        crc^=*p++;
        for(unsigned j=0;j<8;j++)crc=(crc>>1)^((crc&1)?0xedb88320u:0);
    }
    return ~crc;
}
inline char fold(char c){return c>='A' && c<='Z'?c+32:c;}
inline bool equal(const char *a,const char *b){
    if(!a || !b)return false;
    for(unsigned i=0;i<64;i++){
        if(fold(a[i])!=fold(b[i]))return false;
        if(!a[i])return true;
    }
    return false;
}
inline bool valid_name(const char *name){
    unsigned part=0;
    for(unsigned i=0;i<64;++i){
        char c=fold(name[i]);
        if(!c || c=='/'){
            if(!part || (part==1 && name[i-1]=='.') ||
               (part==2 && name[i-2]=='.' && name[i-1]=='.'))return false;
            if(!c)return true;
            part=0;continue;
        }
        if(!(c>='a' && c<='z') && !(c>='0' && c<='9') &&
           c!='.' && c!='_' && c!=' ' && c!='+' && c!='-')return false;
        ++part;
    }
    return false;
}
template<class Allocate> bool decode_icon(const uint8_t *p,unsigned n,Allocate alloc){
    if(n<54 || p[0]!='B' || p[1]!='M')return false;
    auto word=[&](unsigned i){return unsigned(p[i])|(unsigned(p[i+1])<<8);};
    auto field=[&](unsigned i){return word(i)|(word(i+2)<<16);};
    unsigned start=field(10),w=field(18),bits=word(28);
    int height=(int32_t)field(22);
    if(start<54 || start>n || field(14)<40 || field(14)>start-14 || word(26)!=1 ||
       field(30) || (bits!=24 && bits!=32) || !w || w>256 ||
       !height || height>256 || height< -256)return false;
    unsigned h=height<0?-height:height,stride=(w*(bits/8)+3)&~3u;
    if(stride*h>n-start)return false;
    auto pixels=alloc(w,h);
    if(!pixels)return false;
    for(unsigned y=0;y<h;++y){
        auto src=p+start+(height<0?y:h-1-y)*stride;
        for(unsigned x=0;x<w;++x,src+=bits/8){
            unsigned rgb=src[0]|(src[1]<<8)|(src[2]<<16);
            unsigned a=rgb==0xff00ff?0:bits==24?255:src[3];
            pixels[y*w+x]=rgb|(a<<24);
        }
    }
    return true;
}
struct Index {
    Header head;
    Entry entries[max_items];
    uint32_t start;

    // Read only fixed-size metadata when the desktop scans package icons.
    template<class Read> bool load(uint64_t size,Read read){
        start=0;
        sacx_fat_header f;
        if(size<sizeof f || size>(32u<<20) || !read(0,&f,sizeof f) ||
           f.magic!=SACX_MAGIC || f.version!=SACX_FAT_VERSION || !(f.flags&flag) ||
           f.header_size!=sizeof f || f.slice_offset!=sizeof f || f.slice_count!=1 ||
           f.reserved0>size || f.reserved1!=size-f.reserved0 || f.reserved1<sizeof head)return false;
        sacx_slice slice;
        if(!read(f.slice_offset,&slice,sizeof slice) || slice.arch!=SACX_ARCH_AA64 ||
           slice.kind!=SACX_SLICE_KIND_NATIVE || slice.file_offset<sizeof f+sizeof slice ||
           slice.file_size<sizeof(sacx_header) || slice.file_offset>f.reserved0 ||
           slice.file_size>f.reserved0-slice.file_offset)return false;
        if(!read(f.reserved0,&head,sizeof head) || head.magic!=0x31534552 || !head.count ||
           head.count>max_items || !head.bytes || head.bytes>max_bytes)return false;
        unsigned n=head.count*sizeof(Entry);
        if(sizeof head+n+head.bytes!=f.reserved1 || !read(f.reserved0+sizeof head,entries,n) ||
           checksum(entries,n)!=head.index_crc)return false;
        unsigned end=0;
        for(unsigned i=0;i<head.count;++i){
            auto &e=entries[i];
            if(!valid_name(e.name) || e.offset!=end || !e.length || e.length>head.bytes-end)return false;
            for(unsigned j=0;j<i;++j)if(equal(entries[j].name,e.name))return false;
            end+=e.length;
        }
        if(end!=head.bytes)return false;
        start=f.reserved0+sizeof head+n;
        return true;
    }
    const Entry *find(const char *name) const {
        if(start)for(unsigned i=0;i<head.count;++i)if(equal(entries[i].name,name))return &entries[i];
        return nullptr;
    }
    int read(const uint8_t *data,const char *name,unsigned offset,void *out,unsigned capacity) const {
        auto e=find(name);
        if(!data || !e || offset>e->length || (!out && capacity))return -1;
        unsigned n=e->length-offset;
        if(n>capacity)n=capacity;
        for(unsigned i=0;i<n;++i)((uint8_t*)out)[i]=data[e->offset+offset+i];
        return (int)n;
    }
};
}
