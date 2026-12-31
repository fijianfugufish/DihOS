#include "editor.h"

// Pixels are journalled in 32x32 tiles, once per gesture. Property snapshots
// reference the same image handles; undo restores only the tiles that changed.
enum { TILE = 32, HISTORY_BYTES = 32 * 1024 * 1024 };
struct editor_pixel_patch
{
    editor_pixel_patch *next;
    uint32_t image, x, y, w, h;
    uint32_t before[TILE * TILE];
    uint32_t after[TILE * TILE];
    uint8_t coverage[TILE * TILE];
};

// SACX exposes only sixteen outstanding page allocations per task. Suballocate
// reusable blocks so a long brush stroke does not consume one API slot per tile.
struct alignas(16) editor_block {editor_block *next,*previous;uint32_t bytes;uint8_t used;};
static editor_block *arenas[12];
static uint32_t arena_count=0,arena_bytes=0;
void *editor_alloc(uint32_t bytes)
{
    if(!bytes||bytes>96u*1024*1024-64)return 0;uint32_t need=(bytes+15u)&~15u;
    for(uint32_t attempt=0;attempt<2;++attempt)
    {
        for(uint32_t i=0;i<arena_count;++i)for(editor_block *b=arenas[i];b;b=b->next)
        {
            if(b->used||b->bytes<need)continue;
            if(b->bytes>=need+sizeof(editor_block)+16)
            {
                editor_block *tail=(editor_block *)((uint8_t *)(b+1)+need);*tail=(editor_block){};
                tail->bytes=b->bytes-need-sizeof(editor_block);tail->next=b->next;tail->previous=b;
                if(tail->next)tail->next->previous=tail;b->next=tail;b->bytes=need;
            }
            b->used=1;editor_zero_memory(b+1,need);return b+1;
        }
        if(attempt||arena_count==12)return 0;
        uint32_t chunk=8u*1024*1024;if(need+sizeof(editor_block)>chunk)chunk=(need+(uint32_t)sizeof(editor_block)+4095u)&~4095u;
        if(arena_bytes+chunk>96u*1024*1024)return 0;
        void *memory=0;if(!SACX_API_HAS(g_api,mem_alloc)||g_api->mem_alloc(chunk,&memory)||!memory)return 0;
        editor_block *b=(editor_block *)memory;*b=(editor_block){};b->bytes=chunk-sizeof(editor_block);arenas[arena_count++]=b;arena_bytes+=chunk;
    }
    return 0;
}
void editor_free(void *p)
{
    if(!p)return;editor_block *b=(editor_block *)p-1;b->used=0;
    if(b->next&&!b->next->used){editor_block *n=b->next;b->bytes+=sizeof(editor_block)+n->bytes;b->next=n->next;if(b->next)b->next->previous=b;}
    if(b->previous&&!b->previous->used){editor_block *previous=b->previous;previous->bytes+=sizeof(editor_block)+b->bytes;previous->next=b->next;if(previous->next)previous->next->previous=previous;}
}

static void free_patches(editor_pixel_patch *p)
{
    while (p) { editor_pixel_patch *next = p->next; editor_free(p); p = next; }
}
static void publish_pixels(uint32_t image,uint32_t *pixels,uint32_t stride,uint32_t x,uint32_t y,uint32_t w,uint32_t h)
{
    if(SACX_API_HAS(g_api,img_publish_region))(void)g_api->img_publish_region(image,pixels,stride,x,y,w,h);
    else (void)g_api->img_touch(image);
}
void document_pixel_history_discard(editor_snapshot *s)
{
    for (editor_pixel_patch *p = s->patches; p; p = p->next)
        if (g_doc.history_bytes >= sizeof(*p)) g_doc.history_bytes -= sizeof(*p);
    free_patches(s->patches); s->patches = 0;
}
void document_pixel_history_clear(editor_document *d)
{
    for (uint32_t i = 0; i < d->history_count; ++i)
    { free_patches(d->history[i].patches); d->history[i].patches = 0; }
    free_patches(d->pending_patches); d->pending_patches = 0; d->history_bytes = 0;
    editor_zero_memory(d->pending_tiles,sizeof(d->pending_tiles));
}
void document_pixel_history_apply(editor_pixel_patch *p, int redo)
{
    for (; p; p = p->next)
    {
        uint32_t *pixels = 0, stride = 0;
        if (g_api->img_pixels(p->image, &pixels, &stride) != 0) continue;
        const uint32_t *src = redo ? p->after : p->before;
        for (uint32_t y = 0; y < p->h; ++y)
            for (uint32_t x = 0; x < p->w; ++x)
                pixels[(uint64_t)(p->y + y) * stride + p->x + x] = src[y * TILE + x];
        publish_pixels(p->image,pixels,stride,p->x,p->y,p->w,p->h);
    }
}
static uint32_t tile_slot(uint32_t image,uint32_t x,uint32_t y)
{
    uint32_t slot=(image*2654435761u^x*73856093u^y*19349663u)&8191u;
    for(uint32_t probe=0;probe<8192;++probe)
    {
        editor_pixel_patch *p=g_doc.pending_tiles[slot];
        if(!p||(p->image==image&&p->x==x&&p->y==y))return slot;
        slot=(slot+1)&8191u;
    }
    return 8192;
}
int document_touch_tile(uint32_t image, uint32_t x, uint32_t y)
{
    x = x / TILE * TILE; y = y / TILE * TILE;
    uint32_t slot=tile_slot(image,x,y);
    if(slot==8192)return -1;
    if(g_doc.pending_tiles[slot])return 0;
    if (g_doc.history_bytes + sizeof(editor_pixel_patch) > HISTORY_BYTES) return -1;
    uint32_t w = 0, h = 0, stride = 0, *pixels = 0;
    if (g_api->img_size(image, &w, &h) != 0 || x >= w || y >= h ||
        g_api->img_pixels(image, &pixels, &stride) != 0) return -1;
    editor_pixel_patch *p = (editor_pixel_patch *)editor_alloc(sizeof(editor_pixel_patch));
    if (!p) return -1;
    p->image = image; p->x = x; p->y = y;
    p->w = w - x < TILE ? w - x : TILE; p->h = h - y < TILE ? h - y : TILE;
    for (uint32_t iy = 0; iy < p->h; ++iy)
        for (uint32_t ix = 0; ix < p->w; ++ix)
            p->before[iy * TILE + ix] = pixels[(uint64_t)(y + iy) * stride + x + ix];
    p->next = g_doc.pending_patches; g_doc.pending_patches = p;
    g_doc.pending_tiles[slot]=p;
    g_doc.history_bytes += sizeof(*p);
    return 0;
}
void document_pixel_history_commit(void)
{
    for (editor_pixel_patch *p = g_doc.pending_patches; p; p = p->next)
    {
        uint32_t *pixels = 0, stride = 0;
        if (g_api->img_pixels(p->image, &pixels, &stride) != 0) continue;
        for (uint32_t y = 0; y < p->h; ++y)
            for (uint32_t x = 0; x < p->w; ++x)
                p->after[y * TILE + x] = pixels[(uint64_t)(p->y + y) * stride + p->x + x];
    }
    g_doc.history[g_doc.history_pos].patches = g_doc.pending_patches;
    g_doc.pending_patches = 0;
    editor_zero_memory(g_doc.pending_tiles,sizeof(g_doc.pending_tiles));
}

