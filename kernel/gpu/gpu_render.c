#include "gpu/gpu_render.h"
#include "gpu/gpu_render_backend.h"

static gpu_render_backend_ops g_backend;
static uint8_t g_backend_registered;

typedef struct gpu_render_surface_slot
{
    gpu_buffer storage;
    gpu_render_surface_desc desc;
    uint16_t generation;
    uint8_t active;
} gpu_render_surface_slot;

static gpu_render_surface_slot g_surfaces[GPU_RENDER_MAX_SURFACES];

static int surface_index(gpu_render_surface_handle surface,
                         uint32_t *out_index)
{
    gpu_render_surface_slot *slot;

    if (!out_index || !surface.generation ||
        surface.slot >= GPU_RENDER_MAX_SURFACES)
        return -1;
    slot = &g_surfaces[surface.slot];
    if (!slot->active || slot->generation != surface.generation)
        return -2;
    *out_index = surface.slot;
    return 0;
}

static int format_valid(gpu_render_pixel_format format)
{
    return format == GPU_RENDER_FORMAT_ARGB8888 ||
           format == GPU_RENDER_FORMAT_XRGB8888 ||
           format == GPU_RENDER_FORMAT_BGRX8888;
}

static int target_valid(const gpu_render_target *target)
{
    uint64_t minimum_stride;
    uint64_t minimum_bytes;

    if (!target || !target->cpu_pixels || !target->width || !target->height ||
        !format_valid(target->format))
        return 0;
    minimum_stride = (uint64_t)target->width * 4u;
    if (minimum_stride > UINT32_MAX || target->stride_bytes < minimum_stride)
        return 0;
    minimum_bytes = (uint64_t)target->stride_bytes * target->height;
    return minimum_bytes >= target->stride_bytes &&
           target->cpu_bytes >= minimum_bytes;
}

static int texture_valid(const gpu_render_texture *texture)
{
    uint64_t minimum_stride;
    uint64_t minimum_bytes;

    if (!texture || !texture->cpu_pixels || !texture->width || !texture->height ||
        !format_valid(texture->format) ||
        texture->device_coherent > 1u || texture->window_alpha > 1u ||
        (texture->window_alpha && texture->format != GPU_RENDER_FORMAT_BGRX8888) ||
        (texture->sample_mode != GPU_RENDER_SAMPLE_NEAREST &&
         texture->sample_mode != GPU_RENDER_SAMPLE_BILINEAR))
        return 0;
    minimum_stride = (uint64_t)texture->width * 4u;
    if (minimum_stride > UINT32_MAX || texture->stride_bytes < minimum_stride)
        return 0;
    minimum_bytes = (uint64_t)texture->stride_bytes * texture->height;
    if (minimum_bytes < texture->stride_bytes ||
        texture->cpu_bytes < minimum_bytes)
        return 0;
    if (texture->surface.generation)
    {
        uint32_t index;
        const gpu_render_surface_slot *slot;

        if (surface_index(texture->surface, &index) != 0)
            return 0;
        slot = &g_surfaces[index];
        if (slot->storage.cpu != texture->cpu_pixels ||
            slot->storage.size_bytes != texture->cpu_bytes ||
            slot->desc.width != texture->width ||
            slot->desc.height != texture->height ||
            slot->desc.format != texture->format ||
            texture->stride_bytes != texture->width * 4u)
            return 0;
    }
    return 1;
}

