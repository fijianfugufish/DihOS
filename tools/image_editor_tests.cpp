#include <cstdio>
#include <cassert>
#include <cstdlib>
#include <cstdint>
#include <chrono>
#include <filesystem>
#include <string>
#include <vector>
#include <fstream>
#define SIMPLEWEBP_DISABLE_STDIO
#define SIMPLEWEBP_IMPLEMENTATION
#include "../third_party/simplewebp/simplewebp.h"

#include "../sdk/sacx/apps/image_viewer/editor.h"

namespace
{
struct mock_image
{
    uint32_t w = 0;
    uint32_t h = 0;
    std::vector<uint32_t> pixels;
};

static mock_image images[4096];
static FILE *files[64];
static uint64_t ticks = 1;
static int failures = 0;
static uint64_t seconds_now=0;
static bool fail_image_save=false,fail_file_write=false,fail_replace=false;
static uint64_t project_read_calls,project_seek_calls,project_checkpoints;
static uint32_t project_short_read_limit=0;
static int64_t project_fail_read_after=-1;
static const std::filesystem::path test_root =
    std::filesystem::current_path() / "build" /
    ("dihcasso_test_" + std::to_string(
         std::chrono::high_resolution_clock::now().time_since_epoch().count()));

static std::string host_path(const char *path)
{
    std::string value = path ? path : "";
    if (value.rfind("0:/", 0) == 0)
        return (test_root / value.substr(3)).string();
    return value;
}

static void check(bool condition, const char *message)
{
    if (!condition)
    {
        std::fprintf(stderr, "FAIL: %s\n", message);
        ++failures;
    }
}

static int mock_file_open(const char *path, uint32_t flags, uint32_t *out)
{
    std::string translated = host_path(path);
    std::filesystem::create_directories(std::filesystem::path(translated).parent_path());
    const char *mode = "rb";
    if (flags & SACX_FILE_WRITE)
    {
        if (flags & SACX_FILE_APPEND)
            mode = "ab+";
        else if (flags & SACX_FILE_TRUNC)
            mode = "wb+";
        else
            mode = "rb+";
    }
    FILE *file = std::fopen(translated.c_str(), mode);
    if (!file && (flags & SACX_FILE_CREATE))
        file = std::fopen(translated.c_str(), "wb+");
    if (!file) return -1;
    for (uint32_t i = 0; i < 64; ++i)
    {
        if (!files[i])
        {
            files[i] = file;
            *out = i + 1;
            return 0;
        }
    }
    std::fclose(file);
    return -1;
}

static int mock_file_read(uint32_t handle, void *buf, uint32_t size, uint32_t *out)
{
    ++project_read_calls;
    if(project_fail_read_after==0){*out=0;return -1;}
    if(project_fail_read_after>0)--project_fail_read_after;
    if(project_short_read_limit && size>project_short_read_limit)size=project_short_read_limit;
    if (!handle || handle > 64 || !files[handle - 1])
        return -1;
    *out = (uint32_t)std::fread(buf, 1, size, files[handle - 1]);
    return std::ferror(files[handle - 1]) ? -1 : 0;
}

static int mock_file_write(uint32_t handle, const void *buf, uint32_t size, uint32_t *out)
{
    if (!handle || handle > 64 || !files[handle - 1])
        return -1;
    if(fail_file_write){*out=0;return -1;}
    *out = (uint32_t)std::fwrite(buf, 1, size, files[handle - 1]);
    return *out == size ? 0 : -1;
}

static int mock_file_seek(uint32_t handle, uint64_t offset)
{
    ++project_seek_calls;
    if (!handle || handle > 64 || !files[handle - 1] || offset > 0x7FFFFFFFu)
        return -1;
    return std::fseek(files[handle - 1], (long)offset, SEEK_SET);
}

static uint64_t mock_file_size(uint32_t handle)
{
    if (!handle || handle > 64 || !files[handle - 1])
        return 0;
    long position = std::ftell(files[handle - 1]);
    std::fseek(files[handle - 1], 0, SEEK_END);
    long size = std::ftell(files[handle - 1]);
    std::fseek(files[handle - 1], position, SEEK_SET);
    return size < 0 ? 0u : (uint64_t)size;
}

static int mock_file_close(uint32_t handle)
{
    if (!handle || handle > 64 || !files[handle - 1])
        return -1;
    std::fclose(files[handle - 1]);
    files[handle - 1] = nullptr;
    return 0;
}

static int mock_file_unlink(const char *path)
{
    return std::remove(host_path(path).c_str());
}

static int mock_file_rename(const char *source, const char *destination)
{
    std::string src = host_path(source);
    std::string dst = host_path(destination);
    if(fail_replace&&src.size()>=4&&src.substr(src.size()-4)==".tmp")return -1;
    int rc=std::rename(src.c_str(), dst.c_str());
    return rc;
}

static uint64_t mock_ticks()
{
    return ticks++;
}

static int mock_img_create(uint32_t w, uint32_t h, uint32_t argb, uint32_t *out)
{
    if (!w || !h || !out)
        return -1;
    uint64_t bytes=(uint64_t)w*h*4;for(uint32_t i=0;i<4096;++i)bytes+=(uint64_t)images[i].w*images[i].h*4;
    if(bytes>256ull*1024*1024)return -1;
    for (uint32_t i = 0; i < 4096; ++i)
    {
        if (!images[i].w)
        {
            images[i].w = w;
            images[i].h = h;
            images[i].pixels.assign((size_t)w * h, argb);
            *out = i + 1;
            return 0;
        }
    }
    return -1;
}

static int mock_img_destroy(uint32_t handle)
{
    if (!handle || handle > 4096 || !images[handle - 1].w)
        return -1;
    images[handle - 1] = mock_image{};
    return 0;
}

static int mock_img_size(uint32_t handle, uint32_t *w, uint32_t *h)
{
    if (!handle || handle > 4096 || !images[handle - 1].w)
        return -1;
    *w = images[handle - 1].w;
    *h = images[handle - 1].h;
    return 0;
}

static int mock_img_pixels(uint32_t handle, uint32_t **pixels, uint32_t *stride)
{
    if (!handle || handle > 4096 || !images[handle - 1].w)
        return -1;
    *pixels = images[handle - 1].pixels.data();
    *stride = images[handle - 1].w;
    return 0;
}

static int mock_img_touch(uint32_t)
{
    return 0;
}

static int mock_img_draw_text(uint32_t, int32_t, int32_t, const char *,
                              sacx_color, uint8_t, uint32_t)
{
    return 0;
}

static int mock_img_save(uint32_t handle, const char *path, uint32_t, uint32_t)
{
    if (fail_image_save || !handle || handle > 4096 || !images[handle - 1].w)
        return -1;
    std::string translated = host_path(path);
    std::filesystem::create_directories(std::filesystem::path(translated).parent_path());
    FILE *file = std::fopen(translated.c_str(), "wb");
    if (!file) return -1;
    const uint32_t header[3] = {0x474D4954u, images[handle - 1].w, images[handle - 1].h};
    bool ok = std::fwrite(header, sizeof(header), 1, file) == 1 &&
              std::fwrite(images[handle - 1].pixels.data(), sizeof(uint32_t),
                          images[handle - 1].pixels.size(), file) == images[handle - 1].pixels.size();
    std::fclose(file);
    return ok ? 0 : -1;
}

static int mock_img_load(const char *path, uint32_t *out)
{
    FILE *file = std::fopen(host_path(path).c_str(), "rb");
    uint32_t header[3];
    if (!file || std::fread(header, sizeof(header), 1, file) != 1 || header[0] != 0x474D4954u ||
        mock_img_create(header[1], header[2], 0u, out) != 0)
    {
        if (file)
            std::fclose(file);
        return -1;
    }
    mock_image &image = images[*out - 1];
    bool ok = std::fread(image.pixels.data(), sizeof(uint32_t), image.pixels.size(), file) ==
              image.pixels.size();
    std::fclose(file);
    if (!ok)
    {
        mock_img_destroy(*out);
        return -1;
    }
    return 0;
}

static int mock_img_load_memory(const void *data,uint32_t size,uint32_t *out)
{
    simplewebp *decoder=nullptr;if(simplewebp_load_from_memory((void *)data,size,nullptr,&decoder)!=SIMPLEWEBP_NO_ERROR)return -1;
    size_t w=0,h=0;simplewebp_get_dimensions(decoder,&w,&h);std::vector<uint32_t> rgba(w*h);
    int rc=simplewebp_decode(decoder,rgba.data(),nullptr);simplewebp_unload(decoder);if(rc||mock_img_create((uint32_t)w,(uint32_t)h,0,out))return -1;
    for(size_t i=0;i<w*h;++i){const unsigned char *p=(const unsigned char *)&rgba[i];images[*out-1].pixels[i]=((uint32_t)p[3]<<24)|((uint32_t)p[0]<<16)|((uint32_t)p[1]<<8)|p[2];}return 0;
}
static sacx_api make_api()
{
    sacx_api api{};
    api.abi_version = SACX_API_ABI_VERSION;
    api.struct_size = sizeof(api);
    api.time_ticks = mock_ticks;
    api.time_seconds=[]()->uint64_t{return seconds_now;};
    api.app_checkpoint=[]()->int{++project_checkpoints;return 0;};
    api.file_open = mock_file_open;
    api.file_read = mock_file_read;
    api.file_write = mock_file_write;
    api.file_seek = mock_file_seek;
    api.file_size = mock_file_size;
    api.file_close = mock_file_close;
    api.file_unlink = mock_file_unlink;
    api.file_rename = mock_file_rename;
    api.img_load = mock_img_load;
    api.img_load_memory=mock_img_load_memory;
    api.img_destroy = mock_img_destroy;
    api.img_size = mock_img_size;
    api.img_create = mock_img_create;
    api.img_pixels = mock_img_pixels;
    api.img_touch = mock_img_touch;
    api.img_save = mock_img_save;
    api.img_draw_text = mock_img_draw_text;
    api.mem_alloc=[](uint32_t n,void **out)->int{*out=std::calloc(1,n);return *out?0:-1;};
    api.mem_free=[](void *p)->int{std::free(p);return 0;};
    return api;
}

static void render_all()
{
    while (document_render_step(8u))
    {
    }
}

static uint32_t new_image(uint32_t w, uint32_t h, const std::vector<uint32_t> &pixels)
{
    uint32_t handle = 0;
    check(mock_img_create(w, h, 0u, &handle) == 0, "create test image");
    images[handle - 1].pixels = pixels;
    return handle;
}

static void test_blending_and_order()
{
    uint32_t black = new_image(1, 1, {0xFF000000u});
    check(document_open_image(black, "", "") == 0, "open base image");
    uint32_t white = new_image(1, 1, {0xFFFFFFFFu});
    check(document_add_raster(white, 0, 0) == 0, "add white raster");
    g_doc.layers[g_doc.selected_layer].opacity = 128u;
    document_commit();
    render_all();
    uint32_t pixel = g_doc.preview_pixels[0];
    check(((pixel >> 16) & 0xFFu) >= 127u && ((pixel >> 16) & 0xFFu) <= 129u,
          "alpha compositing");

    uint32_t red = new_image(1, 1, {0xFFFF0000u});
    uint32_t blue = new_image(1, 1, {0xFF0000FFu});
    check(document_add_raster(red, 0, 0) == 0, "add red raster");
    document_commit();
    check(document_add_raster(blue, 0, 0) == 0, "add blue raster");
    document_commit();
    render_all();
    check(g_doc.preview_pixels[0] == 0xFF0000FFu, "top layer wins");
    document_move_selected(-1);
    render_all();
    check(g_doc.preview_pixels[0] == 0xFFFF0000u, "layer reorder changes composition");
}

static void test_transforms_and_undo()
{
    uint32_t source = new_image(2, 1, {0xFFFF0000u, 0xFF00FF00u});
    check(document_open_image(source, "", "") == 0, "open transform image");
    render_all();
    g_doc.rotation = 90u;
    uint32_t flattened = 0;
    check(document_export_flattened(&flattened) == 0, "export rotated image");
    check(images[flattened - 1].w == 1u && images[flattened - 1].h == 2u,
          "rotation swaps dimensions");
    check(images[flattened - 1].pixels[0] == 0xFFFF0000u &&
              images[flattened - 1].pixels[1] == 0xFF00FF00u,
          "rotation maps pixels");
    mock_img_destroy(flattened);
    g_doc.resize_w = 2u;
    g_doc.resize_h = 4u;
    check(document_export_flattened(&flattened) == 0, "export resized image");
    check(images[flattened - 1].w == 2u && images[flattened - 1].h == 4u,
          "non-destructive resize controls export dimensions");
    mock_img_destroy(flattened);

    int layer = document_add_layer(EDITOR_LAYER_RECT);
    check(layer >= 0, "add undo layer");
    g_doc.layers[layer].x0 = 3;
    document_commit();
    g_doc.layers[layer].x0 = 9;
    document_commit();
    check(document_undo() == 1 && g_doc.layers[layer].x0 == 3, "undo coalesced edit");
    check(document_redo() == 1 && g_doc.layers[layer].x0 == 9, "redo coalesced edit");

    g_doc.dirty_bounds_valid = 0u;
    document_request_render_rect(1, 0, 1u, 1u);
    document_request_render_rect(-2, -2, 3u, 3u);
    check(g_doc.dirty_bounds_valid && g_doc.dirty_x0 == 0 && g_doc.dirty_y0 == 0 &&
              g_doc.dirty_x1 == 1 && g_doc.dirty_y1 == 0,
          "dirty rectangle union and clipping");
}

static void test_effects_and_crop()
{
    uint32_t source = new_image(4, 2, {
        0xFF100000u, 0xFF200000u, 0xFF300000u, 0xFF400000u,
        0xFF500000u, 0xFF600000u, 0xFF700000u, 0xFF800000u,
    });
    check(document_open_image(source, "", "") == 0, "open pixelate image");
    int pixelate = document_add_layer(EDITOR_LAYER_PIXELATE);
    check(pixelate >= 0, "add pixelate layer");
    g_doc.layers[pixelate].x0 = 0;
    g_doc.layers[pixelate].y0 = 0;
    g_doc.layers[pixelate].x1 = 3;
    g_doc.layers[pixelate].y1 = 1;
    g_doc.layers[pixelate].effect_strength = 2u;
    document_commit();
    document_render_now();
    check(g_doc.preview_pixels[0] == 0xFF100000u &&
              g_doc.preview_pixels[1] == 0xFF100000u &&
              g_doc.preview_pixels[4] == 0xFF100000u,
          "pixelate block size controls sampled pixels");
    check(g_doc.preview_pixels[2] == 0xFF300000u &&
              g_doc.preview_pixels[3] == 0xFF300000u &&
              g_doc.preview_pixels[6] == 0xFF300000u,
          "pixelate preserves separate blocks");

    source = new_image(3, 1, {0xFF000000u, 0xFFFFFFFFu, 0xFF000000u});
    check(document_open_image(source, "", "") == 0, "open blur image");
    int blur = document_add_layer(EDITOR_LAYER_BLUR);
    check(blur >= 0, "add blur layer");
    g_doc.layers[blur].x0 = 0;
    g_doc.layers[blur].y0 = 0;
    g_doc.layers[blur].x1 = 2;
    g_doc.layers[blur].y1 = 0;
    g_doc.layers[blur].effect_strength = 1u;
    document_commit();
    document_render_now();
    uint32_t center = (g_doc.preview_pixels[1] >> 16) & 0xFFu;
    check(center >= 84u && center <= 86u, "blur radius produces box average");

    source = new_image(3, 2, {
        0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu,
        0xFFFFFFFFu, 0xFF808080u, 0xFF000000u,
    });
    check(document_open_image(source, "", "") == 0, "open crop image");
    g_doc.crop_x = 1;
    g_doc.crop_y = 0;
    g_doc.crop_w = 2u;
    g_doc.crop_h = 2u;
    document_commit();
    uint32_t flattened = 0u;
    check(document_export_flattened(&flattened) == 0, "export cropped image");
    check(images[flattened - 1].w == 2u && images[flattened - 1].h == 2u,
          "crop controls exported dimensions");
    check(images[flattened - 1].pixels[0] == 0xFF00FF00u &&
              images[flattened - 1].pixels[1] == 0xFF0000FFu &&
              images[flattened - 1].pixels[2] == 0xFF808080u &&
              images[flattened - 1].pixels[3] == 0xFF000000u,
          "crop exports selected pixels");
    mock_img_destroy(flattened);
}

static void test_highlighter_defaults_and_async_export()
{
    const char *path = "0:/async-export.png";
    uint32_t source = new_image(3, 2, {
        0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu,
        0xFFFFFFFFu, 0xFF808080u, 0xFF000000u,
    });
    check(document_open_image(source, "", "") == 0, "open async export image");
    int layer = document_add_layer(EDITOR_LAYER_HIGHLIGHTER);
    check(layer >= 0, "add highlighter");
    check(g_doc.layers[layer].color == 0xFFFFD60Au &&
              g_doc.layers[layer].stroke == 32u &&
              g_doc.layers[layer].opacity == 15u,
          "highlighter defaults are thick yellow and transparent");
    document_commit();

    check(project_export_begin_async(path, SACX_IMG_FORMAT_PNG, 90u) == 0,
          "begin async export");
    check(project_export_active(), "async export reports active");
    uint32_t previous_progress = 0u;
    uint32_t steps = 0u;
    int rc = 1;
    while (rc > 0 && steps < 64u)
    {
        uint32_t progress = 0u;
        rc = project_export_step_async(1u, &progress);
        check(progress >= previous_progress, "async export progress is monotonic");
        previous_progress = progress;
        ++steps;
    }
    check(rc == 0 && !project_export_active(), "async export completes");
    check(steps > 3u, "async export yields across multiple steps");
    check(std::filesystem::exists(host_path(path)), "async export replaces destination");
}

static int unavailable_async(uint32_t,const char *,uint32_t,uint32_t,uint32_t *id){*id=0;return -1;}
static uint32_t failed_async(uint32_t,int *result){*result=-1;return SACX_WORK_STATUS_FAILED;}
static int release_async(uint32_t){return 0;}
static int run_export(const char *path)
{
    if(project_export_begin_async(path,SACX_IMG_FORMAT_PNG,90))return -1;
    int rc=1;for(int i=0;i<2048&&rc>0;++i){uint32_t progress=0;rc=project_export_step_async(32,&progress);}return rc;
}
static void test_worker_fallback()
{
    sacx_api api=*g_api;const sacx_api *old=g_api;g_api=&api;
    api.img_save_async=unavailable_async;api.img_save_status=failed_async;api.img_save_release=release_async;
    check(run_export("0:/fallback.png")==0,"unavailable async worker uses local encoder");
    check(!project_export_active(),"fallback releases export job");g_api=old;
}
static void test_native_and_pixel_history()
{
    check(document_new(64,48,0xFFFFFFFF)==0,"new canvas");
    g_doc.foreground=0xFFFF0000;g_doc.brush_size=8;g_doc.brush_hardness=100;
    check(document_paint(8,8,28,8,0,0,0,0)==0,"paint stroke");document_commit();render_all();
    uint32_t painted=g_doc.layers[0].pixels[8*g_doc.layers[0].stride+12];
    check(painted==0xFFFF0000,"brush paints selected raster");
    check(document_undo()==1,"pixel undo");check(g_doc.layers[0].pixels[8*g_doc.layers[0].stride+12]==0xFFFFFFFF,"undo restores pixel tile");
    check(document_redo()==1&&g_doc.layers[0].pixels[8*g_doc.layers[0].stride+12]==painted,"redo restores pixel tile");
    check(document_add_mask()==0,"add layer mask");g_doc.foreground=0xFF000000;
    check(document_paint(12,8,12,8,0,0,0,0)==0,"paint mask");document_commit();render_all();
    check((g_doc.preview_pixels[8*g_doc.preview_stride+12]>>24)==0,"black mask hides pixels");
    check(document_undo()==1,"mask undo");render_all();check((g_doc.preview_pixels[8*g_doc.preview_stride+12]>>24)==255,"mask undo restores coverage");
    check(document_redo()==1,"mask redo");
    g_doc.layers[0].blend_mode=EDITOR_BLEND_MULTIPLY;editor_copy_text(g_doc.layers[0].name,48,"Painted source");
    check(project_save("0:/native.dihc","/native.dihc")==0,"native tiled project save");
    check(project_load("0:/native.dihc","/native.dihc")==0,"native tiled project load");
    check(g_doc.layers[0].mask!=0&&g_doc.layers[0].blend_mode==EDITOR_BLEND_MULTIPLY,"native preserves mask and blend");
    check(std::string(g_doc.layers[0].name)=="Painted source","native preserves names");render_all();
    check((g_doc.preview_pixels[8*g_doc.preview_stride+12]>>24)==0,"native restores mask pixels");
    check(document_duplicate_layer()==0,"duplicate raster and mask");
    check(g_doc.layers[0].image!=g_doc.layers[1].image&&g_doc.layers[0].mask!=g_doc.layers[1].mask,"duplicate owns independent pixels");
    check(g_doc.layers[0].id!=g_doc.layers[1].id,"stable unique layer IDs");
    check(editor_blend(0xFF808080,0xFFFF0000,255,EDITOR_BLEND_MULTIPLY)==0xFF800000,"multiply compositor");
    check(editor_blend(0,0xFFFF0000,255,EDITOR_BLEND_MULTIPLY)==0xFFFF0000,"blend over transparent backdrop");
    g_doc.mask_edit=0;document_select_shape(0,0,3,3,0,0);g_doc.foreground=0xFF00FF00;
    check(document_paint(2,2,12,2,0,0,0,0)==0,"paint within selection");document_commit();
    check(g_doc.layers[1].pixels[2*g_doc.layers[1].stride+2]==0xFF00FF00,"selected pixel changes");
    check(g_doc.layers[1].pixels[2*g_doc.layers[1].stride+12]==0xFFFFFFFF,"outside selection unchanged");
    check(document_undo()==1,"undo selected stroke");g_doc.foreground=0xFF0000FF;
    check(document_fill(1,1,0)==0,"bounded fill");check(document_redo()==0,"new edit discards redo branch");
    document_select_none();
    uint32_t layers=g_doc.layer_count;
    std::string path=host_path("0:/native.dihc");FILE *f=std::fopen(path.c_str(),"rb+");
    if(f){std::fseek(f,-1,SEEK_END);int c=std::fgetc(f);std::fseek(f,-1,SEEK_END);std::fputc(c^1,f);std::fclose(f);}
    check(project_load("0:/native.dihc","/native.dihc")!=0&&g_doc.layer_count==layers,"corrupt native load preserves active document");
}

static void test_animation()
{
    const unsigned char gif[]={71,73,70,56,57,97,3,0,2,0,129,0,0,255,0,0,0,0,0,0,0,0,0,0,0,33,255,11,78,69,84,83,67,65,80,69,50,46,48,3,1,0,0,0,33,249,4,0,5,0,0,0,44,0,0,0,0,3,0,2,0,0,8,6,0,1,8,28,24,16,0,33,249,4,1,10,0,1,0,44,0,0,0,0,3,0,2,0,129,0,0,255,0,0,0,0,0,0,0,0,0,8,6,0,1,8,28,24,16,0,59};
    uint32_t f=0,written=0;mock_file_open("0:/animated.gif",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f);mock_file_write(f,gif,sizeof(gif),&written);mock_file_close(f);
    check(animation_open("0:/animated.gif","/animated.gif")==1,"open animated GIF");render_all();
    check(g_doc.preview_pixels[0]==0xFFFF0000,"GIF first frame");
    check(animation_step(1)==1,"GIF advance frame");render_all();check(g_doc.preview_pixels[0]==0xFF0000FF,"GIF second frame");
    check(animation_step(1)==1,"GIF loops");render_all();check(g_doc.preview_pixels[0]==0xFFFF0000,"GIF loop first frame");
    animation_freeze();check(!g_doc.animation,"edit freezes displayed animation frame");
    const unsigned char webp[]={82,73,70,70,132,0,0,0,87,69,66,80,86,80,56,88,10,0,0,0,2,0,0,0,2,0,0,1,0,0,65,78,73,77,6,0,0,0,0,0,0,0,0,0,65,78,77,70,40,0,0,0,0,0,0,0,0,0,2,0,0,1,0,0,50,0,0,2,86,80,56,76,15,0,0,0,47,2,64,0,0,7,16,253,143,254,7,34,162,255,1,0,65,78,77,70,40,0,0,0,0,0,0,0,0,0,2,0,0,1,0,0,100,0,0,0,86,80,56,76,15,0,0,0,47,2,64,0,0,7,16,209,255,254,7,34,162,255,1,0};
    mock_file_open("0:/animated.webp",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f);mock_file_write(f,webp,sizeof(webp),&written);mock_file_close(f);
    check(animation_open("0:/animated.webp","/animated.webp")==1,"open animated WebP");render_all();check(g_doc.preview_pixels[0]==0xFFFF0000,"WebP first frame");
    check(animation_step(1)==1,"WebP advance frame");render_all();check(g_doc.preview_pixels[0]==0xFF0000FF,"WebP second frame decoded through production codec");
    animation_freeze();
}

static std::vector<char> bytes_at(const char *path)
{
    std::ifstream f(host_path(path),std::ios::binary);return std::vector<char>((std::istreambuf_iterator<char>(f)),{});
}
static void test_failure_safety_and_owner()
{
    check(document_new(16,16,0x80FF0000)==0,"new failure fixture");
    check(project_save("0:/protected.dihc","/protected.dihc")==0,"save protected destination");auto before=bytes_at("0:/protected.dihc");
    g_doc.foreground=0xFF00FF00;g_doc.brush_size=1;document_paint(1,1,1,1,0,0,0,0);document_commit();
    fail_replace=true;check(project_save("0:/protected.dihc","/protected.dihc")!=0,"injected replacement failure");fail_replace=false;
    check(before==bytes_at("0:/protected.dihc")&&g_doc.dirty,"failed replacement restores destination and dirty state");
    fail_file_write=true;check(project_save("0:/protected.dihc","/protected.dihc")!=0,"injected native write failure");fail_file_write=false;
    check(before==bytes_at("0:/protected.dihc"),"failed write preserves destination");
    fail_image_save=true;check(run_export("0:/failed.png")<0,"encoder failure reported");fail_image_save=false;
    check(!project_export_active()&&project_export_error()[0],"failed encoder releases job and supplies error");
    check(project_export_begin_async("0:/cancelled.png",SACX_IMG_FORMAT_PNG,90)==0,"begin cancellable export");project_export_cancel();uint32_t progress=0;
    check(project_export_step_async(2,&progress)<0&&!std::filesystem::exists(host_path("0:/cancelled.png")),"cancel leaves destination untouched");
    editor_document *owner=g_active_document;
    check(project_export_begin_async("0:/owned.png",SACX_IMG_FORMAT_PNG,90)==0,"begin document-owned export");
    editor_document *other=(editor_document *)editor_alloc(sizeof(editor_document));check(other!=nullptr,"allocate independent document");
    g_active_document=other;document_reset();check(document_new(2,2,0xFF0000FF)==0,"open another document during export");
    int rc=1;for(int i=0;i<512&&rc>0;++i)rc=project_export_step_async(16,&progress);
    check(rc==0&&g_active_document==other&&g_doc.canvas_w==2,"export restores active tab after every step");
    uint32_t loaded=0;check(mock_img_load("0:/owned.png",&loaded)==0,"load owned export");check(images[loaded-1].w==16,"export uses source document dimensions");mock_img_destroy(loaded);
    document_reset();editor_free(other);g_active_document=owner;
    project_export_background(0xFFFFFFFF);check(run_export("0:/alpha.png")==0,"PNG alpha export");
    check(project_export_begin_async("0:/alpha.jpg",SACX_IMG_FORMAT_JPEG,90)==0,"JPEG alpha export start");rc=1;for(int i=0;i<512&&rc>0;++i)rc=project_export_step_async(16,&progress);
    check(rc==0,"JPEG alpha export completes");check(mock_img_load("0:/alpha.jpg",&loaded)==0,"load JPEG mock output");check((images[loaded-1].pixels[0]>>24)==255,"JPEG flattens alpha onto chosen opaque background");mock_img_destroy(loaded);
}
static void test_advanced_documents()
{
    check(document_new(96,96,0)==0,"advanced canvas");
    // More than sixteen tile allocations must work under the pooled allocator.
    g_doc.brush_size=80;g_doc.brush_hardness=100;g_doc.foreground=0xFFFF0000;
    check(document_paint(10,10,85,85,0,0,0,0)==0,"large gesture spans many tiles");document_commit();
    check(document_undo()==1&&g_doc.layers[0].pixels[48*g_doc.layers[0].stride+48]==0,"large stroke undo restores transparency");document_redo();
    check(document_canvas_resize(128,64)==0,"canvas resize");check(document_undo()==1&&g_doc.canvas_w==96&&g_doc.canvas_h==96,"canvas size undo reallocates render buffers");check(document_redo()==1&&g_doc.canvas_w==128,"canvas size redo");
    document_select_shape(10,10,20,20,0,0);check(document_select_feather(2)==0,"feather selection");check(document_select_morph(1,1)==0&&document_select_morph(1,0)==0,"grow/shrink selection");document_select_none();
    int group=document_add_group();check(group==0,"create group");uint32_t group_id=g_doc.layers[g_doc.selected_layer].id;
    check(g_doc.layers[0].parent_id==group_id,"group stores stable child link");g_doc.layers[g_doc.selected_layer].visible=0;document_commit();render_all();check(g_doc.preview_pixels[48*g_doc.preview_stride+48]==0,"hidden group hides children");document_undo();
    check(project_save("0:/group.dihc","/group.dihc")==0&&project_load("0:/group.dihc","/group.dihc")==0,"native groups round trip");
    uint32_t source=new_image(3,3,{0,0xFFFF0000,0,0,0,0,0,0,0});check(document_open_image(source,"","")==0,"rotation fixture");g_doc.layers[0].angle=90;document_commit();render_all();check(g_doc.preview_pixels[1*g_doc.preview_stride+2]==0xFFFF0000,"per-layer rotation samples inverse transform");
    int effect=document_add_layer(EDITOR_LAYER_ADJUSTMENT);g_doc.layers[effect].effect_kind=6;document_commit();render_all();check(g_doc.preview_pixels[1*g_doc.preview_stride+2]==0xFF00FFFF,"invert adjustment");
    check(project_save("0:/effects.dihc","/effects.dihc")==0&&project_load("0:/effects.dihc","/effects.dihc")==0,"native preserves adjustments and angle");check(g_doc.layers[0].angle==90&&g_doc.layers[1].effect_kind==6,"native effect metadata");
    check(document_flatten_visible()==0&&g_doc.layer_count==1,"flatten visible");check(document_undo()==1&&g_doc.layer_count==2,"flatten undo restores editable layers");
    source=new_image(2,1,{0x00FF0000,0xFF0000FF});check(document_open_image(source,"","")==0,"resample fixture");render_all();g_doc.resample=1;
    uint32_t sample=document_sample_output(1,0,3,1);check((sample>>24)>=127&&(sample&0xFFFFFF)==0x0000FF,"bilinear resampling preserves alpha without red fringe");
    int redact=document_add_layer(EDITOR_LAYER_REDACT);g_doc.layers[redact].x0=0;g_doc.layers[redact].x1=1;g_doc.layers[redact].y0=g_doc.layers[redact].y1=0;g_doc.layers[redact].opacity=0;document_commit();render_all();check(g_doc.preview_pixels[0]==0xFF000000,"redaction remains opaque even with layer opacity zero");
}
static void test_typography()
{
    std::string font_path=host_path("0:/OS/System/Fonts/Web/Sans.ttf");std::filesystem::create_directories(std::filesystem::path(font_path).parent_path());
    std::filesystem::copy_file("OS/System/Fonts/Web/Sans.ttf",font_path,std::filesystem::copy_options::overwrite_existing);
    check(document_new(160,80,0)==0,"text canvas");int text=document_add_layer(EDITOR_LAYER_TEXT);g_doc.layers[text].font_size=24;g_doc.layers[text].color=0xFFFFFFFF;g_doc.layers[text].x0=2;g_doc.layers[text].y0=2;g_doc.layers[text].x1=150;editor_copy_text(g_doc.layers[text].text,EDITOR_TEXT_CAP,"Hello\nDihcasso");document_commit();render_all();
    unsigned visible=0;for(unsigned y=0;y<80;++y)for(unsigned x=0;x<160;++x)if(g_doc.preview_pixels[y*g_doc.preview_stride+x]>>24)++visible;
    check(visible>100,"bundled TrueType font rasterizes multiline text");
    check(project_save("0:/text.dihc","/text.dihc")==0&&project_load("0:/text.dihc","/text.dihc")==0,"text project round trip");check(g_doc.layers[text].font_size==24&&std::string(g_doc.layers[text].text)=="Hello\nDihcasso","native preserves editable multiline text and size");
}

static void test_group_duplicate()
{
    check(document_new(8,8,0xFFFF0000)==0,"group duplication fixture");check(document_add_mask()==0,"group child mask");
    check(document_add_group()==0&&document_add_group()==0,"nested group hierarchy");
    uint32_t root_id=g_doc.layers[2].id;
    g_doc.layers[2].locked=1;g_doc.selected_layer=0;check(document_paint(1,1,1,1,0,0,0,0)<0,"parent group lock prevents child pixel edits");g_doc.layers[2].locked=0;g_doc.selected_layer=2;
    check(document_duplicate_layer()==0&&g_doc.layer_count==6,"duplicate complete nested group");
    check(g_doc.selected_layer==5&&g_doc.layers[3].parent_id==g_doc.layers[4].id&&g_doc.layers[4].parent_id==g_doc.layers[5].id,"duplicate remaps nested parent IDs");
    check(g_doc.layers[0].image!=g_doc.layers[3].image&&g_doc.layers[0].mask!=g_doc.layers[3].mask,"group duplicate owns independent raster and mask");
    g_doc.selected_layer=3;g_doc.mask_edit=0;g_doc.brush_size=1;g_doc.foreground=0xFF0000FF;document_paint(2,2,2,2,0,0,0,0);document_commit();
    check(g_doc.layers[0].pixels[2*g_doc.layers[0].stride+2]==0xFFFF0000&&g_doc.layers[3].pixels[2*g_doc.layers[3].stride+2]==0xFF0000FF,"editing duplicate preserves original group");
    document_undo();document_undo();check(g_doc.layer_count==3&&g_doc.layers[2].id==root_id,"group duplicate undo restores original tree");document_redo();
    check(g_doc.layer_count==6&&project_save("0:/duplicated-group.dihc","/duplicated-group.dihc")==0&&project_load("0:/duplicated-group.dihc","/duplicated-group.dihc")==0,"duplicated groups round trip");
}

static void test_stroke_opacity()
{
    check(document_new(8,8,0)==0,"opacity fixture");g_doc.foreground=0xFFFF0000;g_doc.brush_size=1;g_doc.brush_opacity=128;
    document_paint(3,3,3,3,0,0,0,0);document_paint(3,3,3,3,0,0,0,0);
    check((g_doc.layers[0].pixels[3*g_doc.layers[0].stride+3]>>24)==128,"overlapping stamps share one stroke opacity");document_commit();
    document_paint(3,3,3,3,0,0,0,0);document_commit();uint32_t alpha=g_doc.layers[0].pixels[3*g_doc.layers[0].stride+3]>>24;
    check(alpha>=190&&alpha<=192,"separate strokes accumulate opacity");
    document_paint(3,3,3,3,1,0,0,0);document_paint(3,3,3,3,1,0,0,0);document_commit();
    check((g_doc.layers[0].pixels[3*g_doc.layers[0].stride+3]>>24)==alpha*127/255,"eraser coverage is stable within a stroke");
    document_undo();check((g_doc.layers[0].pixels[3*g_doc.layers[0].stride+3]>>24)==alpha,"eraser undo restores original coverage");
}

static void test_legacy_container()
{
    std::vector<uint8_t> data,doc,layer,png;
    auto u32=[](std::vector<uint8_t> &v,uint32_t n){for(unsigned i=0;i<4;++i)v.push_back((uint8_t)(n>>(i*8)));};
    auto chunk=[&](uint32_t type,const std::vector<uint8_t> &v){u32(data,type);u32(data,(uint32_t)v.size());data.insert(data.end(),v.begin(),v.end());};
    u32(data,0x474D4944);data.push_back(1);data.push_back(0);data.push_back(20);data.push_back(0);u32(data,0);u32(data,0);u32(data,0);
    uint32_t settings[12]={1,1,1,0,0,0,0,1,1,0,0,0};for(auto v:settings)u32(doc,v);u32(doc,0);assert(doc.size()==52);
    uint32_t properties[15]={EDITOR_LAYER_RASTER,1,1,0,0,0,0,0,0,0xFFFF0000,2,0,0,0,4};for(auto v:properties)u32(layer,v);
    layer.push_back(1);layer.push_back(0);layer.push_back(255);layer.push_back(0);layer.resize(160); // Original v1 text field is 96 bytes.
    u32(png,0);u32(png,0x474D4954);u32(png,1);u32(png,1);u32(png,0xFF336699);
    chunk(0x20434F44,doc);chunk(0x5259414C,layer);chunk(0x544E4F50,{});chunk(0x53474E50,png);
    for(unsigned i=0;i<4;++i)data[12+i]=(uint8_t)(data.size()>>(i*8));uint32_t crc=0xFFFFFFFF;
    for(uint8_t c:data){crc^=c;for(unsigned bit=0;bit<8;++bit)crc=crc&1?(crc>>1)^0xEDB88320:crc>>1;}crc=~crc;for(unsigned i=0;i<4;++i)data[16+i]=(uint8_t)(crc>>(i*8));
    uint32_t f=0,written=0;mock_file_open("0:/legacy.dimg",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f);mock_file_write(f,data.data(),(uint32_t)data.size(),&written);mock_file_close(f);
    check(project_load("0:/legacy.dimg","/legacy.dimg")==0,"legacy DIMG v1 layout imports without changed text field size");render_all();check(g_doc.preview_pixels[0]==0xFF336699,"legacy embedded raster imports");
    check(project_save("0:/legacy-upgraded.dihc","/legacy-upgraded.dihc")==0,"legacy document upgrades to native DIHC");
}
static void test_large_export_budget()
{
    document_reset();check(document_new(4096,4096,0xFF336699)==0,"4096-square image opens under production 256MB image budget");
    check(g_doc.scratch==0,"viewer does not allocate a full scratch image");
    check(run_export("0:/large.png")==0,"4096-square export fits production image budget");document_reset();
}

static void test_project_round_trip_and_corruption()
{
    const char *path = "0:/roundtrip.dimg";
    uint32_t source = new_image(2, 2, {
        0xFFFF0000u, 0xFF00FF00u,
        0xFF0000FFu, 0xFFFFFFFFu,
    });
    check(document_open_image(source, "0:/source.png", "/source.png") == 0, "open project image");
    int layer = document_add_layer(EDITOR_LAYER_RECT);
    g_doc.layers[layer].x0 = 0;
    g_doc.layers[layer].y0 = 0;
    g_doc.layers[layer].x1 = 1;
    g_doc.layers[layer].y1 = 1;
    g_doc.resize_w = 4u;
    g_doc.resize_h = 4u;
    document_commit();
    uint32_t saved_layers = g_doc.layer_count;
    check(project_save(path, "/roundtrip.dimg") == 0, "save dimg");
    check(document_add_layer(EDITOR_LAYER_ARROW) >= 0, "mutate after save");
    document_commit();
    check(project_load(path, "/roundtrip.dimg") == 0, "load dimg");
    check(g_doc.layer_count == saved_layers && g_doc.resize_w == 4u &&
              g_doc.resize_h == 4u && g_doc.dirty == 0u,
          "dimg round trip");

    check(document_add_layer(EDITOR_LAYER_ELLIPSE) >= 0, "prepare preserved document");
    document_commit();
    uint32_t preserved_layers = g_doc.layer_count;
    std::string translated = host_path(path);
    FILE *file = std::fopen(translated.c_str(), "rb+");
    check(file != nullptr, "open dimg for corruption");
    if (file)
    {
        std::fseek(file, -1, SEEK_END);
        int byte = std::fgetc(file);
        std::fseek(file, -1, SEEK_END);
        std::fputc(byte ^ 0x5Au, file);
        std::fclose(file);
    }
    check(project_load(path, "/roundtrip.dimg") != 0, "reject corrupt dimg");
    check(g_doc.layer_count == preserved_layers, "corrupt load preserves current document");
}
}

