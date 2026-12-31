#include <cassert>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <vector>
extern "C" {
#include "../kernel/include/kwrappers/kimg.h"
#include "../kernel/include/system/kbusy.h"
}
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#define STBI_NO_STDIO
#include "../kernel/include/third_party/stb_image.h"

extern "C" void *pmem_alloc_pages(uint64_t pages){return std::calloc((size_t)pages,4096);}
extern "C" void pmem_free_pages(void *p,uint64_t){std::free(p);}
extern "C" void kbusy_begin(void){}
extern "C" void kbusy_end(void){}
extern "C" void kbusy_pump(void){}
static KFile *file_key;
static FILE *file_stream;
static bool fail_write=false;
extern "C" int kfile_open(KFile *key,const char *path,uint32_t){file_stream=std::fopen(path,"wb");file_key=key;return file_stream?0:-1;}
extern "C" int kfile_write(KFile *key,const void *data,uint32_t count,uint32_t *written)
{if(fail_write||key!=file_key||!file_stream){*written=0;return -1;}*written=(uint32_t)std::fwrite(data,1,count,file_stream);return *written==count?0:-1;}
extern "C" void kfile_close(KFile *){if(file_stream)std::fclose(file_stream);file_stream=nullptr;}
int main()
{
    for(unsigned format=1;format<=3;++format)
    {
        std::vector<uint32_t> pixels(257*129);
        for(unsigned y=0;y<129;++y)for(unsigned x=0;x<257;++x)pixels[y*257+x]=((x&1?255u:128u)<<24)|(x%256<<16)|(y<<8)|50u;
        kimg image={257,129,pixels.data()};unsigned bound=kimg_encode_bound(&image,format);assert(bound);
        std::vector<unsigned char> encoded(bound);unsigned size=0;
        assert(kimg_encode_to_buffer(&image,format,90,encoded.data(),bound,&size)==0&&size>50);
        int w=0,h=0,channels=0;unsigned char *decoded=stbi_load_from_memory(encoded.data(),size,&w,&h,&channels,4);
        assert(decoded&&w==257&&h==129);
        if(format==1||format==3)
            for(unsigned i=0;i<pixels.size();++i)
            {unsigned pixel=pixels[i];assert(decoded[i*4]==((pixel>>16)&255)&&decoded[i*4+1]==((pixel>>8)&255)&&decoded[i*4+2]==(pixel&255)&&decoded[i*4+3]==(pixel>>24));}
        stbi_image_free(decoded);
        unsigned too_small=0;assert(kimg_encode_to_buffer(&image,format,90,encoded.data(),8,&too_small)!=0);
        assert(kimg_save(&image,"build/dihcasso-encoder-output.tmp",format,90)==0);
        fail_write=true;assert(kimg_save(&image,"build/dihcasso-encoder-output.tmp",format,90)!=0);fail_write=false;
    }
    // Exercise the widest supported PNG row and a larger image without huge test allocations.
    std::vector<uint32_t> wide(8192*8,0x800040FF);kimg image={8192,8,wide.data()};
    std::vector<unsigned char> data(kimg_encode_bound(&image,1));unsigned size=0;
    assert(kimg_encode_to_buffer(&image,1,100,data.data(),(unsigned)data.size(),&size)==0);
    std::puts("Dihcasso production PNG/JPEG/BMP encoders: decode round trips, alpha, bounds, wide rows, file and write failure passed");
}
