#include <stddef.h>
#include "kwrappers/kgfx.h"
#include "kwrappers/ktext.h"
#include "memory/pmem.h" // for pmem_alloc_pages
#include "asm/asm.h"
#include "system/kwork.h"
#include "system/smp.h"
#include "system/dihos_time.h"

#if defined(DIHOS_ARCH_AARCH64) || defined(KERNEL_ARCH_AA64) || defined(__aarch64__) || defined(__arm64__) || defined(_M_ARM64)
#include <arm_neon.h>
#define KGFX_USE_AA64_NEON 1
#else
#define KGFX_USE_AA64_NEON 0
#endif

static kfb FB;
static gpu_render_rect g_cpu_damage[24];
static uint32_t g_cpu_damage_count;
static void cpu_damage_add(gpu_render_rect r)
{
    if (!r.width || !r.height) return;
    for (uint32_t i=0;i<g_cpu_damage_count;++i) {
        gpu_render_rect *p=&g_cpu_damage[i];
        if (p->x<=r.x && p->y<=r.y && p->x+p->width>=r.x+r.width && p->y+p->height>=r.y+r.height) return;
        if (p->x==r.x && p->width==r.width && p->y+p->height==r.y) { p->height+=r.height; return; }
    }
    if (g_cpu_damage_count==24) { g_cpu_damage[0]=(gpu_render_rect){0,0,FB.width,FB.height}; g_cpu_damage_count=1; }
    else g_cpu_damage[g_cpu_damage_count++]=r;
}
uint32_t kgfx_cpu_present_damage(gpu_render_rect *out,uint32_t capacity)
{
    uint32_t count=g_cpu_damage_count<capacity ? g_cpu_damage_count:capacity;
    if (!out) return 0;
    for (uint32_t i=0;i<count;++i) out[i]=g_cpu_damage[i];
    /* Damage belongs to the display consumer, not to one renderer invocation.
     * Input/busy handlers can render more than once before Hyper-V polls. */
    for (uint32_t i=count;i<g_cpu_damage_count;++i)g_cpu_damage[i-count]=g_cpu_damage[i];
    g_cpu_damage_count-=count;
    return count;
}
static uint8_t g_coherent_cpu_present;
void kgfx_set_coherent_cpu_present(uint8_t enabled) { g_coherent_cpu_present = enabled != 0; }

static uint32_t sR = 16, sG = 8, sB = 0; // defaults
static uint32_t mR = 0x00FF0000, mG = 0x0000FF00, mB = 0x000000FF;

static inline uint32_t ctz32(uint32_t x)
{
    uint32_t n = 0;
    if (!x)
        return 0;
    while (!(x & 1u))
    {
        x >>= 1;
        ++n;
    }
    return n;
}

int kgfx_init(const boot_info *bi)
{
    FB.base = (volatile uint8_t *)(uintptr_t)bi->fb.fb_base;
    FB.width = bi->fb.width;
    FB.height = bi->fb.height;
    FB.pitch = bi->fb.pitch;
    FB.fmt = bi->fb.pixel_format;
    FB.rmask = bi->fb.rmask;
    FB.gmask = bi->fb.gmask;
    FB.bmask = bi->fb.bmask;
    // derive shifts/masks from framebuffer info (fallback to 8-bit channels)
    mR = FB.rmask ? FB.rmask : 0x00FF0000;
    mG = FB.gmask ? FB.gmask : 0x0000FF00;
    mB = FB.bmask ? FB.bmask : 0x000000FF;
    sR = ctz32(mR);
    sG = ctz32(mG);
    sB = ctz32(mB);
    return FB.base ? 0 : -1;
}

static uint32_t kstrlen(const char *s)
{
    uint32_t n = 0;
    if (!s)
        return 0;
    while (s[n])
        ++n;
    return n;
}
static void kmemcpy64(void *dst, const void *src, uint32_t n)
{
    uint8_t *d8 = (uint8_t *)dst;
    const uint8_t *s8 = (const uint8_t *)src;

#if KGFX_USE_AA64_NEON
    while (n >= 64u)
    {
        uint8x16_t v0 = vld1q_u8(s8);
        uint8x16_t v1 = vld1q_u8(s8 + 16u);
        uint8x16_t v2 = vld1q_u8(s8 + 32u);
        uint8x16_t v3 = vld1q_u8(s8 + 48u);
        vst1q_u8(d8, v0);
        vst1q_u8(d8 + 16u, v1);
        vst1q_u8(d8 + 32u, v2);
        vst1q_u8(d8 + 48u, v3);
        s8 += 64u;
        d8 += 64u;
        n -= 64u;
    }

    while (n >= 16u)
    {
        uint8x16_t v = vld1q_u8(s8);
        vst1q_u8(d8, v);
        s8 += 16u;
        d8 += 16u;
        n -= 16u;
    }
#endif

    while (n >= 8u)
    {
        *(uint64_t *)d8 = *(const uint64_t *)s8;
        s8 += 8u;
        d8 += 8u;
        n -= 8u;
    }

    while (n)
    {
        *d8++ = *s8++;
        --n;
    }
}

static inline void kgfx_store_u32_repeat(uint32_t *dst, uint32_t value, uint32_t count)
{
#if KGFX_USE_AA64_NEON
    uint32x4_t v = vdupq_n_u32(value);

    while (count >= 16u)
    {
        vst1q_u32(dst, v);
        vst1q_u32(dst + 4u, v);
        vst1q_u32(dst + 8u, v);
        vst1q_u32(dst + 12u, v);
        dst += 16u;
        count -= 16u;
    }

    while (count >= 4u)
    {
        vst1q_u32(dst, v);
        dst += 4u;
        count -= 4u;
    }
#endif

    while (count)
    {
        *dst++ = value;
        --count;
    }
}

char *kgfx_pmem_strdup(const char *s)
{
    if (!s)
        return 0;
    uint32_t n = kstrlen(s);
    uint64_t bytes = (uint64_t)n + 1;
    uint64_t pages = (bytes + 4095) >> 12;
    char *p = (char *)pmem_alloc_pages(pages);
    if (!p)
        return 0;
    kmemcpy64(p, s, n);
    p[n] = '\0';
    return p;
}

static inline void kgfx_flush_range_raw(uintptr_t start, uintptr_t end)
{
    if (end > start)
        asm_dma_clean_range_raw((const void *)start, (uint64_t)(end - start));
}

static inline void kgfx_flush_commit(void)
{
    asm_mmio_barrier();
}

static inline void kgfx_flush_range(uintptr_t start, uintptr_t end)
{
    kgfx_flush_range_raw(start, end);
    kgfx_flush_commit();
}

void kgfx_flush(void)
{
    if (!FB.base)
        return;
    uintptr_t s = (uintptr_t)FB.base;
    uintptr_t e = s + (uintptr_t)FB.pitch * FB.height;
    kgfx_flush_range(s, e);
}

static uint32_t kgfx_pack(kcolor c)
{
    if (FB.fmt == 0)
        return (uint32_t)c.r | ((uint32_t)c.g << 8) | ((uint32_t)c.b << 16);
    if (FB.fmt == 1)
        return (uint32_t)c.b | ((uint32_t)c.g << 8) | ((uint32_t)c.r << 16);
    return ((uint32_t)c.r << sR) | ((uint32_t)c.g << sG) | ((uint32_t)c.b << sB);
}

void kgfx_rect(uint32_t x, uint32_t y, uint32_t w, uint32_t h, kcolor c)
{
    if (!FB.base || x >= FB.width || y >= FB.height)
        return;
    if (x + w > FB.width)
        w = FB.width - x;
    if (y + h > FB.height)
        h = FB.height - y;
    uint32_t px = kgfx_pack(c);
    for (uint32_t yy = 0; yy < h; ++yy)
    {
        volatile uint32_t *row = (volatile uint32_t *)(FB.base + (y + yy) * FB.pitch + x * 4);
        for (uint32_t xx = 0; xx < w; ++xx)
            row[xx] = px;
    }
}

void kgfx_fill(kcolor c) { kgfx_rect(0, 0, FB.width, FB.height, c); }
const kfb *kgfx_info(void) { return &FB; }

/* =================== scene + backbuffer =================== */

#ifndef KGFX_MAX_OBJS
// Shared by the desktop, native windows, and every SACX application's widgets.
// A single creative workspace uses several hundred objects, including hidden
// controls; keep bounded room for it alongside Explorer and browser windows.
#define KGFX_MAX_OBJS 4096
#endif

#ifndef KGFX_DIRTY_TILE_SIZE
#define KGFX_DIRTY_TILE_SIZE 64
#endif

#ifndef KGFX_IMAGE_CACHE_MAX_BYTES
#define KGFX_IMAGE_CACHE_MAX_BYTES (64ull * 1024ull * 1024ull)
#endif

#ifndef KGFX_OCCLUSION_MAX_RECTS
#define KGFX_OCCLUSION_MAX_RECTS 48u
#endif

#ifndef KGFX_ENABLE_PERF_COUNTERS
#define KGFX_ENABLE_PERF_COUNTERS 1
#endif

#ifndef KGFX_PARALLEL_MIN_PIXELS
#define KGFX_PARALLEL_MIN_PIXELS (320u * 240u)
#endif

#ifndef KGFX_PARALLEL_MAX_JOBS
#define KGFX_PARALLEL_MAX_JOBS 8u
#endif

/* kwork currently has no blocking completion event or safe cancellation for
 * a job whose context lives on the caller's stack. Never make presentation
 * progress depend on it until that contract exists. The implementation stays
 * here for controlled re-enablement after the work queue is hardened. */
#ifndef KGFX_PARALLEL_BLIT
#define KGFX_PARALLEL_BLIT 0
#endif

#define KGFX_DIRTY_TILE_MAX_COLS 64u
#define KGFX_DIRTY_TILE_MAX_ROWS 64u
#define KGFX_DIRTY_TILE_MAX_COUNT (KGFX_DIRTY_TILE_MAX_COLS * KGFX_DIRTY_TILE_MAX_ROWS)

typedef struct __attribute__((aligned(64)))
{
    uint64_t objects_visited;
    uint64_t objects_drawn;
    uint64_t objects_occluded;
    uint64_t dirty_tiles;
    uint64_t full_redraws;
    uint64_t scaled_cache_hits;
    uint64_t scaled_cache_misses;
    uint64_t scaled_cache_pixels;
    uint64_t present_bytes;
    uint64_t flush_bytes;
} kgfx_perf_counters;
static kgfx_render_metrics g_metrics;

#if KGFX_ENABLE_PERF_COUNTERS
static volatile kgfx_perf_counters g_perf;
#define KGFX_PERF_INC(field, value) (g_perf.field += (uint64_t)(value))
#else
#define KGFX_PERF_INC(field, value) ((void)0)
#endif

/* object pool */
static kgfx_obj g_objs[KGFX_MAX_OBJS];
static uint16_t g_obj_count = 0;
static uint8_t g_obj_used[KGFX_MAX_OBJS];
static uint16_t g_obj_generation[KGFX_MAX_OBJS];

typedef struct __attribute__((aligned(64)))
{
    int32_t x0, y0, x1, y1;
    uint8_t enabled;
} kgfx_clip_rect;

typedef struct
{
    uint16_t cols;
    uint16_t rows;
    uint16_t count;
    uint8_t valid;
    uint8_t force_full;
    uint8_t bits[KGFX_DIRTY_TILE_MAX_COUNT];
} kgfx_dirty_tiles;

typedef struct
{
    int32_t origin_x;
    int32_t origin_y;
    int32_t z;
    int32_t root_z;
    uint16_t root_idx;
    kgfx_clip_rect clip;
    uint8_t ready;
    uint8_t visiting;
} kgfx_resolved_obj;

typedef struct
{
    uint16_t idx;
    int32_t z;
} kgfx_render_entry;

/* backbuffer (you already have these) */
static uint8_t *BB_ptr = NULL;
static gpu_render_surface_handle g_gpu_backbuffer_surfaces[2];
static gpu_render_target g_gpu_backbuffer_targets[2];
static uint8_t g_gpu_backbuffer_index;
static uint8_t g_gpu_present_enabled;
static uint8_t g_gpu_frame_dirty;
static gpu_render_rect g_gpu_frame_damage;
static uint8_t g_gpu_base_dirty;
static gpu_render_rect g_gpu_base_damage;
static uint64_t g_rendered_frame_count;
static uint64_t g_last_render_us;
static uint32_t BB_stride = 0;
static uint64_t BB_bytes = 0;
static kgfx_clip_rect g_bb_clip = {0, 0, 0, 0, 0};
static uint8_t g_gpu_ui_capture;
static uint8_t g_layer_alpha; /* Retained premultiplied RGBA */
static uint8_t g_layer_clear;
static uint8_t g_gpu_backdrop;
void kgfx_gpu_backdrop_enable(uint8_t enabled){g_gpu_backdrop=enabled;}
static uint8_t g_gpu_ui_capture_failed;
static uint16_t g_gpu_ui_object;
static void kgfx_gpu_capture_rect(int32_t x,int32_t y,uint32_t w,uint32_t h,kcolor c,uint8_t a);
static void kgfx_gpu_capture_image(int32_t x,int32_t y,uint32_t w,uint32_t h,
    const uint32_t *source,uint32_t stride,uint8_t alpha,uint8_t opaque);
static uint32_t *G_argb_target = 0;
static uint32_t G_argb_target_w = 0u;
static uint32_t G_argb_target_h = 0u;
static uint32_t G_argb_target_stride = 0u;

static uint8_t g_have_prev_frame = 0;

#ifndef KGFX_COUNTER_OVERRIDE
static uint64_t kgfx_counter_now(void)
{
#if KGFX_USE_AA64_NEON
    uint64_t value;
    __asm__ volatile("isb; mrs %0, cntvct_el0" : "=r"(value));
    return value;
#else
    return dihos_time_monotonic_ms();
#endif
}

static uint64_t kgfx_counter_frequency(void)
{
#if KGFX_USE_AA64_NEON
    uint64_t value;
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(value));
    return value;
#else
    return 1000u;
#endif
}
#endif

typedef struct
{
    uint8_t in_use;
    uint8_t renderable;
    uint8_t flat_rect;
    uint8_t foreground;
    kgfx_clip_rect bounds;
    uint64_t visual_hash;
    uint64_t appearance_hash;
    uint64_t image_geometry_hash;
    uint32_t image_version;
    uint32_t damage_base_version;
    kgfx_clip_rect image_damage;
} kgfx_obj_snapshot;

typedef struct {
    kgfx_clip_rect rect;
    uint32_t base_version;
} kgfx_image_damage_state;
static kgfx_image_damage_state g_image_damage[KGFX_MAX_OBJS];

void kgfx_image_touch(kgfx_obj_handle h)
{
    kgfx_obj *o = kgfx_obj_ref(h);
    if (!o || o->kind != KGFX_OBJ_IMAGE) return;
    g_image_damage[h.idx] = (kgfx_image_damage_state){0};
    ++o->u.image.content_version;
}

void kgfx_image_touch_region(kgfx_obj_handle h, uint32_t x, uint32_t y,
                            uint32_t width, uint32_t height)
{
    kgfx_obj *o = kgfx_obj_ref(h);
    if (!o || o->kind != KGFX_OBJ_IMAGE || !width || !height ||
        x >= o->u.image.src_w || y >= o->u.image.src_h ||
        width > o->u.image.src_w - x || height > o->u.image.src_h - y)
        return;
    kgfx_image_damage_state *d = &g_image_damage[h.idx];
    if (!d->rect.enabled) {
        d->base_version = o->u.image.content_version;
        d->rect = (kgfx_clip_rect){(int32_t)x, (int32_t)y,
            (int32_t)(x + width), (int32_t)(y + height), 1u};
    } else {
        if ((int32_t)x < d->rect.x0) d->rect.x0 = (int32_t)x;
        if ((int32_t)y < d->rect.y0) d->rect.y0 = (int32_t)y;
        if ((int32_t)(x + width) > d->rect.x1) d->rect.x1 = (int32_t)(x + width);
        if ((int32_t)(y + height) > d->rect.y1) d->rect.y1 = (int32_t)(y + height);
    }
    ++o->u.image.content_version;
}

static kgfx_obj_snapshot g_prev_snapshot[KGFX_MAX_OBJS];
static uint16_t g_prev_snapshot_count = 0;
static kcolor g_prev_clear_color = {0, 0, 0};

typedef struct
{
    uint8_t valid;
    uint8_t opaque;
    uint8_t alloc_failed;
    const uint32_t *argb;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t stride_px;
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t content_version;
    uint8_t sample_mode;
    uint8_t alpha;
    uint32_t *pixels;
    uint64_t pages;
} kgfx_image_cache;

typedef struct
{
    uint8_t valid;
    uint8_t alloc_failed;
    uint64_t key;
    int32_t local_x;
    int32_t local_y;
    uint32_t width;
    uint32_t height;
    uint32_t *pixels;
    uint64_t pages;
} kgfx_text_cache;

static kgfx_image_cache g_image_cache[KGFX_MAX_OBJS];
static kgfx_text_cache g_text_cache[KGFX_MAX_OBJS];
static uint64_t kgfx_text_cache_key(const kgfx_obj *o);
static kgfx_resolved_obj g_render_resolved[KGFX_MAX_OBJS];
static kgfx_render_entry g_render_entries[KGFX_MAX_OBJS];
static kgfx_render_entry g_render_sort_tmp[KGFX_MAX_OBJS];
static kgfx_obj_snapshot g_render_current[KGFX_MAX_OBJS];
static uint8_t g_dirty_rendered[KGFX_DIRTY_TILE_MAX_COUNT];

typedef struct
{
    kgfx_obj_handle root;
    gpu_render_surface_handle surface;
    gpu_render_target target;
    gpu_render_texture texture;
    gpu_render_rect destination;
    uint32_t source_x;
    uint32_t source_y;
    uint64_t content_hash;
    uint64_t source_hash;
    int32_t z;
    uint16_t root_idx;
    uint8_t used;
    uint8_t compositable;
    uint16_t snapshot_count;
    uint32_t painted_width;
    uint32_t painted_height;
    uint32_t painted_pad;
    uint8_t painted_radius, painted_blur, revealing;
    kcolor clear_color;
    uint32_t gpu_verified_features;
} kgfx_window_layer_state;

static kgfx_window_layer_state g_window_layers[KGFX_MAX_COMPOSITION_LAYERS];
/* Local snapshots describe the pixels actually published, never an unpainted
 * scene observed while the GPU still owns the layer. */
static kgfx_obj_snapshot g_window_layer_previous[KGFX_MAX_COMPOSITION_LAYERS][KGFX_MAX_OBJS];
static kgfx_obj_handle g_window_layer_roots[KGFX_MAX_COMPOSITION_LAYERS];
static uint32_t g_window_layer_root_count;
static uint8_t g_window_layer_updates_allowed;
static uint8_t g_window_stack_on_base;
static uint8_t g_window_layers_enabled;
static uint8_t g_render_filter_mode; /* 0=all, 1=desktop, 2=one root */
static uint16_t g_render_filter_root;
static kgfx_obj_handle g_gpu_foreground_roots[KGFX_MAX_GPU_FOREGROUND_ROOTS];
static uint32_t g_gpu_foreground_root_count;
static kgfx_obj_handle g_gpu_overlay_object = {-1, 0u};
static gpu_render_rect g_gpu_overlay_previous_bounds;
static uint8_t g_gpu_overlay_previous_visible;
static kgfx_resolved_obj g_layer_resolved[KGFX_MAX_OBJS];
static kgfx_render_entry g_layer_entries[KGFX_MAX_OBJS];
static kgfx_obj_snapshot g_layer_current[KGFX_MAX_OBJS];
static uint16_t g_render_entry_count;

static int kgfx_image_cache_key_matches(const kgfx_image_cache *cache,
                                        const uint32_t *argb,
                                        uint32_t src_w, uint32_t src_h,
                                        uint32_t stride_px,
                                        uint32_t dst_w, uint32_t dst_h,
                                        uint32_t content_version,
                                        uint8_t sample_mode,
                                        uint8_t alpha)
{
    return cache &&
           cache->argb == argb &&
           cache->src_w == src_w &&
           cache->src_h == src_h &&
           cache->stride_px == stride_px &&
           cache->dst_w == dst_w &&
           cache->dst_h == dst_h &&
           cache->content_version == content_version &&
           cache->sample_mode == sample_mode &&
           cache->alpha == alpha;
}

static void kgfx_image_cache_store_key(kgfx_image_cache *cache,
                                       const uint32_t *argb,
                                       uint32_t src_w, uint32_t src_h,
                                       uint32_t stride_px,
                                       uint32_t dst_w, uint32_t dst_h,
                                       uint32_t content_version,
                                       uint8_t sample_mode,
                                       uint8_t alpha)
{
    if (!cache)
        return;
    cache->argb = argb;
    cache->src_w = src_w;
    cache->src_h = src_h;
    cache->stride_px = stride_px;
    cache->dst_w = dst_w;
    cache->dst_h = dst_h;
    cache->content_version = content_version;
    cache->sample_mode = sample_mode;
    cache->alpha = alpha;
}

static void kgfx_image_cache_invalidate(uint16_t idx)
{
    kgfx_image_cache *cache = 0;

    if (idx >= KGFX_MAX_OBJS)
        return;

    cache = &g_image_cache[idx];
    if (cache->pixels && cache->pages)
        pmem_free_pages(cache->pixels, cache->pages);

    g_image_cache[idx] = (kgfx_image_cache){0};
}

static void kgfx_image_cache_invalidate_all(void)
{
    for (uint16_t i = 0; i < KGFX_MAX_OBJS; ++i)
        kgfx_image_cache_invalidate(i);
}

static void kgfx_text_cache_invalidate(uint16_t idx)
{
    kgfx_text_cache *cache;

    if (idx >= KGFX_MAX_OBJS)
        return;
    cache = &g_text_cache[idx];
    if (cache->pixels && cache->pages)
        pmem_free_pages(cache->pixels, cache->pages);
    g_text_cache[idx] = (kgfx_text_cache){0};
}

static void kgfx_text_cache_invalidate_all(void)
{
    for (uint16_t i = 0u; i < KGFX_MAX_OBJS; ++i)
        kgfx_text_cache_invalidate(i);
}

static int kgfx_alloc_slot(uint16_t *out_idx)
{
    if (!out_idx)
        return 0;

    for (uint16_t i = 0; i < g_obj_count; ++i)
    {
        if (g_obj_used[i])
            continue;
        g_obj_used[i] = 1u;
        ++g_obj_generation[i];
        if (!g_obj_generation[i])
            g_obj_generation[i] = 1u;
        *out_idx = i;
        return 1;
    }

    if (g_obj_count >= KGFX_MAX_OBJS)
        return 0;

    g_obj_used[g_obj_count] = 1u;
    ++g_obj_generation[g_obj_count];
    if (!g_obj_generation[g_obj_count])
        g_obj_generation[g_obj_count] = 1u;
    *out_idx = g_obj_count;
    ++g_obj_count;
    return 1;
}

static void kgfx_clear_slot(uint16_t idx)
{
    if (idx >= KGFX_MAX_OBJS)
        return;
    g_objs[idx] = (kgfx_obj){0};
    g_objs[idx].parent_idx = -1;
    g_objs[idx].parent_generation = 0u;
    g_objs[idx].clip_to_parent = 1u;
}

/* ---------- creation ---------- */

kgfx_obj_handle kgfx_obj_add_rect(int32_t x, int32_t y, uint32_t w, uint32_t height,
                                  int32_t z, kcolor fill, uint8_t visible)
{
    uint16_t idx = 0;
    kgfx_obj_handle handle = {.idx = -1};
    if (!kgfx_alloc_slot(&idx))
        return handle;

    kgfx_obj *o = &g_objs[idx];
    *o = (kgfx_obj){0};
    o->kind = KGFX_OBJ_RECT;
    o->z = z;
    o->visible = visible ? 1 : 0;
    o->parent_idx = -1;
    o->parent_generation = 0u;
    o->clip_to_parent = 1;

    o->fill = fill; // NEW
    o->alpha = 255;
    o->outline_width = 0;           // NEW (default 0px)
    o->outline = (kcolor){0, 0, 0}; // NEW (default black, unused until width>0)
    o->outline_alpha = 255;

    o->u.rect.x = x;
    o->u.rect.y = y;
    o->u.rect.w = w;
    o->u.rect.h = height;
    handle.idx = (int)idx;
    handle.generation = g_obj_generation[idx];
    return handle;
}

kgfx_obj_handle kgfx_obj_add_circle(int32_t cx, int32_t cy, uint32_t r,
                                    int32_t z, kcolor fill, uint8_t visible)
{
    uint16_t idx = 0;
    kgfx_obj_handle handle = {.idx = -1};
    if (!kgfx_alloc_slot(&idx))
        return handle;

    kgfx_obj *o = &g_objs[idx];
    *o = (kgfx_obj){0};
    o->kind = KGFX_OBJ_CIRCLE;
    o->z = z;
    o->visible = visible ? 1 : 0;
    o->parent_idx = -1;
    o->parent_generation = 0u;
    o->clip_to_parent = 1;

    o->fill = fill; // NEW
    o->alpha = 255;
    o->outline_width = 0;           // NEW
    o->outline = (kcolor){0, 0, 0}; // NEW
    o->outline_alpha = 255;

    o->u.circle.cx = cx;
    o->u.circle.cy = cy;
    o->u.circle.r = r;
    handle.idx = (int)idx;
    handle.generation = g_obj_generation[idx];
    return handle;
}

kgfx_obj_handle kgfx_obj_add_text(const kfont *font, const char *text,
                                  int32_t x, int32_t y, int32_t z,
                                  kcolor color, uint8_t alpha,
                                  uint32_t scale,
                                  int32_t char_spacing, int32_t line_spacing,
                                  ktext_align align, uint8_t visible)
{
    uint16_t idx = 0;
    kgfx_obj_handle h = {.idx = -1};
    if (!font || !text || scale == 0)
        return h;
    if (!kgfx_alloc_slot(&idx))
        return h;

    kgfx_obj *o = &g_objs[idx];
    *o = (kgfx_obj){0};
    o->kind = KGFX_OBJ_TEXT;
    o->z = z;
    o->visible = visible ? 1 : 0;
    o->parent_idx = -1;
    o->parent_generation = 0u;
    o->clip_to_parent = 1;

    o->fill = color;
    o->alpha = alpha ? alpha : 255;
    o->outline_width = 0;
    o->outline = (kcolor){0, 0, 0};
    o->outline_alpha = 255;

    o->u.text.font = font;
    o->u.text.text = text; // you can pass a kgfx_pmem_strdup(...) here if you want it owned
    o->u.text.x = x;
    o->u.text.y = y;
    o->u.text.scale = scale;
    o->u.text.char_spacing = char_spacing;
    o->u.text.line_spacing = line_spacing;
    o->u.text.align = align;

    h.idx = (int)idx;
    h.generation = g_obj_generation[idx];
    return h;
}