static void test_universal_selection_clips()
{
    const unsigned w=24,h=20;std::vector<uint32_t> background(w*h);
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)background[y*w+x]=0xFF000000|((x*37+y*53)%256)*0x010101;
    for(unsigned type: {EDITOR_LAYER_RASTER,EDITOR_LAYER_PEN,EDITOR_LAYER_ARROW,EDITOR_LAYER_RECT,EDITOR_LAYER_ELLIPSE,EDITOR_LAYER_TEXT,EDITOR_LAYER_BLUR,EDITOR_LAYER_PIXELATE,EDITOR_LAYER_REDACT,EDITOR_LAYER_ADJUSTMENT})
    {
        check(!document_open_image(new_image(w,h,background),"",""),"selection fixture");document_select_shape(5,4,18,15,1,0);
        auto selected=images[g_doc.selection-1].pixels;unsigned selection=g_doc.selection;
        int index=-1;
        if(type==EDITOR_LAYER_RASTER){check(!document_add_raster(new_image(w,h,std::vector<uint32_t>(w*h,0xFF00FF00)),0,0,1),"selection-clipped paste");index=g_doc.selected_layer;}
        else index=document_add_layer(type);
        editor_layer &l=g_doc.layers[index];l.x0=l.y0=0;l.x1=w-1;l.y1=h-1;l.opacity=255;l.stroke=5;l.color=l.fill_color=0xFFFF0000;l.filled=1;l.effect_strength=4;
        if(type==EDITOR_LAYER_PEN){l.point_start=0;l.point_count=2;g_doc.points[0]={0,10};g_doc.points[1]={23,10};g_doc.point_count=2;}
        if(type==EDITOR_LAYER_TEXT){l.font_size=12;editor_copy_text(l.text,sizeof(l.text),"MMMMMM");}
        if(type==EDITOR_LAYER_ADJUSTMENT)l.effect_kind=6;
        check(l.clip==selection,"visual layer captures the active selection");document_select_none();document_commit();render_all();
        unsigned changed=0;for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){uint32_t p=g_doc.preview_pixels[y*g_doc.preview_stride+x];if(!selected[y*w+x])check(p==background[y*w+x],"every edit preserves pixels outside the ellipse after deselect");else changed+=p!=background[y*w+x];}
        check(changed>0,"selected region receives the edit");uint32_t flat=0;check(!document_export_flattened(&flat),"clipped export");
        for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x)check(images[flat-1].pixels[y*w+x]==g_doc.preview_pixels[y*g_doc.preview_stride+x],"clip preview/export agreement");mock_img_destroy(flat);
    }
    check(!document_new(w,h,0xFF000000),"editable cut fixture");document_select_shape(5,4,18,15,1,0);
    int layer=document_add_layer(EDITOR_LAYER_RECT);g_doc.layers[layer].x1=w-1;g_doc.layers[layer].y1=h-1;g_doc.layers[layer].filled=1;g_doc.layers[layer].color=g_doc.layers[layer].fill_color=0xFFFF0000;document_commit();render_all();
    document_select_none();auto before=images[g_doc.preview-1].pixels;
    int32_t bx0=0,by0=0,bx1=0,by1=0;check(document_visible_bounds(&g_doc.layers[layer],&bx0,&by0,&bx1,&by1)&&bx0>=5&&bx1<=18&&by0>=4&&by1<=15,"object bounds fit the visible clipped portion");
    g_doc.layers[layer].x0+=2;g_doc.layers[layer].x1+=2;g_doc.layers[layer].y0+=1;g_doc.layers[layer].y1+=1;document_commit();render_all();
    for(unsigned y=1;y<h;++y)for(unsigned x=2;x<w;++x)check(g_doc.preview_pixels[y*g_doc.preview_stride+x]==before[(y-1)*w+x-2],"the cut result moves with its object, including every clipped edge");
    check(g_doc.layer_count==2,"moving creates no outside duplicate");check(document_undo()==1,"undo cut object move");render_all();check(images[g_doc.preview-1].pixels==before,"undo restores cut object position");
    document_select_shape(0,0,8,8,0,0);editor_edit_scope scope;check(!document_begin_scoped_edit(&scope)&&!scope.split&&g_doc.layer_count==2,"editing an existing object never splits an outside copy");
    g_doc.layers[layer].fill_color=0xFF0000FF;document_commit();render_all();check(g_doc.layers[layer].type==EDITOR_LAYER_RECT&&g_doc.layer_count==2,"cut shapes remain editable vectors");
    document_delete_selected();check(g_doc.layer_count==1,"delete removes the selected element without preserving an outside fragment");
    check(!document_new(w,h,0xFF000000),"shared clip fixture");document_select_shape(5,4,18,15,1,0);
    for(unsigned i=0;i<3;++i){int n=document_add_layer(EDITOR_LAYER_PEN);g_doc.layers[n].softness=70;g_doc.layers[n].point_count=2;g_doc.layers[n].point_start=g_doc.point_count;g_doc.points[g_doc.point_count++]={0,(int)(8+i)};g_doc.points[g_doc.point_count++]={23,(int)(8+i)};}
    unsigned clip=g_doc.layers[1].clip;document_select_invert();check(g_doc.selection!=clip&&g_doc.layers[1].clip==clip,"changing selection uses copy-on-write for captured clips");document_select_none();document_commit();render_all();before=images[g_doc.preview-1].pixels;
    check(!project_save("0:/shared-clips.dihc","shared-clips.dihc")&&!project_load("0:/shared-clips.dihc","shared-clips.dihc"),"clip assets and softness native round trip");render_all();
    check(images[g_doc.preview-1].pixels==before&&g_doc.layers[1].clip==g_doc.layers[2].clip&&g_doc.layers[1].softness==70,"native load preserves one shared immutable clip and softness");
    std::ifstream input(host_path("0:/shared-clips.dihc"),std::ios::binary);std::vector<uint8_t> valid((std::istreambuf_iterator<char>(input)),{});
    auto word=[](const std::vector<uint8_t>&v,size_t p){return (uint32_t)v[p]|(uint32_t)v[p+1]<<8|(uint32_t)v[p+2]<<16|(uint32_t)v[p+3]<<24;};
    auto corrupt=[&](std::vector<uint8_t> bytes,size_t offset,uint32_t value){for(unsigned i=0;i<4;++i)bytes[offset+i]=(uint8_t)(value>>(i*8));for(unsigned i=16;i<20;++i)bytes[i]=0;uint32_t crc=0xFFFFFFFF;for(uint8_t b:bytes){crc^=b;for(unsigned k=0;k<8;++k)crc=crc&1?(crc>>1)^0xEDB88320:crc>>1;}crc=~crc;for(unsigned i=0;i<4;++i)bytes[16+i]=(uint8_t)(crc>>(i*8));std::ofstream file(host_path("0:/bad-clip.dihc"),std::ios::binary);file.write((const char*)bytes.data(),bytes.size());file.close();unsigned old_count=g_doc.layer_count;check(project_load("0:/bad-clip.dihc","bad")<0&&g_doc.layer_count==old_count,"reject corrupt required clip features without replacing document");};
    check(word(valid,8)==15,"clipped projects declare required feature flag");corrupt(valid,8,16);
    for(size_t p=20;p+8<valid.size();p+=8+word(valid,p+4))
    {if(word(valid,p)==0x52545845u){corrupt(valid,p+12,129);break;}}
}