uint32_t editor_blend(uint32_t dst, uint32_t src, uint8_t opacity, uint32_t mode)
{
    uint32_t sa = (src >> 24) * opacity / 255u, da = dst >> 24;
    if(!sa)return da?dst:0;
    if(!mode)
    {
        if(sa==255)return src;
        if(!da)return (sa<<24)|(src&0xFFFFFFu);
        if(da==255)
        {
            uint32_t out=0xFF000000u;
            for(uint32_t shift=0;shift<=16;shift+=8)out|=((((src>>shift)&255)*sa+((dst>>shift)&255)*(255-sa)+127)/255)<<shift;
            return out;
        }
    }
    uint32_t a = sa + (da * (255u - sa) + 127u) / 255u;
    if (!a) return 0;
    uint32_t out = a << 24;
    for (uint32_t shift = 0; shift <= 16; shift += 8)
    {
        uint32_t s = (src >> shift) & 255, d = (dst >> shift) & 255, b = s;
        switch (mode)
        {
        case EDITOR_BLEND_MULTIPLY: b = s * d / 255; break;
        case EDITOR_BLEND_SCREEN: b = 255 - (255 - s) * (255 - d) / 255; break;
        case EDITOR_BLEND_OVERLAY: b = d < 128 ? 2 * s * d / 255 : 255 - 2 * (255-s) * (255-d) / 255; break;
        case EDITOR_BLEND_DARKEN: b = s < d ? s : d; break;
        case EDITOR_BLEND_LIGHTEN: b = s > d ? s : d; break;
        case EDITOR_BLEND_DIFFERENCE: b = s > d ? s - d : d - s; break;
        }
        // Blend against transparent backdrops using the unblended source colour.
        uint32_t mixed = ((255-da) * s + da * b + 127) / 255;
        uint32_t c = (mixed * sa + (d * da * (255-sa) + 127) / 255 + a/2) / a;
        out |= c << shift;
    }
    return out;
}