static int submission_valid(const gpu_render_submission *submission)
{
    if (!submission || !target_valid(&submission->target) ||
        (submission->pipeline != GPU_RENDER_PIPELINE_COMPOSITOR_SOLID &&
         submission->pipeline != GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED &&
         submission->pipeline != GPU_RENDER_PIPELINE_DESKTOP_RIPPLE) ||
        ((submission->primitive == GPU_RENDER_PRIMITIVE_TRIANGLE_LIST &&
          submission->vertex_count != 3u && submission->vertex_count != 6u) ||
         (submission->primitive == GPU_RENDER_PRIMITIVE_RECTANGLE_LIST &&
          submission->vertex_count != 2u) ||
         submission->primitive > GPU_RENDER_PRIMITIVE_RECTANGLE_LIST) ||
        submission->vertex_uniform_count > GPU_RENDER_MAX_UNIFORM_VEC4S ||
        submission->fragment_uniform_count > GPU_RENDER_MAX_UNIFORM_VEC4S ||
        submission->texture_count > GPU_RENDER_MAX_TEXTURES ||
        (submission->vertex_uniform_count && !submission->vertex_uniform_vec4s) ||
        (submission->fragment_uniform_count && !submission->fragment_uniform_vec4s) ||
        (submission->texture_count && !submission->textures))
        return 0;
    if (submission->pipeline == GPU_RENDER_PIPELINE_COMPOSITOR_SOLID &&
        submission->texture_count)
        return 0;
    if ((submission->pipeline == GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED ||
         submission->pipeline == GPU_RENDER_PIPELINE_DESKTOP_RIPPLE) &&
        submission->texture_count != 1u)
        return 0;
    if ((submission->source_rect.width || submission->source_rect.height ||
         submission->destination_rect.width || submission->destination_rect.height) &&
        (!submission->source_rect.width || !submission->source_rect.height ||
         !submission->destination_rect.width || !submission->destination_rect.height ||
         (submission->pipeline != GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED &&
          submission->pipeline != GPU_RENDER_PIPELINE_DESKTOP_RIPPLE) ||
         submission->source_rect.x >= submission->textures[0].width ||
         submission->source_rect.y >= submission->textures[0].height ||
         submission->source_rect.width >
             submission->textures[0].width - submission->source_rect.x ||
         submission->source_rect.height >
             submission->textures[0].height - submission->source_rect.y ||
         submission->destination_rect.x >= submission->target.width ||
         submission->destination_rect.y >= submission->target.height ||
         submission->destination_rect.width >
             submission->target.width - submission->destination_rect.x ||
         submission->destination_rect.height >
             submission->target.height - submission->destination_rect.y ||
         submission->source_rect.width != submission->destination_rect.width ||
         submission->source_rect.height != submission->destination_rect.height))
        return 0;
    for (uint32_t i = 0u; i < submission->texture_count; ++i)
        if (!texture_valid(&submission->textures[i]))
            return 0;
    return 1;
}

void gpu_render_init(void)
{
    for (uint32_t i = 0u; i < GPU_RENDER_MAX_SURFACES; ++i)
        gpu_buffer_release(&g_surfaces[i].storage);
    for (uint32_t i = 0u; i < GPU_RENDER_MAX_SURFACES; ++i)
        g_surfaces[i] = (gpu_render_surface_slot){0};
    g_backend = (gpu_render_backend_ops){0};
    g_backend_registered = 0u;
}

static int surface_create(const gpu_render_surface_desc *desc,
                          gpu_render_surface_handle *out_surface,
                          uint32_t storage_flags, uint64_t reserve_bytes)
{
    uint64_t stride;
    uint64_t bytes;

    if (!desc || !out_surface || !desc->width || !desc->height ||
        !format_valid(desc->format))
        return -1;
    stride = (uint64_t)desc->width * 4u;
    bytes = stride * desc->height;
    if (stride > UINT32_MAX || !bytes || bytes < stride ||
        bytes > GPU_RENDER_MAX_SURFACE_BYTES)
        return -2;
    if (reserve_bytes) {
        if (reserve_bytes < bytes || reserve_bytes > GPU_RENDER_MAX_SURFACE_BYTES)
            return -2;
        bytes = reserve_bytes;
    }
    for (uint32_t i = 0u; i < GPU_RENDER_MAX_SURFACES; ++i)
    {
        gpu_render_surface_slot *slot = &g_surfaces[i];

        if (slot->active)
            continue;
        if (gpu_buffer_alloc(&slot->storage, bytes,
                             GPU_BUFFER_DATA | GPU_BUFFER_ZEROED |
                                 storage_flags) != 0)
            return -3;
        slot->generation = (uint16_t)(slot->generation + 1u);
        if (!slot->generation)
            slot->generation = 1u;
        slot->desc = *desc;
        slot->active = 1u;
        *out_surface = (gpu_render_surface_handle){(uint16_t)i,
                                                    slot->generation};
        return 0;
    }
    return -4;
}

