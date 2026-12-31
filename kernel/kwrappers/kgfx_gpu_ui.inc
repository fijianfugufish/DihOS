/* Retained UI raster jobs. Included by KGFX so CPU and GPU share clipping,
 * circle spans, text layout and sampling caches. Core 0 owns this queue;
 * a submitted job owns its target, atlas and immutable geometry until its
 * final fence. Nothing here exposes device addresses. */
#define KGFX_UI_DRAWS 4096u
#define KGFX_UI_VERTICES 65536u
#define KGFX_UI_ATLASES 4u
typedef struct {
    gpu_render_surface_handle surface;
    gpu_render_target target;
    gpu_render_texture texture;
    uint32_t x,y,row_height;
} kgfx_ui_atlas;
typedef struct {
    uint64_t key;
    const uint32_t *source;
    uint32_t x,y,w,h,version;
    uint16_t generation;
    uint8_t atlas,valid,alpha,opaque;
} kgfx_ui_cached_texture;
static struct {
    gpu_render_ui_draw draws[KGFX_UI_DRAWS];
    gpu_render_ui_vertex vertices[KGFX_UI_VERTICES];
    kgfx_ui_atlas atlases[KGFX_UI_ATLASES];
    kgfx_ui_cached_texture textures[KGFX_MAX_OBJS];
    gpu_render_target target;
    kgfx_window_layer_state *layer;
    uint32_t draw_count,vertex_count,next_draw,width,height,features;
    uint64_t fence,started;
    uint32_t *reference;
    uint64_t reference_pages;
    uint8_t active,failed,evict,foreground,present_pending;
    uint8_t resources_sealed,resources_ready;
    uint32_t status;
    uint32_t palette[1024],palette_count;
} U = {.status=1u};

/* All UI storage must exist before the native backend attaches its translation
 * domain. Runtime resize/atlas growth must not add a new device mapping. */
int kgfx_gpu_ui_prepare_resources(void)
{
    if(U.resources_sealed)return U.resources_ready?0:-1;
    if(U.active || g_gpu_present_enabled || !FB.width || !FB.height)return -1;
    U.resources_sealed=1u;
    uint64_t width=((uint64_t)FB.width+128u+63u)&~63ull;
    uint64_t height=((uint64_t)FB.height+128u+63u)&~63ull;
    if(width<1024u)width=1024u;
    if(height<1024u)height=1024u;
    uint64_t bytes=width*height*4u;
    if(width>UINT32_MAX || height>UINT32_MAX || bytes>GPU_RENDER_MAX_SURFACE_BYTES)goto failed;
    for(uint32_t i=0;i<KGFX_MAX_COMPOSITION_LAYERS;++i) {
        kgfx_window_layer_state *layer=&g_window_layers[i];
        if(gpu_render_surface_create_reserved(&(gpu_render_surface_desc){64,64,GPU_RENDER_FORMAT_BGRX8888},bytes,&layer->surface) ||
            gpu_render_surface_target(layer->surface,&layer->target) ||
            gpu_render_surface_texture(layer->surface,GPU_RENDER_SAMPLE_NEAREST,&layer->texture))goto failed;
        asm_dma_clean_range(layer->target.cpu_pixels,layer->target.cpu_bytes);
    }
    for(uint32_t i=0;i<KGFX_UI_ATLASES;++i) {
        kgfx_ui_atlas *atlas=&U.atlases[i];
        if(gpu_render_surface_create(&(gpu_render_surface_desc){(uint32_t)width,(uint32_t)height,GPU_RENDER_FORMAT_ARGB8888},&atlas->surface) ||
            gpu_render_surface_target(atlas->surface,&atlas->target) ||
            gpu_render_surface_texture(atlas->surface,GPU_RENDER_SAMPLE_NEAREST,&atlas->texture))goto failed;
        asm_dma_clean_range(atlas->target.cpu_pixels,atlas->target.cpu_bytes);
        atlas->texture.device_coherent=1u;
    }
    U.atlases[0].y=1u;U.resources_ready=1u;return 0;
failed:
    /* No GPU domain exists yet, so partial preparation can be released. */
    for(uint32_t i=0;i<KGFX_MAX_COMPOSITION_LAYERS;++i) {
        if(g_window_layers[i].surface.generation)(void)gpu_render_surface_release(g_window_layers[i].surface);
        g_window_layers[i]=(kgfx_window_layer_state){0};
    }
    for(uint32_t i=0;i<KGFX_UI_ATLASES;++i) {
        if(U.atlases[i].surface.generation)(void)gpu_render_surface_release(U.atlases[i].surface);
        U.atlases[i]=(kgfx_ui_atlas){0};
    }
    U.status=0u;return -1;
}
static kgfx_gpu_ui_diagnostic g_gpu_ui_diagnostic;
void kgfx_gpu_ui_diagnostic_read(kgfx_gpu_ui_diagnostic *out)
{ if(out)*out=g_gpu_ui_diagnostic; }