int document_new(uint32_t w, uint32_t h, uint32_t color)
{
    uint32_t image = 0;
    if (!w || !h || w > 8192 || h > 8192 || g_api->img_create(w,h,color,&image) != 0) return -1;
    if (document_open_image(image,"","Untitled") != 0) {g_api->img_destroy(image);return -1;}
    g_doc.edit_mode = 1; g_doc.dirty = 1;
    return 0;
}
int document_new_raster(void)
{
    uint32_t image = 0;
    if (g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,&image) != 0) return -1;
    if (document_add_raster(image,0,0) != 0) { g_api->img_destroy(image); return -1; }
    editor_copy_text(g_doc.layers[g_doc.selected_layer].name,48,"Paint layer");
    g_doc.layers[g_doc.selected_layer].clip=0;
    document_commit(); return 0;
}
int document_add_group(void)
{
    if(g_doc.layer_count>=EDITOR_MAX_LAYERS)return -1;
    int32_t selected=g_doc.selected_layer;editor_layer *l=&g_doc.layers[g_doc.layer_count++];*l=(editor_layer){};
    l->type=EDITOR_LAYER_GROUP;l->id=g_doc.next_layer_id++;l->visible=1;l->opacity=255;
    editor_copy_text(l->name,48,"Group");
    if(selected>=0){l->parent_id=g_doc.layers[selected].parent_id;g_doc.layers[selected].parent_id=l->id;}
    g_doc.selected_layer=(int32_t)g_doc.layer_count-1;document_commit();return 0;
}
static int clone_layer(const editor_layer *source,editor_layer *copy)
{
    *copy=*source;copy->image=copy->mask=0;
    if(source->type==EDITOR_LAYER_RASTER)
    {
        uint32_t *pixels=0,stride=0;
        if(g_api->img_create(source->raster_w,source->raster_h,0,&copy->image))return -1;
        if(g_api->img_pixels(copy->image,&pixels,&stride)){g_api->img_destroy(copy->image);copy->image=0;return -1;}
        for(uint32_t y=0;y<source->raster_h;++y)for(uint32_t x=0;x<source->raster_w;++x)pixels[(uint64_t)y*stride+x]=source->pixels[(uint64_t)y*source->stride+x];
        copy->pixels=pixels;copy->stride=stride;g_api->img_touch(copy->image);
    }
    if(source->mask)
    {
        uint32_t *src=0,*dst=0,ss=0,ds=0;
        if(g_api->img_create(source->raster_w,source->raster_h,0,&copy->mask)||
           g_api->img_pixels(source->mask,&src,&ss)||g_api->img_pixels(copy->mask,&dst,&ds))
        {if(copy->mask)g_api->img_destroy(copy->mask);if(copy->image)g_api->img_destroy(copy->image);copy->image=copy->mask=0;return -1;}
        for(uint32_t y=0;y<source->raster_h;++y)for(uint32_t x=0;x<source->raster_w;++x)dst[(uint64_t)y*ds+x]=src[(uint64_t)y*ss+x];
        g_api->img_touch(copy->mask);
    }
    return 0;
}
int editor_clone_image(uint32_t image,uint32_t *copy)
{
    uint32_t w=0,h=0,*src=0,*dst=0,ss=0,ds=0;*copy=0;
    if(g_api->img_size(image,&w,&h)||g_api->img_pixels(image,&src,&ss)||g_api->img_create(w,h,0,copy))return -1;
    if(g_api->img_pixels(*copy,&dst,&ds)){g_api->img_destroy(*copy);*copy=0;return -1;}
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)dst[(uint64_t)y*ds+x]=src[(uint64_t)y*ss+x];g_api->img_touch(*copy);return 0;
}
int document_image_referenced(uint32_t image)
{
    if(!image)return 0;
    for(uint32_t i=0;i<g_doc.layer_count;++i){editor_layer &l=g_doc.layers[i];if(l.image==image||l.mask==image||l.clip==image)return 1;}
    for(uint32_t h=0;h<g_doc.history_count;++h)for(uint32_t i=0;i<g_doc.history[h].layer_count;++i){editor_layer &l=g_doc.history[h].layers[i];if(l.image==image||l.mask==image||l.clip==image)return 1;}return 0;
}
void document_release_layer_assets(const editor_layer *layer)
{
    uint32_t handles[3]={layer->image,layer->mask,layer->clip};
    for(uint32_t i=0;i<3;++i){uint32_t image=handles[i];bool duplicate=false;for(uint32_t j=0;j<i;++j)duplicate=duplicate||handles[j]==image;
        if(image&&!duplicate&&image!=g_doc.selection&&!document_image_referenced(image))g_api->img_destroy(image);}
}
// Selections constrain creation and pixel tools. Later element edits act on
// the same editable object; they never retain a second outside fragment.
int document_begin_scoped_edit(editor_edit_scope *scope)
{
    *scope={};scope->index=g_doc.selected_layer;
    if(scope->index<0||(uint32_t)scope->index>=g_doc.layer_count)return -1;
    scope->original=g_doc.layers[scope->index];
    return document_layer_locked(&g_doc.layers[scope->index])?-1:0;
}
void document_cancel_scoped_edit(editor_edit_scope *scope)
{scope->split=0;}
void document_anchor_clip(editor_layer *l)
{
    if((l->type==EDITOR_LAYER_PEN||l->type==EDITOR_LAYER_HIGHLIGHTER)&&l->point_count&&!l->point_local)
    {
        int32_t x0=g_doc.points[l->point_start].x,x1=x0,y0=g_doc.points[l->point_start].y,y1=y0;
        for(uint32_t i=1;i<l->point_count;++i){editor_point p=g_doc.points[l->point_start+i];if(p.x<x0)x0=p.x;if(p.x>x1)x1=p.x;if(p.y<y0)y0=p.y;if(p.y>y1)y1=p.y;}
        l->x0=x0+l->point_dx;l->x1=x1+l->point_dx;l->y0=y0+l->point_dy;l->y1=y1+l->point_dy;l->point_local=1;
    }
    if(!l->clip||l->clip_local)return;
    int32_t pad=(l->type==EDITOR_LAYER_PEN||l->type==EDITOR_LAYER_HIGHLIGHTER)?l->stroke/2:0;
    l->clip_local=1;l->clip_x0=l->x0-pad;l->clip_y0=l->y0-pad;l->clip_x1=l->x1+pad;l->clip_y1=l->y1+pad;
}
int document_duplicate_layer(void)
{
    if(g_doc.selected_layer<0)return -1;
    uint32_t root=(uint32_t)g_doc.selected_layer,root_id=g_doc.layers[root].id;
    uint32_t source_indices[EDITOR_MAX_LAYERS],new_ids[EDITOR_MAX_LAYERS]={},count=0,rasters=0;
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        bool included=i==root;uint32_t parent=g_doc.layers[i].parent_id;
        if(g_doc.layers[root].type==EDITOR_LAYER_GROUP)
            for(uint32_t depth=0;parent&&depth<g_doc.layer_count&&!included;++depth)
            {
                if(parent==root_id){included=true;break;}
                uint32_t next=0;for(uint32_t k=0;k<g_doc.layer_count;++k)if(g_doc.layers[k].id==parent){next=g_doc.layers[k].parent_id;break;}parent=next;
            }
        if(included){source_indices[count++]=i;if(g_doc.layers[i].type==EDITOR_LAYER_RASTER)++rasters;}
    }
    if(!count||g_doc.layer_count+count>EDITOR_MAX_LAYERS||document_raster_count()+rasters>EDITOR_MAX_RASTER_LAYERS||g_doc.next_layer_id>0xFFFFFFFEu-count)return -1;
    editor_layer *copies=(editor_layer *)editor_alloc(count*sizeof(editor_layer));if(!copies)return -1;
    for(uint32_t i=0;i<count;++i)new_ids[source_indices[i]]=g_doc.next_layer_id+i;
    uint32_t cloned=0;
    for(;cloned<count;++cloned)
    {
        uint32_t index=source_indices[cloned];editor_layer *copy=&copies[cloned];
        if(clone_layer(&g_doc.layers[index],copy))break;
        copy->id=new_ids[index];
        for(uint32_t k=0;k<count;++k)if(g_doc.layers[source_indices[k]].id==copy->parent_id){copy->parent_id=new_ids[source_indices[k]];break;}
        if(index==root)editor_append_text(copy->name,sizeof(copy->name)," copy");
    }
    if(cloned!=count)
    {
        for(uint32_t i=0;i<cloned;++i){if(copies[i].image)g_api->img_destroy(copies[i].image);if(copies[i].mask)g_api->img_destroy(copies[i].mask);}
        editor_free(copies);return -1;
    }
    for(uint32_t i=0;i<count;++i){g_doc.layers[g_doc.layer_count+i]=copies[i];if(source_indices[i]==root)g_doc.selected_layer=(int32_t)(g_doc.layer_count+i);}
    g_doc.layer_count+=count;g_doc.next_layer_id+=count;editor_free(copies);document_commit();return 0;
}