static void test_image_resize_and_fun_filters()
{
    check(!document_new(32,24,0xFF806040),"resize fixture");int rect=document_add_layer(EDITOR_LAYER_RECT);g_doc.layers[rect].x0=4;g_doc.layers[rect].y0=3;g_doc.layers[rect].x1=11;g_doc.layers[rect].y1=8;g_doc.layers[rect].filled=1;g_doc.layers[rect].fill_color=0xFF00FF00;document_commit();render_all();
    unsigned count=g_doc.layer_count,history=g_doc.history_pos;check(!document_resize_image(64,48),"resize editable image");render_all();check(g_doc.canvas_w==64&&g_doc.canvas_h==48&&g_doc.layer_count==count&&g_doc.layers[rect].x0==8&&g_doc.layers[rect].x1==23&&g_doc.history_pos==history+1,"image resize scales layers in one undo operation");
    check(document_undo()==1&&g_doc.canvas_w==32&&g_doc.layers[rect].x0==4,"undo restores original editable image size");check(document_redo()==1&&g_doc.canvas_w==64,"redo restores scaled image");
    check(!document_resize_image(13,17)&&g_doc.canvas_w==13&&g_doc.canvas_h==17,"arbitrary image dimensions");
    check(document_resize_image(0,17)<0&&g_doc.canvas_w==13,"invalid image resize leaves document intact");
    check(!document_resize_image(1,1)&&g_doc.layers[rect].x1>=g_doc.layers[rect].x0&&g_doc.layers[rect].y1>=g_doc.layers[rect].y0,"tiny image resize keeps small element bounds valid");check(document_undo()==1&&g_doc.canvas_w==13,"undo tiny image resize");
    document_select_shape(2,2,10,14,1,0);int filter=document_add_layer(EDITOR_LAYER_ADJUSTMENT);g_doc.layers[filter].effect_kind=9;g_doc.layers[filter].parameters[0]=100;document_select_none();document_commit();render_all();auto original=images[g_doc.preview-1].pixels;
    check(!project_save("0:/fun-filters.dihc","fun")&&!project_load("0:/fun-filters.dihc","fun"),"new filter native round trip");render_all();check(g_doc.layers[filter].effect_kind==9&&images[g_doc.preview-1].pixels==original,"sepia remains editable and preserves output after load");
    editor_layer effect={};effect.effect_kind=10;effect.parameters[0]=2;check(document_adjust_pixel(&effect,0xFF808080,0,0)==0xFFFFFFFF,"posterize two-level quantization");effect.effect_kind=11;effect.parameters[0]=128;check(document_adjust_pixel(&effect,0xFF101010,0,0)==0xFF000000,"threshold dark values");effect.effect_kind=12;check(document_adjust_pixel(&effect,0xFFFF0000,0,0)==0xFF000000,"solarize channels over threshold");effect.effect_kind=14;effect.parameters[0]=100;check((document_adjust_pixel(&effect,0xFFFFFFFF,0,0)&255)<(document_adjust_pixel(&effect,0xFFFFFFFF,6,8)&255),"vignette darkens edges more than centre");
}