uint8_t kgfx_gpu_ui_busy(void) { return U.active; }
uint8_t kgfx_gpu_ui_needs_present(void) { return U.present_pending; }
void kgfx_gpu_ui_frame_submitted(void) { U.present_pending=0u; }
uint32_t kgfx_gpu_ui_status(void) { return U.status; }
void kgfx_gpu_ui_enable(uint8_t enabled) {
    if(!U.active)U.status=enabled && !(U.resources_sealed && !U.resources_ready)?1u:0u;
}

static gpu_render_ui_draw *kgfx_gpu_ui_material(gpu_render_pipeline_kind pipeline,
    kcolor colour,uint8_t alpha,const gpu_render_texture *texture)
{
    if(U.failed)return 0;
    gpu_render_ui_draw material={.pipeline=pipeline,.scissor={0u,0u,U.width,U.height},
        .colour={(float)colour.r/255.0f,(float)colour.g/255.0f,(float)colour.b/255.0f,(float)alpha/255.0f},
        .alpha_blend=!g_layer_clear && (texture!=0 || alpha!=255u)};
    if(texture)material.texture=*texture;
    if(alpha!=255u)U.features|=32u;
    gpu_render_ui_draw *draw=U.draw_count?&U.draws[U.draw_count-1u]:0;
    uint8_t same=draw && draw->pipeline==pipeline && draw->alpha_blend==material.alpha_blend &&
        draw->texture.surface.slot==material.texture.surface.slot &&
        draw->texture.surface.generation==material.texture.surface.generation;
    if(same)for(uint32_t i=0u;i<4u;++i)if(draw->colour[i]!=material.colour[i])same=0u;
    if(!same || draw->vertex_count+6u>GPU_RENDER_MAX_UI_VERTICES) {
        if(U.draw_count==KGFX_UI_DRAWS){U.failed=1u;return 0;}
        draw=&U.draws[U.draw_count++];*draw=material;draw->vertices=&U.vertices[U.vertex_count];
    }
    if(U.vertex_count+6u>KGFX_UI_VERTICES){U.failed=1u;return 0;}
    return draw;
}

static void kgfx_gpu_ui_quad(gpu_render_ui_draw *draw,float x0,float y0,float x1,float y1,
    float u0,float v0,float u1,float v1)
{
    if(!draw)return;
    const gpu_render_ui_vertex vertices[6]={
        {x0,y0,u0,v0},{x1,y0,u1,v0},{x0,y1,u0,v1},
        {x1,y0,u1,v0},{x1,y1,u1,v1},{x0,y1,u0,v1}};
    for(uint32_t i=0u;i<6u;++i)U.vertices[U.vertex_count++]=vertices[i];
    draw->vertex_count+=6u;
}

