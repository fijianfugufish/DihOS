// Use the dock's finished-frame backdrop for topmost glass panels. The
// window collector returns slot order, so peel from the highest z and
// reverse for painting. Keep the other slots stable for retained surfaces.
static unsigned backdrop_foreground(kgfx_obj_handle *roots,unsigned *count,
                                    kgfx_obj_handle *out,unsigned capacity)
{
    unsigned n=0;
    while(*count && n<capacity){
        unsigned top=0;
        for(unsigned i=1;i<*count;++i)
            if(kgfx_obj_ref(roots[i])->z>=kgfx_obj_ref(roots[top])->z)top=i;
        const kgfx_obj *panel=kgfx_obj_ref(roots[top]);
        if(panel->kind!=KGFX_OBJ_RECT || !panel->u.rect.blur || panel->alpha==255)break;
        for(unsigned i=n;i;i--)out[i]=out[i-1];
        out[0]=roots[top];
        ++n;
        --*count;
        for(unsigned i=top;i<*count;++i)roots[i]=roots[i+1];
    }
    return n;
}

/* Filter the completed scene below a popup, never the popup text. One
 * quarter-resolution scratch surface is reserved before IOMMU attachment.
 * Submission phases own their targets until the corresponding fence retires. */
static struct {
    gpu_render_target target;
    gpu_render_texture texture;
    kgfx_composition_layer popup;
    gpu_render_rect area;
    uint8_t pending;
    uint8_t probing,probe_ready,changed,translucent,matched;
    uint32_t before[24],filtered[24],surface[24];
} backdrop;

// Probe a small grid after each fence, before overlays and scanout. Only
// totals are reported. Skip expensive full-frame readback on native GPU.
static uint32_t backdrop_read(const void *base,unsigned stride,unsigned x,unsigned y)
{
    const uint32_t *p=(const uint32_t *)((const uint8_t *)base+stride*y)+x;
    asm_dma_invalidate_range(p,sizeof(*p));
    return *p;
}

static void backdrop_probe(unsigned stage)
{
    gpu_render_rect p=backdrop.popup.destination_rect,s=backdrop.popup.source_rect;
    const gpu_render_target *frame=&G_compositor.composition_target[G_compositor.inflight_target_index];
    const gpu_render_texture *surface=&backdrop.popup.texture;
    if(stage==2)backdrop.changed=backdrop.translucent=backdrop.matched=0;
    for(unsigned i=0;i<24;++i){
        unsigned x=(1+i%6)*p.width/7,y=(1+i/6)*p.height/5;
        uint32_t pixel=backdrop_read(frame->cpu_pixels,frame->stride_bytes,p.x+x,p.y+y);
        if(stage==0)backdrop.before[i]=pixel;
        else if(stage==1){
            backdrop.filtered[i]=pixel;
            backdrop.surface[i]=backdrop_read(surface->cpu_pixels,surface->stride_bytes,s.x+x,s.y+y);
        } else {
            uint32_t fg=backdrop.surface[i],bg=backdrop.filtered[i],alpha=fg>>24;
            if((bg^backdrop.before[i])&0xffffffu)++backdrop.changed;
            if(!alpha || alpha==255)continue;
            ++backdrop.translucent;
            int match=1;
            for(unsigned shift=0;shift<24;shift+=8){
                int expected=((fg>>shift)&255)+(((bg>>shift)&255)*(255-alpha)+127)/255;
                int delta=(int)((pixel>>shift)&255)-expected;
                if(delta < -2 || delta > 2)match=0;
            }
            if(match)++backdrop.matched;
        }
    }
    if(stage==2){backdrop.probe_ready=1;backdrop.probing=0;}
}

