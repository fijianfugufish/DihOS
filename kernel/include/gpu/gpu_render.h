#pragma once

#include <stdint.h>

/*
 * Driver-neutral kernel rendering contract.
 *
 * KGFX supplies retained scene content to the UI and composition interfaces.
 * A backend consumes bounded, kernel-owned geometry and surfaces; unsupported
 * work returns an explicit fallback result to the always-available CPU renderer.
 *
 * No type here exposes a CP packet, GPU virtual address, physical address, or
 * vendor register.  A backend (Adreno today, another GPU later) owns those
 * details behind gpu_render_backend_ops.
 */

#define GPU_RENDER_ABI_VERSION 2u
#define GPU_RENDER_MAX_UNIFORM_VEC4S 64u
#define GPU_RENDER_MAX_TEXTURES 8u
#define GPU_RENDER_MAX_SURFACES 32u
/* Matches the isolated per-surface aperture reserved by gpu_core. Keeping a
 * surface inside one fixed slot means a backend can map it once without
 * creating a general-purpose IOVA allocator. */
#define GPU_RENDER_MAX_SURFACE_BYTES (32u * 1024u * 1024u)

#define GPU_RENDER_CAP_COLOR_TARGET       (1u << 0)
#define GPU_RENDER_CAP_AUTO_TRIANGLES     (1u << 1)
#define GPU_RENDER_CAP_UNIFORM_VEC4       (1u << 2)
#define GPU_RENDER_CAP_TEXTURE_2D         (1u << 3)
#define GPU_RENDER_CAP_ALPHA_BLEND        (1u << 4)
#define GPU_RENDER_CAP_RECTANGLE_LIST     (1u << 5)
#define GPU_RENDER_CAP_BATCHED_LAYERS     (1u << 6)
#define GPU_RENDER_CAP_UI_GEOMETRY        (1u << 7)
#define GPU_RENDER_MAX_BATCH_DRAWS 8u
#define GPU_RENDER_MAX_UI_VERTICES 1536u

typedef enum gpu_render_pixel_format
{
    GPU_RENDER_FORMAT_INVALID = 0,
    GPU_RENDER_FORMAT_ARGB8888 = 1,
    GPU_RENDER_FORMAT_XRGB8888 = 2,
    GPU_RENDER_FORMAT_BGRX8888 = 3,
} gpu_render_pixel_format;

typedef enum gpu_render_sample_mode
{
    GPU_RENDER_SAMPLE_NEAREST = 0,
    GPU_RENDER_SAMPLE_BILINEAR = 1,
} gpu_render_sample_mode;

typedef enum gpu_render_pipeline_kind
{
    /* Kernel-selected signed shader pair; the backend never accepts a shader
     * address or name from a caller. */
    GPU_RENDER_PIPELINE_COMPOSITOR_SOLID = 1,
    GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED = 2,
    GPU_RENDER_PIPELINE_DESKTOP_RIPPLE = 3,
    GPU_RENDER_PIPELINE_POPUP_FILTER = 4,
} gpu_render_pipeline_kind;

typedef enum gpu_render_primitive
{
    GPU_RENDER_PRIMITIVE_TRIANGLE_LIST = 0,
    /* Driver-neutral blit rectangle. Backends may lower this to a native
     * rectangle primitive or to two ordinary triangles. */
    GPU_RENDER_PRIMITIVE_RECTANGLE_LIST = 1,
} gpu_render_primitive;

/* Opaque identity of a CPU-fallback-capable kernel render surface.  It is
 * not an address, and a stale identity is rejected by the private backend
 * bridge.  A zero-initialized handle deliberately means "external CPU view"
 * so existing callers can be migrated to surfaces gradually. */
typedef struct gpu_render_surface_handle
{
    uint16_t slot;
    uint16_t generation;
} gpu_render_surface_handle;

#define GPU_RENDER_EXTERNAL_SURFACE ((gpu_render_surface_handle){0u, 0u})