static void kgfx_gpu_capture_rect(int32_t x,int32_t y,uint32_t w,uint32_t h,kcolor c,uint8_t a)
{
    if((!a && !g_layer_clear)||!w||!h||U.failed)return;
    kgfx_clip_rect rect={x,y,x+(int32_t)w,y+(int32_t)h,1u},screen=fb_clip_rect();
    if(!clip_intersect(&rect,&screen) || !clip_intersect(&rect,&g_bb_clip))return;
    if(g_gpu_ui_object<g_obj_count)U.features|=1u<<g_objs[g_gpu_ui_object].kind;
    /* Put solid colours in the atlas's reserved first row. Solid geometry
     * and coloured text now share one signed textured pipeline and can stay
     * in painter order in the same draw, rather than three draws/button. */
    uint32_t colour=((uint32_t)a<<24)|((uint32_t)c.r<<16)|((uint32_t)c.g<<8)|c.b;
    uint32_t index=0u;while(index<U.palette_count && U.palette[index]!=colour)++index;
    kgfx_ui_atlas *atlas=&U.atlases[0];
    if(index==U.palette_count) {
        if(U.palette_count==1024u){U.failed=U.evict=1u;return;}
        U.palette[U.palette_count++]=colour;
        ((uint32_t *)atlas->target.cpu_pixels)[index]=colour;
        asm_dma_clean_range((uint32_t *)atlas->target.cpu_pixels+index,4u);
        g_metrics.gpu_upload_bytes+=4u;
    }
    if(a!=255u)U.features|=32u;
    float u=((float)index+0.5f)/(float)atlas->target.width;
    float v=0.5f/(float)atlas->target.height;
    kgfx_gpu_ui_quad(kgfx_gpu_ui_material(GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED,white,255u,&atlas->texture),
        (float)rect.x0,(float)rect.y0,(float)rect.x1,(float)rect.y1,u,v,u,v);
}

static kgfx_ui_cached_texture *kgfx_gpu_ui_texture(const uint32_t *source,
    uint32_t width,uint32_t height,uint32_t stride,uint8_t alpha,uint8_t opaque)
{
    uint16_t idx=g_gpu_ui_object;
    kgfx_obj *object=&g_objs[idx];
    kgfx_ui_cached_texture *cache=&U.textures[idx];
    uint64_t key=object->kind==KGFX_OBJ_TEXT?kgfx_text_cache_key(object):
        obj_visual_hash(object,&(kgfx_resolved_obj){0});
    if(cache->valid && cache->generation==g_obj_generation[idx] && cache->key==key &&
        cache->source==source && cache->w==width && cache->h==height &&
        cache->alpha==alpha && cache->opaque==opaque)return cache;
    uint8_t reuse=cache->valid && cache->generation==g_obj_generation[idx] &&
        cache->w==width && cache->h==height;
    kgfx_clip_rect upload={0,0,(int32_t)width,(int32_t)height,1u};
    if(reuse && object->kind==KGFX_OBJ_IMAGE && cache->source==source &&
        cache->alpha==alpha && cache->opaque==opaque && width==object->u.image.src_w &&
        height==object->u.image.src_h && g_image_damage[idx].rect.enabled &&
        g_image_damage[idx].base_version==cache->version)
        upload=g_image_damage[idx].rect;
    if(!reuse) {
        uint32_t a;
        for(a=0u;a<KGFX_UI_ATLASES;++a) {
            kgfx_ui_atlas *atlas=&U.atlases[a];
            if(!atlas->surface.generation) {
                if(U.resources_sealed)continue;
                uint32_t aw=width>1024u?(width+63u)&~63u:1024u,ah=height>1024u?height:1024u;
                gpu_render_surface_desc desc={aw,ah,GPU_RENDER_FORMAT_ARGB8888};
                if(gpu_render_surface_create(&desc,&atlas->surface) ||
                    gpu_render_surface_target(atlas->surface,&atlas->target) ||
                    gpu_render_surface_texture(atlas->surface,GPU_RENDER_SAMPLE_NEAREST,&atlas->texture)) {
                    if(atlas->surface.generation)(void)gpu_render_surface_release(atlas->surface);
                    *atlas=(kgfx_ui_atlas){0};continue;
                }
                asm_dma_clean_range(atlas->target.cpu_pixels,atlas->target.cpu_bytes);
                atlas->texture.device_coherent=1u;
            }
            if(width>atlas->target.width||height>atlas->target.height)continue;
            if(atlas->x+width>atlas->target.width) { atlas->x=0u;atlas->y+=atlas->row_height;atlas->row_height=0u; }
            if(atlas->y+height>atlas->target.height)continue;
            *cache=(kgfx_ui_cached_texture){.atlas=(uint8_t)a,.x=atlas->x,.y=atlas->y,.w=width,.h=height};
            atlas->x+=width;if(height>atlas->row_height)atlas->row_height=height;
            break;
        }
        if(a==KGFX_UI_ATLASES){U.failed=U.evict=1u;return 0;}
    }
    kgfx_ui_atlas *atlas=&U.atlases[cache->atlas];
    for(int32_t y=upload.y0;y<upload.y1;++y) {
        uint32_t *dst=(uint32_t *)((uint8_t *)atlas->target.cpu_pixels+
            (uint64_t)(cache->y+y)*atlas->target.stride_bytes)+cache->x;
        for(int32_t x=upload.x0;x<upload.x1;++x) {
            uint32_t p=source[(uint64_t)y*stride+x];
            uint32_t a=opaque?255u:((p>>24)*alpha)/255u;
            if(a && a!=255u)U.features|=32u;
            dst[x]=(p&0xffffffu)|(a<<24);
        }
        asm_dma_clean_range_raw(dst+upload.x0,(uint64_t)(upload.x1-upload.x0)*4u);
        g_metrics.gpu_upload_bytes+=(uint64_t)(upload.x1-upload.x0)*4u;
    }
    kgfx_flush_commit();
    cache->key=key;cache->source=source;cache->version=object->kind==KGFX_OBJ_IMAGE?object->u.image.content_version:0u;
    cache->generation=g_obj_generation[idx];cache->alpha=alpha;cache->opaque=opaque;cache->valid=1u;
    return cache;
}