kgfx_obj_handle kgfx_obj_add_image(const uint32_t *argb,
                                   uint32_t w, uint32_t h,
                                   int32_t x, int32_t y,
                                   uint32_t stride_px)
{
    uint16_t idx = 0;
    kgfx_obj_handle handle = {.idx = -1};
    if (!kgfx_alloc_slot(&idx))
        return handle;

    if (!argb || w == 0 || h == 0)
    {
        g_obj_used[idx] = 0u;
        if (idx + 1u == g_obj_count)
            --g_obj_count;
        return handle;
    }

    if (stride_px == 0)
        stride_px = w;

    kgfx_obj *o = &g_objs[idx];
    *o = (kgfx_obj){0};
    o->kind = KGFX_OBJ_IMAGE;
    o->visible = 1;
    o->z = 0;
    o->parent_idx = -1;
    o->parent_generation = 0u;
    o->clip_to_parent = 1;

    // keep these consistent with your other objects
    o->fill = (kcolor){255, 255, 255}; // unused for image, but harmless
    o->alpha = 255;
    o->outline_width = 0;
    o->outline = (kcolor){0, 0, 0};
    o->outline_alpha = 255;

    o->u.image.x = x;
    o->u.image.y = y;
    o->u.image.w = w;
    o->u.image.h = h;
    o->u.image.src_w = w;
    o->u.image.src_h = h;
    o->u.image.argb = argb;
    o->u.image.stride_px = stride_px;
    o->u.image.content_version = 1u;
    o->u.image.sample_mode = KGFX_IMAGE_SAMPLE_NEAREST;
    o->u.image.opaque_hint = 0u;

    handle.idx = (int)idx;
    handle.generation = g_obj_generation[idx];
    return handle;
}

kgfx_obj *kgfx_obj_ref(kgfx_obj_handle h)
{
    if (h.idx < 0 || (uint16_t)h.idx >= g_obj_count || !g_obj_used[(uint16_t)h.idx])
        return 0;
    if (h.generation != g_obj_generation[(uint16_t)h.idx])
        return 0;
    return &g_objs[h.idx];
}

static inline void unpack_rgb(uint32_t p, uint8_t *r, uint8_t *g, uint8_t *b)
{
    *r = (uint8_t)((p & mR) >> sR);
    *g = (uint8_t)((p & mG) >> sG);
    *b = (uint8_t)((p & mB) >> sB);
}
static inline uint32_t pack_rgb(uint8_t r, uint8_t g, uint8_t b)
{
    return ((uint32_t)r << sR) | ((uint32_t)g << sG) | ((uint32_t)b << sB);
}

static inline int bb_clip_reject_point(int32_t x, int32_t y)
{
    if (!g_bb_clip.enabled)
        return 0;
    return x < g_bb_clip.x0 || y < g_bb_clip.y0 || x >= g_bb_clip.x1 || y >= g_bb_clip.y1;
}

static int clip_intersect(kgfx_clip_rect *dst, const kgfx_clip_rect *other)
{
    if (!dst || !other || !dst->enabled || !other->enabled)
        return 1;

    if (other->x0 > dst->x0)
        dst->x0 = other->x0;
    if (other->y0 > dst->y0)
        dst->y0 = other->y0;
    if (other->x1 < dst->x1)
        dst->x1 = other->x1;
    if (other->y1 < dst->y1)
        dst->y1 = other->y1;

    return dst->x0 < dst->x1 && dst->y0 < dst->y1;
}

static int clip_equal(const kgfx_clip_rect *a, const kgfx_clip_rect *b)
{
    if (!a || !b)
        return 0;
    return a->enabled == b->enabled &&
           a->x0 == b->x0 && a->y0 == b->y0 &&
           a->x1 == b->x1 && a->y1 == b->y1;
}

static int clip_intersects(const kgfx_clip_rect *a, const kgfx_clip_rect *b)
{
    if (!a || !b || !a->enabled || !b->enabled)
        return 0;
    return a->x0 < b->x1 && a->y0 < b->y1 && b->x0 < a->x1 && b->y0 < a->y1;
}

static void clip_union(kgfx_clip_rect *dst, const kgfx_clip_rect *src)
{
    if (!dst || !src || !src->enabled)
        return;

    if (!dst->enabled)
    {
        *dst = *src;
        return;
    }

    if (src->x0 < dst->x0)
        dst->x0 = src->x0;
    if (src->y0 < dst->y0)
        dst->y0 = src->y0;
    if (src->x1 > dst->x1)
        dst->x1 = src->x1;
    if (src->y1 > dst->y1)
        dst->y1 = src->y1;
}

static int color_equal(kcolor a, kcolor b)
{
    return a.r == b.r && a.g == b.g && a.b == b.b;
}

static int text_world_bounds(const kgfx_text_data *t, uint16_t outline_width, int32_t *x0, int32_t *y0, int32_t *x1, int32_t *y1);

static int32_t norm_deg(int32_t deg)
{
    deg %= 360;
    if (deg < 0)
        deg += 360;
    return deg;
}

static int32_t sin_deg_q14(int32_t deg)
{
    int32_t x = norm_deg(deg);
    int32_t sign = 1;
    int32_t a = 0;
    int32_t den = 0;

    if (x > 180)
    {
        x -= 180;
        sign = -1;
    }
    if (x > 90)
        x = 180 - x;

    a = x * (180 - x);
    den = 40500 - a;
    if (den == 0)
        return 0;
    return sign * (int32_t)(((int64_t)4 * a * 16384) / den);
}

static int32_t cos_deg_q14(int32_t deg)
{
    return sin_deg_q14(deg + 90);
}

static int obj_rotation_active(const kgfx_obj *o)
{
    return o && norm_deg(o->rotation_deg) != 0;
}

static void obj_local_size(const kgfx_obj *o, int32_t *w, int32_t *h)
{
    int32_t x0 = 0, y0 = 0, x1 = 0, y1 = 0;

    if (!o || !w || !h)
        return;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        *w = (int32_t)o->u.rect.w;
        *h = (int32_t)o->u.rect.h;
        return;
    case KGFX_OBJ_IMAGE:
        *w = (int32_t)o->u.image.w;
        *h = (int32_t)o->u.image.h;
        return;
    case KGFX_OBJ_TEXT:
        if (text_world_bounds(&o->u.text, 0, &x0, &y0, &x1, &y1))
        {
            *w = x1 - x0;
            *h = y1 - y0;
            return;
        }
        break;
    case KGFX_OBJ_CIRCLE:
        *w = (int32_t)o->u.circle.r * 2;
        *h = (int32_t)o->u.circle.r * 2;
        return;
    default:
        break;
    }

    *w = 0;
    *h = 0;
}

static void obj_rotation_pivot(const kgfx_obj *o, int32_t *px, int32_t *py)
{
    int32_t w = 0, h = 0;

    if (!o || !px || !py)
        return;
    if (o->pivot_set)
    {
        *px = o->pivot_x;
        *py = o->pivot_y;
        return;
    }
    obj_local_size(o, &w, &h);
    *px = w / 2;
    *py = h / 2;
}

static void rotate_point_q14(int32_t x, int32_t y, int32_t px, int32_t py, int32_t sin_q14, int32_t cos_q14,
                             int32_t *out_x, int32_t *out_y)
{
    int32_t dx = x - px;
    int32_t dy = y - py;
    *out_x = px + (int32_t)(((int64_t)dx * cos_q14 - (int64_t)dy * sin_q14) >> 14);
    *out_y = py + (int32_t)(((int64_t)dx * sin_q14 + (int64_t)dy * cos_q14) >> 14);
}

static void inverse_rotate_point_q14(int32_t x, int32_t y, int32_t px, int32_t py, int32_t sin_q14, int32_t cos_q14,
                                     int32_t *out_x, int32_t *out_y)
{
    int32_t dx = x - px;
    int32_t dy = y - py;
    *out_x = px + (int32_t)(((int64_t)dx * cos_q14 + (int64_t)dy * sin_q14) >> 14);
    *out_y = py + (int32_t)((-((int64_t)dx * sin_q14) + ((int64_t)dy * cos_q14)) >> 14);
}

static void rotated_box_bounds(int32_t x, int32_t y, int32_t w, int32_t h, int32_t pad,
                               int32_t pivot_x, int32_t pivot_y, int32_t deg,
                               kgfx_clip_rect *raw)
{
    int32_t sin_q14 = sin_deg_q14(deg);
    int32_t cos_q14 = cos_deg_q14(deg);
    int32_t xs[4] = {-pad, w + pad, w + pad, -pad};
    int32_t ys[4] = {-pad, -pad, h + pad, h + pad};
    int32_t min_x = 0, min_y = 0, max_x = 0, max_y = 0;

    for (uint32_t i = 0; i < 4u; ++i)
    {
        int32_t rx = 0, ry = 0;
        rotate_point_q14(xs[i], ys[i], pivot_x, pivot_y, sin_q14, cos_q14, &rx, &ry);
        rx += x;
        ry += y;
        if (i == 0u || rx < min_x)
            min_x = rx;
        if (i == 0u || ry < min_y)
            min_y = ry;
        if (i == 0u || rx > max_x)
            max_x = rx;
        if (i == 0u || ry > max_y)
            max_y = ry;
    }

    raw->x0 = min_x - 2;
    raw->y0 = min_y - 2;
    raw->x1 = max_x + 3;
    raw->y1 = max_y + 3;
    raw->enabled = 1;
}

static kgfx_clip_rect fb_clip_rect(void)
{
    kgfx_clip_rect clip;
    clip.x0 = 0;
    clip.y0 = 0;
    clip.x1 = (int32_t)FB.width;
    clip.y1 = (int32_t)FB.height;
    clip.enabled = 1;
    return clip;
}

static void dirty_tiles_init(kgfx_dirty_tiles *tiles)
{
    uint32_t cols = 0;
    uint32_t rows = 0;

    if (!tiles)
        return;

    tiles->cols = 0;
    tiles->rows = 0;
    tiles->count = 0;
    tiles->valid = 0;
    tiles->force_full = 0;
    for (uint32_t i = 0; i < KGFX_DIRTY_TILE_MAX_COUNT; ++i)
        tiles->bits[i] = 0u;

    if (!FB.width || !FB.height)
        return;

    cols = (FB.width + KGFX_DIRTY_TILE_SIZE - 1u) / KGFX_DIRTY_TILE_SIZE;
    rows = (FB.height + KGFX_DIRTY_TILE_SIZE - 1u) / KGFX_DIRTY_TILE_SIZE;

    if (cols > KGFX_DIRTY_TILE_MAX_COLS || rows > KGFX_DIRTY_TILE_MAX_ROWS)
    {
        return;
    }

    tiles->cols = (uint16_t)cols;
    tiles->rows = (uint16_t)rows;
    tiles->valid = 1u;
}

static void dirty_tiles_mark_rect(kgfx_dirty_tiles *tiles, const kgfx_clip_rect *rect)
{
    kgfx_clip_rect clipped;
    uint32_t tx0 = 0;
    uint32_t ty0 = 0;
    uint32_t tx1 = 0;
    uint32_t ty1 = 0;
    uint32_t total = 0;

    if (!tiles || !rect || !rect->enabled || tiles->force_full)
        return;

    if (!tiles->valid)
    {
        tiles->force_full = 1u;
        return;
    }

    clipped = *rect;
    if (!clip_intersect(&clipped, &(kgfx_clip_rect){0, 0, (int32_t)FB.width, (int32_t)FB.height, 1}))
        return;

    tx0 = (uint32_t)clipped.x0 / KGFX_DIRTY_TILE_SIZE;
    ty0 = (uint32_t)clipped.y0 / KGFX_DIRTY_TILE_SIZE;
    tx1 = (uint32_t)(clipped.x1 - 1) / KGFX_DIRTY_TILE_SIZE;
    ty1 = (uint32_t)(clipped.y1 - 1) / KGFX_DIRTY_TILE_SIZE;

    if (tx1 >= tiles->cols)
        tx1 = (uint32_t)tiles->cols - 1u;
    if (ty1 >= tiles->rows)
        ty1 = (uint32_t)tiles->rows - 1u;

    for (uint32_t ty = ty0; ty <= ty1; ++ty)
    {
        for (uint32_t tx = tx0; tx <= tx1; ++tx)
        {
            uint32_t idx = ty * (uint32_t)tiles->cols + tx;
            if (idx >= KGFX_DIRTY_TILE_MAX_COUNT)
            {
                tiles->force_full = 1u;
                return;
            }
            if (!tiles->bits[idx])
            {
                tiles->bits[idx] = 1u;
                ++tiles->count;
            }
        }
    }

    total = (uint32_t)tiles->cols * (uint32_t)tiles->rows;
    if (total && (uint32_t)tiles->count * 4u >= total * 3u)
        tiles->force_full = 1u;
}

static int dirty_tiles_any(const kgfx_dirty_tiles *tiles)
{
    return tiles && (tiles->force_full || tiles->count != 0u);
}

static int dirty_tiles_bit(const kgfx_dirty_tiles *tiles, uint32_t tx, uint32_t ty)
{
    uint32_t idx = 0;

    if (!tiles || !tiles->valid || tx >= tiles->cols || ty >= tiles->rows)
        return 0;

    idx = ty * (uint32_t)tiles->cols + tx;
    return idx < KGFX_DIRTY_TILE_MAX_COUNT && tiles->bits[idx] != 0u;
}

static kgfx_clip_rect dirty_tile_run_clip(const kgfx_dirty_tiles *tiles, uint32_t ty, uint32_t tx0, uint32_t tx1_exclusive)
{
    kgfx_clip_rect clip = {0, 0, 0, 0, 0};

    if (!tiles || !tiles->valid || tx0 >= tx1_exclusive)
        return clip;

    clip.x0 = (int32_t)(tx0 * KGFX_DIRTY_TILE_SIZE);
    clip.y0 = (int32_t)(ty * KGFX_DIRTY_TILE_SIZE);
    clip.x1 = (int32_t)(tx1_exclusive * KGFX_DIRTY_TILE_SIZE);
    clip.y1 = (int32_t)((ty + 1u) * KGFX_DIRTY_TILE_SIZE);
    if (clip.x1 > (int32_t)FB.width)
        clip.x1 = (int32_t)FB.width;
    if (clip.y1 > (int32_t)FB.height)
        clip.y1 = (int32_t)FB.height;
    clip.enabled = clip.x0 < clip.x1 && clip.y0 < clip.y1;
    return clip;
}

static inline void hash_mix_u8(uint64_t *h, uint8_t v)
{
    *h ^= (uint64_t)v;
    *h *= 1099511628211ull;
}

static inline void hash_mix_u16(uint64_t *h, uint16_t v)
{
    hash_mix_u8(h, (uint8_t)(v & 0xFFu));
    hash_mix_u8(h, (uint8_t)(v >> 8));
}

static inline void hash_mix_u32(uint64_t *h, uint32_t v)
{
    hash_mix_u16(h, (uint16_t)(v & 0xFFFFu));
    hash_mix_u16(h, (uint16_t)(v >> 16));
}

static inline void hash_mix_i32(uint64_t *h, int32_t v)
{
    hash_mix_u32(h, (uint32_t)v);
}

static inline void hash_mix_u64(uint64_t *h, uint64_t v)
{
    hash_mix_u32(h, (uint32_t)(v & 0xFFFFFFFFu));
    hash_mix_u32(h, (uint32_t)(v >> 32));
}

static uint64_t hash_cstr(const char *s)
{
    uint64_t h = 1469598103934665603ull;
    uint32_t i = 0;

    if (!s)
    {
        hash_mix_u8(&h, 0xFFu);
        return h;
    }

    while (s[i])
    {
        hash_mix_u8(&h, (uint8_t)s[i]);
        ++i;
    }
    hash_mix_u8(&h, 0);
    return h;
}

static void obj_local_origin(const kgfx_obj *o, int32_t *x, int32_t *y)
{
    if (!o || !x || !y)
        return;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        *x = o->u.rect.x;
        *y = o->u.rect.y;
        break;
    case KGFX_OBJ_CIRCLE:
        *x = o->u.circle.cx;
        *y = o->u.circle.cy;
        break;
    case KGFX_OBJ_TEXT:
        *x = o->u.text.x;
        *y = o->u.text.y;
        break;
    case KGFX_OBJ_IMAGE:
        *x = o->u.image.x;
        *y = o->u.image.y;
        break;
    default:
        *x = 0;
        *y = 0;
        break;
    }
}

static int obj_world_bounds_clip(const kgfx_obj *o, int32_t origin_x, int32_t origin_y, kgfx_clip_rect *clip)
{
    if (!o || !clip)
        return 0;

    clip->enabled = 1;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        clip->x0 = origin_x;
        clip->y0 = origin_y;
        clip->x1 = origin_x + (int32_t)o->u.rect.w;
        clip->y1 = origin_y + (int32_t)o->u.rect.h;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    case KGFX_OBJ_CIRCLE:
        clip->x0 = origin_x - (int32_t)o->u.circle.r;
        clip->y0 = origin_y - (int32_t)o->u.circle.r;
        clip->x1 = origin_x + (int32_t)o->u.circle.r + 1;
        clip->y1 = origin_y + (int32_t)o->u.circle.r + 1;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    case KGFX_OBJ_IMAGE:
        clip->x0 = origin_x;
        clip->y0 = origin_y;
        clip->x1 = origin_x + (int32_t)o->u.image.w;
        clip->y1 = origin_y + (int32_t)o->u.image.h;
        return clip->x0 < clip->x1 && clip->y0 < clip->y1;
    default:
        break;
    }

    return 0;
}

static int resolve_obj(uint16_t idx, kgfx_resolved_obj *resolved)
{
    kgfx_resolved_obj *r = 0;
    const kgfx_obj *o = 0;
    int32_t local_x = 0;
    int32_t local_y = 0;
    kgfx_clip_rect parent_bounds = {0, 0, 0, 0, 0};

    if (!resolved || idx >= g_obj_count || !g_obj_used[idx])
        return 0;

    r = &resolved[idx];
    if (r->ready)
        return 1;
    if (r->visiting)
        return 0;

    r->visiting = 1;
    o = &g_objs[idx];
    obj_local_origin(o, &local_x, &local_y);

    r->origin_x = local_x;
    r->origin_y = local_y;
    if (o->kind==KGFX_OBJ_RECT) r->origin_y+=o->u.rect.visual_y;
    r->z = o->z;
    r->root_z = o->z;
    r->root_idx = idx;
    r->clip.enabled = 1;
    r->clip.x0 = 0;
    r->clip.y0 = 0;
    r->clip.x1 = (int32_t)FB.width;
    r->clip.y1 = (int32_t)FB.height;

    if (o->parent_idx >= 0 &&
        (uint16_t)o->parent_idx < g_obj_count &&
        g_obj_used[(uint16_t)o->parent_idx] &&
        o->parent_generation == g_obj_generation[(uint16_t)o->parent_idx])
    {
        if (!g_objs[(uint16_t)o->parent_idx].visible)
        {
            r->visiting = 0;
            return 0;
        }

        kgfx_resolved_obj *parent = &resolved[(uint16_t)o->parent_idx];
        if (!resolve_obj((uint16_t)o->parent_idx, resolved))
        {
            r->visiting = 0;
            return 0;
        }

        r->origin_x += parent->origin_x;
        r->origin_y += parent->origin_y;
        r->z += parent->z;
        r->root_z = parent->root_z;
        r->root_idx = parent->root_idx;
        r->clip = parent->clip;

        if (o->clip_to_parent && obj_world_bounds_clip(&g_objs[(uint16_t)o->parent_idx], parent->origin_x, parent->origin_y, &parent_bounds))
        {
            if (!clip_intersect(&r->clip, &parent_bounds))
            {
                r->visiting = 0;
                return 0;
            }
        }
    }

    if (o->kind==KGFX_OBJ_RECT && o->u.rect.reveal && o->u.rect.reveal<256) {
        int32_t bottom=r->origin_y+(int32_t)(((uint64_t)o->u.rect.h*o->u.rect.reveal+255)/256);
        if (bottom<r->clip.y1) r->clip.y1=bottom;
    }
    if (r->clip.enabled && (r->clip.x0 >= r->clip.x1 || r->clip.y0 >= r->clip.y1))
    {
        r->visiting = 0;
        return 0;
    }

    r->ready = 1;
    r->visiting = 0;
    return 1;
}

static int text_world_bounds(const kgfx_text_data *t, uint16_t outline_width, int32_t *x0, int32_t *y0, int32_t *x1, int32_t *y1)
{
    const char *p = 0;
    int32_t line_y = 0;
    int32_t min_x = 0;
    int32_t min_y = 0;
    int32_t max_x = 0;
    int32_t max_y = 0;
    uint8_t have_bounds = 0;
    int32_t glyph_h = 0;

    if (!t || !t->font || !t->text || !t->scale || !x0 || !y0 || !x1 || !y1)
        return 0;

    p = t->text;
    line_y = t->y;
    glyph_h = (int32_t)ktext_scale_mul_px(t->font->h, t->scale);

    do
    {
        uint32_t line_w = ktext_measure_line_px(t->font, p, t->scale, t->char_spacing);
        int32_t line_x = t->x;

        if (t->align == KTEXT_ALIGN_CENTER)
            line_x -= (int32_t)(line_w / 2u);
        else if (t->align == KTEXT_ALIGN_RIGHT)
            line_x -= (int32_t)line_w;

        if (line_w != 0 && glyph_h > 0)
        {
            if (!have_bounds)
            {
                min_x = line_x;
                min_y = line_y;
                max_x = line_x + (int32_t)line_w;
                max_y = line_y + glyph_h;
                have_bounds = 1;
            }
            else
            {
                if (line_x < min_x)
                    min_x = line_x;
                if (line_y < min_y)
                    min_y = line_y;
                if (line_x + (int32_t)line_w > max_x)
                    max_x = line_x + (int32_t)line_w;
                if (line_y + glyph_h > max_y)
                    max_y = line_y + glyph_h;
            }
        }

        while (*p && *p != '\n')
            ++p;
        if (*p == '\n')
        {
            ++p;
            line_y += glyph_h + t->line_spacing;
        }
    } while (*p);

    if (!have_bounds)
        return 0;

    min_x -= (int32_t)outline_width;
    min_y -= (int32_t)outline_width;
    max_x += (int32_t)outline_width;
    max_y += (int32_t)outline_width;

    *x0 = min_x;
    *y0 = min_y;
    *x1 = max_x;
    *y1 = max_y;
    return min_x < max_x && min_y < max_y;
}

static int obj_draw_bounds(const kgfx_obj *o, const kgfx_resolved_obj *r, kgfx_clip_rect *bounds)
{
    int32_t pad = 0;
    kgfx_clip_rect raw = {0, 0, 0, 0, 1};
    kgfx_clip_rect screen = fb_clip_rect();
    uint8_t outline_visible = 0;

    if (!o || !r || !bounds)
        return 0;

    outline_visible = (o->outline_width != 0 && o->outline_alpha != 0) ? 1u : 0u;
    pad = outline_visible ? (int32_t)o->outline_width : 0;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        if (!o->u.rect.w || !o->u.rect.h)
            return 0;
        if (o->alpha == 0 && !outline_visible)
            return 0;
        if (obj_rotation_active(o))
        {
            int32_t px = 0, py = 0;
            obj_rotation_pivot(o, &px, &py);
            rotated_box_bounds(r->origin_x, r->origin_y, (int32_t)o->u.rect.w, (int32_t)o->u.rect.h,
                               pad, px, py, o->rotation_deg, &raw);
        }
        else
        {
            pad+=o->u.rect.shadow;
            raw.x0 = r->origin_x - pad;
            raw.y0 = r->origin_y - pad;
            raw.x1 = r->origin_x + (int32_t)o->u.rect.w + pad;
            raw.y1 = r->origin_y + (int32_t)o->u.rect.h + pad;
        }
        break;
    case KGFX_OBJ_CIRCLE: {
        int32_t radius = 0;
        if (!o->u.circle.r)
            return 0;
        if (o->alpha == 0 && !outline_visible)
            return 0;
        radius = (int32_t)o->u.circle.r + pad;
        raw.x0 = r->origin_x - radius;
        raw.y0 = r->origin_y - radius;
        raw.x1 = r->origin_x + radius + 1;
        raw.y1 = r->origin_y + radius + 1;
        break;
    }
    case KGFX_OBJ_TEXT:
        if (o->alpha == 0 && !outline_visible)
            return 0;
        if(!obj_rotation_active(o)) {
            const kgfx_text_cache *cached=&g_text_cache[o-g_objs];
            if(cached->valid && cached->key==kgfx_text_cache_key(o)) {
                raw=(kgfx_clip_rect){r->origin_x+cached->local_x,r->origin_y+cached->local_y,
                    r->origin_x+cached->local_x+(int32_t)cached->width,
                    r->origin_y+cached->local_y+(int32_t)cached->height,1u};
                break;
            }
        }
        if (!text_world_bounds(&o->u.text, outline_visible ? o->outline_width : 0, &raw.x0, &raw.y0, &raw.x1, &raw.y1))
            return 0;
        if (obj_rotation_active(o))
        {
            int32_t px = 0, py = 0;
            int32_t text_x = raw.x0 + r->origin_x - o->u.text.x;
            int32_t text_y = raw.y0 + r->origin_y - o->u.text.y;
            int32_t text_w = raw.x1 - raw.x0;
            int32_t text_h = raw.y1 - raw.y0;
            obj_rotation_pivot(o, &px, &py);
            rotated_box_bounds(text_x, text_y, text_w, text_h, pad, px, py, o->rotation_deg, &raw);
        }
        else
        {
            raw.x0 += r->origin_x - o->u.text.x;
            raw.y0 += r->origin_y - o->u.text.y;
            raw.x1 += r->origin_x - o->u.text.x;
            raw.y1 += r->origin_y - o->u.text.y;
        }
        break;
    case KGFX_OBJ_IMAGE:
        if (!o->u.image.argb || !o->u.image.w || !o->u.image.h)
            return 0;
        if (o->alpha == 0 && !outline_visible)
            return 0;
        if (obj_rotation_active(o))
        {
            int32_t px = 0, py = 0;
            obj_rotation_pivot(o, &px, &py);
            rotated_box_bounds(r->origin_x, r->origin_y, (int32_t)o->u.image.w, (int32_t)o->u.image.h,
                               pad, px, py, o->rotation_deg, &raw);
        }
        else
        {
            raw.x0 = r->origin_x - pad;
            raw.y0 = r->origin_y - pad;
            raw.x1 = r->origin_x + (int32_t)o->u.image.w + pad;
            raw.y1 = r->origin_y + (int32_t)o->u.image.h + pad;
        }
        break;
    default:
        return 0;
    }

    *bounds = raw;
    if (!clip_intersect(bounds, &r->clip))
        return 0;
    if (!clip_intersect(bounds, &screen))
        return 0;
    return bounds->x0 < bounds->x1 && bounds->y0 < bounds->y1;
}