typedef struct gpu_render_surface_desc
{
    uint32_t width;
    uint32_t height;
    gpu_render_pixel_format format;
} gpu_render_surface_desc;

typedef struct gpu_render_target
{
    /* CPU mapping is supplied only by trusted kernel code so it can retain a
     * CPU fallback. The selected backend translates it into its private GPU
     * allocation/scanout mapping itself. */
    gpu_render_surface_handle surface;
    void *cpu_pixels;
    /* Exact CPU-visible allocation size.  This lets the generic layer reject
     * a malformed stride/height before a backend ever derives a GPU mapping.
     * It is not a GPU address and it is never passed through to a driver. */
    uint64_t cpu_bytes;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    gpu_render_pixel_format format;
} gpu_render_target;

typedef struct gpu_render_texture
{
    /* Optional opaque surface identity. A zero handle describes an external
     * CPU texture, which a backend must copy into a private surface before
     * sampling; a nonzero one names kernel-owned storage directly. */
    gpu_render_surface_handle surface;
    const void *cpu_pixels;
    uint64_t cpu_bytes;
    uint32_t width;
    uint32_t height;
    uint32_t stride_bytes;
    gpu_render_pixel_format format;
    gpu_render_sample_mode sample_mode;
    /* Trusted kernel producers set this only after publishing all CPU writes
     * or when the surface was produced by the GPU. It avoids walking a large
     * immutable retained surface with cache-clean instructions every time it
     * is used in a composition batch. */
    uint8_t device_coherent;
    /* A retained BGRX layer can publish premultiplied alpha in its spare byte.
     * Keep its storage identity and GPU mapping stable across style changes. */
    uint8_t window_alpha;
} gpu_render_texture;

typedef struct gpu_render_rect
{
    uint32_t x;
    uint32_t y;
    uint32_t width;
    uint32_t height;
} gpu_render_rect;

typedef struct gpu_render_submission
{
    gpu_render_pipeline_kind pipeline;
    gpu_render_primitive primitive;
    gpu_render_target target;
    /* Zero rectangles mean the complete source/target.  A compositor may
     * use matching nonzero rectangles to update only damaged pixels. */
    gpu_render_rect source_rect;
    gpu_render_rect destination_rect;
    /* Triangle lists accept one triangle or one quad. Rectangle lists use
     * two diagonal vertices; the backend owns the hardware lowering. */
    uint32_t vertex_count;
    /* Arrays contain count consecutive vec4 values (four floats each).
     * The generic layer only validates their bounds; a backend copies their
     * values to a private constant allocation and never DMA-reads caller
     * pointers directly. */
    const float *vertex_uniform_vec4s;
    uint32_t vertex_uniform_count;
    const float *fragment_uniform_vec4s;
    uint32_t fragment_uniform_count;
    const gpu_render_texture *textures;
    uint32_t texture_count;
} gpu_render_submission;

typedef struct gpu_render_backend_info
{
    const char *name;
    uint32_t abi_version;
    uint32_t capabilities;
} gpu_render_backend_info;

/* Kernel-owned immutable UI geometry. Positions are target pixel coordinates;
 * UVs are normalized. The backend copies vertices/uniforms before returning. */
typedef struct gpu_render_ui_vertex { float x, y, u, v; } gpu_render_ui_vertex;
typedef struct gpu_render_ui_draw {
    gpu_render_pipeline_kind pipeline;
    gpu_render_rect scissor;
    const gpu_render_ui_vertex *vertices;
    uint32_t vertex_count;
    float colour[4];
    gpu_render_texture texture;
    uint8_t alpha_blend;
} gpu_render_ui_draw;
typedef int (*gpu_render_backend_submit_ui_fn)(const gpu_render_target *target,
    const gpu_render_ui_draw *draws, uint32_t count, uint64_t *out_fence);

typedef int (*gpu_render_backend_submit_fn)(
    const gpu_render_submission *submission, uint64_t *out_fence);