static void kgfx_gpu_capture_image(int32_t x,int32_t y,uint32_t w,uint32_t h,
    const uint32_t *source,uint32_t stride,uint8_t alpha,uint8_t opaque)
{
    if(!source||!w||!h||stride<w||!alpha||U.failed)return;
    kgfx_clip_rect rect={x,y,x+(int32_t)w,y+(int32_t)h,1u},screen=fb_clip_rect();
    if(!clip_intersect(&rect,&screen)||!clip_intersect(&rect,&g_bb_clip))return;
    U.features|=1u<<g_objs[g_gpu_ui_object].kind;
    kgfx_ui_cached_texture *cache=kgfx_gpu_ui_texture(source,w,h,stride,alpha,opaque);
    if(!cache)return;
    U.features|=32u;
    kgfx_ui_atlas *atlas=&U.atlases[cache->atlas];
    kgfx_gpu_ui_quad(kgfx_gpu_ui_material(GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED,white,255u,&atlas->texture),
        (float)rect.x0,(float)rect.y0,(float)rect.x1,(float)rect.y1,
        (float)(cache->x+rect.x0-x)/atlas->target.width,(float)(cache->y+rect.y0-y)/atlas->target.height,
        (float)(cache->x+rect.x1-x)/atlas->target.width,(float)(cache->y+rect.y1-y)/atlas->target.height);
}

static uint8_t kgfx_gpu_ui_begin(kgfx_window_layer_state *layer,uint16_t n)
{
    gpu_render_status status;gpu_render_query_status(&status);
    if(!g_gpu_present_enabled||!U.status||U.status==3u||U.active||
        (U.resources_sealed && !U.resources_ready)||
        !(status.capabilities&GPU_RENDER_CAP_UI_GEOMETRY))return 0u;
    for(uint16_t i=0u;i<n;++i)
        if(obj_rotation_active(&g_objs[g_layer_entries[i].idx]))return 0u;
    if(!U.atlases[0].surface.generation) {
        if(U.resources_sealed)return 0u;
        kgfx_ui_atlas *atlas=&U.atlases[0];
        gpu_render_surface_desc desc={1024u,1024u,GPU_RENDER_FORMAT_ARGB8888};
        if(gpu_render_surface_create(&desc,&atlas->surface) ||
            gpu_render_surface_target(atlas->surface,&atlas->target) ||
            gpu_render_surface_texture(atlas->surface,GPU_RENDER_SAMPLE_NEAREST,&atlas->texture)) {
            if(atlas->surface.generation)(void)gpu_render_surface_release(atlas->surface);
            *atlas=(kgfx_ui_atlas){0};return 0u;
        }
        asm_dma_clean_range(atlas->target.cpu_pixels,atlas->target.cpu_bytes);
        atlas->texture.device_coherent=1u;atlas->y=1u;
    }
    if(U.evict) {
        for(uint32_t i=0u;i<KGFX_MAX_OBJS;++i)U.textures[i].valid=0u;
        for(uint32_t i=0u;i<KGFX_UI_ATLASES;++i)U.atlases[i].x=U.atlases[i].y=U.atlases[i].row_height=0u;
        U.atlases[0].y=1u;U.palette_count=0u;
        U.evict=0u;
    }
    U.draw_count=U.vertex_count=U.next_draw=0u;U.fence=0u;U.failed=0u;U.features=0u;
    if(g_layer_alpha)U.features|=64u;
    U.foreground=0u;
    U.target=layer->target;U.layer=layer;U.width=FB.width;U.height=FB.height;
    U.started=kgfx_counter_now();
    for(uint16_t i=0u;i<n;++i)U.features|=1u<<g_objs[g_layer_entries[i].idx].kind;
    g_gpu_ui_capture_failed=0u;g_gpu_ui_capture=1u;return 1u;
}