static void backdrop_prepare(unsigned w,unsigned h)
{
    if(backdrop.target.cpu_pixels)return;
    gpu_render_surface_handle surface={0};
    gpu_render_surface_desc desc={((w+3)/4+63u)&~63u,(h+3)/4,GPU_RENDER_FORMAT_BGRX8888};
    if(gpu_render_surface_create(&desc,&surface))return;
    if(gpu_render_surface_target(surface,&backdrop.target) ||
       gpu_render_surface_texture(surface,GPU_RENDER_SAMPLE_BILINEAR,&backdrop.texture)) {
        gpu_render_surface_release(surface);
        backdrop.target=(gpu_render_target){0};
        return;
    }
    asm_dma_clean_range(backdrop.target.cpu_pixels,backdrop.target.cpu_bytes);
    backdrop.texture.device_coherent=1;
}

static unsigned backdrop_min(unsigned a,unsigned b){return a<b?a:b;}
static unsigned backdrop_max(unsigned a,unsigned b){return a>b?a:b;}

/* Ensure every source texel is fresh, including the filter halo. Damage
 * outside the popup costs no extra passes. The topmost panel is deferred. */
static void backdrop_plan(kgfx_composition_layer *layers,uint32_t *count,gpu_render_rect *damage)
{
    backdrop.pending=0;
    if(!*count || !backdrop.target.cpu_pixels)return;
    kgfx_composition_layer panel=layers[*count-1];
    if(!panel.blur)return;
    gpu_render_rect p=panel.destination_rect,d=*damage;
    if(d.x>=p.x+p.width || d.y>=p.y+p.height || p.x>=d.x+d.width || p.y>=d.y+d.height)return;
    unsigned x=p.x>8?p.x-8:0,y=p.y>8?p.y-8:0;
    unsigned r=backdrop_min(p.x+p.width+8,G_compositor.frame_source.width);
    unsigned b=backdrop_min(p.y+p.height+8,G_compositor.frame_source.height);
    if(r<=x || b<=y || (r-x+3)/4>backdrop.target.width || (b-y+3)/4>backdrop.target.height)return;
    backdrop.area=(gpu_render_rect){x,y,r-x,b-y};
    damage->x=backdrop_min(d.x,x);damage->y=backdrop_min(d.y,y);
    damage->width=backdrop_max(d.x+d.width,r)-damage->x;
    damage->height=backdrop_max(d.y+d.height,b)-damage->y;
    backdrop.popup=panel;backdrop.pending=1;
    --*count;
}

static float backdrop_clamp(float value,float lo,float hi)
{
    return value<lo?lo:(value>hi?hi:value);
}

static void backdrop_quad(gpu_render_ui_draw *draw,gpu_render_ui_vertex *buffer,
    float x,float y,float w,float h,float sx,float sy,float sw,float sh,
    unsigned scratch_w,unsigned scratch_h)
{
    /* The UI broker rejects out-of-range UVs before sampler clamping.
     * On the return pass the scratch allocation can be larger than the
     * freshly written region. Stop at texel centres to exclude old data. */
    float lo=scratch_w?0.5f:0.0f;
    float max_x=scratch_w?scratch_w-0.5f:draw->texture.width;
    float max_y=scratch_h?scratch_h-0.5f:draw->texture.height;
    float u=backdrop_clamp(sx,lo,max_x)/draw->texture.width;
    float v=backdrop_clamp(sy,lo,max_y)/draw->texture.height;
    float r=backdrop_clamp(sx+sw,lo,max_x)/draw->texture.width;
    float b=backdrop_clamp(sy+sh,lo,max_y)/draw->texture.height;
    const gpu_render_ui_vertex q[]={{x,y,u,v},{x+w,y,r,v},{x,y+h,u,b},
                                    {x+w,y,r,v},{x+w,y+h,r,b},{x,y+h,u,b}};
    for(int i=0;i<6;i++)buffer[draw->vertex_count++]=q[i];
}

/* Keep shader changes across fences on X1-85. Pass 2 draws sharp content
 * after the filter. The standard textured fallback batches it with pass 1. */
