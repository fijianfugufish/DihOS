// DIHC v1: little-endian, CRC-protected chunks; pixels use row-major 32px
// tiles encoded as (run length, ARGB) pairs. No external asset dependencies.
#define DIHC_MAGIC 0x43484944u
#define DIHC_LAYER 0x52594C44u
#define DIHC_TILE 0x454C4954u
#define DIHC_PREVIEW 0x57455250u
#define DIHC_CLIP 0x50494C43u
#define DIHC_EXTRA 0x52545845u
struct dihc_clip_disk {uint32_t id,w,h;};
struct dihc_extra_disk {uint32_t layer,clip_id,softness,local;int32_t x0,y0,x1,y1;};
struct dihc_layer_disk
{
    dimg_layer_disk base;
    uint32_t id, blend, has_mask;
    char name[48];
    uint32_t effect_kind,parent_id;
    int32_t parameters[8];
    uint32_t font_face,font_size,text_align;
    int32_t angle,point_dx,point_dy;
    uint32_t filled,fill_color;
    char text[EDITOR_TEXT_CAP];
};
struct dihc_tile_disk { uint32_t layer, mask, x, y, w, h, runs; };

static int native_chunk(project_write_stream &stream,uint32_t type,const void *data,uint32_t size)
{
    dimg_chunk_header h={type,size};
    return stream.write(&h,sizeof(h)) || stream.write(data,size) ? -1:0;
}
static int native_write_tiles(project_write_stream &stream,uint32_t index,uint32_t mask,uint32_t image)
{
    uint32_t w=0,h=0,*p=0,s=0;
    if(g_api->img_size(image,&w,&h)!=0||g_api->img_pixels(image,&p,&s)!=0)return -1;
    uint32_t encoded[32*32*2];
    for(uint32_t y=0;y<h;y+=32)for(uint32_t x=0;x<w;x+=32)
    {
        dihc_tile_disk t={index,mask,x,y,w-x<32?w-x:32,h-y<32?h-y:32,0};
        for(uint32_t iy=0;iy<t.h;++iy)for(uint32_t ix=0;ix<t.w;++ix)
        {
            uint32_t color=p[(uint64_t)(y+iy)*s+x+ix];
            if(t.runs&&encoded[t.runs*2-1]==color)++encoded[t.runs*2-2];
            else{encoded[t.runs*2]=1;encoded[t.runs*2+1]=color;++t.runs;}
        }
        dimg_chunk_header ch={DIHC_TILE,(uint32_t)sizeof(t)+t.runs*8};
        if(stream.write(&ch,sizeof(ch))||stream.write(&t,sizeof(t))||stream.write(encoded,t.runs*8))return -1;
    }
    return 0;
}
int native_project_save(const char *raw,const char *friendly)
{
    project_io_scope scope;
    if(!raw||!raw[0]||!g_doc.canvas_w||!g_doc.canvas_h)return -1;
    char temp[EDITOR_PATH_CAP];editor_copy_text(temp,sizeof(temp),raw);
    uint32_t length=0;while(temp[length])++length;if(length+4>=sizeof(temp))return -1;
    editor_append_text(temp,sizeof(temp),".tmp");
    uint32_t f=0;dimg_header header={DIHC_MAGIC,1,sizeof(dimg_header),14,0,0};
    uint32_t clips[EDITOR_MAX_LAYERS]={},clip_count=0;
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        uint32_t image=g_doc.layers[i].clip;if(image){uint32_t k=0;while(k<clip_count&&clips[k]!=image)++k;if(k==clip_count)clips[clip_count++]=image;}
        if(image||g_doc.layers[i].softness)header.flags|=1;
    }
    if(g_api->file_open(temp,SACX_FILE_READ|SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f)!=0)return -1;
    project_write_stream stream(f,sizeof(header));
    if(stream.write(&header,sizeof(header)))goto fail_native_save;
    {
        dimg_document_disk d={g_doc.canvas_w,g_doc.canvas_h,g_doc.layer_count,g_doc.selected_layer,g_doc.point_count,
          g_doc.crop_x,g_doc.crop_y,g_doc.crop_w,g_doc.crop_h,g_doc.resize_w,g_doc.resize_h,g_doc.rotation,g_doc.flip_x,g_doc.flip_y,{(uint8_t)g_doc.resample,0}};
        if(native_chunk(stream,DIMG_CHUNK_DOC,&d,sizeof(d))||native_chunk(stream,DIMG_CHUNK_POINTS,g_doc.points,g_doc.point_count*sizeof(editor_point)))goto fail_native_save;
    }
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        dihc_layer_disk d={};layer_to_disk(&g_doc.layers[i],&d.base);
        d.filled=g_doc.layers[i].filled;d.fill_color=g_doc.layers[i].fill_color;
        d.angle=g_doc.layers[i].angle;d.point_dx=g_doc.layers[i].point_dx;d.point_dy=g_doc.layers[i].point_dy;
        d.font_face=g_doc.layers[i].font_face;d.font_size=g_doc.layers[i].font_size;d.text_align=g_doc.layers[i].text_align;editor_copy_text(d.text,sizeof(d.text),g_doc.layers[i].text);
        d.parent_id=g_doc.layers[i].parent_id;
        d.effect_kind=g_doc.layers[i].effect_kind;for(uint32_t k=0;k<8;++k)d.parameters[k]=g_doc.layers[i].parameters[k];
        d.id=g_doc.layers[i].id;d.blend=g_doc.layers[i].blend_mode;d.has_mask=!!g_doc.layers[i].mask;
        editor_copy_text(d.name,sizeof(d.name),g_doc.layers[i].name);
        if(native_chunk(stream,DIHC_LAYER,&d,sizeof(d)))goto fail_native_save;
    }
    for(uint32_t i=0;i<clip_count;++i)
    {
        dihc_clip_disk c={i,0,0};if(g_api->img_size(clips[i],&c.w,&c.h)||native_chunk(stream,DIHC_CLIP,&c,sizeof(c))||native_write_tiles(stream,i,2,clips[i]))goto fail_native_save;
    }
    for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].clip||g_doc.layers[i].softness)
    {
        const editor_layer &l=g_doc.layers[i];dihc_extra_disk e={i,0,l.softness,l.clip_local,l.clip_x0,l.clip_y0,l.clip_x1,l.clip_y1};if(l.clip){uint32_t k=0;while(k<clip_count&&clips[k]!=l.clip)++k;e.clip_id=k+1;}
        if(native_chunk(stream,DIHC_EXTRA,&e,sizeof(e)))goto fail_native_save;
    }
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        if(g_doc.layers[i].type==EDITOR_LAYER_RASTER&&native_write_tiles(stream,i,0,g_doc.layers[i].image))goto fail_native_save;
        if(g_doc.layers[i].mask&&native_write_tiles(stream,i,1,g_doc.layers[i].mask))goto fail_native_save;
    }
    {
        // A small composite preview is independent of the editing layer payloads.
        document_render_now();
        if(!g_doc.render_error)
        {
        uint32_t preview[2+128*128];
        uint32_t w=0,h=0;document_output_size(&w,&h);
        if(w>128||h>128){if(w>=h){h=(uint32_t)((uint64_t)h*128/w);w=128;}else{w=(uint32_t)((uint64_t)w*128/h);h=128;}}
        if(!w)w=1;if(!h)h=1;preview[0]=w;preview[1]=h;
        for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)
            preview[2+y*w+x]=document_sample_output(x,y,w,h);
        if(native_chunk(stream,DIHC_PREVIEW,preview,(2+w*h)*4))goto fail_native_save;
        }
    }
    {
        if(stream.flush())goto fail_native_save;
        uint64_t size=stream.bytes();if(size>0xFFFFFFFFu)goto fail_native_save;header.file_size=(uint32_t)size;
        uint32_t header_crc=crc32_update(0xFFFFFFFFu,(const uint8_t *)&header,sizeof(header))^0xFFFFFFFFu;
        header.crc32=crc32_combine(header_crc,stream.payload_crc(),size-sizeof(header));
        if(g_api->file_seek(f,0)||file_write_all(f,&header,sizeof(header)))goto fail_native_save;
    }
    if(g_api->file_close(f)!=0){f=0;goto fail_native_save;}f=0;
    if(replace_file(temp,raw))goto fail_native_save;
    editor_copy_text(g_doc.project_raw,sizeof(g_doc.project_raw),raw);
    editor_copy_text(g_doc.project_friendly,sizeof(g_doc.project_friendly),friendly?friendly:raw);
    g_doc.saved_history_pos=g_doc.history_pos;g_doc.dirty=0;return 0;