int document_add_mask(void)
{
    if (g_doc.selected_layer < 0) return -1;
    editor_layer *l = &g_doc.layers[g_doc.selected_layer];
    if (l->type != EDITOR_LAYER_RASTER || document_layer_locked(l)) return -1;
    if (!l->mask && g_api->img_create(l->raster_w,l->raster_h,0xFFFFFFFF,&l->mask) != 0) return -1;
    g_doc.mask_edit = 1; document_commit(); return 0;
}

void document_select_none(void)
{
    if (g_doc.selection&&!document_image_referenced(g_doc.selection)) g_api->img_destroy(g_doc.selection);
    g_doc.selection = 0;
}
static uint32_t *selection_pixels(uint32_t *stride)
{
    // Layers retain immutable selection clips; editing the marquee uses COW.
    if(g_doc.selection&&document_image_referenced(g_doc.selection))
    {uint32_t copy=0;if(editor_clone_image(g_doc.selection,&copy))return 0;g_doc.selection=copy;}
    if (!g_doc.selection && g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,&g_doc.selection) != 0) return 0;
    uint32_t *p = 0; if (g_api->img_pixels(g_doc.selection,&p,stride) != 0) return 0; return p;
}
void document_select_shape(int32_t ax,int32_t ay,int32_t bx,int32_t by,int ellipse,int operation)
{
    uint32_t stride = 0, *p = selection_pixels(&stride); if (!p) return;
    int32_t x0=ax<bx?ax:bx, x1=ax>bx?ax:bx, y0=ay<by?ay:by, y1=ay>by?ay:by;
    int64_t w=x1-x0+1,h=y1-y0+1;
    for (uint32_t y=0;y<g_doc.canvas_h;++y) for (uint32_t x=0;x<g_doc.canvas_w;++x)
    {
        bool in=(int32_t)x>=x0 && (int32_t)x<=x1 && (int32_t)y>=y0 && (int32_t)y<=y1;
        if (in && ellipse) { int64_t dx=2*(int64_t)x-x0-x1,dy=2*(int64_t)y-y0-y1; in=dx*dx*h*h+dy*dy*w*w<=w*w*h*h; }
        uint32_t &v=p[(uint64_t)y*stride+x];
        if (!operation) v=in?255:0;
        else if (operation==1 && in) v=255;
        else if (operation==2 && in) v=0;
        else if (operation==3 && !in) v=0;
    }
    g_api->img_touch(g_doc.selection);
}
void document_select_invert(void)
{
    uint32_t stride=0,*p=selection_pixels(&stride); if (!p) return;
    for(uint32_t y=0;y<g_doc.canvas_h;++y) for(uint32_t x=0;x<g_doc.canvas_w;++x) p[(uint64_t)y*stride+x]=255-(p[(uint64_t)y*stride+x]&255);
    g_api->img_touch(g_doc.selection);
}
void document_select_polygon(const editor_point *points,uint32_t count,int operation)
{
    if(count<3||count>1024)return;
    uint32_t stride=0,*pixels=selection_pixels(&stride);if(!pixels)return;
    // Scan edges once per row, instead of testing every edge at every pixel.
    int32_t crossings[1024];
    for(uint32_t y=0;y<g_doc.canvas_h;++y)
    {
        uint32_t crossings_count=0;
        for(uint32_t i=0,j=count-1;i<count;j=i++)
        {
            int64_t ax=points[i].x,ay=points[i].y,bx=points[j].x,by=points[j].y;
            if((ay>(int64_t)y)==(by>(int64_t)y))continue;
            int32_t value=(int32_t)(ax+(bx-ax)*((int64_t)y-ay)/(by-ay));
            uint32_t k=crossings_count++;while(k&&crossings[k-1]>value){crossings[k]=crossings[k-1];--k;}crossings[k]=value;
        }
        uint32_t interval=0;
        for(uint32_t x=0;x<g_doc.canvas_w;++x)
        {
            while(interval+1<crossings_count&&(int32_t)x>=crossings[interval+1])interval+=2;
            bool inside=interval+1<crossings_count&&(int32_t)x>=crossings[interval]&&(int32_t)x<crossings[interval+1];
            uint32_t &v=pixels[(uint64_t)y*stride+x];
            if(!operation)v=inside?255:0;
            else if(operation==1&&inside)v=255;
            else if(operation==2&&inside)v=0;
            else if(operation==3&&!inside)v=0;
        }
    }
    g_api->img_touch(g_doc.selection);
}