static void test_dirty_render_agreement()
{
    const unsigned w=512,h=384;std::vector<uint32_t> source(w*h);for(unsigned i=0;i<w*h;++i)source[i]=0xC0000000|((i*3767)&0xFFFFFF);
    check(!document_open_image(new_image(w,h,source),"",""),"dirty rendering fixture");
    document_select_shape(40,30,110,115,1,0);int rect=document_add_layer(EDITOR_LAYER_RECT);auto &r=g_doc.layers[rect];r.x0=50;r.y0=40;r.x1=95;r.y1=100;r.filled=1;r.fill_color=0x8080FF20;r.opacity=170;document_select_none();document_commit();render_all();
    for(unsigned mode=0;mode<EDITOR_BLEND_COUNT;++mode)
    {
        r.blend_mode=mode;r.x0+=2;r.x1+=2;uint64_t before=g_doc.render_pixels;document_request_render_rect(35,25,100,110);render_all();uint64_t dirty=g_doc.render_pixels-before;auto partial=images[g_doc.preview-1].pixels;
        before=g_doc.render_pixels;document_request_render();render_all();uint64_t full=g_doc.render_pixels-before;
        check(images[g_doc.preview-1].pixels==partial,"dirty render matches full render for masked translucent shapes and every blend mode");check(dirty*10<full,"small shape render visits less than a tenth of full-image pixels");
    }
    int pen=document_add_layer(EDITOR_LAYER_PEN);auto &p=g_doc.layers[pen];p.point_start=0;p.point_count=2;p.stroke=12;p.softness=60;p.opacity=100;p.x0=20;p.y0=200;p.x1=25;p.y1=201;g_doc.points[0]={20,200};g_doc.points[1]={25,201};g_doc.point_count=2;document_request_render();render_all();
    uint64_t total_dirty=0,total_full=0;
    for(unsigned i=0;i<20;++i)
    {
        editor_point last=g_doc.points[g_doc.point_count-1],next={last.x+4,last.y+(int)(i%3)-1};g_doc.points[g_doc.point_count++]=next;++p.point_count;p.x1=next.x;p.y1=next.y;
        int32_t y=last.y<next.y?last.y:next.y;uint64_t before=g_doc.render_pixels;document_request_render_rect(last.x-15,y-15,35,33);render_all();total_dirty+=g_doc.render_pixels-before;auto partial=images[g_doc.preview-1].pixels;
        before=g_doc.render_pixels;document_request_render();render_all();total_full+=g_doc.render_pixels-before;check(images[g_doc.preview-1].pixels==partial,"incremental soft translucent pen stroke matches full composition exactly");
    }
    check(total_dirty*20<total_full,"pen updates visit less than a twentieth of the full-image pixels");
    auto completed=images[g_doc.preview-1].pixels;document_commit(1);check(!g_doc.render_pending,"finished pen gesture commits without another full render");document_request_render();render_all();check(images[g_doc.preview-1].pixels==completed,"anchoring an editable completed pen preserves the already rendered pixels");
    std::printf("PASS: pen damage rendering visited %llu pixels vs %llu for full renders (%llux less); exact pixel agreement\n",(unsigned long long)total_dirty,(unsigned long long)total_full,(unsigned long long)(total_full/total_dirty));
    g_doc.selected_layer=0;g_doc.mask_edit=0;g_doc.brush_size=12;g_doc.brush_opacity=100;g_doc.brush_hardness=60;g_doc.brush_spacing=20;
    check(!document_paint(200,150,204,153,0,0,0,0),"dirty brush fixture");document_render_step(1);unsigned active_row=g_doc.render_row;
    for(int i=0;i<12;++i)check(!document_paint(204+i*3,153,207+i*3,153+i%4,i%3==0,0,0,0),"queued brush/eraser stroke");
    check(g_doc.render_row==active_row&&g_doc.queued_damage,"brush input queues damage without resetting active progress");render_all();auto brush_partial=images[g_doc.preview-1].pixels;
    document_request_render();render_all();check(images[g_doc.preview-1].pixels==brush_partial,"coalesced translucent brush and eraser damage matches full composition");document_commit(1);
    auto &paint_layer=g_doc.layers[0];paint_layer.x1=1023;paint_layer.y1=767;paint_layer.angle=15;document_request_render();render_all();g_doc.brush_size=1;
    check(!document_paint(250,200,255,205,0,0,0,0),"paint scaled rotated raster");render_all();auto transformed_paint=images[g_doc.preview-1].pixels;document_request_render();render_all();check(images[g_doc.preview-1].pixels==transformed_paint,"brush damage includes full transformed source-texel footprint");
    paint_layer.x1=w-1;paint_layer.y1=h-1;paint_layer.angle=0;document_commit();render_all();
    int blur=document_add_layer(EDITOR_LAYER_BLUR);g_doc.layers[blur].x1=100;g_doc.layers[blur].y1=100;document_commit();render_all();document_request_render_rect(20,20,10,10);check(g_doc.dirty_x0==0&&g_doc.dirty_x1>=104&&g_doc.dirty_x1<(int)w-1,"blur dependencies expand to the filter and input halo, not the entire image");render_all();auto blurred=images[g_doc.preview-1].pixels;document_request_render();render_all();check(images[g_doc.preview-1].pixels==blurred,"partial blur dependencies agree with full-image rendering");
    int pix=document_add_layer(EDITOR_LAYER_PIXELATE);g_doc.layers[pix].x0=80;g_doc.layers[pix].y0=80;g_doc.layers[pix].x1=140;g_doc.layers[pix].y1=130;document_commit();render_all();
    for(int i=0;i<4;++i){r.x0+=3;r.x1+=3;document_request_render_rect(35,25,110,110);render_all();auto filtered=images[g_doc.preview-1].pixels;document_request_render();render_all();check(images[g_doc.preview-1].pixels==filtered,"overlapping blur and pixelate dependencies preserve exact partial/full agreement");}
}