int gpu_render_surface_create(const gpu_render_surface_desc *desc,
                              gpu_render_surface_handle *out_surface)
{
    return surface_create(desc, out_surface, 0u, 0u);
}

int gpu_render_surface_create_reserved(const gpu_render_surface_desc *desc,
    uint64_t reserve_bytes, gpu_render_surface_handle *out_surface)
{
    return surface_create(desc, out_surface, 0u, reserve_bytes);
}

int gpu_render_surface_reconfigure(gpu_render_surface_handle surface,
    const gpu_render_surface_desc *desc)
{
    uint32_t index;
    if (!desc || !desc->width || !desc->height ||
        surface_index(surface, &index) != 0) return -1;
    gpu_render_surface_slot *slot = &g_surfaces[index];
    uint64_t stride = (uint64_t)desc->width * 4u;
    if (desc->format != slot->desc.format || stride > UINT32_MAX ||
        stride * desc->height > slot->storage.size_bytes) return -2;
    slot->desc = *desc;
    return 0;
}

int gpu_render_surface_create_scanout(const gpu_render_surface_desc *desc,
                                      gpu_render_surface_handle *out_surface)
{
    return surface_create(desc, out_surface, GPU_BUFFER_LOWDMA, 0u);
}

int gpu_render_surface_target(gpu_render_surface_handle surface,
                              gpu_render_target *out_target)
{
    uint32_t index;
    gpu_render_surface_slot *slot;

    if (!out_target || surface_index(surface, &index) != 0)
        return -1;
    slot = &g_surfaces[index];
    *out_target = (gpu_render_target){
        .surface = surface,
        .cpu_pixels = slot->storage.cpu,
        .cpu_bytes = slot->storage.size_bytes,
        .width = slot->desc.width,
        .height = slot->desc.height,
        .stride_bytes = slot->desc.width * 4u,
        .format = slot->desc.format,
    };
    return 0;
}

int gpu_render_surface_texture(gpu_render_surface_handle surface,
                               gpu_render_sample_mode sample_mode,
                               gpu_render_texture *out_texture)
{
    uint32_t index;
    gpu_render_surface_slot *slot;

    if (!out_texture ||
        (sample_mode != GPU_RENDER_SAMPLE_NEAREST &&
         sample_mode != GPU_RENDER_SAMPLE_BILINEAR) ||
        surface_index(surface, &index) != 0)
        return -1;
    slot = &g_surfaces[index];
    *out_texture = (gpu_render_texture){
        .surface = surface,
        .cpu_pixels = slot->storage.cpu,
        .cpu_bytes = slot->storage.size_bytes,
        .width = slot->desc.width,
        .height = slot->desc.height,
        .stride_bytes = slot->desc.width * 4u,
        .format = slot->desc.format,
        .sample_mode = sample_mode,
    };
    return 0;
}

int gpu_render_surface_release(gpu_render_surface_handle surface)
{
    uint32_t index;

    if (surface_index(surface, &index) != 0)
        return -1;
    if(g_surfaces[index].storage.iova && (!g_backend_registered || !g_backend.release_surface ||
        g_backend.release_surface(surface)!=0))return -2;
    gpu_buffer_release(&g_surfaces[index].storage);
    g_surfaces[index].desc = (gpu_render_surface_desc){0};
    g_surfaces[index].active = 0u;
    return 0;
}