int document_select_feather(uint32_t radius)
{
    if(!g_doc.selection||radius<1||radius>32)return -1;
    uint32_t stride=0,*p=selection_pixels(&stride),w=g_doc.canvas_w,h=g_doc.canvas_h;
    uint8_t *temp=(uint8_t *)editor_alloc(w*h);if(!temp)return -1;
    for(uint32_t y=0;y<h;++y)
    {
        uint32_t sum=0;
        for(uint32_t x=0;x<=radius&&x<w;++x)sum+=p[(uint64_t)y*stride+x]&255;
        for(uint32_t x=0;x<w;++x)
        {
            temp[(uint64_t)y*w+x]=(uint8_t)(sum/(radius*2+1));
            if(x>=radius)sum-=p[(uint64_t)y*stride+x-radius]&255;
            if(x+radius+1<w)sum+=p[(uint64_t)y*stride+x+radius+1]&255;
        }
    }
    for(uint32_t x=0;x<w;++x)
    {
        uint32_t sum=0;for(uint32_t y=0;y<=radius&&y<h;++y)sum+=temp[(uint64_t)y*w+x];
        for(uint32_t y=0;y<h;++y)
        {
            p[(uint64_t)y*stride+x]=sum/(radius*2+1);
            if(y>=radius)sum-=temp[(uint64_t)(y-radius)*w+x];
            if(y+radius+1<h)sum+=temp[(uint64_t)(y+radius+1)*w+x];
        }
    }
    editor_free(temp);g_api->img_touch(g_doc.selection);return 0;
}
int document_select_morph(uint32_t radius,int grow)
{
    if(!g_doc.selection||radius<1||radius>16)return -1;
    uint32_t stride=0,*p=selection_pixels(&stride),w=g_doc.canvas_w,h=g_doc.canvas_h;
    uint8_t *temp=(uint8_t *)editor_alloc(w*h);if(!temp)return -1;
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)
    {
        uint32_t value=grow?0:255;
        for(int32_t dx=-(int32_t)radius;dx<=(int32_t)radius;++dx)
        {int32_t sx=(int32_t)x+dx;uint32_t v=sx>=0&&sx<(int32_t)w?p[(uint64_t)y*stride+sx]&255:0;if(grow?v>value:v<value)value=v;}
        temp[(uint64_t)y*w+x]=(uint8_t)value;
    }
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)
    {
        uint32_t value=grow?0:255;
        for(int32_t dy=-(int32_t)radius;dy<=(int32_t)radius;++dy)
        {int32_t sy=(int32_t)y+dy;uint32_t v=sy>=0&&sy<(int32_t)h?temp[(uint64_t)sy*w+x]:0;if(grow?v>value:v<value)value=v;}
        p[(uint64_t)y*stride+x]=value;
    }
    editor_free(temp);g_api->img_touch(g_doc.selection);return 0;
}
static uint32_t *paint_selection=0,*paint_mask=0;
static uint32_t paint_selection_stride=0,paint_mask_stride=0;
static bool paint_region_valid=false;
static int32_t paint_x0,paint_y0,paint_x1,paint_y1;
static uint32_t coverage(int32_t x,int32_t y)
{
    if (x<0||y<0||x>=(int32_t)g_doc.canvas_w||y>=(int32_t)g_doc.canvas_h) return 0;
    if (!g_doc.selection) return 255;
    if(!paint_selection)return 0;
    return paint_selection[(uint64_t)y*paint_selection_stride+x]&255;
}
int document_layer_locked(const editor_layer *layer)
{
    if(!layer||layer->locked)return 1;
    uint32_t parent=layer->parent_id;
    for(uint32_t depth=0;parent&&depth<EDITOR_MAX_LAYERS;++depth)
    {
        bool found=false;
        for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].id==parent)
        {if(g_doc.layers[i].locked)return 1;parent=g_doc.layers[i].parent_id;found=true;break;}
        if(!found)return 1;
    }
    return parent!=0;
}
static editor_layer *paint_target(uint32_t *image,uint32_t **pixels,uint32_t *stride)
{
    if(g_doc.selected_layer<0) return 0;
    editor_layer *l=&g_doc.layers[g_doc.selected_layer];
    if(l->type!=EDITOR_LAYER_RASTER||document_layer_locked(l)) return 0;
    paint_selection=paint_mask=0;
    if(g_doc.selection)g_api->img_pixels(g_doc.selection,&paint_selection,&paint_selection_stride);
    if(l->mask&&!g_doc.mask_edit)g_api->img_pixels(l->mask,&paint_mask,&paint_mask_stride);
    *image=g_doc.mask_edit?l->mask:l->image;
    if(!*image||g_api->img_pixels(*image,pixels,stride)!=0) return 0;
    return l;
}
int32_t editor_sine(int32_t degrees)
{
    degrees%=360;if(degrees<0)degrees+=360;int sign=degrees>180?-1:1;if(degrees>180)degrees-=180;
    int64_t product=(int64_t)degrees*(180-degrees);return (int32_t)(sign*4*product*65536/(40500-product));
}
int document_layer_coordinates(const editor_layer *l,int32_t x,int32_t y,int32_t *sx,int32_t *sy)
{
    int32_t w=l->x1-l->x0+1,h=l->y1-l->y0+1;if(w<=0||h<=0)return 0;
    if(!l->angle)
    {
        if(x<l->x0||y<l->y0||x>l->x1||y>l->y1)return 0;
        *sx=(int32_t)((int64_t)(x-l->x0)*l->raster_w/w);*sy=(int32_t)((int64_t)(y-l->y0)*l->raster_h/h);return 1;
    }
    int32_t c=editor_sine(l->angle+90),s=editor_sine(l->angle);
    int64_t dx=2*(int64_t)x-l->x0-l->x1,dy=2*(int64_t)y-l->y0-l->y1;
    int64_t tx=(dx*c+dy*s)/65536,ty=(-dx*s+dy*c)/65536;
    if(tx< -w||ty< -h||tx>=w||ty>=h)return 0;
    *sx=(int32_t)((tx+w)*l->raster_w/(2*w));*sy=(int32_t)((ty+h)*l->raster_h/(2*h));return 1;
}
static bool image_xy(editor_layer *l,int32_t x,int32_t y,int32_t *sx,int32_t *sy){return document_layer_coordinates(l,x,y,sx,sy)!=0;}