typedef int (*gpu_render_backend_submit_batch_fn)(
    const gpu_render_submission *submissions, uint32_t count,
    uint64_t *out_fence);

typedef struct gpu_render_backend_ops
{
    gpu_render_backend_info info;
    gpu_render_backend_submit_fn submit;
    gpu_render_backend_submit_batch_fn submit_batch;
    gpu_render_backend_submit_ui_fn submit_ui;
    int (*release_surface)(gpu_render_surface_handle surface);
} gpu_render_backend_ops;

typedef enum gpu_render_dispatch_result
{
    GPU_RENDER_DISPATCH_SUBMITTED = 0,
    /* Normal result: no accelerator is registered or this frame needs a
     * feature the backend does not yet support. KGFX should rasterize it. */
    GPU_RENDER_DISPATCH_CPU_FALLBACK = 1,
} gpu_render_dispatch_result;

/* A small, driver-neutral readiness report for the compositor and shell.
 * `accelerator_ready` means a backend actually accepted registration.  It
 * deliberately says nothing about vendor state or raw hardware addresses. */
typedef struct gpu_render_status
{
    uint32_t abi_version;
    uint32_t capabilities;
    uint8_t accelerator_ready;
} gpu_render_status;

void gpu_render_init(void);
/* Surface storage is always CPU-mapped and zeroed so a caller can preserve a
 * byte-for-byte CPU rendering fallback.  Releasing a surface requires the
 * caller to have waited for every fence returned for it. */
int gpu_render_surface_create(const gpu_render_surface_desc *desc,
                              gpu_render_surface_handle *out_surface);
/* Reserve backing for future dimensions while keeping the current row pitch.
 * reserve_bytes is bounded by GPU_RENDER_MAX_SURFACE_BYTES. */
int gpu_render_surface_create_reserved(const gpu_render_surface_desc *desc,
    uint64_t reserve_bytes, gpu_render_surface_handle *out_surface);
/* Caller must retire every reader/writer fence first. Changes only the view;
 * storage, GPU mapping and handle generation stay stable. No pixel preservation
 * across a changed pitch is promised; repaint before publishing the new view. */
int gpu_render_surface_reconfigure(gpu_render_surface_handle surface,
    const gpu_render_surface_desc *desc);
/* Scanout-capable storage is physically below 4 GiB for display engines
 * whose inherited firmware pipe exposes only a 32-bit source address. */
int gpu_render_surface_create_scanout(const gpu_render_surface_desc *desc,
                                      gpu_render_surface_handle *out_surface);
int gpu_render_surface_target(gpu_render_surface_handle surface,
                              gpu_render_target *out_target);
int gpu_render_surface_texture(gpu_render_surface_handle surface,
                               gpu_render_sample_mode sample_mode,
                               gpu_render_texture *out_texture);
int gpu_render_surface_release(gpu_render_surface_handle surface);
int gpu_render_register_backend(const gpu_render_backend_ops *ops);
void gpu_render_unregister_backend(void);
const gpu_render_backend_info *gpu_render_backend(void);
void gpu_render_query_status(gpu_render_status *out_status);

/* Validates the driver-neutral primitive before dispatch.  A malformed
 * kernel request is negative; a valid request without a usable accelerator
 * returns GPU_RENDER_DISPATCH_CPU_FALLBACK. */
int gpu_render_submit(const gpu_render_submission *submission,
                      uint64_t *out_fence);
/* Submits an ordered set of layers to one target under one backend fence.
 * A backend without native batching returns CPU fallback; the generic layer
 * never decomposes this into independently visible partial frames. */
int gpu_render_submit_batch(const gpu_render_submission *submissions,
                            uint32_t count, uint64_t *out_fence);
int gpu_render_submit_ui(const gpu_render_target *target,
    const gpu_render_ui_draw *draws, uint32_t count, uint64_t *out_fence);
