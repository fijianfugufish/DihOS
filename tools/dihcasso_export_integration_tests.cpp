// Exercise the application's complete export state machine with production
// PNG/JPEG/BMP encoders and real host files, rather than the model's fake saver.
#define main dihcasso_model_test_main
#include "image_editor_tests.cpp"
#undef main
extern "C" {
#include "../kernel/include/kwrappers/kimg.h"
}
#define STB_IMAGE_IMPLEMENTATION
#define STBI_ONLY_PNG
#define STBI_ONLY_JPEG
#define STBI_ONLY_BMP
#define STBI_NO_HDR
#define STBI_NO_LINEAR
#include "../kernel/include/third_party/stb_image.h"

static KFile *encoder_file;
static FILE *encoder_stream;
static bool encoder_open_failure=false,encoder_write_failure=false;
static unsigned worker_calls=0,busy_pumps=0;
extern "C" void *pmem_alloc_pages(uint64_t n){return std::calloc((size_t)n,4096);}
extern "C" void pmem_free_pages(void *p,uint64_t){std::free(p);}
extern "C" void kbusy_begin(void){}
extern "C" void kbusy_end(void){}
extern "C" void kbusy_pump(void){++busy_pumps;}
extern "C" int kfile_open(KFile *key,const char *path,uint32_t)
{if(encoder_open_failure)return -1;encoder_stream=std::fopen(path,"wb");encoder_file=key;return encoder_stream?0:-1;}
extern "C" int kfile_write(KFile *key,const void *data,uint32_t n,uint32_t *written)
{*written=0;if(encoder_write_failure||key!=encoder_file||!encoder_stream)return -1;*written=(uint32_t)std::fwrite(data,1,n,encoder_stream);return *written==n?0:-1;}
extern "C" void kfile_close(KFile *){if(encoder_stream)std::fclose(encoder_stream);encoder_stream=nullptr;}
static int real_save(uint32_t image,const char *path,uint32_t format,uint32_t quality)
{auto &source=images[image-1];kimg im={source.w,source.h,source.pixels.data()};return kimg_save(&im,host_path(path).c_str(),format,quality);}
static int stuck_worker(uint32_t,const char *,uint32_t,uint32_t,uint32_t *id){++worker_calls;*id=1;return 0;}
static uint32_t stuck_status(uint32_t,int *result){++worker_calls;*result=-12;return SACX_WORK_STATUS_RUNNING;}
static int uncancellable_worker(uint32_t){++worker_calls;return -2;}
static int export_file(const char *path,uint32_t format)
{
    if(project_export_begin_async(path,format,90))return -1;
    int rc=1;unsigned steps=0,progress=0;while(rc>0&&steps++<4096)rc=project_export_step_async(7,&progress);
    assert(steps<4096);if(!rc)assert(progress==100);assert(!project_export_active());return rc;
}
int main()
{
    std::filesystem::create_directories(test_root);
    sacx_api api=make_api();g_api=&api;document_reset();api.img_save=real_save;
    // A worker reporting encoding forever (the old 92% state) must never be
    // submitted, polled, cancelled, or relied on for completion.
    api.img_save_async=stuck_worker;api.img_save_status=stuck_status;api.img_save_cancel=uncancellable_worker;api.img_save_release=uncancellable_worker;
    const unsigned w=257,h=129;std::vector<uint32_t> source(w*h);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)source[y*w+x]=((x&1?255u:128u)<<24)|(x%256<<16)|(y<<8)|50u;
    assert(!document_open_image(new_image(w,h,source),"",""));g_doc.dirty=1;project_export_background(0xFFEEDDCC);
    for(unsigned format=1;format<=3;++format)
    {
        const char *path=format==1?"0:/real.png":format==2?"0:/real.jpg":"0:/real.bmp";assert(!export_file(path,format)&&g_doc.dirty);
        int dw=0,dh=0,channels=0;unsigned char *decoded=stbi_load(host_path(path).c_str(),&dw,&dh,&channels,4);assert(decoded&&dw==(int)w&&dh==(int)h);
        for(unsigned i=0;i<w*h;++i)
        {
            if(format==SACX_IMG_FORMAT_JPEG)assert(decoded[i*4+3]==255);
            else assert(decoded[i*4]==((source[i]>>16)&255)&&decoded[i*4+1]==((source[i]>>8)&255)&&decoded[i*4+2]==(source[i]&255)&&decoded[i*4+3]==(source[i]>>24));
        }
        stbi_image_free(decoded);
    }
    assert(!worker_calls&&busy_pumps);
    auto protected_bytes=bytes_at("0:/real.png");
    encoder_write_failure=true;assert(export_file("0:/real.png",1)<0);encoder_write_failure=false;assert(bytes_at("0:/real.png")==protected_bytes&&!std::filesystem::exists(host_path("0:/real.png.tmp")));
    encoder_open_failure=true;assert(export_file("0:/real.png",1)<0);encoder_open_failure=false;assert(bytes_at("0:/real.png")==protected_bytes);
    fail_replace=true;assert(export_file("0:/real.png",1)<0);fail_replace=false;assert(bytes_at("0:/real.png")==protected_bytes);
    assert(!project_export_begin_async("0:/real.png",1,90));unsigned progress=0;for(unsigned i=0;i<4;++i)assert(project_export_step_async(1,&progress)>0);project_export_cancel();assert(project_export_step_async(1,&progress)<0&&bytes_at("0:/real.png")==protected_bytes);
    api.img_save_async=unavailable_async;assert(!export_file("0:/retry.png",1));
    assert(!document_new(1024,513,0x80402010));assert(!export_file("0:/large.png",1));int lw=0,lh=0,lc=0;unsigned char *large=stbi_load(host_path("0:/large.png").c_str(),&lw,&lh,&lc,4);assert(large&&lw==1024&&lh==513&&large[3]==128);stbi_image_free(large);
    assert(!document_new(16,16,0x80FF0000));project_export_background(0xFFFFFFFF);assert(!export_file("0:/alpha.jpg",2));int jw=0,jh=0,jc=0;unsigned char *jpeg=stbi_load(host_path("0:/alpha.jpg").c_str(),&jw,&jh,&jc,4);assert(jpeg&&jw==16&&jh==16&&jpeg[0]>=250&&jpeg[1]>=125&&jpeg[1]<=132&&jpeg[2]>=125&&jpeg[2]<=132&&jpeg[3]==255);stbi_image_free(jpeg);
    assert(!worker_calls);document_reset();std::filesystem::remove_all(test_root);
    std::puts("PASS: complete export pipeline with production PNG/JPEG/BMP, real decode round trips, alpha, permanently running/unavailable workers, cancellation, failed writes/replacements, retry and large image");
}