static bool write_paint(editor_layer *l,uint32_t image,uint32_t *p,uint32_t s,int32_t x,int32_t y,uint32_t color,uint32_t opacity,int erase)
{
    int32_t sx,sy; if(!image_xy(l,x,y,&sx,&sy)) return true;
    opacity=opacity*coverage(x,y)/255;
    if(paint_mask)opacity=opacity*(paint_mask[(uint64_t)sy*paint_mask_stride+sx]&255)/255;
    if(!opacity) return true;
    if(document_touch_tile(image,(uint32_t)sx,(uint32_t)sy)!=0) return false;
    editor_pixel_patch *patch=g_doc.pending_tiles[tile_slot(image,(uint32_t)sx/TILE*TILE,(uint32_t)sy/TILE*TILE)];
    uint32_t index=((uint32_t)sy-patch->y)*TILE+(uint32_t)sx-patch->x;
    if(opacity<=patch->coverage[index])return true;
    patch->coverage[index]=(uint8_t)opacity;
    uint32_t &d=p[(uint64_t)sy*s+sx];
    uint32_t previous=d;
    d=patch->before[index];
    if(g_doc.mask_edit) { uint32_t v=erase?0:(((color>>16)&255)*77+((color>>8)&255)*150+(color&255)*29)/256; v=((d&255)*(255-opacity)+v*opacity)/255; d=0xFF000000|v*0x010101; }
    else if(erase) d=(d&0xFFFFFF)|(((d>>24)*(255-opacity)/255)<<24);
    else d=editor_blend(d,color,(uint8_t)opacity,0);
    if(d!=previous)
    {
        if(!paint_region_valid){paint_x0=paint_x1=sx;paint_y0=paint_y1=sy;paint_region_valid=true;}
        else{if(sx<paint_x0)paint_x0=sx;if(sx>paint_x1)paint_x1=sx;if(sy<paint_y0)paint_y0=sy;if(sy>paint_y1)paint_y1=sy;}
    }
    return true;
}
static int abort_pixels(void)
{
    document_pixel_history_apply(g_doc.pending_patches,0);
    for(editor_pixel_patch *p=g_doc.pending_patches;p;p=p->next) g_doc.history_bytes-=sizeof(*p);
    free_patches(g_doc.pending_patches);g_doc.pending_patches=0;editor_zero_memory(g_doc.pending_tiles,sizeof(g_doc.pending_tiles));document_request_render();return -1;
}
void document_cancel_pixels(void)
{
    if(g_doc.pending_patches)(void)abort_pixels();
}
static uint32_t original_pixel(uint32_t image,uint32_t *pixels,uint32_t stride,uint32_t x,uint32_t y)
{
    uint32_t slot=tile_slot(image,x/TILE*TILE,y/TILE*TILE);
    editor_pixel_patch *patch=slot<8192?g_doc.pending_tiles[slot]:0;
    if(patch)return patch->before[(y-patch->y)*TILE+x-patch->x];
    return pixels[(uint64_t)y*stride+x];
}
int document_paint(int32_t x0,int32_t y0,int32_t x1,int32_t y1,int erase,int32_t cdx,int32_t cdy,int clone)
{
    paint_region_valid=false;
    uint32_t image=0,*p=0,s=0;editor_layer *l=paint_target(&image,&p,&s);if(!l)return -1;
    int32_t dx=x1-x0,dy=y1-y0,steps=(dx<0?-dx:dx)>(dy<0?-dy:dy)?(dx<0?-dx:dx):(dy<0?-dy:dy);
    int32_t denominator=steps?steps:1;
    int32_t spacing=(int32_t)(g_doc.brush_size*g_doc.brush_spacing/100);if(spacing<1)spacing=1;
    int32_t r=(int32_t)g_doc.brush_size/2;if(r>256)r=256;
    for(int32_t i=0;;i+=spacing)
    {
        if(i>steps)i=steps;
        int32_t cx=x0+(int64_t)dx*i/denominator,cy=y0+(int64_t)dy*i/denominator;
        for(int32_t y=-r;y<=r;++y)for(int32_t x=-r;x<=r;++x)
        {
            int32_t d=x*x+y*y;if(d>r*r)continue;
            uint32_t alpha=g_doc.brush_opacity,color=g_doc.foreground;
            int32_t hard=r*r*(int32_t)g_doc.brush_hardness/100;
            if(d>hard&&hard<r*r)alpha=alpha*(r*r-d)/(r*r-hard);
            if(clone)
            {
                int32_t sx,sy;if(!image_xy(l,cx+x+cdx,cy+y+cdy,&sx,&sy))continue;
                color=original_pixel(image,p,s,(uint32_t)sx,(uint32_t)sy);
                if(clone==2)
                {
                    int32_t tx,ty;if(!image_xy(l,cx+x,cy+y,&tx,&ty))continue;
                    int32_t sums[6]={},count=0;
                    for(int32_t oy=-2;oy<=2;++oy)for(int32_t ox=-2;ox<=2;++ox)
                    {
                        int32_t ax=sx+ox,ay=sy+oy,bx=tx+ox,by=ty+oy;
                        if(ax<0||ay<0||bx<0||by<0||ax>=(int32_t)l->raster_w||bx>=(int32_t)l->raster_w||ay>=(int32_t)l->raster_h||by>=(int32_t)l->raster_h)continue;
                        uint32_t a=original_pixel(image,p,s,ax,ay),b=original_pixel(image,p,s,bx,by);
                        for(uint32_t k=0;k<3;++k){sums[k]+=(a>>(k*8))&255;sums[k+3]+=(b>>(k*8))&255;}++count;
                    }
                    uint32_t healed=color&0xFF000000;
                    for(uint32_t k=0;k<3;++k){int32_t v=(color>>(k*8))&255;if(count)v+=(sums[k+3]-sums[k])/count;if(v<0)v=0;if(v>255)v=255;healed|=(uint32_t)v<<(k*8);}color=healed;
                }
            }
            if(!write_paint(l,image,p,s,cx+x,cy+y,color,alpha,erase))return abort_pixels();
        }
        if(i==steps)break;
    }
    if(!paint_region_valid)return 0;
    publish_pixels(image,p,s,paint_x0,paint_y0,paint_x1-paint_x0+1,paint_y1-paint_y0+1);
    int32_t left=x0<x1?x0:x1,top=y0<y1?y0:y1;
    int32_t right=x0>x1?x0:x1,bottom=y0>y1?y0:y1;
    // One source texel can cover several document pixels on a transformed
    // raster. Include its complete footprint, including rotated edges.
    int32_t px=(int32_t)(((uint64_t)(l->x1-l->x0+1)+l->raster_w-1)/l->raster_w)+1;
    int32_t py=(int32_t)(((uint64_t)(l->y1-l->y0+1)+l->raster_h-1)/l->raster_h)+1;
    if(l->angle){px+=py;py=px;}
    document_request_render_rect(left-r-px,top-r-py,(uint32_t)(right-left+2*(r+px)+1),(uint32_t)(bottom-top+2*(r+py)+1));
    return 0;
}
static bool similar(uint32_t a,uint32_t b,uint32_t tolerance)
{
    for(uint32_t shift=0;shift<=24;shift+=8){int d=(int)((a>>shift)&255)-(int)((b>>shift)&255);if(d<0)d=-d;if((uint32_t)d>tolerance)return false;}return true;
}
// A bounded queue and visited bitmap prevent recursion/stack overflow on large fills.
static int flood(int32_t x,int32_t y,uint32_t tolerance,int wand)
{
    if(x<0||y<0||x>=(int32_t)g_doc.canvas_w||y>=(int32_t)g_doc.canvas_h)return -1;
    uint32_t count=g_doc.canvas_w*g_doc.canvas_h;
    if(count>16u*1024*1024)return -1;
    uint8_t *seen=(uint8_t *)editor_alloc(count);uint32_t *queue=(uint32_t *)editor_alloc(count*4);
    if(!seen||!queue){editor_free(seen);editor_free(queue);return -1;}
    document_render_now();uint32_t target=g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x];
    uint32_t image=0,*pixels=0,stride=0,ss=0,*sel=0;editor_layer *l=0;
    if(wand){sel=selection_pixels(&ss);if(sel)for(uint32_t iy=0;iy<g_doc.canvas_h;++iy)for(uint32_t ix=0;ix<g_doc.canvas_w;++ix)sel[(uint64_t)iy*ss+ix]=0;}
    else l=paint_target(&image,&pixels,&stride);
    if((wand&&!sel)||(!wand&&!l)){editor_free(seen);editor_free(queue);return -1;}
    uint32_t head=0,tail=1;queue[0]=(uint32_t)y*g_doc.canvas_w+x;seen[queue[0]]=1;int rc=0;
    while(head<tail)
    {
        uint32_t v=queue[head++],px=v%g_doc.canvas_w,py=v/g_doc.canvas_w;
        if(!similar(target,g_doc.preview_pixels[(uint64_t)py*g_doc.preview_stride+px],tolerance))continue;
        if(wand)sel[(uint64_t)py*ss+px]=255;
        else if(!write_paint(l,image,pixels,stride,(int32_t)px,(int32_t)py,g_doc.foreground,g_doc.brush_opacity,0)){rc=abort_pixels();break;}
        uint32_t n[4]={v-1,v+1,v-g_doc.canvas_w,v+g_doc.canvas_w};
        bool valid[4]={px>0,px+1<g_doc.canvas_w,py>0,py+1<g_doc.canvas_h};
        for(uint32_t k=0;k<4;++k)if(valid[k]&&!seen[n[k]]){seen[n[k]]=1;queue[tail++]=n[k];}
    }
    editor_free(seen);editor_free(queue);
    g_api->img_touch(wand?g_doc.selection:image);if(!wand&&rc==0)document_commit();return rc;
}
int document_wand(int32_t x,int32_t y,uint32_t t){return flood(x,y,t,1);}
int document_fill(int32_t x,int32_t y,uint32_t t){return flood(x,y,t,0);}
int document_gradient(int32_t x0,int32_t y0,int32_t x1,int32_t y1,int radial)
{
    int64_t dx=x1-x0,dy=y1-y0,den=dx*dx+dy*dy;if(!den)return 0;
    if(!g_doc.canvas_w||g_doc.layer_count==EDITOR_MAX_LAYERS||document_raster_count()==EDITOR_MAX_RASTER_LAYERS)return -1;
    uint32_t image=0,*p=0,s=0,*selection=0,ss=0;
    if(g_doc.selection&&g_api->img_pixels(g_doc.selection,&selection,&ss))return -1;
    if(g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,&image))return -1;
    if(g_api->img_pixels(image,&p,&s)){g_api->img_destroy(image);return -1;}
    for(uint32_t y=0;y<g_doc.canvas_h;++y)for(uint32_t x=0;x<g_doc.canvas_w;++x)
    {
        int64_t a=(int64_t)x-x0,b=(int64_t)y-y0,t=radial?(a*a+b*b)*255/den:(a*dx+b*dy)*255/den;
        if(t<0)t=0;if(t>255)t=255;uint32_t color=0;
        for(uint32_t shift=0;shift<=24;shift+=8)color|=((((g_doc.foreground>>shift)&255)*(255-(uint32_t)t)+((g_doc.background>>shift)&255)*(uint32_t)t)/255)<<shift;
        uint32_t alpha=(color>>24)*g_doc.brush_opacity/255;if(selection)alpha=alpha*(selection[(uint64_t)y*ss+x]&255)/255;
        p[(uint64_t)y*s+x]=(color&0xFFFFFF)|(alpha<<24);
    }
    g_api->img_touch(image);if(document_add_raster(image,0,0)){g_api->img_destroy(image);return -1;}
    editor_layer *l=&g_doc.layers[g_doc.selected_layer];editor_copy_text(l->name,sizeof(l->name),radial?"Radial gradient":"Linear gradient");
    if(document_layer_locked(l))l->parent_id=0;g_doc.mask_edit=0;document_commit();return 0;
}