static uint64_t obj_visual_hash(const kgfx_obj *o, const kgfx_resolved_obj *r)
{
    uint64_t h = 1469598103934665603ull;

    if (!o || !r)
        return 0;

    hash_mix_u32(&h, (uint32_t)o->kind);
    hash_mix_i32(&h, r->origin_x);
    hash_mix_i32(&h, r->origin_y);
    hash_mix_i32(&h, r->z);
    hash_mix_i32(&h, r->root_z);
    hash_mix_u16(&h, r->root_idx);
    hash_mix_u8(&h, r->clip.enabled);
    hash_mix_i32(&h, r->clip.x0);
    hash_mix_i32(&h, r->clip.y0);
    hash_mix_i32(&h, r->clip.x1);
    hash_mix_i32(&h, r->clip.y1);
    hash_mix_u8(&h, o->visible);
    hash_mix_u8(&h, o->clip_to_parent);
    hash_mix_u8(&h, o->fill.r);
    hash_mix_u8(&h, o->fill.g);
    hash_mix_u8(&h, o->fill.b);
    hash_mix_u8(&h, o->alpha);
    hash_mix_u16(&h, o->outline_width);
    hash_mix_u8(&h, o->outline.r);
    hash_mix_u8(&h, o->outline.g);
    hash_mix_u8(&h, o->outline.b);
    hash_mix_u8(&h, o->outline_alpha);
    hash_mix_i32(&h, o->rotation_deg);
    hash_mix_i32(&h, o->pivot_x);
    hash_mix_i32(&h, o->pivot_y);
    hash_mix_u8(&h, o->pivot_set);

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        hash_mix_i32(&h, o->u.rect.x);
        hash_mix_i32(&h, o->u.rect.y);
        hash_mix_u32(&h, o->u.rect.w);
        hash_mix_u32(&h, o->u.rect.h);
        hash_mix_u8(&h,o->u.rect.radius);
        hash_mix_u8(&h,o->u.rect.shadow);
        hash_mix_u8(&h,o->u.rect.top_only);
        hash_mix_u8(&h,o->u.rect.blur);
        hash_mix_u16(&h,o->u.rect.reveal);
        hash_mix_u16(&h,(uint16_t)o->u.rect.visual_y);
        break;
    case KGFX_OBJ_CIRCLE:
        hash_mix_i32(&h, o->u.circle.cx);
        hash_mix_i32(&h, o->u.circle.cy);
        hash_mix_u32(&h, o->u.circle.r);
        break;
    case KGFX_OBJ_TEXT:
        hash_mix_u64(&h, (uint64_t)(uintptr_t)o->u.text.font);
        hash_mix_i32(&h, o->u.text.x);
        hash_mix_i32(&h, o->u.text.y);
        hash_mix_u32(&h, o->u.text.scale);
        hash_mix_i32(&h, o->u.text.char_spacing);
        hash_mix_i32(&h, o->u.text.line_spacing);
        hash_mix_u32(&h, (uint32_t)o->u.text.align);
        hash_mix_u64(&h, (uint64_t)(uintptr_t)o->u.text.text);
        hash_mix_u64(&h, hash_cstr(o->u.text.text));
        break;
    case KGFX_OBJ_IMAGE:
        hash_mix_i32(&h, o->u.image.x);
        hash_mix_i32(&h, o->u.image.y);
        hash_mix_u32(&h, o->u.image.w);
        hash_mix_u32(&h, o->u.image.h);
        hash_mix_u32(&h, o->u.image.src_w);
        hash_mix_u32(&h, o->u.image.src_h);
        hash_mix_u64(&h, (uint64_t)(uintptr_t)o->u.image.argb);
        hash_mix_u32(&h, o->u.image.stride_px);
        hash_mix_u32(&h, o->u.image.content_version);
        hash_mix_u8(&h, o->u.image.sample_mode);
        hash_mix_u8(&h, o->u.image.opaque_hint);
        break;
    default:
        break;
    }

    return h;
}

static int snapshot_build(const kgfx_obj *o, const kgfx_resolved_obj *r, kgfx_obj_snapshot *snap)
{
    if (!snap)
        return 0;

    snap->in_use = 1;
    snap->renderable = 0;
    snap->flat_rect = 0;
    snap->visual_hash = 0;
    snap->appearance_hash = 0;
    snap->bounds = (kgfx_clip_rect){0, 0, 0, 0, 0};
    snap->image_damage = (kgfx_clip_rect){0};
    snap->image_geometry_hash = 0u;

    if (!o || !r)
        return 0;

    if (!obj_draw_bounds(o, r, &snap->bounds))
        return 0;

    snap->renderable = 1;
    snap->visual_hash = obj_visual_hash(o, r);
    if (o->kind == KGFX_OBJ_IMAGE) {
        kgfx_obj geometry = *o;
        geometry.u.image.content_version = 0u;
        geometry.u.image.opaque_hint = 0u;
        snap->image_geometry_hash = obj_visual_hash(&geometry, r);
        snap->image_version = o->u.image.content_version;
        uint16_t idx = (uint16_t)(o - g_objs);
        if (!obj_rotation_active(o) && o->u.image.w == o->u.image.src_w &&
            o->u.image.h == o->u.image.src_h && g_image_damage[idx].rect.enabled) {
            snap->damage_base_version = g_image_damage[idx].base_version;
            snap->image_damage = g_image_damage[idx].rect;
            snap->image_damage.x0 += r->origin_x;
            snap->image_damage.x1 += r->origin_x;
            snap->image_damage.y0 += r->origin_y;
            snap->image_damage.y1 += r->origin_y;
            clip_intersect(&snap->image_damage, &snap->bounds);
        }
    }
    if (o->kind == KGFX_OBJ_RECT && !o->outline_width && !obj_rotation_active(o) &&
        !o->u.rect.radius && !o->u.rect.shadow && !o->u.rect.blur && !o->u.rect.reveal)
    {
        uint64_t h = 1469598103934665603ull;
        snap->flat_rect = 1u;
        hash_mix_i32(&h, r->z);
        hash_mix_i32(&h, r->root_z);
        hash_mix_u16(&h, r->root_idx);
        hash_mix_u8(&h, o->fill.r);
        hash_mix_u8(&h, o->fill.g);
        hash_mix_u8(&h, o->fill.b);
        hash_mix_u8(&h, o->alpha);
        snap->appearance_hash = h;
    }
    return 1;
}

static void dirty_tiles_mark_rect_difference(kgfx_dirty_tiles *dirty,
                                             const kgfx_clip_rect *a,
                                             const kgfx_clip_rect *b)
{
    kgfx_clip_rect inter;
    kgfx_clip_rect pieces[4];

    if (!a || !a->enabled)
        return;
    if (!b || !b->enabled)
    {
        dirty_tiles_mark_rect(dirty, a);
        return;
    }
    inter = *a;
    if (!clip_intersect(&inter, b))
    {
        dirty_tiles_mark_rect(dirty, a);
        return;
    }

    pieces[0] = (kgfx_clip_rect){a->x0, a->y0, a->x1, inter.y0, 1};
    pieces[1] = (kgfx_clip_rect){a->x0, inter.y1, a->x1, a->y1, 1};
    pieces[2] = (kgfx_clip_rect){a->x0, inter.y0, inter.x0, inter.y1, 1};
    pieces[3] = (kgfx_clip_rect){inter.x1, inter.y0, a->x1, inter.y1, 1};
    for (uint32_t i = 0u; i < 4u; ++i)
        if (pieces[i].x0 < pieces[i].x1 && pieces[i].y0 < pieces[i].y1)
            dirty_tiles_mark_rect(dirty, &pieces[i]);
}

static int dirty_compare_and_accumulate(const kgfx_obj_snapshot *prev, const kgfx_obj_snapshot *curr, kgfx_dirty_tiles *dirty)
{
    if (!dirty)
        return 0;

    if ((!prev || !prev->in_use) && (!curr || !curr->in_use))
        return 0;

    if (!prev || !prev->in_use)
    {
        if (curr->renderable)
            dirty_tiles_mark_rect(dirty, &curr->bounds);
        return 1;
    }

    if (!curr || !curr->in_use)
    {
        if (prev->renderable)
            dirty_tiles_mark_rect(dirty, &prev->bounds);
        return 1;
    }

    if (prev->renderable != curr->renderable)
    {
        if (prev->renderable)
            dirty_tiles_mark_rect(dirty, &prev->bounds);
        if (curr->renderable)
            dirty_tiles_mark_rect(dirty, &curr->bounds);
        return 1;
    }

    if (!curr->renderable)
        return 0;

    if (prev->visual_hash != curr->visual_hash || !clip_equal(&prev->bounds, &curr->bounds))
    {
        if (curr->image_geometry_hash &&
            curr->image_geometry_hash == prev->image_geometry_hash &&
            prev->image_version == curr->damage_base_version &&
            curr->image_version != prev->image_version && curr->image_damage.enabled &&
            clip_equal(&prev->bounds, &curr->bounds)) {
            dirty_tiles_mark_rect(dirty, &curr->image_damage);
            return 1;
        }
        if (prev->flat_rect && curr->flat_rect &&
            prev->appearance_hash == curr->appearance_hash)
        {
            dirty_tiles_mark_rect_difference(dirty, &prev->bounds, &curr->bounds);
            dirty_tiles_mark_rect_difference(dirty, &curr->bounds, &prev->bounds);
            return 1;
        }
        dirty_tiles_mark_rect(dirty, &prev->bounds);
        dirty_tiles_mark_rect(dirty, &curr->bounds);
        return 1;
    }

    return 0;
}

static void bb_rect_clip(int32_t x, int32_t y, uint32_t w, uint32_t h, kcolor c, uint8_t a);

static void bb_clear_region(const kgfx_clip_rect *clip, kcolor c)
{
    if (!clip || !clip->enabled)
        return;
    bb_rect_clip(clip->x0, clip->y0,
                 (uint32_t)(clip->x1 - clip->x0),
                 (uint32_t)(clip->y1 - clip->y0),
                 c, 255);
}

static void gpu_damage_add(gpu_render_rect *damage, uint8_t *dirty,
                           gpu_render_rect rect)
{
    uint32_t x1;
    uint32_t y1;
    uint32_t old_x1;
    uint32_t old_y1;

    if (!damage || !dirty || !rect.width || !rect.height ||
        rect.x >= FB.width || rect.y >= FB.height)
        return;
    if (rect.width > FB.width - rect.x)
        rect.width = FB.width - rect.x;
    if (rect.height > FB.height - rect.y)
        rect.height = FB.height - rect.y;
    if (!*dirty)
    {
        *damage = rect;
        *dirty = 1u;
        return;
    }
    x1 = rect.x + rect.width;
    y1 = rect.y + rect.height;
    old_x1 = damage->x + damage->width;
    old_y1 = damage->y + damage->height;
    if (rect.x > damage->x)
        rect.x = damage->x;
    if (rect.y > damage->y)
        rect.y = damage->y;
    if (x1 < old_x1)
        x1 = old_x1;
    if (y1 < old_y1)
        y1 = old_y1;
    *damage = (gpu_render_rect){rect.x, rect.y, x1 - rect.x, y1 - rect.y};
}

static void gpu_composition_damage_add(gpu_render_rect rect)
{
    const uint32_t cleanup_pad = 2u;

    if (!g_gpu_present_enabled)
        return;
    /* Composition primitives use an inclusive hardware scissor and raster
     * top-left rules.  Retire a tiny guard band around moved layers so the
     * old bottom/right outline cannot survive a boundary-rounding pixel. */
    if (rect.x > cleanup_pad)
    {
        rect.x -= cleanup_pad;
        rect.width += cleanup_pad;
    }
    else
    {
        rect.width += rect.x;
        rect.x = 0u;
    }
    if (rect.y > cleanup_pad)
    {
        rect.y -= cleanup_pad;
        rect.height += cleanup_pad;
    }
    else
    {
        rect.height += rect.y;
        rect.y = 0u;
    }
    if (rect.x < FB.width && rect.width < FB.width - rect.x)
    {
        uint32_t room = FB.width - rect.x - rect.width;
        rect.width += room < cleanup_pad ? room : cleanup_pad;
    }
    if (rect.y < FB.height && rect.height < FB.height - rect.y)
    {
        uint32_t room = FB.height - rect.y - rect.height;
        rect.height += room < cleanup_pad ? room : cleanup_pad;
    }
    gpu_damage_add(&g_gpu_frame_damage, &g_gpu_frame_dirty, rect);
}

static void gpu_base_damage_add(gpu_render_rect rect)
{
    if (!g_gpu_present_enabled)
        return;
    gpu_damage_add(&g_gpu_frame_damage, &g_gpu_frame_dirty, rect);
    gpu_damage_add(&g_gpu_base_damage, &g_gpu_base_dirty, rect);
}

static void present_full(void)
{
    if (!g_gpu_present_enabled) cpu_damage_add((gpu_render_rect){0,0,FB.width,FB.height});
    if (g_gpu_present_enabled)
    {
        gpu_base_damage_add((gpu_render_rect){0u, 0u, FB.width, FB.height});
        return;
    }
    uint32_t row_bytes = FB.pitch;

    for (uint32_t y = 0; y < FB.height; ++y)
    {
        void *dst_row = (void *)(FB.base + y * FB.pitch);
        const void *src_row = (const void *)(BB_ptr + y * BB_stride);
        kmemcpy64(dst_row, src_row, row_bytes);
    }
    KGFX_PERF_INC(present_bytes, (uint64_t)row_bytes * FB.height);
    KGFX_PERF_INC(flush_bytes, (uint64_t)FB.pitch * FB.height);
    kgfx_flush();
}

void kgfx_session_clear(kcolor background)
{
    g_have_prev_frame=0;
    uint32_t pixel = pack_rgb(background.r, background.g, background.b);
    if (!BB_ptr)
    {
        kgfx_fill(background);
        return;
    }
    for (uint32_t y = 0u; y < FB.height; ++y)
    {
        uint32_t *row = (uint32_t *)(BB_ptr + y * BB_stride);
        for (uint32_t x = 0u; x < FB.width; ++x)
            row[x] = pixel;
    }
}

void kgfx_panic_begin(kcolor background)
{
    kgfx_session_clear(background);
    if(BB_ptr)present_full();
}

void kgfx_panic_present(void)
{
    if (BB_ptr)
        present_full();
    else
        kgfx_flush();
}

static uint8_t present_region_raw(const kgfx_clip_rect *clip)
{
    if (g_gpu_present_enabled)
    {
        if (clip && clip->enabled)
        {
            gpu_base_damage_add((gpu_render_rect){
                (uint32_t)clip->x0, (uint32_t)clip->y0,
                (uint32_t)(clip->x1 - clip->x0),
                (uint32_t)(clip->y1 - clip->y0)});
        }
        return 0u;
    }
    if (!clip || !clip->enabled)
        return 0u;

    cpu_damage_add((gpu_render_rect){(uint32_t)clip->x0,(uint32_t)clip->y0,
        (uint32_t)(clip->x1-clip->x0),(uint32_t)(clip->y1-clip->y0)});

    uint32_t copy_bytes = (uint32_t)(clip->x1 - clip->x0) * 4u;
    uint8_t flushed = 0;

    for (int32_t y = clip->y0; y < clip->y1; ++y)
    {
        void *dst = (void *)(FB.base + (uint32_t)y * FB.pitch + (uint32_t)clip->x0 * 4u);
        const void *src = (const void *)(BB_ptr + (uint32_t)y * BB_stride + (uint32_t)clip->x0 * 4u);
        uintptr_t start = (uintptr_t)dst;

        kmemcpy64(dst, src, copy_bytes);
        kgfx_flush_range_raw(start, start + (uintptr_t)copy_bytes);
        KGFX_PERF_INC(present_bytes, copy_bytes);
        KGFX_PERF_INC(flush_bytes, copy_bytes);
        flushed = 1;
    }

    return flushed;
}

static void present_region(const kgfx_clip_rect *clip)
{
    uint8_t flushed = present_region_raw(clip);
    if (flushed)
        kgfx_flush_commit();
}

// blend a solid src color (sr,sg,sb,sa) over an existing packed dst pixel
static inline uint32_t blend_over(uint32_t dst, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa)
{
    if (sa == 255)
        return pack_rgb(sr, sg, sb) | (g_layer_alpha ? 0xff000000u : 0u);
    if (sa == 0)
        return dst;
    uint8_t dr, dg, db;
    unpack_rgb(dst, &dr, &dg, &db);
    uint32_t inv = (uint32_t)(255 - sa);
    uint32_t coverage = g_layer_alpha ? sa + ((dst >> 24) * inv + 127u) / 255u : 0u;
    uint8_t or = (uint8_t)((sr * sa + dr * inv + 127) / 255);
    uint8_t og = (uint8_t)((sg * sa + dg * inv + 127) / 255);
    uint8_t ob = (uint8_t)((sb * sa + db * inv + 127) / 255);
    return pack_rgb(or, og, ob) | (coverage << 24);
}

void kgfx_put_px_blend(int x, int y, kcolor c, uint8_t a)
{
    if (G_argb_target)
    {
        uint32_t *pixel = 0;
        uint32_t dst = 0u;
        uint32_t da = 0u;
        uint32_t out_a = 0u;
        uint32_t inv = 0u;
        uint32_t dr = 0u;
        uint32_t dg = 0u;
        uint32_t db = 0u;
        uint32_t out_r = 0u;
        uint32_t out_g = 0u;
        uint32_t out_b = 0u;

        if (a == 0u || x < 0 || y < 0 ||
            x >= (int32_t)G_argb_target_w || y >= (int32_t)G_argb_target_h)
            return;

        pixel = G_argb_target + (uint64_t)(uint32_t)y * G_argb_target_stride + (uint32_t)x;
        dst = *pixel;
        da = dst >> 24;
        dr = (dst >> 16) & 0xFFu;
        dg = (dst >> 8) & 0xFFu;
        db = dst & 0xFFu;
        inv = 255u - a;
        out_a = a + (da * inv + 127u) / 255u;
        if (!out_a)
        {
            *pixel = 0u;
            return;
        }

        out_r = ((uint32_t)c.r * a + (dr * da * inv + 127u) / 255u + out_a / 2u) / out_a;
        out_g = ((uint32_t)c.g * a + (dg * da * inv + 127u) / 255u + out_a / 2u) / out_a;
        out_b = ((uint32_t)c.b * a + (db * da * inv + 127u) / 255u + out_a / 2u) / out_a;
        *pixel = (out_a << 24) | (out_r << 16) | (out_g << 8) | out_b;
        return;
    }

    if (a == 0)
        return;
    if (x < 0 || y < 0 || x >= (int)FB.width || y >= (int)FB.height)
        return;
    if (bb_clip_reject_point(x, y))
        return;

    // Choose target: backbuffer if allocated, else front buffer
    uint8_t *base = BB_ptr ? BB_ptr : (uint8_t *)((uintptr_t)FB.base);
    uint8_t *p = base + (uint32_t)y * (BB_ptr ? BB_stride : FB.pitch) + (uint32_t)x * 4u;
    uint32_t *pix = (uint32_t *)p;
    if (g_layer_alpha) {
        *pix = blend_over(*pix, c.r, c.g, c.b, a);
        return;
    }

    if (a == 255)
    {
        *pix = ((uint32_t)c.r << sR) | ((uint32_t)c.g << sG) | ((uint32_t)c.b << sB);
        return;
    }

    // Blend src over dst
    uint8_t dr = (uint8_t)((*pix & mR) >> sR);
    uint8_t dg = (uint8_t)((*pix & mG) >> sG);
    uint8_t db = (uint8_t)((*pix & mB) >> sB);

    uint32_t inv = (uint32_t)(255 - a);
    uint8_t or_ = (uint8_t)((c.r * a + dr * inv + 127) / 255);
    uint8_t og = (uint8_t)((c.g * a + dg * inv + 127) / 255);
    uint8_t ob = (uint8_t)((c.b * a + db * inv + 127) / 255);

    *pix = ((uint32_t)or_ << sR) | ((uint32_t)og << sG) | ((uint32_t)ob << sB);
}

int kgfx_target_argb_begin(uint32_t *argb, uint32_t w, uint32_t h, uint32_t stride_px)
{
    if (!argb || !w || !h || stride_px < w || G_argb_target)
        return -1;
    G_argb_target = argb;
    G_argb_target_w = w;
    G_argb_target_h = h;
    G_argb_target_stride = stride_px;
    return 0;
}

void kgfx_target_argb_end(void)
{
    G_argb_target = 0;
    G_argb_target_w = 0u;
    G_argb_target_h = 0u;
    G_argb_target_stride = 0u;
}

int kgfx_capture_argb(uint32_t *dst, uint32_t dst_stride_px,
                      int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (!dst || dst_stride_px < w || !w || !h || !BB_ptr)
        return -1;
    if (x < 0 || y < 0 ||
        (uint64_t)(uint32_t)x + w > FB.width ||
        (uint64_t)(uint32_t)y + h > FB.height)
        return -1;

    for (uint32_t iy = 0u; iy < h; ++iy)
    {
        const uint32_t *src_row = (const uint32_t *)(BB_ptr + ((uint32_t)y + iy) * BB_stride) + (uint32_t)x;
        uint32_t *dst_row = dst + (uint64_t)iy * dst_stride_px;
        for (uint32_t ix = 0u; ix < w; ++ix)
        {
            uint32_t pixel = src_row[ix];
            uint32_t r = (pixel & mR) >> sR;
            uint32_t g = (pixel & mG) >> sG;
            uint32_t b = (pixel & mB) >> sB;
            dst_row[ix] = 0xFF000000u | (r << 16) | (g << 8) | b;
        }
    }
    return 0;
}

// fast span blender for a constant src color+alpha
static inline void bb_hspan_blend(int32_t y, int32_t x0, int32_t x1, uint8_t sr, uint8_t sg, uint8_t sb, uint8_t sa)
{
    if(g_gpu_ui_capture) {
        if(x0>x1){int32_t t=x0;x0=x1;x1=t;}
        kgfx_gpu_capture_rect(x0,y,(uint32_t)(x1-x0+1),1u,(kcolor){sr,sg,sb},sa);return;
    }
    if (!BB_ptr)
        return;
    if (y < 0 || y >= (int32_t)FB.height)
        return;
    if (g_bb_clip.enabled && (y < g_bb_clip.y0 || y >= g_bb_clip.y1))
        return;
    if (x0 > x1)
    {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
    }
    if (x1 < 0 || x0 >= (int32_t)FB.width)
        return;
    if (x0 < 0)
        x0 = 0;
    if (x1 >= (int32_t)FB.width)
        x1 = (int32_t)FB.width - 1;
    if (g_bb_clip.enabled)
    {
        if (x0 < g_bb_clip.x0)
            x0 = g_bb_clip.x0;
        if (x1 >= g_bb_clip.x1)
            x1 = g_bb_clip.x1 - 1;
    }
    if (x0 > x1)
        return;

    uint32_t *row = (uint32_t *)(BB_ptr + (uint32_t)y * BB_stride + (uint32_t)x0 * 4u);
    uint32_t count = (uint32_t)(x1 - x0 + 1);

    if (sa == 255)
    {
        uint32_t px = pack_rgb(sr, sg, sb) | (g_layer_alpha ? (uint32_t)sa << 24 : 0u);
        kgfx_store_u32_repeat(row, px, count);
        return;
    }
    if (sa == 0)
        return;

    for (uint32_t i = 0; i < count; ++i)
    {
        row[i] = blend_over(row[i], sr, sg, sb, sa);
    }
}

/* ---------- draw helpers (clipped) ---------- */

static void bb_clear(kcolor c)
{
    uint32_t px = kgfx_pack(c);
    for (uint32_t y = 0; y < FB.height; ++y)
    {
        uint32_t *row = (uint32_t *)(BB_ptr + y * BB_stride);
        kgfx_store_u32_repeat(row, px, FB.width);
    }
}

static void bb_rect_clip(int32_t x, int32_t y, uint32_t w, uint32_t h, kcolor c, uint8_t a)
{
    if(g_gpu_ui_capture){kgfx_gpu_capture_rect(x,y,w,h,c,a);return;}
    kgfx_clip_rect rect_clip = {0, 0, 0, 0, 1};

    if (!BB_ptr || !FB.width || !FB.height)
        return;
    int32_t x0 = x, y0 = y, x1 = x + (int32_t)w, y1 = y + (int32_t)h;
    if (g_bb_clip.enabled)
    {
        rect_clip = g_bb_clip;
        if (!clip_intersect(&rect_clip, &(kgfx_clip_rect){x0, y0, x1, y1, 1}))
            return;
        x0 = rect_clip.x0;
        y0 = rect_clip.y0;
        x1 = rect_clip.x1;
        y1 = rect_clip.y1;
    }
    if (x0 < 0)
        x0 = 0;
    if (y0 < 0)
        y0 = 0;
    if (x1 > (int32_t)FB.width)
        x1 = (int32_t)FB.width;
    if (y1 > (int32_t)FB.height)
        y1 = (int32_t)FB.height;
    if (x1 <= x0 || y1 <= y0)
        return;

    for (int32_t yy = y0; yy < y1; ++yy)
    {
        bb_hspan_blend(yy, x0, x1 - 1, c.r, c.g, c.b, a);
    }
}