fail_native_save:
    if(f)g_api->file_close(f);g_api->file_unlink(temp);return -1;
}
int native_project_load(const char *raw,const char *friendly)
{
    project_io_scope scope;
    project_read_stream reader;
    uint32_t f=0;if(g_api->file_open(raw,SACX_FILE_READ,&f))return -1;
    dimg_header header={};uint64_t size=g_api->file_size(f);reader.attach(f,size);
    bool valid=!reader.read(&header,sizeof(header))&&header.magic==DIHC_MAGIC&&header.version==1&&header.header_size==sizeof(header)&&header.file_size==size&&header.flags<=15;
    if(!valid){g_api->file_close(f);return -1;}
    // Load transactionally into a separate document; a corrupt file cannot
    // replace the active tab or leak partially decoded image handles.
    editor_document *previous=g_active_document;
    editor_document *candidate=(editor_document *)editor_alloc(sizeof(editor_document));if(!candidate){g_api->file_close(f);return -1;}
    g_active_document=candidate;document_reset();
    uint32_t layer_read=0,tile_counts[EDITOR_MAX_LAYERS][2]={};
    struct clip_asset {uint32_t image,w,h,tiles,refs;};clip_asset assets[EDITOR_MAX_LAYERS]={};uint32_t asset_count=0;bool extras[EDITOR_MAX_LAYERS]={};
    bool have_doc=false,have_points=false;uint64_t offset=sizeof(header);
    if(reader.seek(offset))goto fail_native_load;
    while(offset+sizeof(dimg_chunk_header)<=size)
    {
        dimg_chunk_header c;if(reader.read(&c,sizeof(c)))goto fail_native_load;
        offset+=sizeof(c);uint64_t next=offset+c.size;if(next>size)goto fail_native_load;
        if(c.type==DIMG_CHUNK_DOC)
        {
            dimg_document_disk d={};if(have_doc||c.size!=sizeof(d)||reader.read(&d,sizeof(d)))goto fail_native_load;
            if(!d.canvas_w||!d.canvas_h||d.canvas_w>8192||d.canvas_h>8192||d.layer_count>EDITOR_MAX_LAYERS||
               d.point_count>EDITOR_MAX_POINTS||d.selected_layer< -1||d.selected_layer>=(int32_t)d.layer_count||
               d.crop_x<0||d.crop_y<0||!d.crop_w||!d.crop_h||(uint64_t)d.crop_x+d.crop_w>d.canvas_w||
               (uint64_t)d.crop_y+d.crop_h>d.canvas_h||d.rotation%90||d.rotation>=360||d.flip_x>1||d.flip_y>1||
               d.resize_w>8192||d.resize_h>8192||!!d.resize_w!=!!d.resize_h||d.reserved[0]>1||d.reserved[1])goto fail_native_load;
            g_doc.resample=d.reserved[0];
            g_doc.canvas_w=d.canvas_w;g_doc.canvas_h=d.canvas_h;g_doc.layer_count=d.layer_count;g_doc.selected_layer=d.selected_layer;
            g_doc.point_count=d.point_count;g_doc.crop_x=d.crop_x;g_doc.crop_y=d.crop_y;g_doc.crop_w=d.crop_w;g_doc.crop_h=d.crop_h;
            g_doc.resize_w=d.resize_w;g_doc.resize_h=d.resize_h;g_doc.rotation=d.rotation;g_doc.flip_x=d.flip_x;g_doc.flip_y=d.flip_y;have_doc=true;
        }
        else if(c.type==DIMG_CHUNK_POINTS)
        {
            if(!have_doc||have_points||c.size!=g_doc.point_count*sizeof(editor_point)||reader.read(g_doc.points,c.size))goto fail_native_load;
            for(uint32_t i=0;i<g_doc.point_count;++i)if(g_doc.points[i].x< -32768||g_doc.points[i].x>32768||g_doc.points[i].y< -32768||g_doc.points[i].y>32768)goto fail_native_load;
            have_points=true;
        }
        else if(c.type==DIHC_LAYER)
        {
            dihc_layer_disk d={};if(!have_doc||layer_read>=g_doc.layer_count||c.size!=sizeof(d)||reader.read(&d,sizeof(d)))goto fail_native_load;
            if(d.filled>1)goto fail_native_load;
            if(d.angle< -180||d.angle>180||d.point_dx< -65536||d.point_dx>65536||d.point_dy< -65536||d.point_dy>65536)goto fail_native_load;
            if(d.font_face>2||d.font_size>256||d.text_align>2)goto fail_native_load;
            if(d.effect_kind>15||(d.effect_kind>8&&!(header.flags&8)))goto fail_native_load;
            if(!d.id||d.id==0xFFFFFFFFu||d.blend>=EDITOR_BLEND_COUNT||d.has_mask>1||d.base.type<EDITOR_LAYER_RASTER||d.base.type>EDITOR_LAYER_GROUP||
               d.base.point_start>g_doc.point_count||d.base.point_count>g_doc.point_count-d.base.point_start||d.base.stroke>512||
               d.base.x0< -32768||d.base.y0< -32768||d.base.x1>32768||d.base.y1>32768||d.base.x0>32768||d.base.y0>32768||d.base.x1< -32768||d.base.y1< -32768)goto fail_native_load;
            for(uint32_t i=0;i<layer_read;++i)if(g_doc.layers[i].id==d.id)goto fail_native_load;
            editor_layer *l=&g_doc.layers[layer_read++];layer_from_disk(&d.base,l);l->id=d.id;l->blend_mode=d.blend;
            editor_copy_text(l->name,sizeof(l->name),d.name);
            l->filled=d.filled;l->fill_color=d.fill_color;
            l->angle=d.angle;l->point_dx=d.point_dx;l->point_dy=d.point_dy;
            l->font_face=d.font_face;l->font_size=d.font_size;l->text_align=d.text_align;editor_copy_text(l->text,sizeof(l->text),d.text);
            l->parent_id=d.parent_id;
            l->effect_kind=d.effect_kind;for(uint32_t k=0;k<8;++k)l->parameters[k]=d.parameters[k];
            if(l->id>=g_doc.next_layer_id)g_doc.next_layer_id=l->id+1;
            if(l->type==EDITOR_LAYER_RASTER)
            {
                if(!l->raster_w||!l->raster_h||l->raster_w>8192||l->raster_h>8192||document_raster_count()>EDITOR_MAX_RASTER_LAYERS||
                   g_api->img_create(l->raster_w,l->raster_h,0,&l->image)||g_api->img_pixels(l->image,&l->pixels,&l->stride))goto fail_native_load;
                if(d.has_mask&&g_api->img_create(l->raster_w,l->raster_h,0,&l->mask))goto fail_native_load;
            }
            else if(d.has_mask)goto fail_native_load;
        }
        else if(c.type==DIHC_CLIP)
        {
            dihc_clip_disk d={};if(!(header.flags&1)||layer_read!=g_doc.layer_count||c.size!=sizeof(d)||reader.read(&d,sizeof(d))||d.id!=asset_count||asset_count==EDITOR_MAX_LAYERS||!d.w||!d.h||d.w>8192||d.h>8192)goto fail_native_load;
            clip_asset &a=assets[asset_count++];a.w=d.w;a.h=d.h;if(g_api->img_create(d.w,d.h,0,&a.image))goto fail_native_load;
        }
        else if(c.type==DIHC_EXTRA)
        {
            dihc_extra_disk d={};if(!(header.flags&1)||layer_read!=g_doc.layer_count||(c.size!=12&&c.size!=sizeof(d))||reader.read(&d,c.size)||d.layer>=layer_read||extras[d.layer]||d.clip_id>asset_count||d.softness>100||d.local>1)goto fail_native_load;
            if(c.size!=12&&!(header.flags&2))goto fail_native_load;
            if(d.x0< -65536||d.x0>65536||d.x1< -65536||d.x1>65536||d.y0< -65536||d.y0>65536||d.y1< -65536||d.y1>65536)goto fail_native_load;
            extras[d.layer]=true;editor_layer &l=g_doc.layers[d.layer];l.softness=d.softness;
            if(d.clip_id){clip_asset &a=assets[d.clip_id-1];l.clip=a.image;l.clip_w=a.w;l.clip_h=a.h;++a.refs;}
            l.clip_local=d.local;l.clip_x0=d.x0;l.clip_y0=d.y0;l.clip_x1=d.x1;l.clip_y1=d.y1;
        }
        else if(c.type==DIHC_TILE)
        {
            dihc_tile_disk t={};if(layer_read!=g_doc.layer_count||c.size<sizeof(t)||reader.read(&t,sizeof(t))||t.mask>2||t.layer>=(t.mask==2?asset_count:layer_read))goto fail_native_load;
            editor_layer *l=t.mask==2?0:&g_doc.layers[t.layer];uint32_t image=t.mask==2?assets[t.layer].image:t.mask?l->mask:l->image,*p=0,stride=0;
            uint32_t width=t.mask==2?assets[t.layer].w:l->raster_w,height=t.mask==2?assets[t.layer].h:l->raster_h;
            uint32_t cols=(width+31)/32,expected=t.mask==2?assets[t.layer].tiles:tile_counts[t.layer][t.mask];
            if(!image||!cols||t.x!=(expected%cols)*32||t.y!=(expected/cols)*32||t.x>=width||t.y>=height||
               t.w!=(width-t.x<32?width-t.x:32)||t.h!=(height-t.y<32?height-t.y:32)||
               !t.runs||t.runs>t.w*t.h||c.size!=sizeof(t)+t.runs*8||g_api->img_pixels(image,&p,&stride))goto fail_native_load;
            uint32_t written=0;
            for(uint32_t i=0;i<t.runs;++i)
            {
                uint32_t pair[2];if(reader.read(pair,sizeof(pair))||!pair[0]||pair[0]>t.w*t.h-written||(t.mask==2&&pair[1]>255))goto fail_native_load;
                for(uint32_t k=0;k<pair[0];++k){p[(uint64_t)(t.y+written/t.w)*stride+t.x+written%t.w]=pair[1];++written;}
            }
            if(written!=t.w*t.h)goto fail_native_load;if(t.mask==2)++assets[t.layer].tiles;else ++tile_counts[t.layer][t.mask];
        }
        else if(c.type!=DIHC_PREVIEW)goto fail_native_load;
        if(reader.seek(next))goto fail_native_load;offset=next;
    }
    if(offset!=size||!have_doc||!have_points||layer_read!=g_doc.layer_count||reader.checksum()!=header.crc32)goto fail_native_load;
    for(uint32_t i=0;i<asset_count;++i)if(!assets[i].refs||assets[i].tiles!=((assets[i].w+31)/32)*((assets[i].h+31)/32))goto fail_native_load;
    for(uint32_t i=0;i<layer_read;++i)if(g_doc.layers[i].type==EDITOR_LAYER_RASTER)
    {
        editor_layer *l=&g_doc.layers[i];uint32_t count=((l->raster_w+31)/32)*((l->raster_h+31)/32);
        if(tile_counts[i][0]!=count||(l->mask&&tile_counts[i][1]!=count))goto fail_native_load;
        g_api->img_touch(l->image);if(l->mask)g_api->img_touch(l->mask);
    }
    for(uint32_t i=0;i<layer_read;++i)
    {
        uint32_t parent=g_doc.layers[i].parent_id,depth=0;
        while(parent)
        {
            if(++depth>layer_read||parent==g_doc.layers[i].id)goto fail_native_load;
            bool found=false;for(uint32_t k=0;k<layer_read;++k)if(g_doc.layers[k].id==parent&&g_doc.layers[k].type==EDITOR_LAYER_GROUP){parent=g_doc.layers[k].parent_id;found=true;break;}
            if(!found)goto fail_native_load;
        }
    }
    if(g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,&g_doc.preview)||g_api->img_pixels(g_doc.preview,&g_doc.preview_pixels,&g_doc.preview_stride))goto fail_native_load;
    g_api->file_close(f);f=0;
    editor_copy_text(g_doc.project_raw,sizeof(g_doc.project_raw),raw);editor_copy_text(g_doc.project_friendly,sizeof(g_doc.project_friendly),friendly?friendly:raw);
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        editor_layer &l=g_doc.layers[i];
        // Earlier projects applied adjustments over the whole canvas, regardless
        // of their placeholder bounds. Preserve that appearance when upgrading.
        if(l.type==EDITOR_LAYER_ADJUSTMENT&&!(header.flags&4)){l.x0=l.y0=0;l.x1=(int32_t)g_doc.canvas_w-1;l.y1=(int32_t)g_doc.canvas_h-1;l.clip_local=0;}
        if(header.flags&2)l.point_local=1;document_anchor_clip(&l);
    }
    g_doc.edit_mode=1;g_doc.preview_incomplete=1;document_history_reset();document_request_render();
    document_dispose(previous);*previous=g_doc;g_active_document=previous;editor_free(candidate);return 0;
fail_native_load:
    if(f)g_api->file_close(f);
    for(uint32_t i=0;i<g_doc.layer_count;++i)g_doc.layers[i].clip=0;
    for(uint32_t i=0;i<asset_count;++i)if(assets[i].image)g_api->img_destroy(assets[i].image);
    document_dispose(candidate);g_active_document=previous;editor_free(candidate);return -1;
}