static int copy_composite(uint32_t *image)
{
    uint32_t *pixels=0,stride=0;
    if(g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,image))return -1;
    if(g_api->img_pixels(*image,&pixels,&stride)){g_api->img_destroy(*image);return -1;}
    for(uint32_t y=0;y<g_doc.canvas_h;++y)for(uint32_t x=0;x<g_doc.canvas_w;++x)pixels[(uint64_t)y*stride+x]=g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x];
    g_api->img_touch(*image);return 0;
}
int document_flatten_visible(void)
{
    document_render_now();uint32_t image=0;if(copy_composite(&image))return -1;
    g_doc.layer_count=0;g_doc.selected_layer=-1;
    if(document_add_raster(image,0,0))return -1;
    editor_copy_text(g_doc.layers[0].name,48,"Flattened image");g_doc.mask_edit=0;document_commit();return 0;
}
int document_merge_down(void)
{
    int32_t selected=g_doc.selected_layer;if(selected<1)return -1;
    editor_layer *a=&g_doc.layers[selected],*b=&g_doc.layers[selected-1];
    // Global adjustments and backdrop-dependent blends need a full flatten
    // to preserve their appearance; the UI reports this instead of changing it.
    if(a->type>=EDITOR_LAYER_BLUR||b->type>=EDITOR_LAYER_BLUR||a->blend_mode||b->blend_mode||a->parent_id!=b->parent_id||document_layer_locked(a)||document_layer_locked(b))return -1;
    uint8_t visible[EDITOR_MAX_LAYERS];
    for(uint32_t i=0;i<g_doc.layer_count;++i){visible[i]=g_doc.layers[i].visible;if(i!=(uint32_t)selected&&i!=(uint32_t)selected-1)g_doc.layers[i].visible=0;}
    uint32_t parent_a=a->parent_id,parent_b=b->parent_id;a->parent_id=b->parent_id=0;
    document_request_render();document_render_now();uint32_t image=0;int rc=copy_composite(&image);
    a->parent_id=parent_a;b->parent_id=parent_b;
    for(uint32_t i=0;i<g_doc.layer_count;++i)g_doc.layers[i].visible=visible[i];
    if(rc){document_request_render();return -1;}
    editor_layer merged={};merged.type=EDITOR_LAYER_RASTER;merged.id=g_doc.next_layer_id++;merged.image=image;
    merged.raster_w=g_doc.canvas_w;merged.raster_h=g_doc.canvas_h;merged.x1=(int32_t)g_doc.canvas_w-1;merged.y1=(int32_t)g_doc.canvas_h-1;
    merged.opacity=255;merged.visible=visible[selected]||visible[selected-1];merged.parent_id=parent_a;editor_copy_text(merged.name,48,"Merged layer");g_api->img_pixels(image,&merged.pixels,&merged.stride);
    g_doc.layers[selected-1]=merged;for(uint32_t i=(uint32_t)selected;i+1<g_doc.layer_count;++i)g_doc.layers[i]=g_doc.layers[i+1];--g_doc.layer_count;
    g_doc.selected_layer=selected-1;g_doc.mask_edit=0;document_commit();return 0;
}