// draw a horizontal span [x0, x1] at row y, fully clipped
static inline void bb_hspan_clip(int32_t y, int32_t x0, int32_t x1, uint32_t px)
{
    if (!BB_ptr)
        return;
    if (y < 0 || y >= (int32_t)FB.height)
        return;
    if (g_bb_clip.enabled && (y < g_bb_clip.y0 || y >= g_bb_clip.y1))
        return;
    if (x0 > x1)
    {
        int32_t t = x0;
        x0 = x1;
        x1 = t;
    }

    if (x1 < 0 || x0 >= (int32_t)FB.width)
        return;
    if (x0 < 0)
        x0 = 0;
    if (x1 >= (int32_t)FB.width)
        x1 = (int32_t)FB.width - 1;
    if (g_bb_clip.enabled)
    {
        if (x0 < g_bb_clip.x0)
            x0 = g_bb_clip.x0;
        if (x1 >= g_bb_clip.x1)
            x1 = g_bb_clip.x1 - 1;
    }
    if (x0 > x1)
        return;

    uint32_t count = (uint32_t)(x1 - x0 + 1);
    uint32_t *row = (uint32_t *)(BB_ptr + (uint32_t)y * BB_stride + (uint32_t)x0 * 4u);
    kgfx_store_u32_repeat(row, px, count);
}

static inline void bb_blit_argb32_pixel(uint32_t *dst, uint32_t sp, uint8_t global_alpha)
{
    uint8_t sa = (uint8_t)(sp >> 24);

    if (sa == 0)
        return;

    if (global_alpha == 255 && sa == 255)
    {
        *dst = (sp & 0x00FFFFFFu) | 0xFF000000u;
        return;
    }

    {
        uint16_t aa = (uint16_t)sa * (uint16_t)global_alpha + 127u;
        uint8_t a = (uint8_t)(aa / 255u);
        uint8_t sr = (uint8_t)(sp >> 16);
        uint8_t sg = (uint8_t)(sp >> 8);
        uint8_t sb = (uint8_t)sp;

        if (a == 0)
            return;

        *dst = blend_over(*dst, sr, sg, sb, a);
    }
}

#if KGFX_USE_AA64_NEON
static inline uint8_t kgfx_neon_u32x4_all(uint32x4_t lanes)
{
    uint32x2_t both = vand_u32(vget_low_u32(lanes), vget_high_u32(lanes));
    return (uint8_t)((vget_lane_u32(both, 0) & vget_lane_u32(both, 1)) == 0xFFFFFFFFu);
}

static uint32_t bb_blit_argb32_opaque_neon(uint32_t *drow, const uint32_t *srow, uint32_t copy_w)
{
    const uint32x4_t alpha_mask = vdupq_n_u32(0xFF000000u);
    const uint32x4_t rgb_mask = vdupq_n_u32(0x00FFFFFFu);
    const uint32x4_t zero = vdupq_n_u32(0u);
    uint32_t ix = 0;

    for (; ix + 4u <= copy_w; ix += 4u)
    {
        uint32x4_t src = vld1q_u32(srow + ix);
        uint32x4_t alpha = vandq_u32(src, alpha_mask);

        if (kgfx_neon_u32x4_all(vceqq_u32(alpha, alpha_mask)))
        {
            vst1q_u32(drow + ix, vorrq_u32(vandq_u32(src, rgb_mask), alpha_mask));
            continue;
        }

        if (kgfx_neon_u32x4_all(vceqq_u32(alpha, zero)))
            continue;

        bb_blit_argb32_pixel(drow + ix, srow[ix], 255);
        bb_blit_argb32_pixel(drow + ix + 1u, srow[ix + 1u], 255);
        bb_blit_argb32_pixel(drow + ix + 2u, srow[ix + 2u], 255);
        bb_blit_argb32_pixel(drow + ix + 3u, srow[ix + 3u], 255);
    }

    return ix;
}
#endif

typedef struct
{
    const uint8_t *src;
    uint8_t *dst;
    uint32_t src_stride_bytes;
    uint32_t dst_stride_bytes;
    uint32_t copy_w;
    uint32_t y0;
    uint32_t y1;
    uint8_t global_alpha;
    uint8_t opaque_source;
} kgfx_blit_job_ctx;

static void kgfx_blit_rows(kgfx_blit_job_ctx *ctx)
{
    if (!ctx || !ctx->src || !ctx->dst || !ctx->copy_w || ctx->y0 >= ctx->y1)
        return;

    for (uint32_t iy = ctx->y0; iy < ctx->y1; ++iy)
    {
        const uint8_t *src8 = ctx->src + (uint64_t)iy * ctx->src_stride_bytes;
        uint8_t *dst8 = ctx->dst + (uint64_t)iy * ctx->dst_stride_bytes;

        if (ctx->opaque_source)
        {
            if (g_layer_alpha) {
                for (uint32_t x=0; x<ctx->copy_w; ++x)
                    ((uint32_t *)dst8)[x] = ((const uint32_t *)src8)[x] | 0xff000000u;
            } else kmemcpy64(dst8, src8, ctx->copy_w * 4u);
            continue;
        }

        {
            const uint32_t *srow = (const uint32_t *)src8;
            uint32_t *drow = (uint32_t *)dst8;
            uint32_t ix = 0u;
#if KGFX_USE_AA64_NEON
            if (ctx->global_alpha == 255u)
                ix = bb_blit_argb32_opaque_neon(drow, srow, ctx->copy_w);
#endif
            for (; ix < ctx->copy_w; ++ix)
                bb_blit_argb32_pixel(drow + ix, srow[ix], ctx->global_alpha);
        }
    }
    // Retained layers publish each dirty run once after all objects are drawn.
    if (g_render_filter_mode == 2u) return;
    asm_dma_clean_range(ctx->dst + (uint64_t)ctx->y0 * ctx->dst_stride_bytes,
                        (uint64_t)(ctx->y1 - ctx->y0 - 1u) *
                            ctx->dst_stride_bytes +
                            (uint64_t)ctx->copy_w * 4u);
}

static void kgfx_blit_job_worker(void *arg)
{
    kgfx_blit_job_ctx *ctx = (kgfx_blit_job_ctx *)arg;
    asm_dma_invalidate_range(ctx, sizeof(*ctx));
    kgfx_blit_rows(ctx);
}

/* A large retained image is the common case while moving Image Editor,
 * Terminal visual mode, and screenshot overlays.  Rows are independent, so
 * use the SMP work queue while preserving strict object/z ordering by joining
 * before the caller advances to the next scene object. */
static void kgfx_blit_rows_parallel(const uint8_t *src, uint32_t src_stride_bytes,
                                    uint8_t *dst, uint32_t dst_stride_bytes,
                                    uint32_t copy_w, uint32_t copy_h,
                                    uint8_t global_alpha, uint8_t opaque_source)
{
    smp_snapshot smp;
    kgfx_blit_job_ctx ctxs[KGFX_PARALLEL_MAX_JOBS];
    uint32_t jobs[KGFX_PARALLEL_MAX_JOBS] = {0};
    uint32_t worker_jobs;
    uint32_t main_rows;

    smp_get_snapshot(&smp);
    /* Keep the two large boot-time redraws deterministic. They happen while
     * the desktop and input stacks are still being constructed and provide
     * no interactive latency benefit from fan-out. */
    if (!KGFX_PARALLEL_BLIT || !smp.worker_count ||
        g_rendered_frame_count < 2u ||
        (uint64_t)copy_w * copy_h < KGFX_PARALLEL_MIN_PIXELS)
    {
        ctxs[0] = (kgfx_blit_job_ctx){src, dst, src_stride_bytes, dst_stride_bytes,
                                      copy_w, 0u, copy_h, global_alpha, opaque_source};
        kgfx_blit_rows(&ctxs[0]);
        return;
    }

    worker_jobs = smp.worker_count;
    if (worker_jobs > KGFX_PARALLEL_MAX_JOBS - 1u)
        worker_jobs = KGFX_PARALLEL_MAX_JOBS - 1u;
    if (worker_jobs > copy_h / 32u)
        worker_jobs = copy_h / 32u;
    if (!worker_jobs)
        worker_jobs = 1u;
    main_rows = (copy_h + worker_jobs) / (worker_jobs + 1u);
    if (main_rows < 8u)
        main_rows = 8u;
    if (main_rows > copy_h)
        main_rows = copy_h;

    ctxs[0] = (kgfx_blit_job_ctx){src, dst, src_stride_bytes, dst_stride_bytes,
                                  copy_w, 0u, main_rows, global_alpha, opaque_source};
    for (uint32_t i = 0u; i < worker_jobs; ++i)
    {
        uint32_t y0 = main_rows +
            (uint32_t)(((uint64_t)(copy_h - main_rows) * i) / worker_jobs);
        uint32_t y1 = main_rows +
            (uint32_t)(((uint64_t)(copy_h - main_rows) * (i + 1u)) / worker_jobs);
        ctxs[i + 1u] = (kgfx_blit_job_ctx){src, dst, src_stride_bytes, dst_stride_bytes,
                                           copy_w, y0, y1, global_alpha, opaque_source};
        if (y1 <= y0)
            continue;
        asm_dma_clean_range(&ctxs[i + 1u], sizeof(ctxs[i + 1u]));
        if (kwork_submit(kgfx_blit_job_worker, &ctxs[i + 1u],
                         KWORK_SUBMIT_REQUIRE_REMOTE | KWORK_SUBMIT_QUIET,
                         &jobs[i]) != 0)
        {
            jobs[i] = 0u;
            kgfx_blit_rows(&ctxs[i + 1u]);
        }
    }
    kgfx_blit_rows(&ctxs[0]);

    for (uint32_t polls = 0u;; ++polls)
    {
        uint32_t pending = 0u;
        for (uint32_t i = 0u; i < worker_jobs; ++i)
        {
            uint32_t status = jobs[i] ? kwork_status(jobs[i]) : KWORK_STATUS_DONE;
            if (status == KWORK_STATUS_QUEUED || status == KWORK_STATUS_RUNNING)
                ++pending;
        }
        if (!pending)
            break;
        /* kwork_status() invalidates the complete shared queue. Polling it
         * continuously can monopolize the cache fabric while remote cores
         * are cleaning multi-megabyte outputs. Give workers a meaningful
         * execution window and only re-send SEV occasionally. */
        if ((polls & 63u) == 0u)
            smp_signal_workers();
        for (uint32_t spin = 0u; spin < 2048u; ++spin)
            asm_relax();
    }
    for (uint32_t i = 0u; i < worker_jobs; ++i)
    {
        uint32_t status = jobs[i] ? kwork_status(jobs[i]) : KWORK_STATUS_DONE;
        if (jobs[i] && status != KWORK_STATUS_DONE)
            kgfx_blit_rows(&ctxs[i + 1u]);
    }
    asm_dma_invalidate_range(dst, (uint64_t)(copy_h - 1u) * dst_stride_bytes +
                                  (uint64_t)copy_w * 4u);
}

static void bb_blit_argb32_clip(int32_t x, int32_t y,
                                uint32_t w, uint32_t h,
                                const uint32_t *src_argb, uint32_t src_stride_px,
                                uint8_t global_alpha)
{
    if(g_gpu_ui_capture){kgfx_gpu_capture_image(x,y,w,h,src_argb,src_stride_px,global_alpha,0u);return;}
    if (!BB_ptr || !src_argb || w == 0 || h == 0 || global_alpha == 0)
        return;

    if (src_stride_px < w)
        return; // prevents out-of-bounds row reads

    // Clip against screen
    int32_t x0 = x;
    int32_t y0 = y;
    int32_t x1 = x + (int32_t)w;
    int32_t y1 = y + (int32_t)h;

    if (x1 <= 0 || y1 <= 0 || x0 >= (int32_t)FB.width || y0 >= (int32_t)FB.height)
        return;
    if (g_bb_clip.enabled &&
        (x1 <= g_bb_clip.x0 || y1 <= g_bb_clip.y0 || x0 >= g_bb_clip.x1 || y0 >= g_bb_clip.y1))
        return;

    int32_t cx0 = (x0 < 0) ? 0 : x0;
    int32_t cy0 = (y0 < 0) ? 0 : y0;
    int32_t cx1 = (x1 > (int32_t)FB.width) ? (int32_t)FB.width : x1;
    int32_t cy1 = (y1 > (int32_t)FB.height) ? (int32_t)FB.height : y1;
    if (g_bb_clip.enabled)
    {
        if (cx0 < g_bb_clip.x0)
            cx0 = g_bb_clip.x0;
        if (cy0 < g_bb_clip.y0)
            cy0 = g_bb_clip.y0;
        if (cx1 > g_bb_clip.x1)
            cx1 = g_bb_clip.x1;
        if (cy1 > g_bb_clip.y1)
            cy1 = g_bb_clip.y1;
    }
    if (cx1 <= cx0 || cy1 <= cy0)
        return;

    uint32_t copy_w = (uint32_t)(cx1 - cx0);
    uint32_t copy_h = (uint32_t)(cy1 - cy0);

    // Offsets into source
    uint32_t sx0 = (uint32_t)(cx0 - x0);
    uint32_t sy0 = (uint32_t)(cy0 - y0);

    kgfx_blit_rows_parallel(
        (const uint8_t *)(src_argb + (uint64_t)sy0 * src_stride_px + sx0),
        src_stride_px * 4u,
        BB_ptr + (uint32_t)cy0 * BB_stride + (uint32_t)cx0 * 4u,
        BB_stride, copy_w, copy_h, global_alpha, 0u);
}

static void bb_blit_argb32_opaque_source_clip(int32_t x, int32_t y,
                                              uint32_t w, uint32_t h,
                                              const uint32_t *src_argb,
                                              uint32_t src_stride_px)
{
    if(g_gpu_ui_capture){kgfx_gpu_capture_image(x,y,w,h,src_argb,src_stride_px,255u,1u);return;}
    if (!BB_ptr || !src_argb || w == 0 || h == 0)
        return;

    if (src_stride_px < w)
        return;

    int32_t x0 = x;
    int32_t y0 = y;
    int32_t x1 = x + (int32_t)w;
    int32_t y1 = y + (int32_t)h;

    if (x1 <= 0 || y1 <= 0 || x0 >= (int32_t)FB.width || y0 >= (int32_t)FB.height)
        return;
    if (g_bb_clip.enabled &&
        (x1 <= g_bb_clip.x0 || y1 <= g_bb_clip.y0 || x0 >= g_bb_clip.x1 || y0 >= g_bb_clip.y1))
        return;

    int32_t cx0 = (x0 < 0) ? 0 : x0;
    int32_t cy0 = (y0 < 0) ? 0 : y0;
    int32_t cx1 = (x1 > (int32_t)FB.width) ? (int32_t)FB.width : x1;
    int32_t cy1 = (y1 > (int32_t)FB.height) ? (int32_t)FB.height : y1;

    if (g_bb_clip.enabled)
    {
        if (cx0 < g_bb_clip.x0)
            cx0 = g_bb_clip.x0;
        if (cy0 < g_bb_clip.y0)
            cy0 = g_bb_clip.y0;
        if (cx1 > g_bb_clip.x1)
            cx1 = g_bb_clip.x1;
        if (cy1 > g_bb_clip.y1)
            cy1 = g_bb_clip.y1;
    }

    if (cx1 <= cx0 || cy1 <= cy0)
        return;

    uint32_t copy_w = (uint32_t)(cx1 - cx0);
    uint32_t copy_h = (uint32_t)(cy1 - cy0);
    uint32_t sx0 = (uint32_t)(cx0 - x0);
    uint32_t sy0 = (uint32_t)(cy0 - y0);
    uint32_t copy_bytes = copy_w * 4u;

    (void)copy_bytes;
    kgfx_blit_rows_parallel(
        (const uint8_t *)(src_argb + (uint64_t)sy0 * src_stride_px + sx0),
        src_stride_px * 4u,
        BB_ptr + (uint32_t)cy0 * BB_stride + (uint32_t)cx0 * 4u,
        BB_stride, copy_w, copy_h, 255u, 1u);
}

static inline uint8_t lerp_u8(uint8_t a, uint8_t b, uint32_t t256)
{
    return (uint8_t)(((uint32_t)a * (256u - t256) + (uint32_t)b * t256 + 128u) >> 8);
}

#include "image_step.h"
static inline uint32_t sample_argb32_nearest(const uint32_t *src_argb,
                                             uint32_t src_w, uint32_t src_h,
                                             uint32_t src_stride_px,
                                             uint32_t fx16, uint32_t fy16)
{
    uint32_t sx = fx16 >> 16;
    uint32_t sy = fy16 >> 16;

    if (sx >= src_w)
        sx = src_w - 1u;
    if (sy >= src_h)
        sy = src_h - 1u;

    return src_argb[(uint64_t)sy * src_stride_px + sx];
}

static inline uint32_t sample_argb32_bilinear(const uint32_t *src_argb,
                                              uint32_t src_w, uint32_t src_h,
                                              uint32_t src_stride_px,
                                              uint32_t fx16, uint32_t fy16)
{
    uint32_t sx0 = fx16 >> 16;
    uint32_t sy0 = fy16 >> 16;
    uint32_t sx1 = sx0 + 1u;
    uint32_t sy1 = sy0 + 1u;
    uint32_t tx = (fx16 >> 8) & 0xFFu;
    uint32_t ty = (fy16 >> 8) & 0xFFu;
    uint32_t p00 = 0;
    uint32_t p10 = 0;
    uint32_t p01 = 0;
    uint32_t p11 = 0;
    uint8_t a0 = 0, r0 = 0, g0 = 0, b0 = 0;
    uint8_t a1 = 0, r1 = 0, g1 = 0, b1 = 0;

    if (sx0 >= src_w)
        sx0 = src_w - 1u;
    if (sy0 >= src_h)
        sy0 = src_h - 1u;
    if (sx1 >= src_w)
        sx1 = src_w - 1u;
    if (sy1 >= src_h)
        sy1 = src_h - 1u;

    p00 = src_argb[(uint64_t)sy0 * src_stride_px + sx0];
    p10 = src_argb[(uint64_t)sy0 * src_stride_px + sx1];
    p01 = src_argb[(uint64_t)sy1 * src_stride_px + sx0];
    p11 = src_argb[(uint64_t)sy1 * src_stride_px + sx1];

    a0 = lerp_u8((uint8_t)(p00 >> 24), (uint8_t)(p10 >> 24), tx);
    r0 = lerp_u8((uint8_t)(p00 >> 16), (uint8_t)(p10 >> 16), tx);
    g0 = lerp_u8((uint8_t)(p00 >> 8), (uint8_t)(p10 >> 8), tx);
    b0 = lerp_u8((uint8_t)p00, (uint8_t)p10, tx);

    a1 = lerp_u8((uint8_t)(p01 >> 24), (uint8_t)(p11 >> 24), tx);
    r1 = lerp_u8((uint8_t)(p01 >> 16), (uint8_t)(p11 >> 16), tx);
    g1 = lerp_u8((uint8_t)(p01 >> 8), (uint8_t)(p11 >> 8), tx);
    b1 = lerp_u8((uint8_t)p01, (uint8_t)p11, tx);

    return ((uint32_t)lerp_u8(a0, a1, ty) << 24) |
           ((uint32_t)lerp_u8(r0, r1, ty) << 16) |
           ((uint32_t)lerp_u8(g0, g1, ty) << 8) |
           (uint32_t)lerp_u8(b0, b1, ty);
}

typedef struct
{
    const uint32_t *src_argb;
    uint32_t src_w;
    uint32_t src_h;
    uint32_t src_stride_px;
    uint32_t *dst_argb;
    uint32_t dst_w;
    uint32_t dst_h;
    uint32_t step_x;
    uint32_t step_y;
    uint32_t y0;
    uint32_t y1;
    uint8_t sample_mode;
    uint8_t global_alpha;
    uint8_t opaque;
} kgfx_scale_job_ctx;

static void kgfx_scale_rows(kgfx_scale_job_ctx *ctx)
{
    uint8_t opaque = 1u;

    if (!ctx || !ctx->src_argb || !ctx->dst_argb || ctx->y0 >= ctx->y1 ||
        !ctx->src_w || !ctx->src_h || !ctx->dst_w || !ctx->dst_h)
        return;

    for (uint32_t iy = ctx->y0; iy < ctx->y1; ++iy)
    {
        uint32_t fy16 = iy * ctx->step_y;
        uint32_t *drow = ctx->dst_argb + (uint64_t)iy * ctx->dst_w;

        for (uint32_t ix = 0; ix < ctx->dst_w; ++ix)
        {
            uint32_t fx16 = ix * ctx->step_x;
            uint32_t sp = ctx->sample_mode==KGFX_IMAGE_SAMPLE_SHARP ?
                image_sharp_argb(ctx->src_argb,ctx->src_w,ctx->src_h,ctx->src_stride_px,
                                 ctx->dst_w,ctx->dst_h,ix,iy) :
                          (ctx->sample_mode == KGFX_IMAGE_SAMPLE_BILINEAR)
                              ? sample_argb32_bilinear(ctx->src_argb, ctx->src_w, ctx->src_h,
                                                       ctx->src_stride_px, fx16, fy16)
                              : sample_argb32_nearest(ctx->src_argb, ctx->src_w, ctx->src_h,
                                                      ctx->src_stride_px, fx16, fy16);

            if (ctx->global_alpha != 255u)
            {
                uint8_t sa = (uint8_t)(sp >> 24);
                uint8_t a = (uint8_t)(((uint16_t)sa * (uint16_t)ctx->global_alpha + 127u) / 255u);
                sp = (sp & 0x00FFFFFFu) | ((uint32_t)a << 24);
            }

            if ((uint8_t)(sp >> 24) != 255u)
                opaque = 0u;
            drow[ix] = sp;
        }
    }

    ctx->opaque = opaque;
    asm_dma_clean_range(ctx->dst_argb + (uint64_t)ctx->y0 * ctx->dst_w,
                        (uint64_t)(ctx->y1 - ctx->y0) * ctx->dst_w * 4ull);
    asm_dma_clean_range(ctx, sizeof(*ctx));
}

static void kgfx_scale_job_worker(void *arg)
{
    kgfx_scale_job_ctx *ctx = (kgfx_scale_job_ctx *)arg;
    asm_dma_invalidate_range(ctx, sizeof(*ctx));
    kgfx_scale_rows(ctx);
}

static uint8_t kgfx_scale_rows_parallel(const uint32_t *src_argb,
                                        uint32_t src_w, uint32_t src_h,
                                        uint32_t src_stride_px,
                                        uint32_t *dst_argb,
                                        uint32_t dst_w, uint32_t dst_h,
                                        uint32_t step_x, uint32_t step_y,
                                        uint8_t sample_mode,
                                        uint8_t global_alpha)
{
    smp_snapshot smp;
    kgfx_scale_job_ctx ctxs[KGFX_PARALLEL_MAX_JOBS];
    uint32_t jobs[KGFX_PARALLEL_MAX_JOBS];
    uint32_t job_count = 0u;
    uint32_t worker_jobs = 0u;
    uint32_t main_rows = 0u;
    uint32_t submitted = 0u;
    uint32_t wait_spins = 0u;
    uint8_t opaque = 1u;

    smp_get_snapshot(&smp);
    /* The work queue cannot currently cancel or safely join jobs whose
     * contexts live on this stack.  Keep scaled-cache construction on the
     * caller for the same reason as ordinary image blits: a delayed worker
     * during the boot wallpaper render can otherwise hold the kernel before
     * it ever reaches the desktop loop (or race the fallback copy). */
    if (!KGFX_PARALLEL_BLIT || !smp.worker_count ||
        (uint64_t)dst_w * dst_h < KGFX_PARALLEL_MIN_PIXELS)
    {
        ctxs[0] = (kgfx_scale_job_ctx){src_argb, src_w, src_h, src_stride_px,
                                       dst_argb, dst_w, dst_h, step_x, step_y,
                                       0u, dst_h, sample_mode, global_alpha, 1u};
        kgfx_scale_rows(&ctxs[0]);
        return ctxs[0].opaque;
    }

    worker_jobs = smp.worker_count;
    if (worker_jobs > KGFX_PARALLEL_MAX_JOBS - 1u)
        worker_jobs = KGFX_PARALLEL_MAX_JOBS - 1u;
    if (worker_jobs > dst_h / 32u)
        worker_jobs = dst_h / 32u;
    if (!worker_jobs)
        worker_jobs = 1u;
    job_count = worker_jobs + 1u;
    main_rows = (dst_h + job_count - 1u) / job_count;
    if (main_rows < 8u)
        main_rows = 8u;
    if (main_rows > dst_h)
        main_rows = dst_h;

    ctxs[0] = (kgfx_scale_job_ctx){src_argb, src_w, src_h, src_stride_px,
                                   dst_argb, dst_w, dst_h, step_x, step_y,
                                   0u, main_rows, sample_mode, global_alpha, 1u};

    for (uint32_t i = 0u; i < worker_jobs; ++i)
    {
        uint32_t y0 = main_rows + (uint32_t)(((uint64_t)(dst_h - main_rows) * i) / worker_jobs);
        uint32_t y1 = main_rows + (uint32_t)(((uint64_t)(dst_h - main_rows) * (i + 1u)) / worker_jobs);
        jobs[i] = 0u;
        ctxs[i + 1u] = (kgfx_scale_job_ctx){src_argb, src_w, src_h, src_stride_px,
                                            dst_argb, dst_w, dst_h, step_x, step_y,
                                            y0, y1, sample_mode, global_alpha, 1u};
        if (y1 <= y0)
            continue;
        asm_dma_clean_range(&ctxs[i + 1u], sizeof(ctxs[i + 1u]));
        if (kwork_submit(kgfx_scale_job_worker, &ctxs[i + 1u],
                         KWORK_SUBMIT_REQUIRE_REMOTE | KWORK_SUBMIT_QUIET, &jobs[i]) == 0 && jobs[i])
            ++submitted;
        else
        {
            kgfx_scale_rows(&ctxs[i + 1u]);
            jobs[i] = 0u;
        }
    }

    kgfx_scale_rows(&ctxs[0]);

    for (;;)
    {
        uint32_t pending = 0u;
        for (uint32_t i = 0u; i < worker_jobs; ++i)
        {
            uint32_t status;
            if (!jobs[i])
                continue;
            status = kwork_status(jobs[i]);
            if (status == KWORK_STATUS_QUEUED || status == KWORK_STATUS_RUNNING)
                ++pending;
        }
        if (!pending)
            break;
        smp_signal_workers();
        asm_relax();
        if (++wait_spins > 1000000u)
        {
            for (uint32_t i = 0u; i < worker_jobs; ++i)
            {
                uint32_t status;
                if (!jobs[i])
                    continue;
                status = kwork_status(jobs[i]);
                if (status == KWORK_STATUS_QUEUED || status == KWORK_STATUS_RUNNING)
                    kgfx_scale_rows(&ctxs[i + 1u]);
            }
            break;
        }
    }

    (void)submitted;
    if (!ctxs[0].opaque)
        opaque = 0u;
    for (uint32_t i = 0u; i < worker_jobs; ++i)
    {
        uint32_t status;
        asm_dma_invalidate_range(&ctxs[i + 1u], sizeof(ctxs[i + 1u]));
        status = jobs[i] ? kwork_status(jobs[i]) : KWORK_STATUS_DONE;
        if (jobs[i] && status != KWORK_STATUS_DONE)
            kgfx_scale_rows(&ctxs[i + 1u]);
        if (!ctxs[i + 1u].opaque)
            opaque = 0u;
    }
    asm_dma_invalidate_range(dst_argb, (uint64_t)dst_w * dst_h * 4ull);
    return opaque;
}

