#define main image_editor_test_main
#include "image_editor_tests.cpp"
#undef main
static uint64_t read_calls,seek_calls,read_bytes,checkpoints;
static int counted_read(uint32_t h,void *p,uint32_t n,uint32_t *out)
{ ++read_calls;int rc=mock_file_read(h,p,n,out);read_bytes+=*out;return rc; }
static int counted_seek(uint32_t h,uint64_t p)
{ ++seek_calls;return mock_file_seek(h,p); }
int main(int argc,char **argv)
{
    if(argc!=2)return 2;
    static sacx_api api=make_api();api.file_read=counted_read;api.file_seek=counted_seek;
    api.app_checkpoint=[]()->int{++checkpoints;return 0;};g_api=&api;document_reset();
    auto started=std::chrono::steady_clock::now();int rc=project_load(argv[1],argv[1]);
    auto ms=std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now()-started).count();
    uint64_t hash=1469598103934665603ull;
    if(!rc)for(unsigned l=0;l<g_doc.layer_count;++l) {
        auto &layer=g_doc.layers[l];
        if(layer.pixels)for(unsigned y=0;y<layer.raster_h;++y)for(unsigned x=0;x<layer.raster_w;++x)
            hash=(hash^layer.pixels[(uint64_t)y*layer.stride+x])*1099511628211ull;
    }
    std::printf("load rc=%d ms=%lld reads=%llu seeks=%llu bytes=%llu checkpoints=%llu canvas=%ux%u layers=%u raster-hash=%016llx\n",
        rc,(long long)ms,(unsigned long long)read_calls,(unsigned long long)seek_calls,
        (unsigned long long)read_bytes,(unsigned long long)checkpoints,g_doc.canvas_w,g_doc.canvas_h,g_doc.layer_count,(unsigned long long)hash);
    document_reset();return rc?1:0;
}