static void test_gradient_layers_and_locks()
{
    check(!document_new(24,20,0xFF203040),"gradient layer fixture");auto original=images[g_doc.layers[0].image-1].pixels;
    g_doc.layers[0].locked=1;render_all();check(document_hit_test(10,10)==-1,"locked raster cannot be selected on canvas");
    g_doc.foreground=0xFFFF0000;g_doc.background=0xFF0000FF;document_select_shape(4,3,19,16,1,0);auto selection=images[g_doc.selection-1].pixels;
    unsigned history=g_doc.history_pos;check(!document_gradient(8,8,16,8,1),"gradient creates a layer even above a locked raster");render_all();
    check(g_doc.layer_count==2&&g_doc.selected_layer==1&&g_doc.history_pos==history+1&&g_doc.layers[1].type==EDITOR_LAYER_RASTER,"gradient is one new raster layer and one undo step");
    check(images[g_doc.layers[0].image-1].pixels==original,"gradient leaves the old raster unchanged");
    auto &gradient=images[g_doc.layers[1].image-1].pixels;for(unsigned i=0;i<24*20;++i)if(!selection[i])check(!(gradient[i]>>24),"gradient selection is baked into alpha without hidden outside pixels");
    check(gradient[8*24+8]==0xFFFF0000&&gradient[8*24+16]==0xFF0000FF&&gradient[12*24+8]==gradient[8*24+12],"radial gradient runs from foreground centre to background radius");
    check(document_hit_test(8,8)==1,"new unlocked gradient can be selected");check(document_undo()==1&&g_doc.layer_count==1,"undo removes only the gradient");check(document_redo()==1&&g_doc.layer_count==2,"redo restores the gradient layer");
    document_select_none();g_doc.layers[1].locked=1;render_all();check(document_hit_test(8,8)==-1,"locked gradient also ignores canvas clicks");
    g_doc.layers[1].locked=0;int group=document_add_group();g_doc.layers[1].parent_id=g_doc.layers[group].id;g_doc.layers[group].locked=1;document_commit();render_all();check(document_hit_test(8,8)==-1,"group lock prevents canvas selection of child layers");
    unsigned count=g_doc.layer_count;check(!document_gradient(5,5,5,5,0)&&g_doc.layer_count==count,"zero length gradient creates no empty layer");
}