static kgfx_image_cache *kgfx_image_cache_ensure_scaled(uint16_t obj_idx,
                                                        const uint32_t *src_argb,
                                                        uint32_t src_w, uint32_t src_h,
                                                        uint32_t src_stride_px,
                                                        uint32_t dst_w, uint32_t dst_h,
                                                        uint32_t content_version,
                                                        uint8_t sample_mode,
                                                        uint8_t global_alpha)
{
    kgfx_image_cache *cache = 0;
    uint64_t px_count = 0;
    uint64_t bytes = 0;
    uint64_t pages = 0;
    uint32_t step_x = 0;
    uint32_t step_y = 0;
    uint8_t opaque = 1u;

    if (obj_idx >= KGFX_MAX_OBJS || !src_argb || !src_w || !src_h || !dst_w || !dst_h)
        return 0;
    if (src_stride_px < src_w || global_alpha == 0u)
        return 0;

    cache = &g_image_cache[obj_idx];
    if (cache->valid &&
        kgfx_image_cache_key_matches(cache, src_argb, src_w, src_h, src_stride_px,
                                     dst_w, dst_h, content_version, sample_mode, global_alpha))
    {
        KGFX_PERF_INC(scaled_cache_hits, 1);
        return cache;
    }
    if (cache->alloc_failed &&
        kgfx_image_cache_key_matches(cache, src_argb, src_w, src_h, src_stride_px,
                                     dst_w, dst_h, content_version, sample_mode, global_alpha))
    {
        return 0;
    }

    kgfx_image_cache_invalidate(obj_idx);
    cache = &g_image_cache[obj_idx];
    kgfx_image_cache_store_key(cache, src_argb, src_w, src_h, src_stride_px,
                               dst_w, dst_h, content_version, sample_mode, global_alpha);

    px_count = (uint64_t)dst_w * (uint64_t)dst_h;
    bytes = px_count * 4ull;
    if (px_count == 0ull || bytes / 4ull != px_count || bytes > KGFX_IMAGE_CACHE_MAX_BYTES)
    {
        cache->alloc_failed = 1u;
        KGFX_PERF_INC(scaled_cache_misses, 1);
        return 0;
    }

    pages = (bytes + 4095ull) >> 12;
    cache->pixels = (uint32_t *)pmem_alloc_pages(pages);
    if (!cache->pixels)
    {
        cache->pages = 0;
        cache->alloc_failed = 1u;
        KGFX_PERF_INC(scaled_cache_misses, 1);
        return 0;
    }

    cache->pages = pages;
    step_x = image_step16(src_w,dst_w,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);
    step_y = image_step16(src_h,dst_h,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);

    opaque = kgfx_scale_rows_parallel(src_argb, src_w, src_h, src_stride_px,
                                      cache->pixels, dst_w, dst_h,
                                      step_x, step_y, sample_mode, global_alpha);

    cache->valid = 1u;
    cache->opaque = opaque;
    cache->alloc_failed = 0u;
    KGFX_PERF_INC(scaled_cache_misses, 1);
    KGFX_PERF_INC(scaled_cache_pixels, px_count);
    return cache;
}

static void bb_blit_argb32_scaled_clip(int32_t x, int32_t y,
                                       uint32_t dst_w, uint32_t dst_h,
                                       const uint32_t *src_argb,
                                       uint32_t src_w, uint32_t src_h,
                                       uint32_t src_stride_px,
                                       uint8_t global_alpha,
                                       uint8_t sample_mode)
{
    int32_t x0 = 0;
    int32_t y0 = 0;
    int32_t x1 = 0;
    int32_t y1 = 0;
    uint32_t cx0 = 0;
    uint32_t cy0 = 0;
    uint32_t copy_w = 0;
    uint32_t copy_h = 0;
    uint32_t step_x = 0;
    uint32_t step_y = 0;

    if (!BB_ptr || !src_argb || dst_w == 0 || dst_h == 0 || src_w == 0 || src_h == 0 || global_alpha == 0)
        return;

    if (src_stride_px < src_w)
        return;

    x0 = x;
    y0 = y;
    x1 = x + (int32_t)dst_w;
    y1 = y + (int32_t)dst_h;

    if (x1 <= 0 || y1 <= 0 || x0 >= (int32_t)FB.width || y0 >= (int32_t)FB.height)
        return;
    if (g_bb_clip.enabled &&
        (x1 <= g_bb_clip.x0 || y1 <= g_bb_clip.y0 || x0 >= g_bb_clip.x1 || y0 >= g_bb_clip.y1))
        return;

    cx0 = (uint32_t)((x0 < 0) ? 0 : x0);
    cy0 = (uint32_t)((y0 < 0) ? 0 : y0);
    x1 = (x1 > (int32_t)FB.width) ? (int32_t)FB.width : x1;
    y1 = (y1 > (int32_t)FB.height) ? (int32_t)FB.height : y1;
    if (g_bb_clip.enabled)
    {
        if ((int32_t)cx0 < g_bb_clip.x0)
            cx0 = (uint32_t)g_bb_clip.x0;
        if ((int32_t)cy0 < g_bb_clip.y0)
            cy0 = (uint32_t)g_bb_clip.y0;
        if (x1 > g_bb_clip.x1)
            x1 = g_bb_clip.x1;
        if (y1 > g_bb_clip.y1)
            y1 = g_bb_clip.y1;
    }
    if (x1 <= (int32_t)cx0 || y1 <= (int32_t)cy0)
        return;

    copy_w = (uint32_t)(x1 - (int32_t)cx0);
    copy_h = (uint32_t)(y1 - (int32_t)cy0);
    step_x = image_step16(src_w,dst_w,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);
    step_y = image_step16(src_h,dst_h,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);

    for (uint32_t iy = 0; iy < copy_h; ++iy)
    {
        uint8_t *drow8 = BB_ptr + (cy0 + iy) * BB_stride + cx0 * 4u;
        uint32_t *drow = (uint32_t *)drow8;
        uint32_t fy16 = ((uint32_t)(((int32_t)cy0 + (int32_t)iy - y) < 0 ? 0 : ((int32_t)cy0 + (int32_t)iy - y)) * step_y);

        for (uint32_t ix = 0; ix < copy_w; ++ix)
        {
            uint32_t fx16 = ((uint32_t)(((int32_t)cx0 + (int32_t)ix - x) < 0 ? 0 : ((int32_t)cx0 + (int32_t)ix - x)) * step_x);
            uint32_t sp = sample_mode==KGFX_IMAGE_SAMPLE_SHARP ?
                image_sharp_argb(src_argb,src_w,src_h,src_stride_px,dst_w,dst_h,
                                 cx0+ix-x,cy0+iy-y) :
                          (sample_mode == KGFX_IMAGE_SAMPLE_BILINEAR)
                              ? sample_argb32_bilinear(src_argb, src_w, src_h, src_stride_px, fx16, fy16)
                              : sample_argb32_nearest(src_argb, src_w, src_h, src_stride_px, fx16, fy16);
            bb_blit_argb32_pixel(drow + ix, sp, global_alpha);
        }
    }
}

static void bb_blit_argb32_scaled_cached_clip(uint16_t obj_idx,
                                              int32_t x, int32_t y,
                                              uint32_t dst_w, uint32_t dst_h,
                                              const uint32_t *src_argb,
                                              uint32_t src_w, uint32_t src_h,
                                              uint32_t src_stride_px,
                                              uint32_t content_version,
                                              uint8_t global_alpha,
                                              uint8_t sample_mode)
{
    kgfx_image_cache *cache = 0;

    if (!g_gpu_ui_capture && sample_mode == KGFX_IMAGE_SAMPLE_NEAREST)
    {
        bb_blit_argb32_scaled_clip(x, y, dst_w, dst_h,
                                   src_argb, src_w, src_h,
                                   src_stride_px, global_alpha, sample_mode);
        return;
    }

    cache = kgfx_image_cache_ensure_scaled(obj_idx,
                                                             src_argb,
                                                             src_w, src_h,
                                                             src_stride_px,
                                                             dst_w, dst_h,
                                                             content_version,
                                                             sample_mode,
                                                             global_alpha);
    if (!cache || !cache->valid || !cache->pixels)
    {
        if(g_gpu_ui_capture){g_gpu_ui_capture_failed=1u;return;}
        bb_blit_argb32_scaled_clip(x, y, dst_w, dst_h,
                                   src_argb, src_w, src_h,
                                   src_stride_px, global_alpha, sample_mode);
        return;
    }

    if (cache->opaque)
    {
        bb_blit_argb32_opaque_source_clip(x, y, dst_w, dst_h, cache->pixels, dst_w);
        return;
    }

    bb_blit_argb32_clip(x, y, dst_w, dst_h, cache->pixels, dst_w, 255);
}

static inline void bb_blend_argb_at(int32_t x, int32_t y, uint32_t sp, uint8_t global_alpha)
{
    uint8_t sa = (uint8_t)(sp >> 24);
    uint8_t a = 0;
    uint8_t sr = 0, sg = 0, sb = 0;
    uint32_t *pix = 0;

    if (!BB_ptr || sa == 0 || global_alpha == 0)
        return;
    if (x < 0 || y < 0 || x >= (int32_t)FB.width || y >= (int32_t)FB.height)
        return;
    if (bb_clip_reject_point(x, y))
        return;

    a = (uint8_t)(((uint16_t)sa * (uint16_t)global_alpha + 127u) / 255u);
    if (a == 0)
        return;
    sr = (uint8_t)(sp >> 16);
    sg = (uint8_t)(sp >> 8);
    sb = (uint8_t)sp;
    pix = (uint32_t *)(BB_ptr + (uint32_t)y * BB_stride + (uint32_t)x * 4u);
    *pix = blend_over(*pix, sr, sg, sb, a);
}

static void bb_rotated_rect_clip(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                 int32_t pivot_x, int32_t pivot_y, int32_t deg,
                                 kcolor fill, uint8_t fill_alpha,
                                 uint32_t outline_w, kcolor outline, uint8_t outline_alpha,
                                 const kgfx_clip_rect *bounds)
{
    int32_t sin_q14 = sin_deg_q14(deg);
    int32_t cos_q14 = cos_deg_q14(deg);

    if (!bounds || !bounds->enabled)
        return;

    for (int32_t py = bounds->y0; py < bounds->y1; ++py)
    {
        for (int32_t px = bounds->x0; px < bounds->x1; ++px)
        {
            int32_t lx = 0, ly = 0;
            int fill_hit = 0;
            inverse_rotate_point_q14(px - x, py - y, pivot_x, pivot_y, sin_q14, cos_q14, &lx, &ly);
            fill_hit = (lx >= 0 && ly >= 0 && lx < (int32_t)w && ly < (int32_t)h);
            if (fill_hit)
            {
                kgfx_put_px_blend(px, py, fill, fill_alpha);
            }
            else if (outline_w && outline_alpha &&
                     lx >= -(int32_t)outline_w && ly >= -(int32_t)outline_w &&
                     lx < (int32_t)w + (int32_t)outline_w &&
                     ly < (int32_t)h + (int32_t)outline_w)
            {
                kgfx_put_px_blend(px, py, outline, outline_alpha);
            }
        }
    }
}

static void bb_rotated_image_clip(int32_t x, int32_t y,
                                  uint32_t dst_w, uint32_t dst_h,
                                  const uint32_t *src_argb,
                                  uint32_t src_w, uint32_t src_h,
                                  uint32_t src_stride_px,
                                  uint8_t global_alpha,
                                  uint8_t sample_mode,
                                  int32_t pivot_x, int32_t pivot_y, int32_t deg,
                                  uint32_t outline_w, kcolor outline, uint8_t outline_alpha,
                                  const kgfx_clip_rect *bounds)
{
    int32_t sin_q14 = sin_deg_q14(deg);
    int32_t cos_q14 = cos_deg_q14(deg);
    uint32_t step_x = 0;
    uint32_t step_y = 0;

    if (!bounds || !bounds->enabled || !src_argb || !dst_w || !dst_h || !src_w || !src_h || src_stride_px < src_w)
        return;

    step_x = image_step16(src_w,dst_w,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);
    step_y = image_step16(src_h,dst_h,sample_mode!=KGFX_IMAGE_SAMPLE_BILINEAR);

    for (int32_t py = bounds->y0; py < bounds->y1; ++py)
    {
        for (int32_t px = bounds->x0; px < bounds->x1; ++px)
        {
            int32_t lx = 0, ly = 0;
            inverse_rotate_point_q14(px - x, py - y, pivot_x, pivot_y, sin_q14, cos_q14, &lx, &ly);
            if (lx >= 0 && ly >= 0 && lx < (int32_t)dst_w && ly < (int32_t)dst_h)
            {
                uint32_t fx16 = (uint32_t)lx * step_x;
                uint32_t fy16 = (uint32_t)ly * step_y;
                uint32_t sp = sample_mode==KGFX_IMAGE_SAMPLE_SHARP ?
                    image_sharp_argb(src_argb,src_w,src_h,src_stride_px,dst_w,dst_h,lx,ly) :
                              (sample_mode == KGFX_IMAGE_SAMPLE_BILINEAR)
                                  ? sample_argb32_bilinear(src_argb, src_w, src_h, src_stride_px, fx16, fy16)
                                  : sample_argb32_nearest(src_argb, src_w, src_h, src_stride_px, fx16, fy16);
                bb_blend_argb_at(px, py, sp, global_alpha);
            }
            else if (outline_w && outline_alpha &&
                     lx >= -(int32_t)outline_w && ly >= -(int32_t)outline_w &&
                     lx < (int32_t)dst_w + (int32_t)outline_w &&
                     ly < (int32_t)dst_h + (int32_t)outline_w)
            {
                kgfx_put_px_blend(px, py, outline, outline_alpha);
            }
        }
    }
}

static uint32_t kgfx_text_scale_tenths(uint32_t scale)
{
    if (!scale)
        return 0;
    return 10u + scale - 1u;
}

static void bb_rotated_text_pixel(int32_t text_x, int32_t text_y,
                                  int32_t pivot_x, int32_t pivot_y,
                                  int32_t sin_q14, int32_t cos_q14,
                                  int32_t lx, int32_t ly,
                                  kcolor color, uint8_t alpha)
{
    int32_t rx = 0, ry = 0;
    rotate_point_q14(lx, ly, pivot_x, pivot_y, sin_q14, cos_q14, &rx, &ry);
    kgfx_put_px_blend(text_x + rx, text_y + ry, color, alpha);
}

static void bb_rotated_text_block(int32_t text_x, int32_t text_y,
                                  int32_t pivot_x, int32_t pivot_y,
                                  int32_t sin_q14, int32_t cos_q14,
                                  int32_t lx0, int32_t ly0, int32_t lx1, int32_t ly1,
                                  kcolor color, uint8_t alpha)
{
    for (int32_t yy = ly0; yy < ly1; ++yy)
        for (int32_t xx = lx0; xx < lx1; ++xx)
            bb_rotated_text_pixel(text_x, text_y, pivot_x, pivot_y, sin_q14, cos_q14, xx, yy, color, alpha);
}

static void bb_rotated_text_outline_block(int32_t text_x, int32_t text_y,
                                          int32_t pivot_x, int32_t pivot_y,
                                          int32_t sin_q14, int32_t cos_q14,
                                          int32_t lx0, int32_t ly0, int32_t lx1, int32_t ly1,
                                          uint32_t outline_w, kcolor outline, uint8_t outline_alpha)
{
    int32_t r = (int32_t)outline_w;
    int32_t r2 = r * r;

    if (!outline_w || !outline_alpha)
        return;

    for (int32_t oy = -r; oy <= r; ++oy)
    {
        for (int32_t ox = -r; ox <= r; ++ox)
        {
            if (ox == 0 && oy == 0)
                continue;
            if (ox * ox + oy * oy > r2)
                continue;
            bb_rotated_text_block(text_x, text_y, pivot_x, pivot_y, sin_q14, cos_q14,
                                  lx0 + ox, ly0 + oy, lx1 + ox, ly1 + oy,
                                  outline, outline_alpha);
        }
    }
}

static void bb_rotated_text_clip(const kgfx_obj *o, const kgfx_resolved_obj *r)
{
    const kgfx_text_data *t = 0;
    const kfont *font = 0;
    const unsigned char *p = 0;
    int32_t bounds_x0 = 0, bounds_y0 = 0, bounds_x1 = 0, bounds_y1 = 0;
    int32_t text_x = 0, text_y = 0;
    int32_t pivot_x = 0, pivot_y = 0;
    int32_t sin_q14 = 0, cos_q14 = 0;
    int32_t line_y = 0;
    uint32_t scale_tenths = 0;
    uint32_t row_bytes = 0;

    if (!o || !r || o->kind != KGFX_OBJ_TEXT)
        return;
    t = &o->u.text;
    font = t->font;
    if (!font || !t->text || !t->scale)
        return;
    if (!text_world_bounds(t, 0, &bounds_x0, &bounds_y0, &bounds_x1, &bounds_y1))
        return;

    text_x = bounds_x0 + r->origin_x - t->x;
    text_y = bounds_y0 + r->origin_y - t->y;
    obj_rotation_pivot(o, &pivot_x, &pivot_y);
    sin_q14 = sin_deg_q14(o->rotation_deg);
    cos_q14 = cos_deg_q14(o->rotation_deg);
    scale_tenths = kgfx_text_scale_tenths(t->scale);
    row_bytes = (font->w + 7u) >> 3;
    p = (const unsigned char *)t->text;
    line_y = t->y;

    do
    {
        uint32_t line_w = ktext_measure_line_px(font, (const char *)p, t->scale, t->char_spacing);
        int32_t pen_x = t->x;

        if (t->align == KTEXT_ALIGN_CENTER)
            pen_x -= (int32_t)(line_w / 2u);
        else if (t->align == KTEXT_ALIGN_RIGHT)
            pen_x -= (int32_t)line_w;

        while (*p && *p != '\n')
        {
            uint32_t gi = (uint32_t)*p++;
            uint8_t left = 0;
            uint8_t tw = 0;
            uint32_t adv = 0;

            if (gi < font->glyph_count)
            {
                left = font->tight_left[gi];
                tw = font->tight_width[gi];
            }
            if (tw != 0 && left < font->w)
                adv = tw;
            else if (gi == ' ')
                adv = font->space_advance;
            else
                adv = font->w;

            if (tw != 0 && left < font->w)
            {
                const uint8_t *glyph = font->glyphs + (uint64_t)gi * font->bytes_per_glyph;
                for (uint32_t row = 0; row < font->h; ++row)
                {
                    int32_t py0 = line_y + (int32_t)(((uint64_t)row * scale_tenths) / 10u) - bounds_y0;
                    int32_t py1 = line_y + (int32_t)((((uint64_t)row + 1u) * scale_tenths) / 10u) - bounds_y0;
                    const uint8_t *rowbits = glyph + row * row_bytes;
                    if (py1 <= py0)
                        py1 = py0 + 1;
                    for (uint32_t bit = 0; bit < tw; ++bit)
                    {
                        uint32_t xcol = (uint32_t)left + bit;
                        uint8_t b = rowbits[xcol >> 3];
                        uint8_t m = (uint8_t)(1u << (7 - (xcol & 7)));
                        if (b & m)
                        {
                            int32_t px0 = pen_x + (int32_t)(((uint64_t)bit * scale_tenths) / 10u) - bounds_x0;
                            int32_t px1 = pen_x + (int32_t)((((uint64_t)bit + 1u) * scale_tenths) / 10u) - bounds_x0;
                            if (px1 <= px0)
                                px1 = px0 + 1;
                            bb_rotated_text_outline_block(text_x, text_y, pivot_x, pivot_y, sin_q14, cos_q14,
                                                          px0, py0, px1, py1,
                                                          o->outline_width, o->outline, o->outline_alpha);
                            bb_rotated_text_block(text_x, text_y, pivot_x, pivot_y, sin_q14, cos_q14,
                                                  px0, py0, px1, py1, o->fill, o->alpha);
                        }
                    }
                }
            }

            pen_x += (int32_t)ktext_scale_mul_px(font->fixed_advance ? font->w : adv, t->scale) +
                     t->char_spacing;
        }

        if (*p == '\n')
        {
            ++p;
            line_y += (int32_t)ktext_line_height(font, t->scale, t->line_spacing);
        }
    } while (*p);
}

// integer sqrt for u64 (fast, no lib)
static inline uint32_t isqrt_u64(uint64_t v)
{
    uint64_t r = 0, bit = 1ull << 62;
    while (bit > v)
        bit >>= 2;
    while (bit)
    {
        if (v >= r + bit)
        {
            v -= r + bit;
            r = (r >> 1) + bit;
        }
        else
        {
            r >>= 1;
        }
        bit >>= 2;
    }
    return (uint32_t)r;
}

/* bb_hspan_blend(y, x0, x1, sr,sg,sb,sa) must treat x0..x1 as INCLUSIVE. */

/* ---------- PERFECT filled circle (alpha) ---------- */
static void bb_circle_fill_clip(int32_t cx, int32_t cy, uint32_t r, kcolor c, uint8_t a)
{
    if (!BB_ptr || !FB.width || !FB.height || r == 0)
        return;

    int32_t y_min = -(int32_t)r;
    int32_t y_max = (int32_t)r;

    for (int32_t dy = y_min; dy <= y_max; ++dy)
    {
        int32_t y = cy + dy;
        if ((unsigned)y >= FB.height)
            continue;

        uint64_t yy = (uint64_t)dy * (uint64_t)dy;
        uint64_t rr = (uint64_t)r * (uint64_t)r;
        uint32_t ox = isqrt_u64(rr - (yy <= rr ? yy : rr)); // clamp for safety

        int32_t x0 = cx - (int32_t)ox;
        int32_t x1 = cx + (int32_t)ox;
        bb_hspan_blend(y, x0, x1, c.r, c.g, c.b, a); // inclusive span
    }
}

/* ------------ OUTSIDE rectangle outline (matches your call) ------------- */
static void bb_rect_outline_clip(int32_t x, int32_t y, uint32_t w, uint32_t h,
                                 uint32_t t, kcolor col, uint8_t a)
{
    if (!BB_ptr || !FB.width || !FB.height || t == 0)
        return;

    int32_t x0 = x - (int32_t)t;
    int32_t y0 = y - (int32_t)t;
    int32_t x1 = x + (int32_t)w + (int32_t)t - 1;
    int32_t y1 = y + (int32_t)h + (int32_t)t - 1;

    /* top band */
    for (int32_t yy = y0; yy < y0 + (int32_t)t; ++yy)
        bb_hspan_blend(yy, x0, x1, col.r, col.g, col.b, a);

    /* bottom band */
    for (int32_t yy = y1 - (int32_t)t + 1; yy <= y1; ++yy)
        bb_hspan_blend(yy, x0, x1, col.r, col.g, col.b, a);

    /* sides */
    for (int32_t yy = y0 + (int32_t)t; yy <= y1 - (int32_t)t; ++yy)
    {
        bb_hspan_blend(yy, x0, x0 + (int32_t)t - 1, col.r, col.g, col.b, a); // left
        bb_hspan_blend(yy, x1 - (int32_t)t + 1, x1, col.r, col.g, col.b, a); // right
    }
}

/* ---- SOLID outside ring: fills between r .. r+t using spans (gap-free) ---- */
static void bb_circle_outline_outside_clip(int32_t cx, int32_t cy,
                                           uint32_t r, uint32_t t,
                                           kcolor col, uint8_t a)
{
    if (!BB_ptr || !FB.width || !FB.height || r == 0 || t == 0)
        return;

    const uint32_t r_out = r + t;
    const uint64_t R2o = (uint64_t)r_out * r_out;
    const uint64_t R2i = (uint64_t)r * r;

    for (int32_t dy = -(int32_t)r_out; dy <= (int32_t)r_out; ++dy)
    {
        int32_t y = cy + dy;
        if ((unsigned)y >= FB.height)
            continue;

        uint64_t yy = (uint64_t)dy * (uint64_t)dy;
        if (yy > R2o)
            continue; // outside outer circle

        // half-widths on this scanline
        int32_t ox = (int32_t)isqrt_u64(R2o - yy);
        int32_t ix = (yy < R2i) ? (int32_t)isqrt_u64(R2i - yy) : -1; // -1 means "no inner hole here"

        int32_t xLo = cx - ox;
        int32_t xRo = cx + ox;

        int drawn = 0;

        if (ix < 0)
        {
            // inner radius not present on this row → draw the whole outer span
            bb_hspan_blend(y, xLo, xRo, col.r, col.g, col.b, a);
            drawn = 1;
        }
        else
        {
            int32_t xLi = cx - ix;
            int32_t xRi = cx + ix;

            // left ring part [xLo .. xLi-1]
            if (xLi - 1 >= xLo)
            {
                bb_hspan_blend(y, xLo, xLi - 1, col.r, col.g, col.b, a);
                drawn = 1;
            }
            // right ring part [xRi+1 .. xRo]
            if (xRo >= xRi + 1)
            {
                bb_hspan_blend(y, xRi + 1, xRo, col.r, col.g, col.b, a);
                drawn = 1;
            }
        }

        // exact poles: if nothing drawn on this row, put a 1-px cap
        if (!drawn && (dy == -(int32_t)r_out || dy == (int32_t)r_out))
        {
            bb_hspan_blend(y, cx, cx, col.r, col.g, col.b, a);
        }
    }
}