int gpu_render_backend_surface_backing(const gpu_render_target *target,
                                       gpu_buffer **out_buffer)
{
    uint32_t index;

    if (!target || !out_buffer)
        return -1;
    *out_buffer = 0;
    if (!target->surface.generation)
        return 1;
    if (surface_index(target->surface, &index) != 0)
        return -2;
    if (g_surfaces[index].storage.cpu != target->cpu_pixels ||
        g_surfaces[index].storage.size_bytes != target->cpu_bytes ||
        g_surfaces[index].desc.width != target->width ||
        g_surfaces[index].desc.height != target->height ||
        g_surfaces[index].desc.format != target->format ||
        target->stride_bytes != target->width * 4u)
        return -3;
    *out_buffer = &g_surfaces[index].storage;
    return 0;
}

int gpu_render_backend_texture_backing(const gpu_render_texture *texture,
                                       gpu_buffer **out_buffer)
{
    uint32_t index;

    if (!texture || !out_buffer)
        return -1;
    *out_buffer = 0;
    if (!texture->surface.generation)
        return 1;
    if (!texture_valid(texture) || surface_index(texture->surface, &index) != 0)
        return -2;
    *out_buffer = &g_surfaces[index].storage;
    return 0;
}

int gpu_render_backend_surface_slot(uint32_t slot, gpu_buffer **out_buffer)
{
    if (!out_buffer || slot >= GPU_RENDER_MAX_SURFACES)
        return -1;
    *out_buffer = 0;
    if (!g_surfaces[slot].active)
        return 1;
    if (!g_surfaces[slot].storage.cpu || !g_surfaces[slot].storage.phys ||
        !g_surfaces[slot].storage.size_bytes)
        return -2;
    *out_buffer = &g_surfaces[slot].storage;
    return 0;
}

int gpu_render_register_backend(const gpu_render_backend_ops *ops)
{
    if (!ops || !ops->info.name || !ops->info.name[0] ||
        ops->info.abi_version != GPU_RENDER_ABI_VERSION ||
        (!ops->submit && !ops->submit_batch) ||
        g_backend_registered)
        return -1;
    g_backend = *ops;
    g_backend_registered = 1u;
    return 0;
}

void gpu_render_unregister_backend(void)
{
    g_backend = (gpu_render_backend_ops){0};
    g_backend_registered = 0u;
}

int gpu_render_submit_ui(const gpu_render_target *target,
    const gpu_render_ui_draw *draws, uint32_t count, uint64_t *out_fence)
{
    uint32_t required=GPU_RENDER_CAP_UI_GEOMETRY|GPU_RENDER_CAP_COLOR_TARGET|
        GPU_RENDER_CAP_AUTO_TRIANGLES|GPU_RENDER_CAP_UNIFORM_VEC4;
    if (out_fence) *out_fence = 0u;
    if (!out_fence || !target_valid(target) || !draws || !count ||
        count > GPU_RENDER_MAX_BATCH_DRAWS) return -1;
    for (uint32_t i=0u;i<count;++i) {
        const gpu_render_ui_draw *d=&draws[i];
        int filter=d->pipeline==GPU_RENDER_PIPELINE_POPUP_FILTER;
        int textured=filter || d->pipeline==GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED;
        if(textured)required|=GPU_RENDER_CAP_TEXTURE_2D;
        if(d->alpha_blend)required|=GPU_RENDER_CAP_ALPHA_BLEND;
        if ((d->pipeline!=GPU_RENDER_PIPELINE_COMPOSITOR_SOLID && !textured) ||
            (filter && (count!=1 || d->alpha_blend || d->texture.window_alpha ||
                        d->texture.sample_mode!=GPU_RENDER_SAMPLE_BILINEAR)) ||
            !d->vertices || !d->vertex_count || d->vertex_count%3u ||
            d->vertex_count>GPU_RENDER_MAX_UI_VERTICES || d->alpha_blend>1u ||
            !d->scissor.width || !d->scissor.height ||
            d->scissor.x>=target->width || d->scissor.y>=target->height ||
            d->scissor.width>target->width-d->scissor.x ||
            d->scissor.height>target->height-d->scissor.y ||
            (textured && !texture_valid(&d->texture)))
            return -1;
        for (uint32_t c=0u;c<4u;++c)
            if (!(d->colour[c]>=0.0f && d->colour[c]<=1.0f)) return -1;
        for (uint32_t v=0u;v<d->vertex_count;++v) {
            const gpu_render_ui_vertex *p=&d->vertices[v];
            if (!(p->x>=-65536.0f && p->x<=65536.0f &&
                  p->y>=-65536.0f && p->y<=65536.0f &&
                  p->u>=0.0f && p->u<=1.0f && p->v>=0.0f && p->v<=1.0f)) return -1;
        }
    }
    if (!g_backend_registered || !g_backend.submit_ui ||
        (g_backend.info.capabilities & required)!=required)
        return GPU_RENDER_DISPATCH_CPU_FALLBACK;
    return g_backend.submit_ui(target,draws,count,out_fence);
}