static void test_movable_filter_regions()
{
    const unsigned w=24,h=20;std::vector<uint32_t> source(w*h);
    for(unsigned i=0;i<w*h;++i)source[i]=0xFF000000|((i*17)&0xFFFFFF);
    check(!document_open_image(new_image(w,h,source),"",""),"filter region fixture");
    int index=document_add_layer(EDITOR_LAYER_ADJUSTMENT);editor_layer &filter=g_doc.layers[index];filter.effect_kind=6;filter.x0=5;filter.y0=4;filter.x1=18;filter.y1=15;document_commit();render_all();
    check(document_hit_test(10,10)==index&&document_hit_test(2,2)==0,"filter region receives clicks instead of underlying image");
    filter.x0+=2;filter.x1+=2;filter.y0+=1;filter.y1+=1;document_commit();render_all();
    for(unsigned y=0;y<h;++y)for(unsigned x=0;x<w;++x){bool inside=x>=7&&x<=20&&y>=5&&y<=16;check(g_doc.preview_pixels[y*g_doc.preview_stride+x]==(inside?source[y*w+x]^0xFFFFFF:source[y*w+x]),"moving filter restores old area and filters new area");}
    check(document_undo()==1,"undo filter move");render_all();check(g_doc.layers[index].x0==5&&document_hit_test(6,6)==index,"undo restores filter placement and hit testing");check(document_redo()==1,"redo filter move");
    g_doc.layers[index].x1=22;g_doc.layers[index].y1=18;document_commit();render_all();auto preview=images[g_doc.preview-1].pixels;
    uint32_t flat=0;check(!document_export_flattened(&flat)&&images[flat-1].pixels==preview,"moved and resized filter preview matches export");mock_img_destroy(flat);
    check(!project_save("0:/filter-region.dihc","filter-region")&&!project_load("0:/filter-region.dihc","filter-region"),"filter region native round trip");render_all();check(g_doc.layers[index].x0==7&&g_doc.layers[index].x1==22&&images[g_doc.preview-1].pixels==preview,"native load preserves resized filter region and appearance");
}