/* ---------- z-sort (stable) over generic objects ---------- */

static int render_entry_cmp(const kgfx_render_entry *a, const kgfx_render_entry *b,
                            const kgfx_resolved_obj *resolved)
{
    const kgfx_resolved_obj *ra = &resolved[a->idx];
    const kgfx_resolved_obj *rb = &resolved[b->idx];

    if (ra->root_z < rb->root_z)
        return -1;
    if (ra->root_z > rb->root_z)
        return 1;

    /*
     * Keep different parent roots isolated even when they share z.
     * Child/local z may reorder only inside the same root subtree.
     */
    if (ra->root_idx < rb->root_idx)
        return -1;
    if (ra->root_idx > rb->root_idx)
        return 1;

    if (ra->z < rb->z)
        return -1;
    if (ra->z > rb->z)
        return 1;

    if (a->idx < b->idx)
        return -1;
    if (a->idx > b->idx)
        return 1;

    return 0;
}

static void sort_render_entries(kgfx_render_entry *entries, uint16_t n,
                                const kgfx_resolved_obj *resolved)
{
    if (n <= 1)
        return;

    if (n <= 32)
    {
        for (uint16_t i = 1; i < n; ++i)
        {
            kgfx_render_entry v = entries[i];
            uint16_t k = i;
            while (k > 0 && render_entry_cmp(&entries[k - 1], &v, resolved) > 0)
            {
                entries[k] = entries[k - 1];
                --k;
            }
            entries[k] = v;
        }
        return;
    }

    for (uint16_t width = 1; width < n; width <<= 1)
    {
        uint16_t out = 0;
        for (uint16_t i = 0; i < n; i += (uint16_t)(width << 1))
        {
            uint16_t L = i;
            uint16_t M = (i + width < n) ? (uint16_t)(i + width) : n;
            uint16_t R = (i + (width << 1) < n) ? (uint16_t)(i + (width << 1)) : n;
            uint16_t a = L, b = M;
            while (a < M && b < R)
            {
                if (render_entry_cmp(&entries[a], &entries[b], resolved) <= 0)
                    g_render_sort_tmp[out++] = entries[a++];
                else
                    g_render_sort_tmp[out++] = entries[b++];
            }
            while (a < M)
                g_render_sort_tmp[out++] = entries[a++];
            while (b < R)
                g_render_sort_tmp[out++] = entries[b++];
        }
        for (uint16_t i = 0; i < n; ++i)
            entries[i] = g_render_sort_tmp[i];
    }
}

static uint64_t kgfx_text_cache_key(const kgfx_obj *o)
{
    const kgfx_text_data *t;
    uint64_t h = 1469598103934665603ull;

    if (!o || o->kind != KGFX_OBJ_TEXT)
        return 0u;
    t = &o->u.text;
    hash_mix_u64(&h, (uint64_t)(uintptr_t)t->font);
    hash_mix_u64(&h, (uint64_t)(uintptr_t)t->text);
    hash_mix_u64(&h, hash_cstr(t->text));
    hash_mix_u32(&h, t->scale);
    hash_mix_i32(&h, t->char_spacing);
    hash_mix_i32(&h, t->line_spacing);
    hash_mix_u32(&h, (uint32_t)t->align);
    hash_mix_u8(&h, o->fill.r);
    hash_mix_u8(&h, o->fill.g);
    hash_mix_u8(&h, o->fill.b);
    hash_mix_u8(&h, o->alpha);
    hash_mix_u16(&h, o->outline_width);
    hash_mix_u8(&h, o->outline.r);
    hash_mix_u8(&h, o->outline.g);
    hash_mix_u8(&h, o->outline.b);
    hash_mix_u8(&h, o->outline_alpha);
    return h;
}

static kgfx_text_cache *kgfx_text_cache_ensure(uint16_t idx,
                                                const kgfx_obj *o)
{
    const kgfx_text_data *t;
    kgfx_text_cache *cache;
    uint64_t key;
    int32_t x0, y0, x1, y1;
    uint64_t bytes;
    uint64_t pages;

    if (idx >= KGFX_MAX_OBJS || !o || o->kind != KGFX_OBJ_TEXT ||
        obj_rotation_active(o))
        return 0;
    t = &o->u.text;
    if (!text_world_bounds(t, o->outline_width, &x0, &y0, &x1, &y1))
        return 0;
    key = kgfx_text_cache_key(o);
    cache = &g_text_cache[idx];
    if (cache->valid && cache->key == key)
        return cache;
    if (cache->alloc_failed && cache->key == key)
        return 0;

    /* Scrollback changes text in the same retained row objects repeatedly.
     * Reuse their raster storage while it fits instead of freeing/allocating
     * every visible line on each wheel event. Position changes need no raster. */
    uint32_t *pixels = cache->pixels;
    uint64_t capacity_pages = cache->pages;
    *cache = (kgfx_text_cache){0};
    cache->pixels = pixels;
    cache->pages = capacity_pages;
    cache->key = key;
    cache->local_x = x0 - t->x;
    cache->local_y = y0 - t->y;
    cache->width = (uint32_t)(x1 - x0);
    cache->height = (uint32_t)(y1 - y0);
    bytes = (uint64_t)cache->width * cache->height * 4ull;
    if (!bytes || bytes > 8ull * 1024ull * 1024ull)
    {
        cache->alloc_failed = 1u;
        return 0;
    }
    pages = (bytes + 4095ull) >> 12;
    if (cache->pages < pages) {
        if (cache->pixels) pmem_free_pages(cache->pixels, cache->pages);
        cache->pixels = (uint32_t *)pmem_alloc_pages(pages);
        cache->pages = cache->pixels ? pages : 0;
    }
    if (!cache->pixels)
    {
        cache->alloc_failed = 1u;
        return 0;
    }
    for (uint64_t i = 0u; i < (uint64_t)cache->width * cache->height; ++i)
        cache->pixels[i] = 0u;
    if (kgfx_target_argb_begin(cache->pixels, cache->width, cache->height,
                               cache->width) != 0)
    {
        kgfx_text_cache_invalidate(idx);
        return 0;
    }
    ktext_draw_str_align_outline(t->font,
                                 t->x - x0, t->y - y0, t->text,
                                 o->fill, o->alpha, t->scale,
                                 t->char_spacing, t->line_spacing, t->align,
                                 o->outline_width, o->outline,
                                 o->outline_alpha);
    kgfx_target_argb_end();
    asm_dma_clean_range(cache->pixels, bytes);
    cache->valid = 1u;
    return cache;
}

int kgfx_obj_destroy(kgfx_obj_handle h)
{
    if (h.idx < 0 || (uint16_t)h.idx >= g_obj_count)
        return -1;
    if (!g_obj_used[(uint16_t)h.idx])
        return -1;
    if (h.generation != g_obj_generation[(uint16_t)h.idx])
        return -1;

    uint16_t idx = (uint16_t)h.idx;
    kgfx_image_cache_invalidate(idx);
    kgfx_text_cache_invalidate(idx);
    g_image_damage[idx] = (kgfx_image_damage_state){0};
    g_obj_used[idx] = 0u;

    for (uint16_t i = 0; i < g_obj_count; ++i)
    {
        if (!g_obj_used[i])
            continue;
        if (g_objs[i].parent_idx == (int16_t)idx &&
            g_objs[i].parent_generation == h.generation)
        {
            g_objs[i].parent_idx = -1;
            g_objs[i].parent_generation = 0u;
        }
    }

    kgfx_clear_slot(idx);
    while (g_obj_count > 0u && !g_obj_used[g_obj_count - 1u])
    {
        kgfx_clear_slot(g_obj_count - 1u);
        --g_obj_count;
    }
    return 0;
}

#include "kgfx_effects.inc"

static uint8_t image_filter(const kgfx_image_data *im)
{
    if(im->sample_mode!=KGFX_IMAGE_SAMPLE_SHARP)return im->sample_mode;
    if(!im->src_w || !im->src_h || im->w<im->src_w || im->h<im->src_h)
        return KGFX_IMAGE_SAMPLE_BILINEAR;
    if(im->w%im->src_w==0 && im->h%im->src_h==0)return KGFX_IMAGE_SAMPLE_NEAREST;
    return KGFX_IMAGE_SAMPLE_SHARP;
}

static void kgfx_draw_entry_obj(uint16_t obj_idx, const kgfx_obj *o, const kgfx_resolved_obj *r, const kgfx_obj_snapshot *snap)
{
    if (!o || !r || !snap)
        return;

    KGFX_PERF_INC(objects_drawn, 1);
    g_gpu_ui_object = obj_idx;

    switch (o->kind)
    {
    case KGFX_OBJ_RECT:
        if (obj_rotation_active(o))
        {
            int32_t px = 0, py = 0;
            obj_rotation_pivot(o, &px, &py);
            bb_rotated_rect_clip(r->origin_x, r->origin_y, o->u.rect.w, o->u.rect.h,
                                 px, py, o->rotation_deg,
                                 o->fill, o->alpha,
                                 o->outline_width, o->outline, o->outline_alpha,
                                 &snap->bounds);
        }
        else if ((o->u.rect.radius || o->u.rect.shadow || o->u.rect.blur) && o->outline_width<=32)
            fx_draw_rect(o,r->origin_x,r->origin_y);
        else
        {
            bb_rect_clip(r->origin_x, r->origin_y, o->u.rect.w, o->u.rect.h, o->fill, o->alpha);
            if (o->outline_width)
                bb_rect_outline_clip(r->origin_x, r->origin_y, o->u.rect.w, o->u.rect.h,
                                     o->outline_width, o->outline, o->outline_alpha);
        }
        break;
    case KGFX_OBJ_CIRCLE:
        bb_circle_fill_clip(r->origin_x, r->origin_y, o->u.circle.r, o->fill, o->alpha);
        if (o->outline_width)
            bb_circle_outline_outside_clip(r->origin_x, r->origin_y,
                                           o->u.circle.r, o->outline_width,
                                           o->outline, o->outline_alpha);
        break;
    case KGFX_OBJ_TEXT: {
        const kgfx_text_data *t = &o->u.text;
        if (obj_rotation_active(o))
        {
            bb_rotated_text_clip(o, r);
        }
        else if (t->font && t->text && t->scale)
        {
            kgfx_text_cache *cache = kgfx_text_cache_ensure(obj_idx, o);
            if (cache && cache->valid && cache->pixels)
            {
                bb_blit_argb32_clip(r->origin_x + cache->local_x,
                                     r->origin_y + cache->local_y,
                                     cache->width, cache->height,
                                     cache->pixels, cache->width, 255u);
            }
            else
            {
                if(g_gpu_ui_capture){g_gpu_ui_capture_failed=1u;break;}
                ktext_draw_str_align_outline(
                    t->font,
                    r->origin_x, r->origin_y,
                    t->text,
                    o->fill, o->alpha,
                    t->scale,
                    t->char_spacing, t->line_spacing,
                    t->align,
                    o->outline_width, o->outline, o->outline_alpha);
            }
        }
        break;
    }
    case KGFX_OBJ_IMAGE: {
        const kgfx_image_data *im = &o->u.image;

        if (obj_rotation_active(o))
        {
            int32_t px = 0, py = 0;
            obj_rotation_pivot(o, &px, &py);
            bb_rotated_image_clip(r->origin_x, r->origin_y,
                                  im->w, im->h,
                                  im->argb,
                                  im->src_w, im->src_h,
                                  im->stride_px,
                                  o->alpha,
                                  image_filter(im),
                                  px, py, o->rotation_deg,
                                  o->outline_width, o->outline, o->outline_alpha,
                                  &snap->bounds);
        }
        else
        {
            if (im->src_w == im->w && im->src_h == im->h)
            {
                if (im->opaque_hint && o->alpha == 255u)
                    bb_blit_argb32_opaque_source_clip(r->origin_x, r->origin_y,
                                                      im->w, im->h,
                                                      im->argb, im->stride_px);
                else
                    bb_blit_argb32_clip(r->origin_x, r->origin_y, im->w, im->h,
                                        im->argb, im->stride_px,
                                        o->alpha);
            }
            else
            {
                bb_blit_argb32_scaled_cached_clip(obj_idx,
                                                  r->origin_x, r->origin_y,
                                                  im->w, im->h,
                                                  im->argb,
                                                  im->src_w, im->src_h,
                                                  im->stride_px,
                                                  im->content_version,
                                                  o->alpha,
                                                  image_filter(im));
            }

            if (o->outline_width)
                bb_rect_outline_clip(r->origin_x, r->origin_y, (int32_t)im->w, (int32_t)im->h,
                                     o->outline_width, o->outline, o->outline_alpha);
        }

        break;
    }
    default:
        break;
    }
}

void kgfx_session_rect(int x,int y,unsigned w,unsigned h,kcolor fill,kcolor edge,
                       unsigned border,unsigned radius,unsigned shadow)
{
    kgfx_obj o={0};
    o.kind=KGFX_OBJ_RECT;
    o.fill=fill; o.outline=edge; o.outline_width=border;
    o.alpha=o.outline_alpha=255;
    o.u.rect.w=w; o.u.rect.h=h;
    o.u.rect.radius=radius; o.u.rect.shadow=shadow;
    fx_draw_rect(&o,x,y);
}

void kgfx_session_icon(int x,int y,unsigned side,const uint32_t *pixels16)
{
    bb_blit_argb32_scaled_clip(x,y,side,side,pixels16,16,16,16,255,
        side%16 ? KGFX_IMAGE_SAMPLE_SHARP : KGFX_IMAGE_SAMPLE_NEAREST);
}

void kgfx_session_cursor(kgfx_obj_handle cursor)
{
    const kgfx_obj *o=kgfx_obj_ref(cursor);
    if (!o || o->kind!=KGFX_OBJ_IMAGE || !o->u.image.argb) return;
    kgfx_resolved_obj r={0};
    kgfx_obj_snapshot snap={0};
    r.origin_x=o->u.image.x;
    r.origin_y=o->u.image.y;
    snap.bounds=fb_clip_rect();
    kgfx_draw_entry_obj(cursor.idx,o,&r,&snap);
}

static int clip_valid(const kgfx_clip_rect *clip)
{
    return clip && clip->enabled && clip->x0 < clip->x1 && clip->y0 < clip->y1;
}

static int occlusion_emit_rect(kgfx_clip_rect *rects, uint16_t *count, const kgfx_clip_rect *rect)
{
    if (!clip_valid(rect))
        return 1;
    if (!rects || !count || *count >= KGFX_OCCLUSION_MAX_RECTS)
        return 0;
    rects[*count] = *rect;
    ++(*count);
    return 1;
}

static int occlusion_subtract_rect(const kgfx_clip_rect *src,
                                   const kgfx_clip_rect *cover,
                                   kgfx_clip_rect *out,
                                   uint16_t *out_count)
{
    kgfx_clip_rect inter = {0, 0, 0, 0, 0};
    kgfx_clip_rect piece = {0, 0, 0, 0, 1};

    if (!clip_valid(src))
        return 1;
    if (!clip_valid(cover))
        return occlusion_emit_rect(out, out_count, src);

    inter = *src;
    if (!clip_intersect(&inter, cover))
        return occlusion_emit_rect(out, out_count, src);

    piece.x0 = src->x0;
    piece.y0 = src->y0;
    piece.x1 = src->x1;
    piece.y1 = inter.y0;
    if (!occlusion_emit_rect(out, out_count, &piece))
        return 0;

    piece.x0 = src->x0;
    piece.y0 = inter.y1;
    piece.x1 = src->x1;
    piece.y1 = src->y1;
    if (!occlusion_emit_rect(out, out_count, &piece))
        return 0;

    piece.x0 = src->x0;
    piece.y0 = inter.y0;
    piece.x1 = inter.x0;
    piece.y1 = inter.y1;
    if (!occlusion_emit_rect(out, out_count, &piece))
        return 0;

    piece.x0 = inter.x1;
    piece.y0 = inter.y0;
    piece.x1 = src->x1;
    piece.y1 = inter.y1;
    return occlusion_emit_rect(out, out_count, &piece);
}

static int kgfx_image_cache_is_opaque_for_obj(uint16_t idx, const kgfx_obj *o)
{
    const kgfx_image_data *im = 0;
    const kgfx_image_cache *cache = 0;

    if (idx >= KGFX_MAX_OBJS || !o || o->kind != KGFX_OBJ_IMAGE)
        return 0;

    im = &o->u.image;
    cache = &g_image_cache[idx];
    return cache->valid && cache->opaque && cache->pixels &&
           kgfx_image_cache_key_matches(cache,
                                        im->argb,
                                        im->src_w, im->src_h,
                                        im->stride_px,
                                        im->w, im->h,
                                        im->content_version,
                                        image_filter(im),
                                        o->alpha);
}

static int kgfx_opaque_occluder_bounds(uint16_t idx,
                                       const kgfx_resolved_obj *resolved,
                                       kgfx_clip_rect *out)
{
    const kgfx_obj *o = 0;
    const kgfx_resolved_obj *r = 0;
    kgfx_clip_rect screen = fb_clip_rect();

    if (!resolved || !out || idx >= g_obj_count || !g_obj_used[idx])
        return 0;

    o = &g_objs[idx];
    r = &resolved[idx];

    if (!o->visible || obj_rotation_active(o))
        return 0;

    if (o->kind == KGFX_OBJ_RECT)
    {
        if (o->alpha != 255u || !o->u.rect.w || !o->u.rect.h)
            return 0;
    }
    else if (o->kind == KGFX_OBJ_IMAGE)
    {
        if (!o->u.image.w || !o->u.image.h ||
            (!o->u.image.opaque_hint && !kgfx_image_cache_is_opaque_for_obj(idx, o)))
            return 0;
    }
    else
    {
        return 0;
    }

    if (!obj_world_bounds_clip(o, r->origin_x, r->origin_y, out))
        return 0;
    // Only the solid centre can hide content behind a rounded rectangle.
    if (o->kind == KGFX_OBJ_RECT && o->u.rect.radius) {
        out->y0 += o->u.rect.radius;
        out->y1 -= o->u.rect.radius;
        if (out->y0 >= out->y1) return 0;
    }
    if (!clip_intersect(out, &r->clip))
        return 0;
    if (!clip_intersect(out, &screen))
        return 0;
    return clip_valid(out);
}

static int kgfx_root_has_compositable_layer(uint16_t root_idx)
{
    if (!g_window_layers_enabled || g_window_stack_on_base)
        return 0;
    for (uint32_t i = 0u; i < KGFX_MAX_COMPOSITION_LAYERS; ++i)
        if (g_window_layers[i].used && g_window_layers[i].compositable &&
            g_window_layers[i].root_idx == root_idx)
            return 1;
    return 0;
}

static int kgfx_root_is_gpu_foreground(uint16_t root_idx)
{
    if (!g_window_layers_enabled)
        return 0;
    for (uint32_t i = 0u; i < g_gpu_foreground_root_count; ++i)
        if (g_gpu_foreground_roots[i].idx >= 0 &&
            (uint16_t)g_gpu_foreground_roots[i].idx == root_idx)
            return 1;
    return 0;
}

static int kgfx_entry_selected(uint16_t root_idx)
{
    if (g_render_filter_mode == 2u)
        return root_idx == g_render_filter_root;
    if (g_render_filter_mode == 1u)
        return !kgfx_root_has_compositable_layer(root_idx) &&
               !kgfx_root_is_gpu_foreground(root_idx) &&
               (!g_window_layers_enabled || g_gpu_overlay_object.idx < 0 ||
                root_idx != (uint16_t)g_gpu_overlay_object.idx);
    return 1;
}

static kgfx_clip_rect g_region_covers[KGFX_OCCLUSION_MAX_RECTS];
static uint16_t g_region_cover_count;
static uint8_t g_region_occluded[KGFX_MAX_OBJS];

static int render_entry_region_fully_occluded(const kgfx_render_entry *entries,
                                              uint16_t n,
                                              uint16_t entry_pos,
                                              const kgfx_resolved_obj *resolved,
                                              const kgfx_obj_snapshot *current,
                                              const kgfx_clip_rect *target)
{
    kgfx_clip_rect uncovered[KGFX_OCCLUSION_MAX_RECTS];
    kgfx_clip_rect next[KGFX_OCCLUSION_MAX_RECTS];
    uint16_t uncovered_count = 1u;

    if (!entries || !resolved || !current || !clip_valid(target) || entry_pos >= n)
        return 0;

    uncovered[0] = *target;

    for (uint16_t upper_pos = 0u; upper_pos < g_region_cover_count; ++upper_pos)
    {
        kgfx_clip_rect cover = g_region_covers[upper_pos];
        uint16_t next_count = 0u;

        for (uint16_t i = 0; i < uncovered_count; ++i)
        {
            if (!occlusion_subtract_rect(&uncovered[i], &cover, next, &next_count))
                return 0;
        }

        uncovered_count = next_count;
        if (uncovered_count == 0u)
            return 1;

        for (uint16_t i = 0; i < uncovered_count; ++i)
            uncovered[i] = next[i];
    }

    return 0;
}

static void render_entries_in_region(const kgfx_render_entry *entries,
                                     uint16_t n,
                                     const kgfx_resolved_obj *resolved,
                                     const kgfx_obj_snapshot *current,
                                     const kgfx_clip_rect *region,
                                     kcolor clear_color)
{
    kgfx_clip_rect saved_clip = g_bb_clip;

    if (!entries || !resolved || !current || !region || !region->enabled)
        return;

    g_bb_clip = *region;
    if (g_layer_alpha && g_gpu_ui_capture) {
        g_layer_clear = 1u;
        kgfx_gpu_capture_rect(region->x0, region->y0, region->x1-region->x0,
                              region->y1-region->y0, (kcolor){0,0,0}, 0);
        g_layer_clear = 0u;
    } else if (g_layer_alpha) {
        for (int y=region->y0; y<region->y1; ++y)
            kgfx_store_u32_repeat((uint32_t *)(BB_ptr+y*BB_stride)+region->x0,0,region->x1-region->x0);
    } else bb_clear_region(region, clear_color);

    /* One reverse pass builds a bounded coverage set. Dense layouts never
     * rescan the entire upper scene for every object. Dropping excess covers
     * merely draws more pixels; it cannot hide visible content. */
    g_region_cover_count = 0u;
    for (uint16_t p = n; p > 0u; --p) {
        uint16_t i = p - 1u, idx = entries[i].idx;
        g_region_occluded[i] = 0u;
        if (!current[idx].renderable || !kgfx_entry_selected(resolved[idx].root_idx)) continue;
        kgfx_clip_rect draw = current[idx].bounds, cover;
        if (!clip_intersect(&draw, region)) continue;
        if (render_entry_region_fully_occluded(entries,n,i,resolved,current,&draw)) {
            g_region_occluded[i]=1u;continue;
        }
        if (!kgfx_opaque_occluder_bounds(idx,resolved,&cover) || !clip_intersect(&cover,region)) continue;
        for (uint16_t c=0u;c<g_region_cover_count;) {
            kgfx_clip_rect old=g_region_covers[c];
            if (cover.x0<=old.x0 && cover.y0<=old.y0 && cover.x1>=old.x1 && cover.y1>=old.y1)
                g_region_covers[c]=g_region_covers[--g_region_cover_count];
            else ++c;
        }
        if (g_region_cover_count<KGFX_OCCLUSION_MAX_RECTS)
            g_region_covers[g_region_cover_count++]=cover;
    }

    for (uint16_t i = 0; i < n; ++i)
    {
        uint16_t idx = entries[i].idx;
        kgfx_clip_rect prev_clip = g_bb_clip;
        kgfx_clip_rect draw_region = {0, 0, 0, 0, 0};
        const kgfx_obj *o = &g_objs[idx];
        const kgfx_resolved_obj *r = &resolved[idx];

        if (!kgfx_entry_selected(r->root_idx))
            continue;

        draw_region = current[idx].bounds;
        if (!clip_intersect(&draw_region, region))
            continue;
        if (g_region_occluded[i])
        {
            KGFX_PERF_INC(objects_occluded, 1);
            continue;
        }

        g_bb_clip = r->clip;
        if (prev_clip.enabled && !clip_intersect(&g_bb_clip, &prev_clip))
        {
            g_bb_clip = prev_clip;
            continue;
        }

        kgfx_draw_entry_obj(idx, o, r, &current[idx]);
        g_bb_clip = prev_clip;
    }

    g_bb_clip = saved_clip;
}

void kgfx_window_layers_prepare(const kgfx_obj_handle *roots,
                                uint32_t count,
                                uint8_t surface_updates_allowed)
{
    if (count > KGFX_MAX_COMPOSITION_LAYERS)
        count = KGFX_MAX_COMPOSITION_LAYERS;
    g_window_layer_root_count = 0u;
    // Only backdrop sampling needs the lower windows in the same framebuffer.
    for (uint32_t i=0;roots && i<count;++i) {
        const kgfx_obj *root=kgfx_obj_ref(roots[i]);
        if (!g_gpu_backdrop && root && root->kind==KGFX_OBJ_RECT && root->u.rect.blur && root->alpha!=255) {
            count=0;
            break;
        }
    }
    if (roots)
        for (uint32_t i = 0u; i < count; ++i)
            if (roots[i].idx >= 0 && kgfx_obj_ref(roots[i]))
                g_window_layer_roots[g_window_layer_root_count++] = roots[i];
    g_window_layer_updates_allowed = surface_updates_allowed ? 1u : 0u;
    g_window_layers_enabled = 1u;
}