static uint8_t kgfx_gpu_ui_finish(uint16_t n,kcolor clear)
{
    g_gpu_ui_capture=0u;
    if(U.failed||g_gpu_ui_capture_failed||!U.draw_count)return 0u;
    if((U.layer->gpu_verified_features&U.features)!=U.features) {
        U.reference_pages=((uint64_t)U.target.stride_bytes*U.height+4095u)/4096u;
        U.reference=pmem_alloc_pages(U.reference_pages);
        if(!U.reference)return 0u;
        uint8_t *saved=BB_ptr;BB_ptr=(uint8_t *)U.reference;
        kgfx_clip_rect full=fb_clip_rect();
        render_entries_in_region(g_layer_entries,n,g_layer_resolved,g_layer_current,&full,clear);
        BB_ptr=saved;
    }
    U.active=1u;++g_metrics.gpu_jobs;return 1u;
}

static void kgfx_gpu_ui_complete(uint8_t success)
{
    uint64_t frequency=kgfx_counter_frequency();
    if(frequency)g_metrics.gpu_last_job_us=((kgfx_counter_now()-U.started)*1000000u)/frequency;
    if(g_metrics.gpu_last_job_us>g_metrics.gpu_max_job_us)g_metrics.gpu_max_job_us=g_metrics.gpu_last_job_us;
    ++g_metrics.gpu_completed_jobs;
    if(U.reference && success) {
        asm_dma_invalidate_range(U.target.cpu_pixels,(uint64_t)U.target.stride_bytes*U.height);
        uint32_t stride=U.target.stride_bytes/4u;
        const uint32_t mask=(U.features & 64u) ? 0xffffffffu : 0xffffffu;
        for(uint32_t y=0u;y<U.height&&success;++y)
            for(uint32_t x=0u;x<U.width;++x)
                if((((uint32_t *)U.target.cpu_pixels)[(uint64_t)y*stride+x]&mask)!=
                   (U.reference[(uint64_t)y*stride+x]&mask)){
                    success=0u;++g_metrics.gpu_parity_failures;
                    g_gpu_ui_diagnostic=(kgfx_gpu_ui_diagnostic){.parity=1u,
                        .foreground=U.foreground,.x=x,.y=y,
                        .expected=U.reference[(uint64_t)y*stride+x]&mask,
                        .actual=((uint32_t *)U.target.cpu_pixels)[(uint64_t)y*stride+x]&mask};
                    break;
                }
    }
    if(success) { U.layer->gpu_verified_features|=U.features;U.status=2u; }
    else {
        U.status=3u;
        if(U.reference) {
            kmemcpy64(U.target.cpu_pixels,U.reference,(uint32_t)((uint64_t)U.target.stride_bytes*U.height));
            asm_dma_clean_range(U.target.cpu_pixels,(uint64_t)U.target.stride_bytes*U.height);
        } else { U.layer->content_hash=U.layer->source_hash=0u;U.layer->compositable=0u;g_have_prev_frame=0u; }
    }
    if(U.reference)pmem_free_pages(U.reference,U.reference_pages);
    U.reference=0;U.reference_pages=0u;U.active=0u;U.fence=0u;
    if(!U.foreground)U.present_pending=1u;
}