const gpu_render_backend_info *gpu_render_backend(void)
{
    return g_backend_registered ? &g_backend.info : 0;
}

void gpu_render_query_status(gpu_render_status *out_status)
{
    if (!out_status)
        return;
    *out_status = (gpu_render_status){
        GPU_RENDER_ABI_VERSION,
        g_backend_registered ? g_backend.info.capabilities : 0u,
        g_backend_registered,
    };
}

int gpu_render_submit(const gpu_render_submission *submission,
                      uint64_t *out_fence)
{
    uint32_t required = GPU_RENDER_CAP_COLOR_TARGET |
                        GPU_RENDER_CAP_AUTO_TRIANGLES |
                        GPU_RENDER_CAP_UNIFORM_VEC4;

    if (out_fence)
        *out_fence = 0u;
    if (!submission_valid(submission))
        return -1;
    if (submission->pipeline == GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED ||
        submission->pipeline == GPU_RENDER_PIPELINE_DESKTOP_RIPPLE)
        required |= GPU_RENDER_CAP_TEXTURE_2D;
    if (!g_backend_registered ||
        (g_backend.info.capabilities & required) != required)
        return GPU_RENDER_DISPATCH_CPU_FALLBACK;
    if (g_backend.submit)
        return g_backend.submit(submission, out_fence);
    return g_backend.submit_batch(submission, 1u, out_fence);
}

int gpu_render_submit_batch(const gpu_render_submission *submissions,
                            uint32_t count, uint64_t *out_fence)
{
    uint32_t required = GPU_RENDER_CAP_COLOR_TARGET |
                        GPU_RENDER_CAP_AUTO_TRIANGLES |
                        GPU_RENDER_CAP_UNIFORM_VEC4 |
                        GPU_RENDER_CAP_BATCHED_LAYERS;

    if (out_fence)
        *out_fence = 0u;
    if (!submissions || !count || count > GPU_RENDER_MAX_BATCH_DRAWS)
        return -1;
    for (uint32_t i = 0u; i < count; ++i)
    {
        if (!submission_valid(&submissions[i]))
            return -1;
        if (submissions[i].pipeline == GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED ||
            submissions[i].pipeline == GPU_RENDER_PIPELINE_DESKTOP_RIPPLE)
            required |= GPU_RENDER_CAP_TEXTURE_2D;
        if (submissions[i].texture_count && submissions[i].textures[0].window_alpha)
            required |= GPU_RENDER_CAP_ALPHA_BLEND;
        if (i && (submissions[i].target.cpu_pixels != submissions[0].target.cpu_pixels ||
                  submissions[i].target.width != submissions[0].target.width ||
                  submissions[i].target.height != submissions[0].target.height ||
                  submissions[i].target.stride_bytes != submissions[0].target.stride_bytes ||
                  submissions[i].target.surface.slot != submissions[0].target.surface.slot ||
                  submissions[i].target.surface.generation != submissions[0].target.surface.generation))
            return -1;
    }
    if (!g_backend_registered || !g_backend.submit_batch ||
        (g_backend.info.capabilities & required) != required)
        return GPU_RENDER_DISPATCH_CPU_FALLBACK;
    return g_backend.submit_batch(submissions, count, out_fence);
}