void kgfx_window_layers_disable(void)
{
    /* The software compositor calls this every frame. Only a transition out
     * of layered composition invalidates the retained CPU frame. */
    if (!g_window_layers_enabled)
        return;
    g_window_layers_enabled = 0u;
    g_window_layer_root_count = 0u;
    g_window_layer_updates_allowed = 0u;
    g_gpu_foreground_root_count = 0u;
    /* The surfaces may still be referenced by the last GPU batch. They are
     * reclaimed on the next update-safe prepare or at reboot. */
    for (uint32_t i = 0u; i < KGFX_MAX_COMPOSITION_LAYERS; ++i)
        g_window_layers[i].compositable = 0u;
    g_gpu_overlay_previous_bounds = (gpu_render_rect){0};
    g_gpu_overlay_previous_visible = 0u;
    g_have_prev_frame = 0u;
}

void kgfx_gpu_foreground_set(const kgfx_obj_handle *roots, uint32_t count)
{
    g_gpu_foreground_root_count = 0u;
    if (!roots)
        return;
    if (count > KGFX_MAX_GPU_FOREGROUND_ROOTS)
        count = KGFX_MAX_GPU_FOREGROUND_ROOTS;
    for (uint32_t i = 0u; i < count; ++i)
    {
        if (roots[i].idx < 0 || !kgfx_obj_ref(roots[i]))
            continue;
        g_gpu_foreground_roots[g_gpu_foreground_root_count++] = roots[i];
    }
}

void kgfx_gpu_overlay_set(kgfx_obj_handle object)
{
    g_gpu_overlay_object = object;
}

void kgfx_gpu_overlay_present_cpu(const gpu_render_target *target,
                                  const gpu_render_rect *damage_rect)
{
    uint8_t *saved_bb;
    uint32_t saved_stride;
    uint64_t saved_bytes;
    kgfx_clip_rect saved_clip;
    kgfx_clip_rect damage_clip;

    if (!g_window_layers_enabled || !target || !target->cpu_pixels ||
        target->width != FB.width || target->height != FB.height ||
        target->stride_bytes < FB.width * 4u || !BB_ptr || !damage_rect ||
        !damage_rect->width || !damage_rect->height)
        return;
    saved_bb = BB_ptr;
    saved_stride = BB_stride;
    saved_bytes = BB_bytes;
    saved_clip = g_bb_clip;
    BB_ptr = (uint8_t *)target->cpu_pixels;
    BB_stride = target->stride_bytes;
    BB_bytes = target->cpu_bytes;
    damage_clip = (kgfx_clip_rect){
        (int32_t)damage_rect->x,
        (int32_t)damage_rect->y,
        (int32_t)(damage_rect->x + damage_rect->width),
        (int32_t)(damage_rect->y + damage_rect->height), 1u};
    if (!clip_intersect(&damage_clip, &saved_clip))
        goto restore;
    // Empty foreground damage needs no readback of the finished GPU frame.
    uint8_t needs_readback = !g_gpu_ui_capture && target->surface.generation;
    g_bb_clip = damage_clip;

    /* Windows are already in scanout. Draw non-window desktop foreground in
     * strict order, then the cursor. This keeps translucent taskbar and the
     * frozen screenshot selector above every retained window. */
    for (uint32_t root_pos = 0u;
         root_pos < g_gpu_foreground_root_count + 1u; ++root_pos)
    {
        kgfx_obj_handle root = root_pos < g_gpu_foreground_root_count
            ? g_gpu_foreground_roots[root_pos] : g_gpu_overlay_object;
        kgfx_clip_rect damage = {0, 0, 0, 0, 0};

        if (root.idx < 0 || (uint16_t)root.idx >= g_obj_count ||
            !g_obj_used[(uint16_t)root.idx] ||
            g_obj_generation[(uint16_t)root.idx] != root.generation)
            continue;
        for (uint16_t pos = 0u; pos < g_render_entry_count; ++pos)
        {
            uint16_t idx = g_render_entries[pos].idx;
            kgfx_clip_rect object_bounds;
            if (idx >= g_obj_count || !g_obj_used[idx] ||
                !g_render_resolved[idx].ready ||
                g_render_resolved[idx].root_idx != (uint16_t)root.idx ||
                !g_render_current[idx].renderable)
                continue;
            object_bounds = g_render_current[idx].bounds;
            g_bb_clip = g_render_resolved[idx].clip;
            if (!clip_intersect(&g_bb_clip, &damage_clip))
                continue;
            if (!clip_intersect(&object_bounds, &damage_clip))
                continue;
            if (needs_readback) {
                const uint64_t start=(uint64_t)damage_clip.y0*target->stride_bytes+(uint64_t)damage_clip.x0*4u;
                const uint64_t length=(uint64_t)(damage_clip.y1-damage_clip.y0-1)*target->stride_bytes+
                    (uint64_t)(damage_clip.x1-damage_clip.x0)*4u;
                asm_dma_invalidate_range((uint8_t *)target->cpu_pixels+start,length);
                needs_readback=0u;
            }
            kgfx_draw_entry_obj(idx, &g_objs[idx], &g_render_resolved[idx],
                                &g_render_current[idx]);
            if (!damage.enabled)
                damage = object_bounds;
            else
            {
                if (object_bounds.x0 < damage.x0) damage.x0 = object_bounds.x0;
                if (object_bounds.y0 < damage.y0) damage.y0 = object_bounds.y0;
                if (object_bounds.x1 > damage.x1) damage.x1 = object_bounds.x1;
                if (object_bounds.y1 > damage.y1) damage.y1 = object_bounds.y1;
            }
        }
        if (damage.enabled && !g_gpu_ui_capture)
            for (int32_t y = damage.y0; y < damage.y1; ++y)
                kgfx_flush_range_raw((uintptr_t)target->cpu_pixels +
                                         (uint64_t)y * target->stride_bytes +
                                         (uint64_t)damage.x0 * 4u,
                                     (uintptr_t)target->cpu_pixels +
                                         (uint64_t)y * target->stride_bytes +
                                         (uint64_t)damage.x1 * 4u);
    }
    kgfx_flush_commit();
restore:
    BB_ptr = saved_bb;
    BB_stride = saved_stride;
    BB_bytes = saved_bytes;
    g_bb_clip = saved_clip;
}

static int kgfx_window_layer_release(kgfx_window_layer_state *layer)
{
    if (!layer)
        return -1;
    if (layer->surface.generation)
        if(gpu_render_surface_release(layer->surface))return -1;
    *layer = (kgfx_window_layer_state){0};
    return 0;
}

static void kgfx_window_layer_forget(kgfx_window_layer_state *layer)
{
    gpu_render_surface_handle surface;
    gpu_render_target target;
    gpu_render_texture texture;

    if (!layer)
        return;
    surface = layer->surface;
    target = layer->target;
    texture = layer->texture;
    *layer = (kgfx_window_layer_state){0};
    layer->surface = surface;
    layer->target = target;
    layer->texture = texture;
}

static uint64_t kgfx_window_layer_hash(uint16_t root_idx,
                                       const kgfx_resolved_obj *resolved,
                                       const kgfx_obj_snapshot *current)
{
    uint64_t h = 1469598103934665603ull;

    for (uint16_t i = 0u; i < g_obj_count; ++i)
    {
        if (!g_obj_used[i] || !resolved[i].ready ||
            resolved[i].root_idx != root_idx)
            continue;
        hash_mix_u16(&h, i);
        hash_mix_u16(&h, g_obj_generation[i]);
        hash_mix_u64(&h, current[i].visual_hash);
    }
    return h;
}

/* Detect compatibility writes through kgfx_obj_ref without rebuilding the
 * local scene, measuring every label and sorting every window on idle polls.
 * Root motion and stacking affect composition, not retained content. */
static uint64_t kgfx_window_source_hash(uint16_t root_idx,
                                       const kgfx_resolved_obj *resolved,
                                       uint32_t pad)
{
    uint64_t hash = 1469598103934665603ull;
    const kgfx_resolved_obj local = {0};
    for (uint16_t i = 0u; i < g_obj_count; ++i) {
        if (!g_obj_used[i] || !resolved[i].ready || resolved[i].root_idx != root_idx)
            continue;
        kgfx_obj object = g_objs[i];
        if (i == root_idx) {
            object.u.rect.x = (int32_t)pad;
            object.u.rect.y = (int32_t)pad;
            object.u.rect.visual_y = 0;
            object.u.rect.reveal = 0;
            object.z = 0;
        }
        hash_mix_u16(&hash, i);
        hash_mix_u16(&hash, g_obj_generation[i]);
        hash_mix_u16(&hash, (uint16_t)object.parent_idx);
        hash_mix_u16(&hash, object.parent_generation);
        hash_mix_u64(&hash, obj_visual_hash(&object, &local));
    }
    return hash;
}

#include "kgfx_gpu_ui.inc"

static int kgfx_window_layer_build(kgfx_window_layer_state *layer,
                                   kgfx_obj_handle root_handle,
                                   const kgfx_resolved_obj *desktop_resolved,
                                   kcolor clear_color)
{
    kgfx_obj *root;
    gpu_render_surface_desc desc;
    kgfx_clip_rect full;
    uint8_t *saved_bb = BB_ptr;
    uint32_t saved_stride = BB_stride;
    uint64_t saved_bytes = BB_bytes;
    uint32_t saved_width = FB.width;
    uint32_t saved_height = FB.height;
    uint32_t saved_pitch = FB.pitch;
    kgfx_clip_rect saved_clip = g_bb_clip;
    int32_t saved_x, saved_y, saved_z;
    uint32_t pad, actual_width, actual_height, surface_width, surface_height;
    int32_t global_x, global_y;
    uint64_t hash;
    uint64_t source_hash;
    uint16_t n = 0u;
    gpu_render_rect old_destination;
    int32_t old_z;
    uint8_t old_visible;
    uint8_t surface_changed = 0u;
    gpu_render_rect painted = {0};
    uint8_t painted_any = 0u;

    if (!layer || root_handle.idx < 0 ||
        (uint16_t)root_handle.idx >= g_obj_count ||
        !desktop_resolved[root_handle.idx].ready)
        return -1;
    root = kgfx_obj_ref(root_handle);
    if (!root || root->kind != KGFX_OBJ_RECT || !root->u.rect.w || !root->u.rect.h)
        return -1;
    pad = root->outline_width && root->outline_alpha ? root->outline_width : 0u;
    const uint8_t alpha_layer = root->u.rect.radius || root->u.rect.shadow ||
        root->alpha != 255 || (pad && root->outline_alpha != 255);
    pad += root->u.rect.shadow;
    const int16_t visual_y = root->u.rect.visual_y;
    const uint16_t reveal = root->u.rect.reveal;
    actual_width = root->u.rect.w + pad * 2u;
    actual_height = root->u.rect.h + pad * 2u;
    /* The A7xx linear descriptor advertises Mesa's 256-byte pitch
     * alignment. Four-byte BGRX pixels therefore require 64-pixel rows. */
    surface_width = (actual_width + 63u) & ~63u;
    surface_height = (actual_height + 63u) & ~63u;
    if (!surface_width || !surface_height || actual_width > surface_width ||
        actual_height > surface_height)
        return -1;
    global_x = desktop_resolved[root_handle.idx].origin_x - (int32_t)pad;
    global_y = desktop_resolved[root_handle.idx].origin_y - (int32_t)pad;
    old_destination = layer->destination;
    old_z = layer->z;
    old_visible = layer->used && layer->compositable &&
                  old_destination.width && old_destination.height;

    if (!layer->surface.generation && !g_window_layer_updates_allowed)
        return 1;
    if (layer->surface.generation &&
        (layer->target.width < surface_width || layer->target.height < surface_height))
    {
        if (!g_window_layer_updates_allowed)
            return 1;
        if (old_visible)
            gpu_composition_damage_add(old_destination);
        desc=(gpu_render_surface_desc){surface_width,surface_height,GPU_RENDER_FORMAT_BGRX8888};
        if (gpu_render_surface_reconfigure(layer->surface,&desc)==0) {
            if (gpu_render_surface_target(layer->surface,&layer->target) ||
                gpu_render_surface_texture(layer->surface,GPU_RENDER_SAMPLE_NEAREST,&layer->texture))
                return -3;
            layer->gpu_verified_features=0u;
        } else {
            gpu_render_status backend;gpu_render_query_status(&backend);
            if(backend.capabilities&GPU_RENDER_CAP_UI_GEOMETRY) {
                /* Oversized windows retain the allocation and paint through
                 * the CPU base layer. Do not reintroduce live IOVA reuse. */
                if(layer->compositable)g_have_prev_frame=0u;
                layer->compositable=0u;return 1;
            }
            if(kgfx_window_layer_release(layer)) {
                layer->compositable=0u;g_have_prev_frame=0u;return -3;
            }
        }
    }
    if (!layer->surface.generation)
    {
        if(U.resources_sealed)return -2;
        desc = (gpu_render_surface_desc){surface_width, surface_height,
                                         GPU_RENDER_FORMAT_BGRX8888};
        gpu_render_status backend;gpu_render_query_status(&backend);
        uint64_t reserve=0u;
        if(backend.capabilities&GPU_RENDER_CAP_UI_GEOMETRY) {
            /* Keep backing and its IOVA stable through ordinary resize.
             * Logical dimensions/pitch remain window-sized. */
            uint64_t rw=((uint64_t)saved_width+2u*pad+63u)&~63ull;
            uint64_t rh=((uint64_t)saved_height+2u*pad+63u)&~63ull;
            reserve=rw*rh*4u;
            uint64_t initial=(uint64_t)surface_width*surface_height*4u;
            if(reserve<initial)reserve=initial;
            if(reserve>GPU_RENDER_MAX_SURFACE_BYTES)reserve=GPU_RENDER_MAX_SURFACE_BYTES;
        }
        int create_rc=reserve?gpu_render_surface_create_reserved(&desc,reserve,&layer->surface):
            gpu_render_surface_create(&desc,&layer->surface);
        if (create_rc != 0 ||
            gpu_render_surface_target(layer->surface, &layer->target) != 0 ||
            gpu_render_surface_texture(layer->surface, GPU_RENDER_SAMPLE_NEAREST,
                                       &layer->texture) != 0)
        {
            kgfx_window_layer_release(layer);
            return -2;
        }
        layer->content_hash = 0u;
        /* The allocator zeroes through the CPU mapping. Publish those dirty
         * lines once before the GPU can become this target's writer. */
        asm_dma_clean_range(layer->target.cpu_pixels,layer->target.cpu_bytes);
    }

    source_hash = kgfx_window_source_hash((uint16_t)root_handle.idx, desktop_resolved, pad);
    if (layer->compositable &&
        ((!g_window_layer_updates_allowed) ||
         (layer->source_hash == source_hash && layer->painted_width == actual_width &&
          layer->painted_height == actual_height && color_equal(layer->clear_color, clear_color))))
        goto position_layer;
    ++g_metrics.layer_builds;

    saved_x = root->u.rect.x;
    saved_y = root->u.rect.y;
    saved_z = root->z;
    root->u.rect.x = (int32_t)pad;
    root->u.rect.y = (int32_t)pad;
    root->u.rect.visual_y = 0;
    root->u.rect.reveal = 0;
    root->z = 0;
    BB_ptr = (uint8_t *)layer->target.cpu_pixels;
    BB_stride = layer->target.stride_bytes;
    BB_bytes = layer->target.cpu_bytes;
    FB.width = actual_width;
    FB.height = actual_height;
    FB.pitch = layer->target.stride_bytes;
    g_bb_clip = fb_clip_rect();
    for (uint16_t i = 0u; i < g_obj_count; ++i)
    {
        g_layer_resolved[i] = (kgfx_resolved_obj){0};
        g_layer_current[i] = (kgfx_obj_snapshot){0};
    }
    for (uint16_t i = 0u; i < g_obj_count; ++i)
    {
        if (!g_obj_used[i] || !g_objs[i].visible ||
            !desktop_resolved[i].ready ||
            desktop_resolved[i].root_idx != (uint16_t)root_handle.idx ||
            !resolve_obj(i, g_layer_resolved) ||
            g_layer_resolved[i].root_idx != (uint16_t)root_handle.idx)
            continue;
        if (snapshot_build(&g_objs[i], &g_layer_resolved[i], &g_layer_current[i]))
        {
            g_layer_entries[n].idx = i;
            g_layer_entries[n].z = g_layer_resolved[i].z;
            ++n;
        }
    }
    sort_render_entries(g_layer_entries, n, g_layer_resolved);
    hash = kgfx_window_layer_hash((uint16_t)root_handle.idx,
                                  g_layer_resolved, g_layer_current);
    if (!layer->compositable || layer->content_hash != hash ||
        layer->painted_width != actual_width || layer->painted_height != actual_height ||
        !color_equal(layer->clear_color, clear_color))
    {
        if (g_window_layer_updates_allowed)
        {
            uint8_t became_compositable = !layer->compositable;
            kgfx_dirty_tiles tiles;
            kgfx_obj_snapshot *previous = g_window_layer_previous[layer - g_window_layers];
            uint16_t max_count = g_obj_count > layer->snapshot_count ?
                g_obj_count : layer->snapshot_count;
            dirty_tiles_init(&tiles);
            if (became_compositable || layer->texture.window_alpha != alpha_layer ||
                layer->painted_pad != pad || layer->painted_width != actual_width ||
                layer->painted_height != actual_height ||
                !color_equal(layer->clear_color, clear_color))
                tiles.force_full = 1u;
            else
                for (uint16_t i = 0u; i < max_count; ++i)
                    dirty_compare_and_accumulate(i < layer->snapshot_count ? &previous[i] : 0,
                        i < g_obj_count ? &g_layer_current[i] : 0, &tiles);
            full = fb_clip_rect();
            g_render_filter_mode = 2u;
            g_render_filter_root = (uint16_t)root_handle.idx;
            // Draw changed regions into retained textures. The compositor can
            // move or reveal a window without submitting its geometry again.
            g_layer_alpha = alpha_layer;
            uint8_t gpu_job=kgfx_gpu_ui_begin(layer,n);
            if (tiles.force_full || !tiles.valid)
            {
                painted = (gpu_render_rect){0u, 0u, actual_width, actual_height};
                painted_any = 1u;
                g_metrics.layer_paint_pixels += (uint64_t)actual_width * actual_height;
                if(!gpu_job)g_metrics.layer_clean_bytes += (uint64_t)actual_width * actual_height * 4u;
                render_entries_in_region(g_layer_entries, n, g_layer_resolved,
                                         g_layer_current, &full, clear_color);
                for (uint32_t y = 0u; !gpu_job && y < actual_height; ++y)
                    asm_dma_clean_range_raw((uint8_t *)layer->target.cpu_pixels +
                        (uint64_t)y * layer->target.stride_bytes, (uint64_t)actual_width * 4u);
            }
            else
            {
                for (uint32_t ty = 0u; ty < tiles.rows; ++ty)
                    for (uint32_t tx = 0u; tx < tiles.cols;)
                    {
                        if (!dirty_tiles_bit(&tiles, tx, ty)) { ++tx; continue; }
                        uint32_t start = tx++;
                        while (tx < tiles.cols && dirty_tiles_bit(&tiles, tx, ty)) ++tx;
                        kgfx_clip_rect clip = dirty_tile_run_clip(&tiles, ty, start, tx);
                        uint64_t pixels = (uint64_t)(clip.x1 - clip.x0) * (clip.y1 - clip.y0);
                        g_metrics.layer_paint_pixels += pixels;
                        if(!gpu_job)g_metrics.layer_clean_bytes += pixels * 4u;
                        gpu_damage_add(&painted, &painted_any, (gpu_render_rect){
                            (uint32_t)clip.x0, (uint32_t)clip.y0,
                            (uint32_t)(clip.x1 - clip.x0), (uint32_t)(clip.y1 - clip.y0)});
                        render_entries_in_region(g_layer_entries, n, g_layer_resolved,
                                                 g_layer_current, &clip, clear_color);
                        for (int32_t y = clip.y0; !gpu_job && y < clip.y1; ++y)
                            asm_dma_clean_range_raw((uint8_t *)layer->target.cpu_pixels +
                                (uint64_t)y * layer->target.stride_bytes + (uint64_t)clip.x0 * 4u,
                                (uint64_t)(clip.x1 - clip.x0) * 4u);
                    }
            }
            if(gpu_job && !kgfx_gpu_ui_finish(n,clear_color)) {
                render_entries_in_region(g_layer_entries,n,g_layer_resolved,g_layer_current,&full,clear_color);
                for(uint32_t y=0u;y<actual_height;++y)
                    asm_dma_clean_range_raw((uint8_t *)layer->target.cpu_pixels+
                        (uint64_t)y*layer->target.stride_bytes,(uint64_t)actual_width*4u);
                painted=(gpu_render_rect){0u,0u,actual_width,actual_height};painted_any=1u;
            }
            kgfx_flush_commit();
            g_layer_alpha = 0;
            layer->texture.window_alpha = alpha_layer;
            g_render_filter_mode = 0u;
            for (uint16_t i = 0u; i < g_obj_count; ++i)
                previous[i] = g_layer_current[i];
            layer->snapshot_count = g_obj_count;
            layer->painted_width = actual_width;
            layer->painted_height = actual_height;
            layer->painted_pad = pad;
            // A queued frame can still own this texture after the UI changes.
            layer->painted_radius = root->u.rect.radius;
            layer->painted_blur = root->u.rect.blur && root->alpha<255;
            layer->clear_color = clear_color;
            layer->texture.device_coherent = 1u;
            layer->content_hash = hash;
            layer->source_hash = source_hash;
            layer->compositable = 1u;
            surface_changed = painted_any;
            // Desktop snapshot comparison removes the old software bounds.
            // Promoting a window does not invalidate the entire wallpaper.
        }
    }
    root->u.rect.x = saved_x;
    root->u.rect.y = saved_y;
    root->u.rect.visual_y = visual_y;
    root->u.rect.reveal = reveal;
    root->z = saved_z;
    BB_ptr = saved_bb;
    BB_stride = saved_stride;
    BB_bytes = saved_bytes;
    FB.width = saved_width;
    FB.height = saved_height;
    FB.pitch = saved_pitch;
    g_bb_clip = saved_clip;

position_layer:
    /* A resize can arrive while a retained paint is awaiting its fence or
     * presentation. Never sample newly exposed, still-unpainted capacity. */
    if(layer->compositable) {
        actual_width=layer->painted_width;actual_height=layer->painted_height;
        global_x=desktop_resolved[root_handle.idx].origin_x-(int32_t)layer->painted_pad;
        global_y=desktop_resolved[root_handle.idx].origin_y-(int32_t)layer->painted_pad;
    }
    layer->revealing=reveal && reveal<256;
    if (layer->revealing && actual_height > 2u*layer->painted_pad) {
        uint32_t body = actual_height - 2u*layer->painted_pad;
        actual_height = layer->painted_pad + (uint32_t)(((uint64_t)body*reveal+255)/256);
    }
    layer->root = root_handle;
    layer->root_idx = (uint16_t)root_handle.idx;
    layer->z = desktop_resolved[root_handle.idx].root_z;
    if(old_visible&&old_z!=layer->z)gpu_composition_damage_add(old_destination);
    layer->used = 1u;
    layer->destination = (gpu_render_rect){
        global_x < 0 ? 0u : (uint32_t)global_x,
        global_y < 0 ? 0u : (uint32_t)global_y,
        actual_width, actual_height,
    };
    layer->source_x = global_x < 0 ? (uint32_t)(-global_x) : 0u;
    layer->source_y = global_y < 0 ? (uint32_t)(-global_y) : 0u;
    if (global_x >= (int32_t)saved_width ||
        global_y >= (int32_t)saved_height ||
        global_x + (int32_t)actual_width <= 0 ||
        global_y + (int32_t)actual_height <= 0)
    {
        layer->destination.width = 0u;
        layer->destination.height = 0u;
        if (old_visible)
            gpu_composition_damage_add(old_destination);
        return 0;
    }
    if (global_x < 0)
        layer->destination.width -= (uint32_t)(-global_x);
    if (global_y < 0)
        layer->destination.height -= (uint32_t)(-global_y);
    if (layer->destination.x + layer->destination.width > saved_width)
        layer->destination.width = saved_width - layer->destination.x;
    if (layer->destination.y + layer->destination.height > saved_height)
        layer->destination.height = saved_height - layer->destination.y;
    if (old_visible &&
        (old_destination.x != layer->destination.x ||
         old_destination.y != layer->destination.y ||
         old_destination.width != layer->destination.width ||
         old_destination.height != layer->destination.height))
        gpu_composition_damage_add(old_destination);
    if (!old_visible ||
        old_destination.x != layer->destination.x ||
        old_destination.y != layer->destination.y ||
        old_destination.width != layer->destination.width ||
        old_destination.height != layer->destination.height)
        gpu_composition_damage_add(layer->destination);
    else if (surface_changed)
    {
        kgfx_clip_rect screen_damage = {
            global_x + (int32_t)painted.x, global_y + (int32_t)painted.y,
            global_x + (int32_t)(painted.x + painted.width),
            global_y + (int32_t)(painted.y + painted.height), 1u};
        kgfx_clip_rect screen = fb_clip_rect();
        if (clip_intersect(&screen_damage, &screen))
            gpu_composition_damage_add((gpu_render_rect){
                (uint32_t)screen_damage.x0, (uint32_t)screen_damage.y0,
                (uint32_t)(screen_damage.x1 - screen_damage.x0),
                (uint32_t)(screen_damage.y1 - screen_damage.y0)});
    }
    return 0;
}