static void test_experimental_filter_values()
{
    check(!document_new(24,20,0xFF805020),"experimental filter fixture");
    int index=document_add_layer(EDITOR_LAYER_ADJUSTMENT);editor_layer &l=g_doc.layers[index];
    for(unsigned kind=1;kind<=15;++kind)for(int32_t value:{(-2147483647-1),-10000,10000,2147483647})
    {
        l.effect_kind=kind;for(unsigned k=0;k<8;++k)l.parameters[k]=value;
        if(kind==4)l.parameters[1]=value==2147483647?(-2147483647-1):2147483647;
        document_request_render();render_all();check(!g_doc.render_error,"full signed parameter range renders safely");
    }
    l.effect_kind=0;l.brightness=2147483647;l.contrast=(-2147483647-1);l.saturation=2147483647;document_request_render();render_all();check(!g_doc.render_error,"unbounded basic adjustments render safely");
    l.effect_kind=5;l.parameters[0]=(-2147483647-1);l.parameters[1]=2147483647;document_commit();
    check(!project_save("0:/experimental.dihc","experimental")&&!project_load("0:/experimental.dihc","experimental"),"experimental values survive native save/load");
    check(g_doc.layers[index].parameters[0]==(-2147483647-1)&&g_doc.layers[index].parameters[1]==2147483647,"native parameters keep their exact signed values");
    index=document_add_layer(EDITOR_LAYER_BLUR);g_doc.layers[index].x1=23;g_doc.layers[index].y1=19;g_doc.layers[index].effect_strength=2147483647;document_commit();render_all();check(!g_doc.render_error,"large blur radius is bounded by image extent during computation");
}