static int backdrop_submit(unsigned pass)
{
    unsigned up=pass!=0;
    unsigned filter=G_compositor.filter_available;
    static gpu_render_ui_vertex verts[5][GPU_RENDER_MAX_UI_VERTICES];
    gpu_render_ui_draw draws[5]={0};
    unsigned index=G_compositor.inflight_target_index;
    gpu_render_target *target=up?&G_compositor.composition_target[index]:&backdrop.target;
    gpu_render_texture source=up?backdrop.texture:G_compositor.composition_texture[index];
    source.sample_mode=GPU_RENDER_SAMPLE_BILINEAR;
    gpu_render_rect a=backdrop.area,p=backdrop.popup.destination_rect,s=backdrop.popup.source_rect;
    unsigned w=(a.width+3)/4,h=(a.height+3)/4;
    float scale_x=(float)w/a.width,scale_y=(float)h/a.height;
    unsigned n=pass==2?0:filter?1:4;
    for(unsigned i=0;i<n;i++){
        draws[i]=(gpu_render_ui_draw){.pipeline=GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED,
            .scissor={0,0,target->width,target->height},.vertices=verts[i],
            .colour={1,1,1,1.0f/(i+1)},.texture=source,.alpha_blend=i!=0};
        float dx=(i&1)?1.0f:-1.0f,dy=(i&2)?1.0f:-1.0f;
        if(filter){
            float offset=up?0.8f:1.0f;
            draws[i].pipeline=GPU_RENDER_PIPELINE_POPUP_FILTER;
            draws[i].colour[0]=offset/source.width;
            draws[i].colour[1]=offset/source.height;
            draws[i].colour[2]=((up?w:source.width)-0.5f)/source.width;
            draws[i].colour[3]=((up?h:source.height)-0.5f)/source.height;
            dx=dy=0;
        }
        if(!up){
            backdrop_quad(&draws[i],verts[i],0,0,w,h,a.x+dx,a.y+dy,a.width,a.height,0,0);
            continue;
        }
        unsigned pad=backdrop.popup.pad;
        unsigned left=p.x+(pad>s.x?pad-s.x:0),top=p.y+(pad>s.y?pad-s.y:0);
        unsigned right=p.x+p.width,bottom=p.y+p.height;
        if(right>left+pad)right-=pad;
        if(bottom>top+pad)bottom-=pad;
        if(right<=left || bottom<=top)continue;
        unsigned radius=backdrop_min(backdrop.popup.radius,backdrop_min((right-left)/2,(bottom-top)/2));
        if(radius>120)radius=120;
        // Rounded strips keep the shadow and transparent corners unfiltered.
        for(unsigned row=0;row<bottom-top;){
            unsigned deep=backdrop_min(row,bottom-top-row-1),inset=0,rows=1;
            if(deep>=radius)rows=bottom-top-row-radius;
            else while((radius-inset)*(radius-inset)+(radius-deep)*(radius-deep)>radius*radius)++inset;
            unsigned x=left+inset,y=top+row,width=right-left-2*inset;
            if(width)backdrop_quad(&draws[i],verts[i],x,y,width,rows,
                (x-a.x)*scale_x+dx*0.8f,(y-a.y)*scale_y+dy*0.8f,width*scale_x,rows*scale_y,
                filter?0:w,filter?0:h);
            row+=rows;
        }
    }
    if(pass==1 && filter && !draws[0].vertex_count)
        return GPU_RENDER_DISPATCH_CPU_FALLBACK;
    if(pass==2 || (up && !filter)){
        if(!draws[0].vertex_count)n=0;
        draws[n]=(gpu_render_ui_draw){.pipeline=GPU_RENDER_PIPELINE_COMPOSITOR_TEXTURED,
            .scissor={0,0,target->width,target->height},.vertices=verts[n],
            .colour={1,1,1,1},.texture=backdrop.popup.texture,.alpha_blend=1};
        backdrop_quad(&draws[n],verts[n],p.x,p.y,p.width,p.height,s.x,s.y,s.width,s.height,0,0);
        ++n;
    }
    uint64_t fence=0;
    return gpu_render_submit_ui(target,draws,n,&fence);
}