static void kgfx_window_layers_sync(const kgfx_resolved_obj *resolved,
                                    kcolor clear_color)
{
    static uint32_t next_layer;
    if (!g_window_layers_enabled)
        return;
    uint32_t start=next_layer;
    g_window_stack_on_base=0;
    for (uint32_t step = 0u; step < KGFX_MAX_COMPOSITION_LAYERS; ++step)
    {
        uint32_t i=(start+step)%KGFX_MAX_COMPOSITION_LAYERS;
        if(kgfx_gpu_ui_busy())g_window_layer_updates_allowed=0u;
        kgfx_window_layer_state *layer = &g_window_layers[i];
        if (i >= g_window_layer_root_count)
        {
            if (layer->used && layer->compositable)
                gpu_composition_damage_add(layer->destination);
            layer->compositable = 0u;
            if (g_window_layer_updates_allowed)
                kgfx_window_layer_forget(layer);
            continue;
        }
        if (layer->used &&
            (layer->root.idx != g_window_layer_roots[i].idx ||
             layer->root.generation != g_window_layer_roots[i].generation))
        {
            if (layer->compositable)
                gpu_composition_damage_add(layer->destination);
            layer->compositable = 0u;
            if (!g_window_layer_updates_allowed)
                continue;
            kgfx_window_layer_forget(layer);
        }
        uint8_t was_busy=kgfx_gpu_ui_busy();
        (void)kgfx_window_layer_build(layer, g_window_layer_roots[i],
                                      resolved, clear_color);
        if(!was_busy && kgfx_gpu_ui_busy())next_layer=(i+1u)%KGFX_MAX_COMPOSITION_LAYERS;
    }
    // The base is always below every retained texture. If an upper window
    // is waiting for a surface, paint this frame in normal desktop order.
    // Keep the cached surfaces intact for the following frame.
    for (uint32_t i=0;i<g_window_layer_root_count;++i) {
        kgfx_obj_handle handle=g_window_layer_roots[i];
        const kgfx_obj *root=kgfx_obj_ref(handle);
        if (!root || !root->visible || kgfx_root_has_compositable_layer(handle.idx)) continue;
        for (uint32_t j=0;j<g_window_layer_root_count;++j) {
            const kgfx_window_layer_state *layer=&g_window_layers[j];
            if (layer->used && layer->compositable &&
                (layer->z<root->z || (layer->z==root->z && layer->root_idx<handle.idx))) {
                g_window_stack_on_base=1;
                return;
            }
        }
    }
}

static void kgfx_window_layers_filter_desktop_snapshots(
    const kgfx_resolved_obj *resolved, kgfx_obj_snapshot *current)
{
    gpu_render_rect overlay_bounds = {0};
    uint8_t overlay_visible = 0u;

    if (!g_window_layers_enabled || !resolved || !current)
        return;
    if (g_gpu_overlay_object.idx >= 0 &&
        (uint16_t)g_gpu_overlay_object.idx < g_obj_count &&
        g_obj_used[(uint16_t)g_gpu_overlay_object.idx] &&
        g_obj_generation[(uint16_t)g_gpu_overlay_object.idx] ==
            g_gpu_overlay_object.generation &&
        current[(uint16_t)g_gpu_overlay_object.idx].renderable)
    {
        const kgfx_clip_rect *bounds =
            &current[(uint16_t)g_gpu_overlay_object.idx].bounds;
        overlay_bounds = (gpu_render_rect){
            (uint32_t)bounds->x0, (uint32_t)bounds->y0,
            (uint32_t)(bounds->x1 - bounds->x0),
            (uint32_t)(bounds->y1 - bounds->y0),
        };
        overlay_visible = overlay_bounds.width && overlay_bounds.height;
    }
    if (g_gpu_overlay_previous_visible != overlay_visible ||
        (overlay_visible &&
         (g_gpu_overlay_previous_bounds.x != overlay_bounds.x ||
          g_gpu_overlay_previous_bounds.y != overlay_bounds.y ||
          g_gpu_overlay_previous_bounds.width != overlay_bounds.width ||
          g_gpu_overlay_previous_bounds.height != overlay_bounds.height)))
    {
        /* The cursor is drawn into GOP only after the GPU fence.  Explicitly
         * republish its old rectangle from the cursor-free composition
         * surface before placing it at the new position.  Without this, a
         * few cursor pixels survive as short horizontal marks in wallpaper. */
        if (g_gpu_overlay_previous_visible)
            gpu_composition_damage_add(g_gpu_overlay_previous_bounds);
        if (overlay_visible)
            gpu_composition_damage_add(overlay_bounds);
        g_gpu_overlay_previous_bounds = overlay_bounds;
        g_gpu_overlay_previous_visible = overlay_visible;
    }
    for (uint16_t i = 0u; i < g_obj_count; ++i)
    {
        if (!current[i].in_use || !resolved[i].ready) continue;
        uint16_t root = resolved[i].root_idx;
        if (kgfx_root_is_gpu_foreground(root) ||
            (g_gpu_overlay_object.idx >= 0 && root == (uint16_t)g_gpu_overlay_object.idx)) {
            current[i].foreground = 1u;
            continue;
        }
        if (!kgfx_root_has_compositable_layer(root)) continue;
        /* This subtree lives in a retained GPU layer. Its position/content
         * affects composition damage, never the immutable desktop base. */
        current[i].renderable = 0u;
        current[i].flat_rect = 0u;
        current[i].visual_hash = 0u;
        current[i].appearance_hash = 0u;
        current[i].bounds = (kgfx_clip_rect){0, 0, 0, 0, 0};
    }
}

// Read only completed retained content. A compositor sampling the same
// texture is read-only. Never read a layer during a GPU paint.
int kgfx_window_thumbnail(kgfx_obj_handle root,uint32_t *pixels,
                          uint32_t width,uint32_t height,uint64_t *version)
{
    if(!g_window_layers_enabled || !pixels || !version || !width || !height ||
       width>512 || height>320 || !kgfx_obj_ref(root))return -1;
    if(kgfx_gpu_ui_busy())return 0;
    for(unsigned i=0;i<KGFX_MAX_COMPOSITION_LAYERS;i++){
        const kgfx_window_layer_state *layer=&g_window_layers[i];
        if(!layer->used || !layer->compositable || layer->root.idx!=root.idx ||
           layer->root.generation!=root.generation)continue;
        const gpu_render_texture *t=&layer->texture;
        unsigned pad=layer->painted_pad;
        if(!t->cpu_pixels || layer->painted_width>t->width || layer->painted_height>t->height ||
           layer->painted_width<=2*pad || layer->painted_height<=2*pad)return -1;
        if(*version && *version==layer->content_hash)return 0;
        unsigned w=layer->painted_width-2*pad,h=layer->painted_height-2*pad;
        unsigned dw=width,dh=height;
        if(w*height>h*width)dh=h*width/w;else dw=w*height/h;
        if(!dw || !dh)return -1;
        kgfx_store_u32_repeat(pixels,0xff191b20u,width*height);
        for(unsigned y=0;y<dh;++y){
            unsigned sy=pad+(2*y+1)*h/(2*dh);
            const uint32_t *row=(const uint32_t *)((const uint8_t *)t->cpu_pixels+sy*t->stride_bytes)+pad;
            asm_dma_invalidate_range(row,w*4u);
            uint32_t *dst=pixels+(y+(height-dh)/2)*width+(width-dw)/2;
            for(unsigned x=0;x<dw;++x)dst[x]=row[(2*x+1)*w/(2*dw)]|0xff000000u;
        }
        *version=layer->content_hash;
        return 1;
    }
    return -1;
}

uint32_t kgfx_window_layers_snapshot(kgfx_composition_layer *out_layers,
                                     uint32_t capacity)
{
    uint32_t count = 0u;

    if (!out_layers || !capacity || !g_window_layers_enabled || g_window_stack_on_base)
        return 0u;
    for (uint32_t i = 0u; i < KGFX_MAX_COMPOSITION_LAYERS && count < capacity; ++i)
    {
        const kgfx_window_layer_state *layer = &g_window_layers[i];
        if (!layer->used || !layer->compositable ||
            !layer->destination.width || !layer->destination.height)
            continue;
        out_layers[count++] = (kgfx_composition_layer){
            .blur = g_gpu_backdrop && layer->painted_blur,
            .radius = layer->painted_radius,
            .revealing = layer->revealing,
            .pad = layer->painted_pad,
            .texture = layer->texture,
            .source_rect = {layer->source_x, layer->source_y,
                            layer->destination.width,
                            layer->destination.height},
            .destination_rect = layer->destination,
            .z = layer->z,
            .root_idx = layer->root_idx,
        };
    }
    for (uint32_t i = 1u; i < count; ++i)
    {
        kgfx_composition_layer v = out_layers[i];
        uint32_t k = i;
        while (k && (out_layers[k - 1u].z > v.z ||
               (out_layers[k - 1u].z == v.z &&
                out_layers[k - 1u].root_idx > v.root_idx)))
        {
            out_layers[k] = out_layers[k - 1u];
            --k;
        }
        out_layers[k] = v;
    }
    return count;
}

static void render_dirty_tile_runs(const kgfx_dirty_tiles *tiles,
                                   const kgfx_render_entry *entries,
                                   uint16_t n,
                                   const kgfx_resolved_obj *resolved,
                                   const kgfx_obj_snapshot *current,
                                   kcolor clear_color)
{
    uint8_t flushed = 0u;
    uint32_t tile_count;

    if (!tiles || !tiles->valid)
        return;

    tile_count = (uint32_t)tiles->cols * tiles->rows;
    for (uint32_t i = 0u; i < tile_count; ++i)
        g_dirty_rendered[i] = 0u;

    for (uint32_t ty = 0; ty < tiles->rows; ++ty)
    {
        uint32_t tx = 0;
        while (tx < tiles->cols)
        {
            uint32_t run_start = 0;
            uint32_t run_end = 0;
            uint32_t run_y_end = ty + 1u;
            kgfx_clip_rect region;

            while (tx < tiles->cols &&
                   (!dirty_tiles_bit(tiles, tx, ty) ||
                    g_dirty_rendered[ty * tiles->cols + tx]))
                ++tx;
            if (tx >= tiles->cols)
                break;

            run_start = tx;
            while (tx < tiles->cols && dirty_tiles_bit(tiles, tx, ty) &&
                   !g_dirty_rendered[ty * tiles->cols + tx])
                ++tx;
            run_end = tx;

            /* Coalesce the same horizontal span through following rows.
             * Moving a large window usually dirties tens of identical tile
             * runs; rendering each row separately repeated scene traversal,
             * clipping, and occlusion work for no visual benefit. */
            while (run_y_end < tiles->rows)
            {
                uint8_t can_extend = 1u;
                for (uint32_t cx = run_start; cx < run_end; ++cx)
                {
                    uint32_t index = run_y_end * tiles->cols + cx;
                    if (!dirty_tiles_bit(tiles, cx, run_y_end) ||
                        g_dirty_rendered[index])
                    {
                        can_extend = 0u;
                        break;
                    }
                }
                if (!can_extend)
                    break;
                ++run_y_end;
            }

            for (uint32_t cy = ty; cy < run_y_end; ++cy)
                for (uint32_t cx = run_start; cx < run_end; ++cx)
                    g_dirty_rendered[cy * tiles->cols + cx] = 1u;

            region = dirty_tile_run_clip(tiles, ty, run_start, run_end);
            region.y1 = (int32_t)(run_y_end * KGFX_DIRTY_TILE_SIZE);
            if (region.y1 > (int32_t)FB.height)
                region.y1 = (int32_t)FB.height;
            if (!region.enabled)
                continue;

            render_entries_in_region(entries, n, resolved, current, &region, clear_color);
            if (!g_coherent_cpu_present && present_region_raw(&region))
                flushed = 1u;
        }
    }

    if (g_coherent_cpu_present) {
        /* Finish every damaged run offscreen before publishing any of them.
         * Distant widget/cursor damage must not repaint the space between. */
        for (uint32_t y=0;y<tiles->rows;++y) {
            uint32_t x=0;
            while (x<tiles->cols) {
                while (x<tiles->cols && !dirty_tiles_bit(tiles,x,y)) ++x;
                uint32_t start=x;
                while (x<tiles->cols && dirty_tiles_bit(tiles,x,y)) ++x;
                if (start==x) continue;
                kgfx_clip_rect region=dirty_tile_run_clip(tiles,y,start,x);
                if (present_region_raw(&region)) flushed=1;
            }
        }
    }
    if (flushed)
        kgfx_flush_commit();
}

/* ---------- scene init & render ---------- */

int kgfx_scene_init(void)
{
    g_cpu_damage_count=0;
    if (!FB.base || !FB.pitch || !FB.width || !FB.height)
        return -1;
    uint64_t need = (uint64_t)FB.pitch * FB.height;
    uint64_t pages = (need + 4095) >> 12;
    void *p = pmem_alloc_pages(pages);
    if (!p)
        return -1;
    BB_ptr = (uint8_t *)p;
    BB_stride = FB.pitch;
    BB_bytes = pages * 4096ull;
    kgfx_image_cache_invalidate_all();
    kgfx_text_cache_invalidate_all();
    g_obj_count = 0;
    for (uint16_t i = 0; i < KGFX_MAX_OBJS; ++i)
    {
        g_obj_used[i] = 0u;
        g_obj_generation[i] = 0u;
        kgfx_clear_slot(i);
    }
    g_prev_snapshot_count = 0;
    g_rendered_frame_count = 0u;
    g_last_render_us = 0u;
    g_prev_clear_color = (kcolor){0, 0, 0};
    g_have_prev_frame = 0;
    g_bb_clip = (kgfx_clip_rect){0, 0, 0, 0, 0};
    for (uint16_t i = 0; i < KGFX_MAX_OBJS; ++i)
        g_prev_snapshot[i] = (kgfx_obj_snapshot){0};
    return 0;
}

int kgfx_gpu_backbuffer_prepare(void)
{
    gpu_render_surface_desc desc;
    uint8_t *old_backbuffer;
    uint32_t old_stride;

    if (!BB_ptr || !FB.width || !FB.height)
        return -1;
    if (g_gpu_backbuffer_surfaces[0].generation &&
        g_gpu_backbuffer_surfaces[1].generation)
        return 0;
    desc = (gpu_render_surface_desc){FB.width, FB.height,
                                     GPU_RENDER_FORMAT_BGRX8888};
    for (uint32_t i = 0u; i < 2u; ++i)
    {
        if (gpu_render_surface_create(&desc, &g_gpu_backbuffer_surfaces[i]) != 0 ||
            gpu_render_surface_target(g_gpu_backbuffer_surfaces[i],
                                      &g_gpu_backbuffer_targets[i]) != 0)
        {
            for (uint32_t k = 0u; k <= i; ++k)
                if (g_gpu_backbuffer_surfaces[k].generation)
                    (void)gpu_render_surface_release(g_gpu_backbuffer_surfaces[k]);
            g_gpu_backbuffer_surfaces[0] = GPU_RENDER_EXTERNAL_SURFACE;
            g_gpu_backbuffer_surfaces[1] = GPU_RENDER_EXTERNAL_SURFACE;
            g_gpu_backbuffer_targets[0] = (gpu_render_target){0};
            g_gpu_backbuffer_targets[1] = (gpu_render_target){0};
            return -2;
        }
    }
    /* Preserve the current CPU frame. The original pmem allocation is kept
     * for this boot rather than risking a stale emergency-render reference. */
    old_backbuffer = BB_ptr;
    old_stride = BB_stride;
    for (uint32_t i = 0u; i < 2u; ++i)
        for (uint32_t y = 0u; y < FB.height; ++y)
            kmemcpy64((uint8_t *)g_gpu_backbuffer_targets[i].cpu_pixels +
                          (uint64_t)y * g_gpu_backbuffer_targets[i].stride_bytes,
                      old_backbuffer + (uint64_t)y * old_stride,
                      FB.width * 4u);
    g_gpu_backbuffer_index = 0u;
    BB_ptr = (uint8_t *)g_gpu_backbuffer_targets[0].cpu_pixels;
    BB_stride = g_gpu_backbuffer_targets[0].stride_bytes;
    BB_bytes = g_gpu_backbuffer_targets[0].cpu_bytes;
    g_have_prev_frame = 0u;
    return 0;
}

int kgfx_gpu_backbuffer_enable(void)
{
    if (!g_gpu_backbuffer_surfaces[0].generation ||
        !g_gpu_backbuffer_surfaces[1].generation || !BB_ptr)
        return -1;
    g_gpu_present_enabled = 1u;
    g_gpu_frame_dirty = 1u;
    g_gpu_frame_damage = (gpu_render_rect){0u, 0u, FB.width, FB.height};
    g_gpu_base_dirty = 1u;
    g_gpu_base_damage = g_gpu_frame_damage;
    return 0;
}

void kgfx_gpu_backbuffer_disable(void)
{
    /* A failed accelerator must not leave KGFX suppressing its ordinary
     * framebuffer presents. Force one redraw, then keep using the existing
     * CPU dirty-region path without retrying a dead GPU every frame. */
    g_gpu_present_enabled = 0u;
    g_gpu_frame_dirty = 0u;
    g_gpu_frame_damage = (gpu_render_rect){0};
    g_gpu_base_dirty = 0u;
    g_gpu_base_damage = (gpu_render_rect){0};
    g_have_prev_frame = 0u;
}

int kgfx_gpu_backbuffer_attach(void)
{
    if (kgfx_gpu_backbuffer_prepare() != 0)
        return -1;
    return kgfx_gpu_backbuffer_enable();
}

int kgfx_gpu_backbuffer_texture(gpu_render_texture *out_texture)
{
    if (!g_gpu_present_enabled || !out_texture)
        return -1;
    return gpu_render_surface_texture(g_gpu_backbuffer_surfaces[g_gpu_backbuffer_index],
                                      GPU_RENDER_SAMPLE_NEAREST,
                                      out_texture);
}

uint8_t kgfx_gpu_frame_dirty(void)
{
    return g_gpu_present_enabled && g_gpu_frame_dirty;
}

int kgfx_gpu_frame_damage(gpu_render_rect *out_damage)
{
    if (!out_damage || !g_gpu_present_enabled || !g_gpu_frame_dirty ||
        !g_gpu_frame_damage.width || !g_gpu_frame_damage.height)
        return -1;
    *out_damage = g_gpu_frame_damage;
    return 0;
}

void kgfx_gpu_force_composition_frame(void)
{
    if (!g_gpu_present_enabled)
        return;
    gpu_composition_damage_add(
        (gpu_render_rect){0u, 0u, FB.width, FB.height});
}

void kgfx_gpu_frame_submitted(void)
{
    uint8_t next;
    gpu_render_rect damage;

    if (!g_gpu_present_enabled)
        return;
    kgfx_gpu_ui_frame_submitted();
    damage = g_gpu_base_damage;
    next = (uint8_t)(g_gpu_backbuffer_index ^ 1u);
    /* Keep both retained frames coherent by copying only the pixels changed
     * in the just-submitted frame.  The GPU reads the current surface while
     * KGFX immediately starts the next frame in the other one. */
    if (g_gpu_base_dirty && damage.width && damage.height)
    {
        const gpu_render_target *src = &g_gpu_backbuffer_targets[g_gpu_backbuffer_index];
        const gpu_render_target *dst = &g_gpu_backbuffer_targets[next];
        kgfx_blit_rows_parallel(
            (const uint8_t *)src->cpu_pixels +
                (uint64_t)damage.y * src->stride_bytes +
                (uint64_t)damage.x * 4u,
            src->stride_bytes,
            (uint8_t *)dst->cpu_pixels +
                (uint64_t)damage.y * dst->stride_bytes +
                (uint64_t)damage.x * 4u,
            dst->stride_bytes, damage.width, damage.height, 255u, 1u);
    }
    g_gpu_backbuffer_index = next;
    BB_ptr = (uint8_t *)g_gpu_backbuffer_targets[next].cpu_pixels;
    BB_stride = g_gpu_backbuffer_targets[next].stride_bytes;
    BB_bytes = g_gpu_backbuffer_targets[next].cpu_bytes;
    g_gpu_frame_dirty = 0u;
    g_gpu_frame_damage = (gpu_render_rect){0};
    g_gpu_base_dirty = 0u;
    g_gpu_base_damage = (gpu_render_rect){0};
}

void kgfx_present_backbuffer_cpu(void)
{
    uint8_t was_gpu = g_gpu_present_enabled;
    g_gpu_present_enabled = 0u;
    present_full();
    g_gpu_present_enabled = was_gpu;
    g_gpu_frame_dirty = 0u;
    g_gpu_frame_damage = (gpu_render_rect){0};
    g_gpu_base_dirty = 0u;
    g_gpu_base_damage = (gpu_render_rect){0};
}

static void store_prev_snapshots(const kgfx_obj_snapshot *current, uint16_t count, kcolor clear_color)
{
    for (uint16_t i = 0; i < count; ++i)
    {
        g_prev_snapshot[i] = current[i];
        g_image_damage[i] = (kgfx_image_damage_state){0};
    }
    for (uint16_t i = count; i < g_prev_snapshot_count; ++i)
        g_prev_snapshot[i] = (kgfx_obj_snapshot){0};
    g_prev_snapshot_count = count;
    g_prev_clear_color = clear_color;
    g_have_prev_frame = 1;
}

void kgfx_render_all(kcolor clear_color)
{
    kgfx_resolved_obj *resolved = g_render_resolved;
    kgfx_render_entry *entries = g_render_entries;
    kgfx_obj_snapshot *current = g_render_current;
    kgfx_dirty_tiles dirty_tiles;
    kgfx_clip_rect full = fb_clip_rect();
    uint8_t full_redraw = 0;
    uint64_t render_started;

    if (!BB_ptr)
        return;

    render_started = kgfx_counter_now();
    ++g_metrics.calls;

    for (uint16_t i = 0; i < g_obj_count; ++i)
    {
        resolved[i] = (kgfx_resolved_obj){0};
        current[i] = (kgfx_obj_snapshot){0};
    }
    dirty_tiles_init(&dirty_tiles);

    // 1) collect visible objects and build visual snapshots
    uint16_t n = 0;
    for (uint16_t i = 0; i < g_obj_count; ++i)
    {
        if (!g_obj_used[i])
            continue;

        KGFX_PERF_INC(objects_visited, 1);
        current[i].in_use = 1;

        if (!g_objs[i].visible)
            continue;
        if (!resolve_obj(i, resolved))
            continue;

        if (snapshot_build(&g_objs[i], &resolved[i], &current[i]))
        {
            entries[n].idx = i;
            entries[n].z = resolved[i].z;
            ++n;
        }
    }

    // 2) stable z-sort
    sort_render_entries(entries, n, resolved);
    g_render_entry_count = n;
    kgfx_window_layers_sync(resolved, clear_color);
    kgfx_window_layers_filter_desktop_snapshots(resolved, current);

    // 3) decide which pixels need to be refreshed
    if (!g_have_prev_frame || !color_equal(g_prev_clear_color, clear_color))
    {
        full_redraw = 1;
    }
    else
    {
        uint16_t max_count = (g_obj_count > g_prev_snapshot_count) ? g_obj_count : g_prev_snapshot_count;
        for (uint16_t i = 0; i < max_count; ++i)
        {
            kgfx_obj_snapshot *prev = (i < g_prev_snapshot_count) ? &g_prev_snapshot[i] : 0;
            kgfx_obj_snapshot *curr = (i < g_obj_count) ? &current[i] : 0;
            // Overlays are painted after the window stack. Preserve their
            // snapshots for GPU submission while leaving the base untouched.
            if ((prev && prev->foreground) || (curr && curr->foreground)) {
                if (prev && curr && prev->foreground && curr->foreground &&
                    prev->renderable == curr->renderable && prev->visual_hash == curr->visual_hash &&
                    clip_equal(&prev->bounds, &curr->bounds)) continue;
                const kgfx_obj_snapshot *pair[2] = {prev,curr};
                for (unsigned j=0; j<2; ++j) {
                    const kgfx_obj_snapshot *s=pair[j];
                    if (!s || !s->renderable) continue;
                    if (!s->foreground) dirty_tiles_mark_rect(&dirty_tiles,&s->bounds);
                    else gpu_composition_damage_add((gpu_render_rect){
                        s->bounds.x0,s->bounds.y0,s->bounds.x1-s->bounds.x0,s->bounds.y1-s->bounds.y0});
                }
                continue;
            }
            dirty_compare_and_accumulate(prev, curr, &dirty_tiles);
        }

        if (dirty_tiles.force_full)
            full_redraw = 1;
    }

    if (!full_redraw && !dirty_tiles_any(&dirty_tiles))
    {
        ++g_metrics.idle_calls;
        store_prev_snapshots(current, g_obj_count, clear_color);
        uint64_t frequency = kgfx_counter_frequency();
        if (frequency)
            g_last_render_us = ((kgfx_counter_now() - render_started) * 1000000u) / frequency;
        g_metrics.last_prepare_us = g_last_render_us;
        g_metrics.last_paint_us = 0u;
        g_metrics.last_total_us = g_last_render_us;
        return;
    }

    uint64_t paint_started = kgfx_counter_now();

    // 4) refresh dirty backbuffer regions and present them
    if (full_redraw)
    {
        KGFX_PERF_INC(full_redraws, 1);
        g_render_filter_mode = g_window_layers_enabled ? 1u : 0u;
        render_entries_in_region(entries, n, resolved, current, &full, clear_color);
        g_render_filter_mode = 0u;
        present_full();
    }
    else
    {
        KGFX_PERF_INC(dirty_tiles, dirty_tiles.count);
        g_render_filter_mode = g_window_layers_enabled ? 1u : 0u;
        render_dirty_tile_runs(&dirty_tiles, entries, n, resolved, current, clear_color);
        g_render_filter_mode = 0u;
    }

    store_prev_snapshots(current, g_obj_count, clear_color);
    ++g_rendered_frame_count;
    {
        uint64_t frequency = kgfx_counter_frequency();
        uint64_t elapsed = kgfx_counter_now() - render_started;
        if (frequency)
        {
            g_last_render_us = (elapsed * 1000000u) / frequency;
            g_metrics.last_prepare_us = ((paint_started - render_started) * 1000000u) / frequency;
            g_metrics.last_paint_us = ((kgfx_counter_now() - paint_started) * 1000000u) / frequency;
            g_metrics.last_total_us = g_last_render_us;
        }
    }
}

uint64_t kgfx_rendered_frame_count(void)
{
    return g_rendered_frame_count;
}

uint64_t kgfx_last_render_us(void)
{
    return g_last_render_us;
}

void kgfx_render_metrics_read(kgfx_render_metrics *out)
{
    if (!out) return;
    *out = g_metrics;
#if KGFX_ENABLE_PERF_COUNTERS
    out->objects_visited = g_perf.objects_visited;
    out->objects_drawn = g_perf.objects_drawn;
    out->objects_occluded = g_perf.objects_occluded;
    out->present_bytes = g_perf.present_bytes;
    out->flush_bytes = g_perf.flush_bytes;
#endif
}

void kgfx_render_metrics_reset(void)
{
    g_metrics = (kgfx_render_metrics){0};
#if KGFX_ENABLE_PERF_COUNTERS
    g_perf = (kgfx_perf_counters){0};
#endif
}