void kgfx_gpu_ui_update(int completed,uint8_t device_busy)
{
    if(!U.active)return;
    if(U.fence) {
        if(completed>0)return;
        if(completed<0){++g_metrics.gpu_submit_errors;g_metrics.gpu_last_error=completed;
            g_gpu_ui_diagnostic=(kgfx_gpu_ui_diagnostic){.error=completed,.foreground=U.foreground};
            kgfx_gpu_ui_complete(0u);return;}
        U.fence=0u;
        if(U.next_draw==U.draw_count){kgfx_gpu_ui_complete(1u);return;}
    }
    if(device_busy)return;
    uint32_t count=U.draw_count-U.next_draw;
    if(count>GPU_RENDER_MAX_BATCH_DRAWS)count=GPU_RENDER_MAX_BATCH_DRAWS;
    int rc=gpu_render_submit_ui(&U.target,&U.draws[U.next_draw],count,&U.fence);
    if(rc!=0){++g_metrics.gpu_submit_errors;g_metrics.gpu_last_error=rc;
        g_gpu_ui_diagnostic=(kgfx_gpu_ui_diagnostic){.error=rc,.foreground=U.foreground};
        kgfx_gpu_ui_complete(0u);return;}
    g_metrics.gpu_draws+=count;
    for(uint32_t i=0u;i<count;++i)g_metrics.gpu_vertices+=U.draws[U.next_draw+i].vertex_count;
    U.next_draw+=count;
}

int kgfx_gpu_overlay_submit(const gpu_render_target *target,
                            const gpu_render_rect *damage)
{
    static kgfx_window_layer_state foreground;
    if(!target||!damage||target->width!=FB.width||target->height!=FB.height)return 0;
    /* FPS text shares the foreground atlas and draw order with the shell. */
    /* Rotation currently uses the exact software sampling path. Do not let
     * a partially captured overlay alter the completed composition target. */
    for(uint16_t i=0u;i<g_render_entry_count;++i) {
        uint16_t idx=g_render_entries[i].idx;
        if(!g_render_current[idx].renderable)continue;
        uint16_t root=g_render_resolved[idx].root_idx;
        // The dock and glass popups sit above the GPU stack. Blur needs
        // the completed pixels, which are unavailable during draw capture.
        // Only fall back for foreground updates intersecting the glass.
        if(idx==root && kgfx_root_is_gpu_foreground(root) &&
           g_objs[idx].kind==KGFX_OBJ_RECT && g_objs[idx].u.rect.blur){
            kgfx_clip_rect area=g_render_current[idx].bounds;
            kgfx_clip_rect changed={(int)damage->x,(int)damage->y,
                (int)(damage->x+damage->width),(int)(damage->y+damage->height),1};
            if(clip_intersect(&area,&changed))return 0;
        }
        if((kgfx_root_is_gpu_foreground(root)||
            (g_gpu_overlay_object.idx>=0 && root==(uint16_t)g_gpu_overlay_object.idx)) &&
            obj_rotation_active(&g_objs[idx]))return 0;
    }
    foreground.target=*target;
    if(!kgfx_gpu_ui_begin(&foreground,0u))return 0;
    U.foreground=1u;
    kgfx_gpu_overlay_present_cpu(target,damage);
    g_gpu_ui_capture=0u;
    if(U.failed||g_gpu_ui_capture_failed||!U.draw_count)return 0;
    if((foreground.gpu_verified_features&U.features)!=U.features) {
        U.reference_pages=((uint64_t)target->stride_bytes*target->height+4095u)/4096u;
        U.reference=pmem_alloc_pages(U.reference_pages);
        if(!U.reference)return 0;
        asm_dma_invalidate_range(target->cpu_pixels,(uint64_t)target->stride_bytes*target->height);
        kmemcpy64(U.reference,target->cpu_pixels,(uint32_t)((uint64_t)target->stride_bytes*target->height));
        gpu_render_target reference=*target;reference.cpu_pixels=U.reference;reference.surface=GPU_RENDER_EXTERNAL_SURFACE;
        kgfx_gpu_overlay_present_cpu(&reference,damage);
    }
    U.active=1u;++g_metrics.gpu_jobs;return 1;
}