static void test_buffered_project_loading()
{
    check(!document_new(96,96,0),"buffered project fixture");
    std::vector<uint32_t> expected(96*96);
    for(unsigned i=0;i<expected.size();++i)expected[i]=0xff000000u|((i*2654435761u)&0xffffffu);
    for(unsigned y=0;y<96;++y)for(unsigned x=0;x<96;++x)
        g_doc.layers[0].pixels[y*g_doc.layers[0].stride+x]=expected[y*96+x];
    check(!project_save("0:/buffered.dihc","buffered"),"save cross-buffer noisy tiles");
    project_read_calls=project_seek_calls=project_checkpoints=0;
    check(!project_load("0:/buffered.dihc","buffered"),"buffered load");
    check(project_read_calls<64 && project_seek_calls==0,"RLE reads are block-sized and chunk seeks stay in memory");
    check(project_checkpoints>0,"project loading cooperates with desktop scheduling");
    check(images[g_doc.layers[0].image-1].pixels==expected,"buffer boundaries preserve all noisy pixels");
    project_short_read_limit=7;
    check(!project_load("0:/buffered.dihc","buffered"),"buffered reader handles short storage reads");
    project_short_read_limit=0;
    check(images[g_doc.layers[0].image-1].pixels==expected,"short reads preserve pixels");
    uint32_t active=g_doc.layers[0].image;
    project_fail_read_after=3;
    check(project_load("0:/buffered.dihc","buffered")<0,"injected buffered I/O failure");
    project_fail_read_after=-1;
    check(g_doc.layers[0].image==active && images[active-1].pixels==expected,"failed read preserves active document");
}
static uint64_t render_test_ms;
static uint32_t reference_normal_blend(uint32_t dst,uint32_t src,uint8_t opacity)
{
    uint32_t sa=(src>>24)*opacity/255,da=dst>>24,a=sa+(da*(255-sa)+127)/255;
    if(!a)return 0;uint32_t out=a<<24;
    for(uint32_t shift=0;shift<=16;shift+=8)
    {uint32_t s=(src>>shift)&255,d=(dst>>shift)&255;out|=((s*sa+(d*da*(255-sa)+127)/255+a/2)/a)<<shift;}
    return out;
}
static void test_blend_fast_paths()
{
    for(unsigned alpha=0;alpha<256;++alpha)for(unsigned opacity=0;opacity<256;++opacity)
        for(unsigned dest_alpha:{0u,127u,255u})
        {uint32_t src=(alpha<<24)|((alpha*71993+opacity*3767)&0xFFFFFF),dst=(dest_alpha<<24)|((opacity*1337+alpha*997)&0xFFFFFF);check(editor_blend(dst,src,(uint8_t)opacity,0)==reference_normal_blend(dst,src,(uint8_t)opacity),"optimized normal blend preserves reference rounding for every alpha/opacity");}
    std::puts("PASS: 196608 independent alpha/opacity blend comparisons match exactly");
}
static void test_history_live_copy()
{
    check(!document_new(32,32,0xFF203040),"history copy fixture");int shape=document_add_layer(EDITOR_LAYER_RECT);g_doc.layers[shape].x1=4;document_commit(1);
    std::vector<int> expected={-1,4};uint64_t rollover_copies=0;
    for(unsigned i=0;i<EDITOR_MAX_HISTORY+8;++i)
    {
        if(i==EDITOR_MAX_HISTORY-5){g_doc.selected_layer=0;g_doc.brush_size=1;g_doc.foreground=0xFFFF0000;check(!document_paint(20,20,20,20,0,0,0,0),"pixel edit survives history compaction");g_doc.selected_layer=shape;}
        g_doc.layers[shape].x1=5+i;uint64_t before=g_doc.history_layer_copies;document_commit(1);rollover_copies=g_doc.history_layer_copies-before;
        expected.push_back(5+i);if(expected.size()>EDITOR_MAX_HISTORY)expected.erase(expected.begin());
    }
    check(rollover_copies==2*EDITOR_MAX_HISTORY,"full history copies live layer records rather than capacity");
    for(unsigned pos=EDITOR_MAX_HISTORY-1;pos>0;--pos){check(document_undo()==1,"history rollover undo");check(g_doc.layers[shape].x1==expected[pos-1],"history rollover restores layer metadata");}
    check(g_doc.layers[0].pixels[20*g_doc.layers[0].stride+20]==0xFF203040,"undo across compacted pixel patch restores original");
    for(unsigned pos=1;pos<EDITOR_MAX_HISTORY;++pos){check(document_redo()==1,"history rollover redo");check(g_doc.layers[shape].x1==expected[pos],"history rollover redoes metadata");}
    check(g_doc.layers[0].pixels[20*g_doc.layers[0].stride+20]==0xFFFF0000,"redo retains compacted pixel patch ownership");
    std::printf("PASS: full history rollover copied %llu live layer records vs %u capacity records, with complete undo/redo and pixel patch ownership\n",(unsigned long long)rollover_copies,EDITOR_MAX_HISTORY*EDITOR_MAX_LAYERS);
}
static void test_render_time_slices()
{
    check(!document_new(64,96,0xFF203040),"render slice fixture");
    int shape=document_add_layer(EDITOR_LAYER_RECT);auto &l=g_doc.layers[shape];l.x1=63;l.y1=95;l.filled=1;l.fill_color=0x8040FF20;document_commit();render_all();auto expected=images[g_doc.preview-1].pixels;
    const sacx_api *original=g_api;sacx_api timed=*original;timed.time_monotonic_ms=[]()->uint64_t{return render_test_ms++;};g_api=&timed;
    document_request_render();document_render_step(4096);check(g_doc.render_pending&&g_doc.render_layer==0&&g_doc.render_row<=8,"elapsed-time budget stops a large requested render slice");render_all();
    check(images[g_doc.preview-1].pixels==expected,"time slices preserve exact composition");
    document_request_render();while(g_doc.render_layer!=(uint32_t)shape+1)document_render_step(1);
    uint32_t first=g_doc.render_row;document_render_step(1);check(g_doc.render_row==first+1&&g_doc.render_pending,"one vector budget unit renders one strip rather than a whole shape");render_all();check(images[g_doc.preview-1].pixels==expected,"vector strips preserve translucent edge blending exactly");
    g_api=original;std::puts("PASS: elapsed-time render budget and resumable vector strips preserve exact pixels");
}
int main()
{
    static sacx_api api = make_api();
    g_api = &api;
    document_reset();
    test_blending_and_order();
    test_transforms_and_undo();
    test_effects_and_crop();
    test_highlighter_defaults_and_async_export();
    test_worker_fallback();
    test_native_and_pixel_history();
    test_animation();
    test_failure_safety_and_owner();
    test_advanced_documents();
    test_typography();
    test_universal_selection_clips();
    test_experimental_filter_values();
    test_movable_filter_regions();
    test_gradient_layers_and_locks();
    test_dirty_render_agreement();
    test_image_resize_and_fun_filters();
    test_project_round_trip_and_corruption();
    test_group_duplicate();
    test_stroke_opacity();
    test_legacy_container();
    test_buffered_project_loading();
    test_render_time_slices();
    test_blend_fast_paths();test_history_live_copy();
    test_large_export_budget();
    document_reset();
    std::filesystem::remove_all(test_root);
    if (failures)
    {
        std::fprintf(stderr, "%d image editor test(s) failed\n", failures);
        return 1;
    }
    std::puts("image editor tests passed");
    return 0;
}
