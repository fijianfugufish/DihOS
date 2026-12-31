#include "editor.h"

const sacx_api *g_api = 0;
static editor_document G_default_document;
editor_document *g_active_document = &G_default_document;
editor_document *editor_initial_document(void) { return &G_default_document; }
uint64_t editor_now_ms(void)
{
    if(SACX_API_HAS(g_api,time_monotonic_ms))return g_api->time_monotonic_ms();
    return SACX_API_HAS(g_api,time_seconds)?g_api->time_seconds()*1000u:0;
}

void editor_zero_memory(void *memory, uint64_t size)
{
    volatile uint8_t *bytes = (volatile uint8_t *)memory;
    for (uint64_t i = 0u; i < size; ++i)
        bytes[i] = 0u;
}

static uint8_t lower_ascii(uint8_t c)
{
    if (c >= 'A' && c <= 'Z')
        return (uint8_t)(c + ('a' - 'A'));
    return c;
}

void editor_copy_text(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || !cap)
        return;
    if (!src)
        src = "";
    while (src[i] && i + 1u < cap)
    {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

void editor_append_text(char *dst, uint32_t cap, const char *src)
{
    uint32_t len = 0u;
    if (!dst || !cap)
        return;
    while (len < cap && dst[len])
        ++len;
    if (len < cap)
        editor_copy_text(dst + len, cap - len, src);
}

void editor_append_uint(char *dst, uint32_t cap, uint32_t value)
{
    char reverse[12];
    uint32_t count = 0u;
    if (!value)
    {
        editor_append_text(dst, cap, "0");
        return;
    }
    while (value && count < sizeof(reverse))
    {
        reverse[count++] = (char)('0' + value % 10u);
        value /= 10u;
    }
    while (count)
    {
        char one[2] = {reverse[--count], 0};
        editor_append_text(dst, cap, one);
    }
}

int editor_path_has_extension(const char *path, const char *extension)
{
    uint32_t path_len = 0u;
    uint32_t ext_len = 0u;
    if (!path || !extension)
        return 0;
    while (path[path_len])
        ++path_len;
    while (extension[ext_len])
        ++ext_len;
    if (!ext_len || path_len < ext_len)
        return 0;
    for (uint32_t i = 0u; i < ext_len; ++i)
    {
        if (lower_ascii((uint8_t)path[path_len - ext_len + i]) != lower_ascii((uint8_t)extension[i]))
            return 0;
    }
    return 1;
}

void editor_split_path(const char *path, char *dir, uint32_t dir_cap, char *name, uint32_t name_cap)
{
    uint32_t len = 0u;
    uint32_t slash = 0u;
    if (!path)
        path = "/";
    while (path[len])
    {
        if (path[len] == '/' || path[len] == '\\')
            slash = len;
        ++len;
    }
    if (dir && dir_cap)
    {
        uint32_t copy = slash ? slash : 1u;
        if (copy >= dir_cap)
            copy = dir_cap - 1u;
        for (uint32_t i = 0u; i < copy; ++i)
            dir[i] = path[i];
        dir[copy] = 0;
    }
    if (name && name_cap)
        editor_copy_text(name, name_cap, path + (slash ? slash + 1u : 0u));
}

static uint8_t clamp_u8(int64_t value)
{
    if (value < 0)
        return 0u;
    if (value > 255)
        return 255u;
    return (uint8_t)value;
}

static uint32_t blend_pixel(uint32_t dst, uint32_t src, uint8_t opacity)
{
    uint32_t sa = ((src >> 24) * opacity + 127u) / 255u;
    uint32_t da = dst >> 24;
    if(!sa)return da?dst:0;
    if(sa==255)return src;
    if(!da)return (sa<<24)|(src&0xFFFFFFu);
    if(da==255)
    {
        uint32_t out=0xFF000000u;
        for(uint32_t shift=0;shift<=16;shift+=8)out|=((((src>>shift)&255)*sa+((dst>>shift)&255)*(255-sa)+127)/255)<<shift;
        return out;
    }
    uint32_t inv = 255u - sa;
    uint32_t out_a = sa + (da * inv + 127u) / 255u;
    uint32_t sr = (src >> 16) & 0xFFu;
    uint32_t sg = (src >> 8) & 0xFFu;
    uint32_t sb = src & 0xFFu;
    uint32_t dr = (dst >> 16) & 0xFFu;
    uint32_t dg = (dst >> 8) & 0xFFu;
    uint32_t db = dst & 0xFFu;
    uint32_t r = 0u;
    uint32_t g = 0u;
    uint32_t b = 0u;

    if (!out_a)
        return 0u;
    r = (sr * sa + (dr * da * inv + 127u) / 255u + out_a / 2u) / out_a;
    g = (sg * sa + (dg * da * inv + 127u) / 255u + out_a / 2u) / out_a;
    b = (sb * sa + (db * da * inv + 127u) / 255u + out_a / 2u) / out_a;
    return (out_a << 24) | (r << 16) | (g << 8) | b;
}

static uint32_t G_vector_blend=0;
static uint32_t G_vector_softness=0;
static editor_layer *G_bounds=0;
static void record_visible(int32_t x,int32_t y)
{
    if(!G_bounds)return;
    if(!G_bounds->bounds_valid){G_bounds->visible_x0=G_bounds->visible_x1=x;G_bounds->visible_y0=G_bounds->visible_y1=y;G_bounds->bounds_valid=1;return;}
    if(x<G_bounds->visible_x0)G_bounds->visible_x0=x;if(x>G_bounds->visible_x1)G_bounds->visible_x1=x;
    if(y<G_bounds->visible_y0)G_bounds->visible_y0=y;if(y>G_bounds->visible_y1)G_bounds->visible_y1=y;
}
int document_visible_bounds(const editor_layer *l,int32_t *x0,int32_t *y0,int32_t *x1,int32_t *y1)
{
    if(!l->bounds_valid)return 0;*x0=l->visible_x0;*y0=l->visible_y0;*x1=l->visible_x1;*y1=l->visible_y1;return 1;
}
void document_record_visible(int32_t x,int32_t y){record_visible(x,y);}
struct render_clip {uint32_t *pixels,stride,w,h;const editor_layer *layer;};
static render_clip G_clips[EDITOR_MAX_LAYERS];static uint32_t G_clip_count=0;static bool G_redact=false;
static void add_render_clip(const editor_layer *l)
{if(!l->clip||G_clip_count>=EDITOR_MAX_LAYERS)return;render_clip &c=G_clips[G_clip_count++];c={0,0,l->clip_w,l->clip_h,l};g_api->img_pixels(l->clip,&c.pixels,&c.stride);}
static uint32_t clip_coverage(const render_clip &c,int32_t x,int32_t y)
{
    const editor_layer *l=c.layer;
    if(l->clip_local)
    {
        int32_t pad=(l->type==EDITOR_LAYER_PEN||l->type==EDITOR_LAYER_HIGHLIGHTER)?l->stroke/2:0;
        int64_t dx=(int64_t)x-l->x0+pad,dy=(int64_t)y-l->y0+pad;
        int64_t w=(int64_t)l->x1-l->x0+2*pad,h=(int64_t)l->y1-l->y0+2*pad;
        if(l->type==EDITOR_LAYER_RASTER&&l->angle)
        {
            int64_t cx=((int64_t)l->x0+l->x1)*32768,cy=((int64_t)l->y0+l->y1)*32768;
            int64_t px=(int64_t)x*65536-cx,py=(int64_t)y*65536-cy;
            int32_t co=editor_sine(l->angle+90),si=editor_sine(l->angle);
            dx=((px*co+py*si)/65536+cx)/65536-l->x0;
            dy=((-px*si+py*co)/65536+cy)/65536-l->y0;
        }
        int64_t rw=(int64_t)l->clip_x1-l->clip_x0,rh=(int64_t)l->clip_y1-l->clip_y0;
        x=l->clip_x0+(int32_t)(w&&w!=rw?dx*rw/w:dx);
        y=l->clip_y0+(int32_t)(h&&h!=rh?dy*rh/h:dy);
    }
    return !c.pixels||x<0||y<0||(uint32_t)x>=c.w||(uint32_t)y>=c.h?0:c.pixels[(uint64_t)y*c.stride+x]&255;
}
uint32_t document_render_coverage(int32_t x,int32_t y)
{if(g_doc.render_pending&&(x<g_doc.dirty_x0||x>g_doc.dirty_x1||y<g_doc.dirty_y0||y>g_doc.dirty_y1))return 0;uint32_t result=255;for(uint32_t i=0;i<G_clip_count;++i)result=(result*clip_coverage(G_clips[i],x,y)+127)/255;return result;}

static void put_pixel(int32_t x, int32_t y, uint32_t color, uint8_t opacity)
{
    if (x < 0 || y < 0 || x >= (int32_t)g_doc.canvas_w || y >= (int32_t)g_doc.canvas_h)
        return;
    if(g_doc.render_pending&&(x<g_doc.dirty_x0||x>g_doc.dirty_x1||y<g_doc.dirty_y0||y>g_doc.dirty_y1))return;
    ++g_doc.render_pixels;
    uint32_t *pixel = g_doc.preview_pixels + (uint64_t)(uint32_t)y * g_doc.preview_stride + (uint32_t)x;
    uint32_t coverage=document_render_coverage(x,y);if(!coverage)return;
    if(!G_redact)opacity=(uint8_t)(opacity*coverage/255);
    if(opacity&&(color>>24))record_visible(x,y);
    *pixel = editor_blend(*pixel, color, opacity, G_vector_blend);
}

static void draw_disc(int32_t cx, int32_t cy, uint32_t radius, uint32_t color, uint8_t opacity)
{
    int32_t r = (int32_t)(radius ? radius : 1u);
    int64_t rr = (int64_t)r * r;
    int32_t x0=-r,x1=r,y0=-r,y1=r;
    if(g_doc.render_pending){if(cx+x0<g_doc.dirty_x0)x0=g_doc.dirty_x0-cx;if(cx+x1>g_doc.dirty_x1)x1=g_doc.dirty_x1-cx;if(cy+y0<g_doc.dirty_y0)y0=g_doc.dirty_y0-cy;if(cy+y1>g_doc.dirty_y1)y1=g_doc.dirty_y1-cy;}
    for (int32_t y = y0; y <= y1; ++y)
        for (int32_t x = x0; x <= x1; ++x)
            if ((int64_t)x * x + (int64_t)y * y <= rr)
            {
                int64_t inner=(int64_t)r*(100-G_vector_softness)/100,dist=(int64_t)x*x+(int64_t)y*y;
                uint32_t falloff=G_vector_softness&&dist>inner*inner?(uint32_t)((rr-dist)*255/(rr-inner*inner)):255;
                put_pixel(cx+x,cy+y,color,(uint8_t)(opacity*falloff/255));
            }
}

static void draw_line(int32_t x0, int32_t y0, int32_t x1, int32_t y1,
                      uint32_t stroke, uint32_t color, uint8_t opacity)
{
    int32_t pad=(int32_t)stroke/2+1;
    if(g_doc.render_pending&&((x0> x1?x0:x1)+pad<g_doc.dirty_x0||(x0<x1?x0:x1)-pad>g_doc.dirty_x1||(y0>y1?y0:y1)+pad<g_doc.dirty_y0||(y0<y1?y0:y1)-pad>g_doc.dirty_y1))return;
    int32_t dx = x1 > x0 ? x1 - x0 : x0 - x1;
    int32_t sx = x0 < x1 ? 1 : -1;
    int32_t dy_abs = y1 > y0 ? y1 - y0 : y0 - y1;
    int32_t dy = -dy_abs;
    int32_t sy = y0 < y1 ? 1 : -1;
    int32_t err = dx + dy;
    uint32_t radius = stroke > 1u ? stroke / 2u : 0u;

    for (;;)
    {
        if (radius)
            draw_disc(x0, y0, radius, color, opacity);
        else
            put_pixel(x0, y0, color, opacity);
        if (x0 == x1 && y0 == y1)
            break;
        int32_t twice = err * 2;
        if (twice >= dy)
        {
            err += dy;
            x0 += sx;
        }
        if (twice <= dx)
        {
            err += dx;
            y0 += sy;
        }
    }
}

static void ordered_rect(const editor_layer *layer, int32_t *x, int32_t *y, uint32_t *w, uint32_t *h)
{
    int32_t x0 = layer->x0 < layer->x1 ? layer->x0 : layer->x1;
    int32_t y0 = layer->y0 < layer->y1 ? layer->y0 : layer->y1;
    int32_t x1 = layer->x0 > layer->x1 ? layer->x0 : layer->x1;
    int32_t y1 = layer->y0 > layer->y1 ? layer->y0 : layer->y1;
    *x = x0;
    *y = y0;
    *w = (uint32_t)(x1 - x0 + 1);
    *h = (uint32_t)(y1 - y0 + 1);
}

static void draw_rect_layer(const editor_layer *layer)
{
    int32_t x = 0;
    int32_t y = 0;
    uint32_t w = 0u;
    uint32_t h = 0u;
    ordered_rect(layer, &x, &y, &w, &h);
    if(layer->filled)
    {
        int32_t x0=x<0?0:x,y0=y<0?0:y,x1=x+(int32_t)w,y1=y+(int32_t)h;
        if(x1>(int32_t)g_doc.canvas_w)x1=(int32_t)g_doc.canvas_w;if(y1>(int32_t)g_doc.canvas_h)y1=(int32_t)g_doc.canvas_h;
        if(g_doc.render_pending){if(x0<g_doc.dirty_x0)x0=g_doc.dirty_x0;if(y0<g_doc.dirty_y0)y0=g_doc.dirty_y0;if(x1>g_doc.dirty_x1+1)x1=g_doc.dirty_x1+1;if(y1>g_doc.dirty_y1+1)y1=g_doc.dirty_y1+1;}
        for(int32_t yy=y0;yy<y1;++yy)for(int32_t xx=x0;xx<x1;++xx)put_pixel(xx,yy,layer->fill_color,layer->opacity);
    }
    draw_line(x, y, x + (int32_t)w - 1, y, layer->stroke, layer->color, layer->opacity);
    draw_line(x, y + (int32_t)h - 1, x + (int32_t)w - 1, y + (int32_t)h - 1,
              layer->stroke, layer->color, layer->opacity);
    draw_line(x, y, x, y + (int32_t)h - 1, layer->stroke, layer->color, layer->opacity);
    draw_line(x + (int32_t)w - 1, y, x + (int32_t)w - 1, y + (int32_t)h - 1,
              layer->stroke, layer->color, layer->opacity);
}

static void draw_ellipse_layer(const editor_layer *layer)
{
    int32_t x = 0;
    int32_t y = 0;
    uint32_t w = 0u;
    uint32_t h = 0u;
    int32_t rx = 0;
    int32_t ry = 0;
    int32_t cx = 0;
    int32_t cy = 0;
    ordered_rect(layer, &x, &y, &w, &h);
    if(layer->filled)
    {
        int32_t x0=x<0?0:x,y0=y<0?0:y,x1=x+(int32_t)w,y1=y+(int32_t)h;
        if(x1>(int32_t)g_doc.canvas_w)x1=(int32_t)g_doc.canvas_w;if(y1>(int32_t)g_doc.canvas_h)y1=(int32_t)g_doc.canvas_h;
        if(g_doc.render_pending){if(x0<g_doc.dirty_x0)x0=g_doc.dirty_x0;if(y0<g_doc.dirty_y0)y0=g_doc.dirty_y0;if(x1>g_doc.dirty_x1+1)x1=g_doc.dirty_x1+1;if(y1>g_doc.dirty_y1+1)y1=g_doc.dirty_y1+1;}
        for(int32_t yy=y0;yy<y1;++yy)for(int32_t xx=x0;xx<x1;++xx)
        {int64_t dx=(2*(int64_t)xx-2*x-w+1)*32768/w,dy=(2*(int64_t)yy-2*y-h+1)*32768/h;if(dx*dx+dy*dy<=1073741824ll)put_pixel(xx,yy,layer->fill_color,layer->opacity);}
    }
    rx = (int32_t)w / 2;
    ry = (int32_t)h / 2;
    cx = x + rx;
    cy = y + ry;
    if (rx <= 0 || ry <= 0)
        return;

    int64_t rx2 = (int64_t)rx * rx;
    int64_t ry2 = (int64_t)ry * ry;
    int64_t px = 0;
    int64_t py = 2 * rx2 * ry;
    int64_t px_step = 2 * ry2;
    int64_t py_step = 2 * rx2;
    int64_t decision = ry2 - rx2 * ry + rx2 / 4;
    int32_t ix = 0;
    int32_t iy = ry;
    uint32_t radius = layer->stroke > 1u ? layer->stroke / 2u : 0u;

    while (px < py)
    {
        draw_disc(cx + ix, cy + iy, radius, layer->color, layer->opacity);
        draw_disc(cx - ix, cy + iy, radius, layer->color, layer->opacity);
        draw_disc(cx + ix, cy - iy, radius, layer->color, layer->opacity);
        draw_disc(cx - ix, cy - iy, radius, layer->color, layer->opacity);
        ++ix;
        px += px_step;
        if (decision < 0)
            decision += ry2 + px;
        else
        {
            --iy;
            py -= py_step;
            decision += ry2 + px - py;
        }
    }

    decision = ry2 * (int64_t)(2 * ix + 1) * (2 * ix + 1) / 4 +
               rx2 * (int64_t)(iy - 1) * (iy - 1) - rx2 * ry2;
    while (iy >= 0)
    {
        draw_disc(cx + ix, cy + iy, radius, layer->color, layer->opacity);
        draw_disc(cx - ix, cy + iy, radius, layer->color, layer->opacity);
        draw_disc(cx + ix, cy - iy, radius, layer->color, layer->opacity);
        draw_disc(cx - ix, cy - iy, radius, layer->color, layer->opacity);
        --iy;
        py -= py_step;
        if (decision > 0)
            decision += rx2 - py;
        else
        {
            ++ix;
            px += px_step;
            decision += rx2 - py + px;
        }
    }
}

static void draw_fallback_text(editor_layer *layer)
{
    if(!SACX_API_HAS(g_api,text_measure_line_px)||!SACX_API_HAS(g_api,text_line_height)){g_doc.render_error=1;return;}
    uint32_t scale=layer->stroke?layer->stroke:2,width=1,lines=1;const char *p=layer->text;
    while(*p){char line[EDITOR_TEXT_CAP]={};uint32_t n=0;while(*p&&*p!='\n')line[n++]=*p++;uint32_t w=g_api->text_measure_line_px(line,scale,0);if(w>width)width=w;if(*p){++p;++lines;}}
    uint32_t height=lines*g_api->text_line_height(scale,0),image=0,*pixels=0,stride=0;
    if(!height||width>8192||height>8192||g_api->img_create(width,height,0,&image)||g_api->img_pixels(image,&pixels,&stride))
    {if(image)g_api->img_destroy(image);g_doc.render_error=1;return;}
    sacx_color color={(uint8_t)(layer->color>>16),(uint8_t)(layer->color>>8),(uint8_t)layer->color};
    if(g_api->img_draw_text(image,0,0,layer->text,color,255,scale))g_doc.render_error=1;
    else for(uint32_t y=0;y<height;++y)for(uint32_t x=0;x<width;++x){uint32_t pixel=pixels[(uint64_t)y*stride+x];if(pixel>>24)put_pixel(layer->x0+x,layer->y0+y,layer->color,(uint8_t)((pixel>>24)*layer->opacity/255));}
    g_api->img_destroy(image);
}
static void draw_vector_layer(editor_layer *layer)
{
    if (!layer || !layer->visible)
        return;
    G_vector_blend=layer->blend_mode;
    G_vector_softness=(layer->type==EDITOR_LAYER_PEN||layer->type==EDITOR_LAYER_HIGHLIGHTER)?layer->softness:0;
    if (layer->type == EDITOR_LAYER_ARROW)
    {
        int32_t dx = layer->x1 - layer->x0;
        int32_t dy = layer->y1 - layer->y0;
        draw_line(layer->x0, layer->y0, layer->x1, layer->y1,
                  layer->stroke, layer->color, layer->opacity);
        draw_line(layer->x1, layer->y1,
                  layer->x1 - dx / 4 + dy / 8,
                  layer->y1 - dy / 4 - dx / 8,
                  layer->stroke, layer->color, layer->opacity);
        draw_line(layer->x1, layer->y1,
                  layer->x1 - dx / 4 - dy / 8,
                  layer->y1 - dy / 4 + dx / 8,
                  layer->stroke, layer->color, layer->opacity);
    }
    else if (layer->type == EDITOR_LAYER_RECT)
    {
        draw_rect_layer(layer);
    }
    else if (layer->type == EDITOR_LAYER_ELLIPSE)
    {
        draw_ellipse_layer(layer);
    }
    else if (layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER)
    {
        int32_t px0=0,py0=0,px1=0,py1=0;
        if(layer->point_count){px0=px1=g_doc.points[layer->point_start].x;py0=py1=g_doc.points[layer->point_start].y;}
        for(uint32_t i=1;i<layer->point_count;++i){editor_point p=g_doc.points[layer->point_start+i];if(p.x<px0)px0=p.x;if(p.x>px1)px1=p.x;if(p.y<py0)py0=p.y;if(p.y>py1)py1=p.y;}
        auto mapped=[&](editor_point p){if(layer->point_local){p.x=layer->x0+(int32_t)(px1!=px0?(int64_t)(p.x-px0)*(layer->x1-layer->x0)/(px1-px0):0);p.y=layer->y0+(int32_t)(py1!=py0?(int64_t)(p.y-py0)*(layer->y1-layer->y0)/(py1-py0):0);}else{p.x+=layer->point_dx;p.y+=layer->point_dy;}return p;};
        if(layer->point_count==1){editor_point p=mapped(g_doc.points[layer->point_start]);draw_disc(p.x,p.y,layer->stroke/2,layer->color,layer->opacity);}
        for (uint32_t p = 1u; p < layer->point_count; ++p)
        {
            editor_point *a = &g_doc.points[layer->point_start + p - 1u];
            editor_point *b = &g_doc.points[layer->point_start + p];
            editor_point aa=mapped(*a),bb=mapped(*b);draw_line(aa.x,aa.y,bb.x,bb.y,layer->stroke,layer->color,layer->opacity);
        }
    }
    else if (layer->type == EDITOR_LAYER_TEXT && layer->text[0] &&
             SACX_API_HAS(g_api, img_draw_text))
    {
        if(document_draw_text(layer)!=0)draw_fallback_text(layer);
    }
    G_vector_blend=0;
    G_vector_softness=0;
}

static int ensure_scratch(void)
{
    if(!g_doc.scratch)
    {
        if(g_api->img_create(g_doc.canvas_w,g_doc.canvas_h,0,&g_doc.scratch)||g_api->img_pixels(g_doc.scratch,&g_doc.scratch_pixels,&g_doc.scratch_stride))
        {if(g_doc.scratch)g_api->img_destroy(g_doc.scratch);g_doc.scratch=0;g_doc.scratch_pixels=0;g_doc.scratch_stride=0;return -1;}
    }
    return 0;
}
static int copy_preview_to_scratch(void)
{
    if(ensure_scratch())return -1;
    for(uint32_t y=(uint32_t)g_doc.dirty_y0;y<=(uint32_t)g_doc.dirty_y1;++y)for(uint32_t x=(uint32_t)g_doc.dirty_x0;x<=(uint32_t)g_doc.dirty_x1;++x)
        g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x]=g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x];
    return 0;
}

static void publish_preview_rect(int32_t x0,int32_t y0,int32_t x1,int32_t y1)
{
    if(SACX_API_HAS(g_api,img_publish_region))
        (void)g_api->img_publish_region(g_doc.preview,g_doc.preview_pixels,g_doc.preview_stride,x0,y0,x1-x0+1,y1-y0+1);
    else if(SACX_API_HAS(g_api,img_touch))(void)g_api->img_touch(g_doc.preview);
}

// A new appended shape cannot change the already composed layers below it.
// Save that completed background once, rather than replaying the photo stack
// on every pointer movement. Scratch is document-owned and no render is pending.
int document_begin_shape_preview(void)
{
    if(g_doc.render_pending||g_doc.preview_incomplete||!g_doc.preview_pixels||!g_doc.layer_count||
       g_doc.selected_layer!=(int32_t)g_doc.layer_count-1)return 0;
    const editor_layer &layer=g_doc.layers[g_doc.selected_layer];
    if((layer.type!=EDITOR_LAYER_RECT&&layer.type!=EDITOR_LAYER_ELLIPSE&&layer.type!=EDITOR_LAYER_ARROW&&layer.type!=EDITOR_LAYER_PEN&&layer.type!=EDITOR_LAYER_HIGHLIGHTER)||layer.angle)return 0;
    int32_t x0=g_doc.dirty_x0,y0=g_doc.dirty_y0,x1=g_doc.dirty_x1,y1=g_doc.dirty_y1;
    g_doc.dirty_x0=g_doc.dirty_y0=0;g_doc.dirty_x1=g_doc.canvas_w-1;g_doc.dirty_y1=g_doc.canvas_h-1;
    int rc=copy_preview_to_scratch();
    g_doc.dirty_x0=x0;g_doc.dirty_y0=y0;g_doc.dirty_x1=x1;g_doc.dirty_y1=y1;
    return rc==0;
}

void document_update_shape_preview(const editor_layer *before)
{
    editor_layer *layer=&g_doc.layers[g_doc.selected_layer];
    int32_t pad=(int32_t)(layer->stroke>before->stroke?layer->stroke:before->stroke)+3;
    int32_t x0=layer->x0,y0=layer->y0,x1=x0,y1=y0;
    const int32_t xs[]={layer->x1,before->x0,before->x1},ys[]={layer->y1,before->y0,before->y1};
    for(uint32_t i=0;i<3;++i){if(xs[i]<x0)x0=xs[i];if(xs[i]>x1)x1=xs[i];if(ys[i]<y0)y0=ys[i];if(ys[i]>y1)y1=ys[i];}
    auto include=[&](int32_t x,int32_t y){if(x<x0)x0=x;if(x>x1)x1=x;if(y<y0)y0=y;if(y>y1)y1=y;};
    if(layer->type==EDITOR_LAYER_ARROW)
    {
        const editor_layer *ends[]={before,layer};for(const editor_layer *l:ends)
        {int32_t dx=l->x1-l->x0,dy=l->y1-l->y0;include(l->x1-dx/4+dy/8,l->y1-dy/4-dx/8);include(l->x1-dx/4-dy/8,l->y1-dy/4+dx/8);}
    }
    if(layer->type==EDITOR_LAYER_PEN||layer->type==EDITOR_LAYER_HIGHLIGHTER)
        for(uint32_t i=0;i<layer->point_count;++i){editor_point p=g_doc.points[layer->point_start+i];include(p.x,p.y);}
    x0-=pad;y0-=pad;x1+=pad;y1+=pad;
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>=(int32_t)g_doc.canvas_w)x1=g_doc.canvas_w-1;if(y1>=(int32_t)g_doc.canvas_h)y1=g_doc.canvas_h-1;
    if(x0>x1||y0>y1)return;
    for(int32_t y=y0;y<=y1;++y)for(int32_t x=x0;x<=x1;++x)
        g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x]=g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x];
    g_doc.render_pixels+=(uint64_t)(x1-x0+1)*(y1-y0+1);
    G_bounds=layer;layer->bounds_valid=0;G_clip_count=0;G_redact=0;add_render_clip(layer);
    editor_layer rendered=*layer;uint32_t parent=rendered.parent_id;
    for(uint32_t depth=0;parent&&depth<EDITOR_MAX_LAYERS;++depth)
    {
        bool found=false;
        for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].id==parent)
        {const editor_layer *group=&g_doc.layers[i];add_render_clip(group);rendered.visible=rendered.visible&&group->visible;rendered.opacity=(uint8_t)(rendered.opacity*group->opacity/255);parent=group->parent_id;found=true;break;}
        if(!found){rendered.visible=0;break;}
    }
    draw_vector_layer(&rendered);
    G_bounds=0;G_clip_count=0;
    g_doc.preview_base_version=g_doc.preview_version;
    g_doc.preview_x0=x0;g_doc.preview_y0=y0;g_doc.preview_x1=x1;g_doc.preview_y1=y1;
    if(!++g_doc.preview_version)++g_doc.preview_version;
    publish_preview_rect(x0,y0,x1,y1);
}

static uint32_t averaged_pixel(uint64_t aa, uint64_t ar, uint64_t ag, uint64_t ab, uint32_t count)
{
    if (!count)
        return 0u;
    return ((uint32_t)(aa / count) << 24) |
           ((uint32_t)(ar / count) << 16) |
           ((uint32_t)(ag / count) << 8) |
           (uint32_t)(ab / count);
}

static void pixel_sum_add(uint32_t pixel, uint64_t *aa, uint64_t *ar, uint64_t *ag, uint64_t *ab)
{
    *aa += pixel >> 24;
    *ar += (pixel >> 16) & 0xFFu;
    *ag += (pixel >> 8) & 0xFFu;
    *ab += pixel & 0xFFu;
}

static void pixel_sum_remove(uint32_t pixel, uint64_t *aa, uint64_t *ar, uint64_t *ag, uint64_t *ab)
{
    *aa -= pixel >> 24;
    *ar -= (pixel >> 16) & 0xFFu;
    *ag -= (pixel >> 8) & 0xFFu;
    *ab -= pixel & 0xFFu;
}

static bool apply_blur_layer(editor_layer *layer,uint32_t &budget)
{
    if(!layer->effect_strength)return true;
    uint32_t extent=g_doc.canvas_w>g_doc.canvas_h?g_doc.canvas_w:g_doc.canvas_h;
    int32_t radius=(int32_t)(layer->effect_strength>extent?extent:layer->effect_strength);
    int32_t rx,ry;uint32_t rw,rh;ordered_rect(layer,&rx,&ry,&rw,&rh);
    int32_t x0=rx<0?0:rx,y0=ry<0?0:ry,x1=rx+(int32_t)rw,y1=ry+(int32_t)rh;
    if(x1>(int32_t)g_doc.canvas_w)x1=g_doc.canvas_w;if(y1>(int32_t)g_doc.canvas_h)y1=g_doc.canvas_h;
    if(x0>=x1||y0>=y1)return true;
    int32_t top=y0-radius;if(top<0)top=0;int32_t bottom=y1+radius;if(bottom>(int32_t)g_doc.canvas_h)bottom=g_doc.canvas_h;
    // Snapshot, horizontal rows, vertical columns and output rows are each
    // resumable. Even a large effect never drains all three passes on release.
    if(g_doc.effect_phase==0)
    {
        if(ensure_scratch()){g_doc.render_error=1;g_doc.render_pending=0;return true;}
        while(budget&&g_doc.effect_cursor<(uint32_t)(g_doc.dirty_y1-g_doc.dirty_y0+1))
        {uint32_t y=g_doc.dirty_y0+g_doc.effect_cursor++;for(int32_t x=g_doc.dirty_x0;x<=g_doc.dirty_x1;++x)g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x]=g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x];--budget;}
        if(g_doc.effect_cursor<(uint32_t)(g_doc.dirty_y1-g_doc.dirty_y0+1))return false;
        g_doc.effect_phase=1;g_doc.effect_cursor=top;
    }
    // Only the filter's rows and input halo need the horizontal box pass.
    if(g_doc.effect_phase==1){for(int32_t y=g_doc.effect_cursor;budget&&y<bottom;++y,--budget,++g_doc.effect_cursor)
    {
        uint64_t aa=0,ar=0,ag=0,ab=0;uint32_t count=0;
        int32_t left=x0-radius;if(left<0)left=0;int32_t right=x0+radius;if(right>=(int32_t)g_doc.canvas_w)right=g_doc.canvas_w-1;
        for(int32_t x=left;x<=right;++x){pixel_sum_add(g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x],&aa,&ar,&ag,&ab);++count;}
        for(int32_t x=x0;x<x1;++x)
        {
            g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x]=averaged_pixel(aa,ar,ag,ab,count);
            if(x-radius>=0){pixel_sum_remove(g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x-radius],&aa,&ar,&ag,&ab);--count;}
            if(x+radius+1<(int32_t)g_doc.canvas_w){pixel_sum_add(g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x+radius+1],&aa,&ar,&ag,&ab);++count;}
        }
    }
    if(g_doc.effect_cursor<(uint32_t)bottom)return false;g_doc.effect_phase=2;g_doc.effect_cursor=x0;}
    if(g_doc.effect_phase==2){for(int32_t x=g_doc.effect_cursor;budget&&x<x1;++x,--budget,++g_doc.effect_cursor)
    {
        uint64_t aa=0,ar=0,ag=0,ab=0;uint32_t count=0;int32_t end=y0+radius;if(end>=(int32_t)g_doc.canvas_h)end=g_doc.canvas_h-1;
        for(int32_t y=top;y<=end;++y){pixel_sum_add(g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x],&aa,&ar,&ag,&ab);++count;}
        for(int32_t y=y0;y<y1;++y)
        {
            uint64_t index=(uint64_t)y*g_doc.scratch_stride+x;uint8_t opacity=(uint8_t)(layer->opacity*document_render_coverage(x,y)/255);
            if(opacity)record_visible(x,y);
            g_doc.scratch_pixels[index]=blend_pixel(g_doc.scratch_pixels[index],averaged_pixel(aa,ar,ag,ab,count),opacity);
            if(y-radius>=0){pixel_sum_remove(g_doc.preview_pixels[(uint64_t)(y-radius)*g_doc.preview_stride+x],&aa,&ar,&ag,&ab);--count;}
            if(y+radius+1<(int32_t)g_doc.canvas_h){pixel_sum_add(g_doc.preview_pixels[(uint64_t)(y+radius+1)*g_doc.preview_stride+x],&aa,&ar,&ag,&ab);++count;}
        }
    }
    if(g_doc.effect_cursor<(uint32_t)x1)return false;g_doc.effect_phase=3;g_doc.effect_cursor=g_doc.dirty_y0;}
    for(int32_t y=g_doc.effect_cursor;budget&&y<=g_doc.dirty_y1;++y,--budget,++g_doc.effect_cursor)for(int32_t x=g_doc.dirty_x0;x<=g_doc.dirty_x1;++x)
        g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x]=g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x];
    return g_doc.effect_cursor>(uint32_t)g_doc.dirty_y1;
}

static void apply_effect_rows(editor_layer *layer, uint32_t first_row, uint32_t end_row)
{
    int32_t x = 0;
    int32_t y = 0;
    uint32_t w = 0u;
    uint32_t h = 0u;

    if (!layer || !layer->visible)
        return;
    ordered_rect(layer,&x,&y,&w,&h);
    int32_t first_x=x<0?0:x;
    int64_t right=(int64_t)x+w;
    int32_t last_x=right>(int64_t)g_doc.canvas_w?(int32_t)g_doc.canvas_w:(int32_t)right;
    if(g_doc.render_pending){if(first_x<g_doc.dirty_x0)first_x=g_doc.dirty_x0;if(last_x>g_doc.dirty_x1+1)last_x=g_doc.dirty_x1+1;}
    if(first_x>=last_x)return;
    if (layer->type == EDITOR_LAYER_ADJUSTMENT)
    {
        for (uint32_t row = first_row; row < end_row; ++row)
        {
            if((int32_t)row<y||(int32_t)row>=y+(int32_t)h)continue;
            for (uint32_t column = (uint32_t)first_x; column < (uint32_t)last_x; ++column)
            {
                uint64_t p = (uint64_t)row * g_doc.preview_stride + column;
                uint32_t pixel = g_doc.preview_pixels[p];
                uint8_t opacity=(uint8_t)(layer->opacity*document_render_coverage(column,row)/255);if(!opacity)continue;record_visible(column,row);
                if(layer->effect_kind)
                {
                    uint32_t adjusted=document_adjust_pixel(layer,pixel,column,row);
                    g_doc.preview_pixels[p]=(pixel&0xFF000000)|(editor_blend(pixel|0xFF000000,adjusted|0xFF000000,opacity,layer->blend_mode)&0xFFFFFF);
                    continue;
                }
                int64_t r = (pixel >> 16) & 0xFFu,g = (pixel >> 8) & 0xFFu,b = pixel & 0xFFu;
                int64_t gray = (r * 77 + g * 150 + b * 29) >> 8;
                int64_t contrast = (int64_t)layer->contrast + 100;
                r = ((r - 128) * contrast) / 100 + 128 + (int64_t)layer->brightness * 255 / 100;
                g = ((g - 128) * contrast) / 100 + 128 + (int64_t)layer->brightness * 255 / 100;
                b = ((b - 128) * contrast) / 100 + 128 + (int64_t)layer->brightness * 255 / 100;
                auto sat=[&](int64_t v){if(v>2147483647)v=2147483647;if(v<(-2147483647LL-1))v=(-2147483647LL-1);return gray+(v-gray)*((int64_t)layer->saturation+100)/100;};
                r=sat(r);g=sat(g);b=sat(b);
                if (layer->grayscale)
                    r = g = b = gray;
                uint32_t adjusted = (pixel & 0xFF000000u) |
                                    ((uint32_t)clamp_u8(r) << 16) |
                                    ((uint32_t)clamp_u8(g) << 8) |
                                    clamp_u8(b);
                g_doc.preview_pixels[p]=(pixel&0xFF000000)|(editor_blend(pixel|0xFF000000,adjusted|0xFF000000,opacity,layer->blend_mode)&0xFFFFFF);
            }
        }
        return;
    }

    if (layer->type != EDITOR_LAYER_BLUR &&
        layer->type != EDITOR_LAYER_PIXELATE &&
        layer->type != EDITOR_LAYER_REDACT)
        return;

    ordered_rect(layer, &x, &y, &w, &h);
    if (layer->type == EDITOR_LAYER_REDACT)
    {
        for (uint32_t row = first_row; row < end_row; ++row)
        {
            if ((int32_t)row < y || (int32_t)row >= y + (int32_t)h)
                continue;
            for (int32_t px=first_x;px<last_x;++px)
                put_pixel(px,(int32_t)row,0xFF000000u,255u);
        }
        return;
    }

    if (layer->type == EDITOR_LAYER_PIXELATE)
    {
        uint32_t block = layer->effect_strength;
        if(block<2u)return;
        for (uint32_t row = first_row; row < end_row; ++row)
        {
            if ((int32_t)row < y || (int32_t)row >= y + (int32_t)h)
                continue;
            for (int32_t px=first_x;px<last_x;++px)
            {
                uint32_t ix=(uint32_t)(px-x);
                int32_t sx = x + (int32_t)((ix / block) * block);
                int32_t sy = y + ((int32_t)row - y) / (int32_t)block * (int32_t)block;
                if (px < 0 || sx < 0 || sy < 0 || px >= (int32_t)g_doc.canvas_w ||
                    sx >= (int32_t)g_doc.canvas_w || sy >= (int32_t)g_doc.canvas_h)
                    continue;
                uint32_t *target = g_doc.preview_pixels + (uint64_t)row * g_doc.preview_stride + (uint32_t)px;
                uint32_t sample = g_doc.scratch_pixels[(uint64_t)(uint32_t)sy * g_doc.scratch_stride + (uint32_t)sx];
                if(layer->opacity&&document_render_coverage(px,row))record_visible(px,row);
                *target = blend_pixel(*target, sample, (uint8_t)(layer->opacity*document_render_coverage(px,row)/255));
            }
        }
        return;
    }

}

static void snapshot_store(editor_snapshot *snapshot)
{
    if (!snapshot)
        return;
    snapshot->resample=g_doc.resample;
    snapshot->canvas_w=g_doc.canvas_w;snapshot->canvas_h=g_doc.canvas_h;
    snapshot->layer_count = g_doc.layer_count;
    snapshot->selected_layer = g_doc.selected_layer;
    snapshot->point_count = g_doc.point_count;
    snapshot->crop_x = g_doc.crop_x;
    snapshot->crop_y = g_doc.crop_y;
    snapshot->crop_w = g_doc.crop_w;
    snapshot->crop_h = g_doc.crop_h;
    snapshot->resize_w = g_doc.resize_w;
    snapshot->resize_h = g_doc.resize_h;
    snapshot->rotation = g_doc.rotation;
    snapshot->flip_x = g_doc.flip_x;
    snapshot->flip_y = g_doc.flip_y;
    for (uint32_t i = 0u; i < g_doc.layer_count; ++i)
        snapshot->layers[i] = g_doc.layers[i];
    g_doc.history_layer_copies+=g_doc.layer_count;
}

static void snapshot_copy_live(editor_snapshot *dst,const editor_snapshot *src)
{
    uint8_t *out=(uint8_t *)dst;const uint8_t *in=(const uint8_t *)src;
    for(uint32_t i=0;i<offsetof(editor_snapshot,layers);++i)out[i]=in[i];
    for(uint32_t i=0;i<src->layer_count;++i)dst->layers[i]=src->layers[i];
    for(uint32_t i=offsetof(editor_snapshot,layer_count);i<sizeof(editor_snapshot);++i)out[i]=in[i];
    g_doc.history_layer_copies+=src->layer_count;
}

static int resize_buffers(uint32_t w,uint32_t h)
{
    if(w==g_doc.canvas_w&&h==g_doc.canvas_h)return 0;
    uint32_t preview=0,scratch=0,*pp=0,*sp=0,ps=0,ss=0;
    if(!w||!h||w>8192||h>8192||g_api->img_create(w,h,0,&preview)||g_api->img_pixels(preview,&pp,&ps))
    {if(preview)g_api->img_destroy(preview);if(scratch)g_api->img_destroy(scratch);return -1;}
    if(g_doc.preview)g_api->img_destroy(g_doc.preview);if(g_doc.scratch)g_api->img_destroy(g_doc.scratch);
    document_select_none();
    g_doc.preview=preview;g_doc.scratch=scratch;g_doc.preview_pixels=pp;g_doc.scratch_pixels=sp;g_doc.preview_stride=ps;g_doc.scratch_stride=ss;g_doc.canvas_w=w;g_doc.canvas_h=h;g_doc.preview_incomplete=1;
    return 0;
}
int document_canvas_resize(uint32_t w,uint32_t h)
{
    if(resize_buffers(w,h))return -1;
    g_doc.crop_x=g_doc.crop_y=0;g_doc.crop_w=w;g_doc.crop_h=h;g_doc.resize_w=g_doc.resize_h=0;
    document_select_none();document_commit();return 0;
}
int document_resize_image(uint32_t w,uint32_t h)
{
    uint32_t ow=g_doc.canvas_w,oh=g_doc.canvas_h;if(!ow||!oh||!w||!h||w>8192||h>8192)return -1;
    if(w==ow&&h==oh)return 0;
    for(uint32_t i=0;i<g_doc.layer_count;++i){const editor_layer &l=g_doc.layers[i];int64_t coords[4]={(int64_t)l.x0*w/ow,(int64_t)l.y0*h/oh,(int64_t)(l.x1+1)*w/ow-1,(int64_t)(l.y1+1)*h/oh-1};for(int64_t v:coords)if(v< -32768||v>32768)return -1;}
    if(resize_buffers(w,h))return -1;
    for(uint32_t i=0;i<g_doc.layer_count;++i)
    {
        editor_layer &l=g_doc.layers[i];document_anchor_clip(&l);bool forward_x=l.x1>=l.x0,forward_y=l.y1>=l.y0;
        l.x0=(int32_t)((int64_t)l.x0*w/ow);l.y0=(int32_t)((int64_t)l.y0*h/oh);
        l.x1=(int32_t)((int64_t)(l.x1+1)*w/ow)-1;l.y1=(int32_t)((int64_t)(l.y1+1)*h/oh)-1;
        if(forward_x&&l.x1<l.x0)l.x1=l.x0;if(!forward_x&&l.x1>l.x0)l.x1=l.x0;
        if(forward_y&&l.y1<l.y0)l.y1=l.y0;if(!forward_y&&l.y1>l.y0)l.y1=l.y0;
        uint64_t scale=((uint64_t)w*65536/ow+(uint64_t)h*65536/oh)/2;
        uint32_t stroke=(uint32_t)(l.stroke*scale/65536);l.stroke=stroke<1?1:stroke>512?512:stroke;
        if(l.type==EDITOR_LAYER_TEXT){uint32_t size=(uint32_t)(l.font_size*scale/65536);l.font_size=size<6?6:size>256?256:size;}
        l.bounds_valid=0;
    }
    g_doc.crop_x=g_doc.crop_y=0;g_doc.crop_w=w;g_doc.crop_h=h;g_doc.resize_w=g_doc.resize_h=0;
    document_select_none();document_commit();return 0;
}

static void snapshot_restore(const editor_snapshot *snapshot)
{
    if (!snapshot)
        return;
    g_doc.resample=snapshot->resample;
    g_doc.layer_count = snapshot->layer_count;
    g_doc.selected_layer = snapshot->selected_layer;
    if(snapshot->point_count>g_doc.point_count)g_doc.point_count = snapshot->point_count;
    g_doc.crop_x = snapshot->crop_x;
    g_doc.crop_y = snapshot->crop_y;
    g_doc.crop_w = snapshot->crop_w;
    g_doc.crop_h = snapshot->crop_h;
    g_doc.resize_w = snapshot->resize_w;
    g_doc.resize_h = snapshot->resize_h;
    g_doc.rotation = snapshot->rotation;
    g_doc.flip_x = snapshot->flip_x;
    g_doc.flip_y = snapshot->flip_y;
    for (uint32_t i = 0u; i < snapshot->layer_count; ++i)
        g_doc.layers[i] = snapshot->layers[i];
    g_doc.history_layer_copies+=snapshot->layer_count;
    document_request_render();
}

static void collect_image_handle(uint32_t *handles, uint32_t *count, uint32_t cap, uint32_t handle)
{
    if (!handle || !handles || !count)
        return;
    for (uint32_t i = 0u; i < *count; ++i)
        if (handles[i] == handle)
            return;
    if (*count < cap)
        handles[(*count)++] = handle;
}

void document_dispose(editor_document *document)
{
    enum
    {
        MAX_OWNED_IMAGES = (EDITOR_MAX_HISTORY + 1u) * EDITOR_MAX_LAYERS * 3u + 3u
    };
    static uint32_t handles[MAX_OWNED_IMAGES];
    uint32_t handle_count = 0u;

    if (!document)
        return;
    if(project_export_active()&&project_export_document()==document)return;
    animation_dispose(document->animation);
    document->animation=0;
    for (uint32_t i = 0u; i < document->layer_count; ++i)
        if (document->layers[i].type == EDITOR_LAYER_RASTER)
            collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->layers[i].image);
    for (uint32_t h = 0u; h < document->history_count && h < EDITOR_MAX_HISTORY; ++h)
        for (uint32_t i = 0u; i < document->history[h].layer_count && i < EDITOR_MAX_LAYERS; ++i)
            if (document->history[h].layers[i].type == EDITOR_LAYER_RASTER)
                collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES,
                                     document->history[h].layers[i].image);
    for (uint32_t i = 0; i < document->layer_count; ++i)
        collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->layers[i].mask);
    for(uint32_t i=0;i<document->layer_count;++i)collect_image_handle(handles,&handle_count,MAX_OWNED_IMAGES,document->layers[i].clip);
    for (uint32_t h = 0; h < document->history_count; ++h)
        for (uint32_t i = 0; i < document->history[h].layer_count; ++i)
            collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->history[h].layers[i].mask);
    for(uint32_t h=0;h<document->history_count;++h)for(uint32_t i=0;i<document->history[h].layer_count;++i)collect_image_handle(handles,&handle_count,MAX_OWNED_IMAGES,document->history[h].layers[i].clip);
    collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->selection);
    document_pixel_history_clear(document);
    collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->preview);
    collect_image_handle(handles, &handle_count, MAX_OWNED_IMAGES, document->scratch);
    if (g_api && g_api->img_destroy)
        for (uint32_t i = 0u; i < handle_count; ++i)
            (void)g_api->img_destroy(handles[i]);
    editor_zero_memory(document, sizeof(*document));
    document->selected_layer = -1;
    document->foreground = 0xFF32D6FFu;
    document->background = 0xFFFFFFFFu;
    document->brush_size = 16u;
    document->brush_opacity = 255u;
    document->brush_hardness = 80u;
    document->resample=1;
    document->brush_spacing=10;document->brush_smoothing=25;
    document->next_layer_id = 1u;
}

void document_reset(void)
{
    G_clip_count=0;G_redact=false;G_bounds=0;
    document_dispose(&g_doc);
}

uint32_t document_raster_count(void)
{
    uint32_t count = 0u;
    for (uint32_t i = 0u; i < g_doc.layer_count; ++i)
        if (g_doc.layers[i].type == EDITOR_LAYER_RASTER)
            ++count;
    return count;
}

int document_add_raster(uint32_t image, int32_t x, int32_t y,int capture_selection)
{
    editor_layer *layer = 0;
    uint32_t w = 0u;
    uint32_t h = 0u;
    if (!g_api || !image || g_doc.layer_count >= EDITOR_MAX_LAYERS ||
        document_raster_count() >= EDITOR_MAX_RASTER_LAYERS)
        return -1;
    if (g_api->img_size(image, &w, &h) != 0 ||
        !SACX_API_HAS(g_api, img_pixels))
        return -1;
    layer = &g_doc.layers[g_doc.layer_count++];
    *layer = (editor_layer){0};
    layer->type = EDITOR_LAYER_RASTER;
    layer->id = g_doc.next_layer_id++;
    if(g_doc.selected_layer>=0){editor_layer *selected=&g_doc.layers[g_doc.selected_layer];layer->parent_id=selected->type==EDITOR_LAYER_GROUP?selected->id:selected->parent_id;}
    editor_copy_text(layer->name, sizeof(layer->name), "Image");
    layer->image = image;
    if(capture_selection){layer->clip=g_doc.selection;layer->clip_w=g_doc.canvas_w;layer->clip_h=g_doc.canvas_h;}
    layer->raster_w = w;
    layer->raster_h = h;
    layer->x0 = x;
    layer->y0 = y;
    layer->x1 = x + (int32_t)w - 1;
    layer->y1 = y + (int32_t)h - 1;
    layer->visible = 1u;
    layer->opacity = 255u;
    if (g_api->img_pixels(image, &layer->pixels, &layer->stride) != 0)
    {
        --g_doc.layer_count;
        return -1;
    }
    g_doc.selected_layer = (int32_t)g_doc.layer_count - 1;
    return 0;
}

int document_open_image(uint32_t image, const char *raw_path, const char *friendly_path)
{
    if(project_export_active()&&project_export_document()==g_active_document)return -1;
    uint32_t w=0,h=0,*source=0,source_stride=0,preview=0,scratch=0,*pp=0,*sp=0,ps=0,ss=0;
    if(!g_api||!image||g_api->img_size(image,&w,&h)||!w||!h||w>8192||h>8192||
       !SACX_API_HAS(g_api,img_pixels)||!SACX_API_HAS(g_api,img_create)||g_api->img_pixels(image,&source,&source_stride))return -1;
    if(g_api->img_create(w,h,0,&preview)||g_api->img_pixels(preview,&pp,&ps))
    {if(preview)g_api->img_destroy(preview);if(scratch)g_api->img_destroy(scratch);return -1;}
    // Allocation succeeds before the previous document is disposed. The caller
    // retains ownership of the incoming image on every failure path.
    char stable_raw[EDITOR_PATH_CAP],stable_friendly[EDITOR_PATH_CAP];editor_copy_text(stable_raw,sizeof(stable_raw),raw_path);editor_copy_text(stable_friendly,sizeof(stable_friendly),friendly_path);
    document_reset();g_doc.canvas_w=w;g_doc.canvas_h=h;g_doc.crop_w=w;g_doc.crop_h=h;
    editor_layer *l=&g_doc.layers[0];l->type=EDITOR_LAYER_RASTER;l->id=g_doc.next_layer_id++;
    l->image=image;l->pixels=source;l->stride=source_stride;l->raster_w=w;l->raster_h=h;
    l->x1=(int32_t)w-1;l->y1=(int32_t)h-1;l->visible=1;l->opacity=255;editor_copy_text(l->name,48,"Image");g_doc.layer_count=1;g_doc.selected_layer=0;
    g_doc.preview=preview;g_doc.scratch=scratch;g_doc.preview_pixels=pp;g_doc.scratch_pixels=sp;g_doc.preview_stride=ps;g_doc.scratch_stride=ss;
    editor_copy_text(g_doc.source_raw,sizeof(g_doc.source_raw),stable_raw);editor_copy_text(g_doc.source_friendly,sizeof(g_doc.source_friendly),stable_friendly);
    for(uint32_t y=0;y<h;++y)for(uint32_t x=0;x<w;++x)pp[(uint64_t)y*ps+x]=source[(uint64_t)y*source_stride+x];
    g_api->img_touch(preview);g_doc.preview_version=1;g_doc.history_count=1;g_doc.history_pos=0;snapshot_store(&g_doc.history[0]);return 0;
}

int document_add_layer(uint32_t type)
{
    editor_layer *layer = 0;
    if (g_doc.layer_count >= EDITOR_MAX_LAYERS || type < EDITOR_LAYER_TEXT || type > EDITOR_LAYER_ADJUSTMENT)
        return -1;
    layer = &g_doc.layers[g_doc.layer_count++];
    *layer = (editor_layer){0};
    layer->type = type;
    layer->id = g_doc.next_layer_id++;
    if(g_doc.selected_layer>=0){editor_layer *selected=&g_doc.layers[g_doc.selected_layer];layer->parent_id=selected->type==EDITOR_LAYER_GROUP?selected->id:selected->parent_id;}
    editor_copy_text(layer->name, sizeof(layer->name), document_layer_name(type));
    layer->visible = 1u;
    layer->opacity = 255u;
    layer->color = 0xFFFF3B30u;
    layer->stroke = (type == EDITOR_LAYER_TEXT) ? 2u : 4u;
    layer->effect_strength = (type == EDITOR_LAYER_PIXELATE) ? 12u : 4u;
    if (type == EDITOR_LAYER_HIGHLIGHTER)
    {
        layer->opacity = 15u;
        layer->color = 0xFFFFD60Au;
        layer->stroke = 32u;
    }
    layer->x0 = 0;
    layer->y0 = 0;
    layer->x1 = 1;
    layer->y1 = 1;
    if(type==EDITOR_LAYER_ADJUSTMENT){layer->x1=(int32_t)g_doc.canvas_w-1;layer->y1=(int32_t)g_doc.canvas_h-1;}
    if (type == EDITOR_LAYER_TEXT)
    {layer->font_size=24;editor_copy_text(layer->text, sizeof(layer->text), "Text");}
    layer->clip=g_doc.selection;layer->clip_w=g_doc.canvas_w;layer->clip_h=g_doc.canvas_h;
    g_doc.selected_layer = (int32_t)g_doc.layer_count - 1;
    return g_doc.selected_layer;
}

void document_delete_selected(void)
{
    if (g_doc.selected_layer < 0 || (uint32_t)g_doc.selected_layer >= g_doc.layer_count)
        return;
    editor_edit_scope scope={};if(g_doc.selection&&document_begin_scoped_edit(&scope))return;
    editor_layer removed=g_doc.layers[g_doc.selected_layer];
    uint32_t deleted_id=g_doc.layers[g_doc.selected_layer].id,parent_id=g_doc.layers[g_doc.selected_layer].parent_id;
    for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].parent_id==deleted_id)g_doc.layers[i].parent_id=parent_id;
    for (uint32_t i = (uint32_t)g_doc.selected_layer; i + 1u < g_doc.layer_count; ++i)
        g_doc.layers[i] = g_doc.layers[i + 1u];
    --g_doc.layer_count;
    if(scope.split)g_doc.selected_layer=scope.index;
    if (!g_doc.layer_count)
        g_doc.selected_layer = -1;
    else if ((uint32_t)g_doc.selected_layer >= g_doc.layer_count)
        g_doc.selected_layer = (int32_t)g_doc.layer_count - 1;
    document_release_layer_assets(&removed);document_commit();
}

void document_move_selected(int direction)
{
    int32_t index = g_doc.selected_layer;
    int32_t other = index + direction;
    if (!direction || index < 0 || other < 0 || (uint32_t)other >= g_doc.layer_count)
        return;
    editor_layer temp = g_doc.layers[index];
    for(int32_t i=index;i!=other;i+=direction>0?1:-1)g_doc.layers[i]=g_doc.layers[i+(direction>0?1:-1)];
    g_doc.layers[other] = temp;
    g_doc.selected_layer = other;
    document_commit();
}

static uint32_t history_handles[EDITOR_MAX_HISTORY*EDITOR_MAX_LAYERS*3u];
static uint32_t gather_history_handles(void)
{
    uint32_t n=0;
    for(uint32_t h=0;h<g_doc.history_count;++h)for(uint32_t i=0;i<g_doc.history[h].layer_count;++i)
    {
        collect_image_handle(history_handles,&n,sizeof(history_handles)/sizeof(history_handles[0]),g_doc.history[h].layers[i].image);
        collect_image_handle(history_handles,&n,sizeof(history_handles)/sizeof(history_handles[0]),g_doc.history[h].layers[i].mask);
        collect_image_handle(history_handles,&n,sizeof(history_handles)/sizeof(history_handles[0]),g_doc.history[h].layers[i].clip);
    }
    return n;
}
static void release_history_handles(uint32_t count)
{
    for(uint32_t n=0;n<count;++n)
    {
        uint32_t image=history_handles[n];bool used=g_doc.selection==image;
        for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].image==image||g_doc.layers[i].mask==image||g_doc.layers[i].clip==image)used=true;
        for(uint32_t h=0;!used&&h<g_doc.history_count;++h)for(uint32_t i=0;i<g_doc.history[h].layer_count;++i)
            if(g_doc.history[h].layers[i].image==image||g_doc.history[h].layers[i].mask==image||g_doc.history[h].layers[i].clip==image){used=true;break;}
        if(!used)g_api->img_destroy(image);
    }
}

void document_commit(int preview_current)
{
    g_doc.last_edit_ms=editor_now_ms();
    for(uint32_t i=0;i<g_doc.layer_count;++i)document_anchor_clip(&g_doc.layers[i]);
    if (!g_doc.canvas_w || !g_doc.canvas_h)
        return;
    uint32_t old_handles=gather_history_handles();
    if(g_doc.saved_history_pos>g_doc.history_pos)g_doc.saved_history_pos=~0u;
    for (uint32_t h = g_doc.history_pos + 1; h < g_doc.history_count; ++h)
        document_pixel_history_discard(&g_doc.history[h]);
    if (g_doc.history_pos + 1u >= EDITOR_MAX_HISTORY)
    {
        if(g_doc.saved_history_pos!=~0u)g_doc.saved_history_pos=g_doc.saved_history_pos?g_doc.saved_history_pos-1:~0u;
        document_pixel_history_discard(&g_doc.history[0]);
        for (uint32_t i = 1u; i < EDITOR_MAX_HISTORY; ++i)
            snapshot_copy_live(&g_doc.history[i-1],&g_doc.history[i]);
        g_doc.history_pos = EDITOR_MAX_HISTORY - 2u;
        g_doc.history_count = EDITOR_MAX_HISTORY - 1u;
    }
    ++g_doc.history_pos;
    g_doc.history_count = g_doc.history_pos + 1u;
    g_doc.history[g_doc.history_pos].patches = 0;
    snapshot_store(&g_doc.history[g_doc.history_pos]);
    document_pixel_history_commit();
    release_history_handles(old_handles);
    g_doc.dirty = 1u;
    if(!preview_current)document_request_render();
}

void document_history_reset(void)
{
    uint32_t old_handles=gather_history_handles();
    document_pixel_history_clear(&g_doc);
    g_doc.history_count = 1u;
    g_doc.history_pos = 0u;
    snapshot_store(&g_doc.history[0]);
    release_history_handles(old_handles);
}

int document_undo(void)
{
    if (!g_doc.history_count || g_doc.history_pos == 0u)
        return 0;
    if(resize_buffers(g_doc.history[g_doc.history_pos-1].canvas_w,g_doc.history[g_doc.history_pos-1].canvas_h))return 0;
    document_pixel_history_apply(g_doc.history[g_doc.history_pos].patches, 0);
    --g_doc.history_pos;
    snapshot_restore(&g_doc.history[g_doc.history_pos]);
    g_doc.last_edit_ms=editor_now_ms();
    g_doc.dirty = g_doc.history_pos != g_doc.saved_history_pos || (!g_doc.project_raw[0] && !g_doc.source_raw[0]);
    return 1;
}

int document_redo(void)
{
    if (g_doc.history_pos + 1u >= g_doc.history_count)
        return 0;
    if(resize_buffers(g_doc.history[g_doc.history_pos+1].canvas_w,g_doc.history[g_doc.history_pos+1].canvas_h))return 0;
    ++g_doc.history_pos;
    document_pixel_history_apply(g_doc.history[g_doc.history_pos].patches, 1);
    snapshot_restore(&g_doc.history[g_doc.history_pos]);
    g_doc.last_edit_ms=editor_now_ms();
    g_doc.dirty = g_doc.history_pos != g_doc.saved_history_pos || (!g_doc.project_raw[0] && !g_doc.source_raw[0]);
    return 1;
}

void document_request_render(void)
{
    g_doc.queued_damage=0;
    g_doc.effect_phase=g_doc.effect_cursor=0;
    g_doc.render_again=0;g_doc.render_error=0;
    g_doc.dirty_x0 = 0;
    g_doc.dirty_y0 = 0;
    g_doc.dirty_x1 = g_doc.canvas_w ? (int32_t)g_doc.canvas_w - 1 : 0;
    g_doc.dirty_y1 = g_doc.canvas_h ? (int32_t)g_doc.canvas_h - 1 : 0;
    g_doc.dirty_bounds_valid = g_doc.canvas_w && g_doc.canvas_h ? 1u : 0u;
    g_doc.render_layer = 0u;
    g_doc.render_row = 0u;
    g_doc.render_pending = g_doc.preview_pixels ? 1u : 0u;
}

void document_request_render_rect(int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (!w || !h || !g_doc.canvas_w || !g_doc.canvas_h)
        return;
    int32_t x0 = x < 0 ? 0 : x;
    int32_t y0 = y < 0 ? 0 : y;
    int64_t right = (int64_t)x + w - 1;
    int64_t bottom = (int64_t)y + h - 1;
    int32_t x1 = right >= (int64_t)g_doc.canvas_w ? (int32_t)g_doc.canvas_w - 1 : (int32_t)right;
    int32_t y1 = bottom >= (int64_t)g_doc.canvas_h ? (int32_t)g_doc.canvas_h - 1 : (int32_t)bottom;
    if (x1 < x0 || y1 < y0)
        return;
    if(g_doc.render_pending&&g_doc.preview_incomplete)
    {
        // Preserve the active pass's bounds and cursor. New input accumulates
        // a follow-up pass instead of continually restarting an unfinished one.
        if(!g_doc.queued_damage){g_doc.queued_x0=x0;g_doc.queued_y0=y0;g_doc.queued_x1=x1;g_doc.queued_y1=y1;}
        else{if(x0<g_doc.queued_x0)g_doc.queued_x0=x0;if(y0<g_doc.queued_y0)g_doc.queued_y0=y0;if(x1>g_doc.queued_x1)g_doc.queued_x1=x1;if(y1>g_doc.queued_y1)g_doc.queued_y1=y1;}
        g_doc.queued_damage=1;
        return;
    }
    if (!g_doc.dirty_bounds_valid)
    {
        g_doc.dirty_x0 = x0;
        g_doc.dirty_y0 = y0;
        g_doc.dirty_x1 = x1;
        g_doc.dirty_y1 = y1;
        g_doc.dirty_bounds_valid = 1u;
    }
    else
    {
        if (x0 < g_doc.dirty_x0) g_doc.dirty_x0 = x0;
        if (y0 < g_doc.dirty_y0) g_doc.dirty_y0 = y0;
        if (x1 > g_doc.dirty_x1) g_doc.dirty_x1 = x1;
        if (y1 > g_doc.dirty_y1) g_doc.dirty_y1 = y1;
    }

    // Expand damage through spatial dependencies. Reconstruct each affected
    // filter's whole backdrop/input halo before applying it; unrelated filters
    // can then be skipped without reading stale composite pixels.
    for(uint32_t pass=0;pass<g_doc.layer_count;++pass)
    {
        bool changed=false;
        for(uint32_t i=0;i<g_doc.layer_count;++i)
        {
            editor_layer &l=g_doc.layers[i];if(!l.visible)continue;
            bool spatial=l.type==EDITOR_LAYER_BLUR||l.type==EDITOR_LAYER_PIXELATE||(l.type==EDITOR_LAYER_ADJUSTMENT&&l.effect_kind==7);if(!spatial)continue;
            uint32_t extent=g_doc.canvas_w>g_doc.canvas_h?g_doc.canvas_w:g_doc.canvas_h;
            int32_t halo=l.type==EDITOR_LAYER_BLUR?(int32_t)(l.effect_strength>extent?extent:l.effect_strength):l.type==EDITOR_LAYER_ADJUSTMENT?1:0;
            int32_t a,b;uint32_t w,h;ordered_rect(&l,&a,&b,&w,&h);int64_t c=(int64_t)a+w-1+halo,d=(int64_t)b+h-1+halo;a-=halo;b-=halo;
            if(c<g_doc.dirty_x0||d<g_doc.dirty_y0||a>g_doc.dirty_x1||b>g_doc.dirty_y1)continue;
            if(a<0)a=0;if(b<0)b=0;if(c>=(int64_t)g_doc.canvas_w)c=g_doc.canvas_w-1;if(d>=(int64_t)g_doc.canvas_h)d=g_doc.canvas_h-1;
            if(a<g_doc.dirty_x0){g_doc.dirty_x0=a;changed=true;}if(b<g_doc.dirty_y0){g_doc.dirty_y0=b;changed=true;}
            if(c>g_doc.dirty_x1){g_doc.dirty_x1=(int32_t)c;changed=true;}if(d>g_doc.dirty_y1){g_doc.dirty_y1=(int32_t)d;changed=true;}
        }
        if(!changed)break;
    }
    g_doc.render_again=0;g_doc.render_error=0;g_doc.render_layer=0;
    g_doc.effect_phase=g_doc.effect_cursor=0;
    g_doc.render_row=(uint32_t)g_doc.dirty_y0;
    g_doc.render_pending=g_doc.preview_pixels?1u:0u;
}

int document_render_step(uint32_t row_budget)
{
    if (!g_doc.render_pending || !g_doc.preview_pixels)
        return 0;
    if (!row_budget)
        row_budget = 1u;

    uint32_t render_end=(uint32_t)g_doc.dirty_y1+1;
    bool timed=SACX_API_HAS(g_api,time_monotonic_ms),worked=false;
    uint64_t deadline=timed?g_api->time_monotonic_ms()+2:0;
    while (row_budget && g_doc.render_pending&&(!worked||!timed||g_api->time_monotonic_ms()<deadline))
    {
        worked=true;
        if (g_doc.render_layer == 0u)
        {
            g_doc.preview_incomplete=1;
            uint32_t rows = render_end - g_doc.render_row;
            if (rows > row_budget)
                rows = row_budget;
            if(rows>4)rows=4;
            for (uint32_t y = g_doc.render_row; y < g_doc.render_row + rows; ++y)
                for (uint32_t x = (uint32_t)g_doc.dirty_x0; x <= (uint32_t)g_doc.dirty_x1; ++x)
                    g_doc.preview_pixels[(uint64_t)y * g_doc.preview_stride + x] = 0u;
            g_doc.render_pixels+=(uint64_t)rows*(g_doc.dirty_x1-g_doc.dirty_x0+1);
            g_doc.render_row += rows;
            row_budget -= rows;
            if (g_doc.render_row == render_end)
            {
                g_doc.render_layer = 1u;
                g_doc.render_row = (uint32_t)g_doc.dirty_y0;
            }
            continue;
        }

        if (g_doc.render_layer > g_doc.layer_count)
        {
            publish_preview_rect(g_doc.dirty_x0,g_doc.dirty_y0,g_doc.dirty_x1,g_doc.dirty_y1);
            g_doc.preview_incomplete=0;
            g_doc.preview_base_version=g_doc.preview_version;g_doc.preview_x0=g_doc.dirty_x0;g_doc.preview_y0=g_doc.dirty_y0;g_doc.preview_x1=g_doc.dirty_x1;g_doc.preview_y1=g_doc.dirty_y1;
            ++g_doc.preview_version;
            if (!g_doc.preview_version)
                ++g_doc.preview_version;
            g_doc.render_pending = 0u;
            g_doc.dirty_bounds_valid = 0u;
            if(g_doc.render_again){g_doc.render_again=0;document_request_render();}
            else if(g_doc.queued_damage)
            {
                int32_t x=g_doc.queued_x0,y=g_doc.queued_y0;
                uint32_t w=g_doc.queued_x1-x+1,h=g_doc.queued_y1-y+1;
                g_doc.queued_damage=0;document_request_render_rect(x,y,w,h);
            }
            break;
        }

        G_bounds=&g_doc.layers[g_doc.render_layer-1];if(g_doc.render_row==(uint32_t)g_doc.dirty_y0&&(G_bounds->type!=EDITOR_LAYER_BLUR||(!g_doc.effect_phase&&!g_doc.effect_cursor))&&(!G_bounds->bounds_valid||(G_bounds->visible_x0>=g_doc.dirty_x0&&G_bounds->visible_y0>=g_doc.dirty_y0&&G_bounds->visible_x1<=g_doc.dirty_x1&&G_bounds->visible_y1<=g_doc.dirty_y1)))G_bounds->bounds_valid=0;
        editor_layer rendered=*G_bounds;
        if(rendered.type==EDITOR_LAYER_BLUR)
        {if(!g_doc.effect_phase&&!g_doc.effect_cursor)g_doc.effect_layer=rendered;else rendered=g_doc.effect_layer;}
        G_clip_count=0;G_redact=rendered.type==EDITOR_LAYER_REDACT;add_render_clip(&rendered);
        uint32_t parent=rendered.parent_id;
        for(uint32_t depth=0;parent&&depth<EDITOR_MAX_LAYERS;++depth)
        {
            bool found=false;
            for(uint32_t i=0;i<g_doc.layer_count;++i)if(g_doc.layers[i].id==parent)
            {editor_layer *group=&g_doc.layers[i];add_render_clip(group);rendered.visible=rendered.visible&&group->visible;rendered.opacity=(uint8_t)(rendered.opacity*group->opacity/255);parent=group->parent_id;found=true;break;}
            if(!found){rendered.visible=0;break;}
        }
        editor_layer *layer=&rendered;
        if (!layer->visible || layer->type==EDITOR_LAYER_GROUP)
        {
            ++g_doc.render_layer;
            g_doc.effect_phase=g_doc.effect_cursor=0;
            g_doc.render_row = (uint32_t)g_doc.dirty_y0;
            continue;
        }

        if(layer->type==EDITOR_LAYER_BLUR||layer->type==EDITOR_LAYER_PIXELATE||(layer->type==EDITOR_LAYER_ADJUSTMENT&&layer->effect_kind==7))
        {
            int32_t x,y;uint32_t w,h;ordered_rect(layer,&x,&y,&w,&h);
            if((int64_t)x+w<=g_doc.dirty_x0||(int64_t)y+h<=g_doc.dirty_y0||x>g_doc.dirty_x1||y>g_doc.dirty_y1){++g_doc.render_layer;g_doc.effect_phase=g_doc.effect_cursor=0;g_doc.render_row=(uint32_t)g_doc.dirty_y0;continue;}
        }

        if (layer->type == EDITOR_LAYER_RASTER)
        {
            int32_t rx = 0;
            int32_t ry = 0;
            uint32_t rw = 0u;
            uint32_t rh = 0u;
            ordered_rect(layer, &rx, &ry, &rw, &rh);
            int32_t bound_x=rx,bound_y=ry;uint32_t bound_w=rw,bound_h=rh;
            if(layer->angle){int32_t c=editor_sine(layer->angle+90),s=editor_sine(layer->angle);if(c<0)c=-c;if(s<0)s=-s;bound_w=(uint32_t)(((uint64_t)c*rw+(uint64_t)s*rh)/65536)+2;bound_h=(uint32_t)(((uint64_t)s*rw+(uint64_t)c*rh)/65536)+2;bound_x=(layer->x0+layer->x1-(int32_t)bound_w)/2;bound_y=(layer->y0+layer->y1-(int32_t)bound_h)/2;}
            uint32_t *mask_pixels=0,mask_stride=0;
            if(layer->mask)g_api->img_pixels(layer->mask,&mask_pixels,&mask_stride);
            uint32_t rows = render_end - g_doc.render_row;
            if (rows > row_budget)
                rows = row_budget;
            if(rows>4)rows=4;
            for (uint32_t y = g_doc.render_row; y < g_doc.render_row + rows; ++y)
            {
                int32_t dy = (int32_t)y - ry;
                if (!layer->pixels || (int32_t)y<bound_y || (int32_t)y>=bound_y+(int32_t)bound_h)
                    continue;
                uint32_t sy = layer->angle?0:(uint32_t)((uint64_t)(uint32_t)dy * layer->raster_h / rh);
                int32_t first_x = bound_x < 0 ? 0 : bound_x;
                int32_t last_x = bound_x + (int32_t)bound_w;
                if (last_x > (int32_t)g_doc.canvas_w)
                    last_x = (int32_t)g_doc.canvas_w;
                if(first_x<g_doc.dirty_x0)first_x=g_doc.dirty_x0;if(last_x>g_doc.dirty_x1+1)last_x=g_doc.dirty_x1+1;
                if(last_x>first_x)g_doc.render_pixels+=last_x-first_x;
                for (int32_t x = first_x; x < last_x; ++x)
                {
                    uint32_t sx = (uint32_t)((uint64_t)(uint32_t)(x - rx) * layer->raster_w / rw);
                    if(layer->angle){int32_t tx=0,ty=0;if(!document_layer_coordinates(layer,x,(int32_t)y,&tx,&ty))continue;sx=(uint32_t)tx;sy=(uint32_t)ty;}
                    uint32_t source = layer->pixels[(uint64_t)sy * layer->stride + sx];
                    uint32_t *target = g_doc.preview_pixels + (uint64_t)y * g_doc.preview_stride + (uint32_t)x;
                    uint8_t opacity = layer->opacity;
                    if(mask_pixels)opacity=(uint8_t)(opacity*(mask_pixels[(uint64_t)sy*mask_stride+sx]&255u)/255u);
                    opacity=(uint8_t)(opacity*document_render_coverage(x,y)/255);
                    if(opacity&&(source>>24))record_visible(x,y);
                    *target = opacity==255&&!layer->blend_mode&&(source>>24)==255?source:editor_blend(*target, source, opacity, layer->blend_mode);
                }
            }
            g_doc.render_row += rows;
            row_budget -= rows;
        }
        else if (layer->type == EDITOR_LAYER_ADJUSTMENT ||
                 layer->type == EDITOR_LAYER_BLUR ||
                 layer->type == EDITOR_LAYER_PIXELATE ||
                 layer->type == EDITOR_LAYER_REDACT)
        {
            if (g_doc.render_row == (uint32_t)g_doc.dirty_y0 &&
                !g_doc.effect_phase &&
                (layer->type == EDITOR_LAYER_PIXELATE || (layer->type==EDITOR_LAYER_ADJUSTMENT && layer->effect_kind==7)))
            {
                if(ensure_scratch()){g_doc.render_error=1;g_doc.render_pending=0;return 0;}
                uint32_t count=render_end-(uint32_t)g_doc.dirty_y0-g_doc.effect_cursor;
                if(count>row_budget)count=row_budget;if(count>4)count=4;
                uint32_t first=(uint32_t)g_doc.dirty_y0+g_doc.effect_cursor;
                for(uint32_t y=first;y<first+count;++y)for(int32_t x=g_doc.dirty_x0;x<=g_doc.dirty_x1;++x)
                    g_doc.scratch_pixels[(uint64_t)y*g_doc.scratch_stride+x]=g_doc.preview_pixels[(uint64_t)y*g_doc.preview_stride+x];
                g_doc.effect_cursor+=count;row_budget-=count;
                if(g_doc.effect_cursor==render_end-(uint32_t)g_doc.dirty_y0){g_doc.effect_phase=1;g_doc.effect_cursor=0;}
                continue;
            }
            if (layer->type == EDITOR_LAYER_BLUR)
            {
                uint32_t slice=row_budget>4?4:row_budget,before=slice;
                if(apply_blur_layer(layer,slice))g_doc.render_row=render_end;
                row_budget-=before-slice;
            }
            else
            {
                uint32_t rows = render_end - g_doc.render_row;
                if (rows > row_budget)
                    rows = row_budget;
                if(rows>4)rows=4;
                apply_effect_rows(layer, g_doc.render_row, g_doc.render_row + rows);
                g_doc.render_row += rows;
                row_budget -= rows;
            }
        }
        else
        {
            // Vector layers used to consume one budget unit for the entire
            // canvas. Clip the same rasterizer to a resumable row strip.
            uint32_t rows=render_end-g_doc.render_row;
            if(rows>row_budget)rows=row_budget;if(rows>4)rows=4;
            int32_t top=g_doc.dirty_y0,bottom=g_doc.dirty_y1;
            g_doc.dirty_y0=(int32_t)g_doc.render_row;g_doc.dirty_y1=(int32_t)(g_doc.render_row+rows-1);
            draw_vector_layer(layer);
            g_doc.dirty_y0=top;g_doc.dirty_y1=bottom;
            g_doc.render_row+=rows;row_budget-=rows;
        }

        if (g_doc.render_row == render_end)
        {
            g_doc.effect_phase=g_doc.effect_cursor=0;
            ++g_doc.render_layer;
            g_doc.render_row = (uint32_t)g_doc.dirty_y0;
        }
    }

    return g_doc.render_pending ? 1 : 0;
}

void document_render_now(void)
{
    while (document_render_step(256u))
    {
        if(project_io_active()&&SACX_API_HAS(g_api,app_checkpoint))(void)g_api->app_checkpoint();
    }
}

int document_export_flattened(uint32_t *out_image)
{
    uint32_t image = 0u;
    uint32_t output_w = 0u;
    uint32_t output_h = 0u;

    document_render_now();
    if(g_doc.render_error)return -1;
    if (!out_image || document_export_begin(&image, &output_w, &output_h) != 0)
        return -1;
    if (document_export_step(image, 0u, output_h) != 0)
    {
        g_api->img_destroy(image);
        return -1;
    }
    (void)g_api->img_touch(image);
    *out_image = image;
    return 0;
}

int document_export_begin(uint32_t *out_image, uint32_t *out_w, uint32_t *out_h)
{
    uint32_t transformed_w = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_h : g_doc.crop_w;
    uint32_t transformed_h = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_w : g_doc.crop_h;
    uint32_t output_w = g_doc.resize_w ? g_doc.resize_w : transformed_w;
    uint32_t output_h = g_doc.resize_h ? g_doc.resize_h : transformed_h;
    uint32_t image = 0u;

    if (g_doc.render_error || !out_image || !out_w || !out_h || !output_w || !output_h ||
        !SACX_API_HAS(g_api, img_create))
        return -1;
    if (g_api->img_create(output_w, output_h, 0u, &image) != 0)
        return -1;
    *out_image = image;
    *out_w = output_w;
    *out_h = output_h;
    return 0;
}

void document_output_size(uint32_t *width,uint32_t *height)
{
    uint32_t w=g_doc.rotation==90||g_doc.rotation==270?g_doc.crop_h:g_doc.crop_w;
    uint32_t h=g_doc.rotation==90||g_doc.rotation==270?g_doc.crop_w:g_doc.crop_h;
    *width=g_doc.resize_w?g_doc.resize_w:w;*height=g_doc.resize_h?g_doc.resize_h:h;
}
uint32_t document_sample_output(uint32_t x,uint32_t y,uint32_t width,uint32_t height)
{
    if(!width||!height||!g_doc.preview_pixels)return 0;
    uint32_t tw=g_doc.rotation==90||g_doc.rotation==270?g_doc.crop_h:g_doc.crop_w;
    uint32_t th=g_doc.rotation==90||g_doc.rotation==270?g_doc.crop_w:g_doc.crop_h;
    if(!tw||!th)return 0;
    if(g_doc.resample&&(width!=tw||height!=th))
    {
        int64_t tx=((2*(int64_t)x+1)*tw*32768/width)-32768,ty=((2*(int64_t)y+1)*th*32768/height)-32768;
        if(tx<0)tx=0;if(ty<0)ty=0;if(tx>((int64_t)tw-1)*65536)tx=((int64_t)tw-1)*65536;if(ty>((int64_t)th-1)*65536)ty=((int64_t)th-1)*65536;
        if(g_doc.flip_x)tx=((int64_t)tw-1)*65536-tx;if(g_doc.flip_y)ty=((int64_t)th-1)*65536-ty;
        int64_t fx=tx,fy=ty;
        if(g_doc.rotation==90){fx=ty;fy=((int64_t)g_doc.crop_h-1)*65536-tx;}
        else if(g_doc.rotation==180){fx=((int64_t)g_doc.crop_w-1)*65536-tx;fy=((int64_t)g_doc.crop_h-1)*65536-ty;}
        else if(g_doc.rotation==270){fx=((int64_t)g_doc.crop_w-1)*65536-ty;fy=tx;}
        uint32_t x0=(uint32_t)(fx/65536),y0=(uint32_t)(fy/65536),x1=x0+1<g_doc.crop_w?x0+1:x0,y1=y0+1<g_doc.crop_h?y0+1:y0;
        uint32_t wx=(uint32_t)(fx%65536),wy=(uint32_t)(fy%65536);uint64_t weights[4]={(uint64_t)(65536-wx)*(65536-wy),(uint64_t)wx*(65536-wy),(uint64_t)(65536-wx)*wy,(uint64_t)wx*wy};
        uint32_t xs[4]={x0,x1,x0,x1},ys[4]={y0,y0,y1,y1};uint64_t alpha=0,channels[3]={};
        for(uint32_t k=0;k<4;++k){uint32_t pixel=g_doc.preview_pixels[(uint64_t)(ys[k]+g_doc.crop_y)*g_doc.preview_stride+xs[k]+g_doc.crop_x];uint64_t a=(pixel>>24)*weights[k];alpha+=a;for(uint32_t c=0;c<3;++c)channels[c]+=((pixel>>(c*8))&255)*a;}
        if(!alpha)return 0;uint32_t result=(uint32_t)((alpha+2147483648ull)>>32)<<24;
        for(uint32_t c=0;c<3;++c)result|=(uint32_t)((channels[c]+alpha/2)/alpha)<<(c*8);return result;
    }
    uint32_t tx=(uint32_t)((uint64_t)x*tw/width),ty=(uint32_t)((uint64_t)y*th/height);
    if(tx>=tw)tx=tw-1;if(ty>=th)ty=th-1;
    if(g_doc.flip_x)tx=tw-1-tx;if(g_doc.flip_y)ty=th-1-ty;
    uint32_t sx=tx,sy=ty;
    if(g_doc.rotation==90){sx=ty;sy=g_doc.crop_h-1-tx;}
    else if(g_doc.rotation==180){sx=g_doc.crop_w-1-tx;sy=g_doc.crop_h-1-ty;}
    else if(g_doc.rotation==270){sx=g_doc.crop_w-1-ty;sy=tx;}
    sx+=(uint32_t)g_doc.crop_x;sy+=(uint32_t)g_doc.crop_y;
    if(sx>=g_doc.canvas_w||sy>=g_doc.canvas_h)return 0;
    return g_doc.preview_pixels[(uint64_t)sy*g_doc.preview_stride+sx];
}

int document_export_step(uint32_t image, uint32_t first_row, uint32_t row_count)
{
    uint32_t transformed_w = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_h : g_doc.crop_w;
    uint32_t transformed_h = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_w : g_doc.crop_h;
    uint32_t output_w = g_doc.resize_w ? g_doc.resize_w : transformed_w;
    uint32_t output_h = g_doc.resize_h ? g_doc.resize_h : transformed_h;
    uint32_t *pixels = 0;
    uint32_t stride = 0u;
    uint32_t end_row = first_row + row_count;

    if (!image || first_row >= output_h || !row_count ||
        g_api->img_pixels(image, &pixels, &stride) != 0)
        return -1;
    if (end_row < first_row || end_row > output_h)
        end_row = output_h;
    for (uint32_t y = first_row; y < end_row; ++y)
    {
        for (uint32_t x = 0u; x < output_w; ++x)
        {
            pixels[(uint64_t)y*stride+x]=document_sample_output(x,y,output_w,output_h);
        }
    }
    return 0;
}

int document_hit_test(int32_t x, int32_t y)
{
    for (int32_t i = (int32_t)g_doc.layer_count - 1; i >= 0; --i)
    {
        editor_layer *layer = &g_doc.layers[i];
        if(document_layer_locked(layer))continue;
        if(layer->clip){render_clip c={0,0,layer->clip_w,layer->clip_h,layer};if(g_api->img_pixels(layer->clip,&c.pixels,&c.stride)||!clip_coverage(c,x,y))continue;}
        int32_t rx = 0;
        int32_t ry = 0;
        uint32_t rw = 0u;
        uint32_t rh = 0u;
        if (!layer->visible)
            continue;
        if (layer->type==EDITOR_LAYER_GROUP)
            continue;
        if(layer->type==EDITOR_LAYER_ADJUSTMENT||layer->type==EDITOR_LAYER_BLUR||layer->type==EDITOR_LAYER_PIXELATE)
        {
            if(layer->bounds_valid&&x>=layer->visible_x0&&y>=layer->visible_y0&&x<=layer->visible_x1&&y<=layer->visible_y1)return i;
            continue;
        }
        if (layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER)
        {
            if(layer->bounds_valid){if(x>=layer->visible_x0-3&&x<=layer->visible_x1+3&&y>=layer->visible_y0-3&&y<=layer->visible_y1+3)return i;continue;}
            for (uint32_t p = 0u; p < layer->point_count; ++p)
            {
                editor_point *point = &g_doc.points[layer->point_start + p];
                if (x >= point->x+layer->point_dx - 8 && x <= point->x+layer->point_dx + 8 && y >= point->y+layer->point_dy - 8 && y <= point->y+layer->point_dy + 8)
                    return i;
            }
            continue;
        }
        ordered_rect(layer, &rx, &ry, &rw, &rh);
        if (x >= rx - 6 && y >= ry - 6 && x < rx + (int32_t)rw + 6 && y < ry + (int32_t)rh + 6)
            return i;
    }
    return -1;
}

const char *document_layer_name(uint32_t type)
{
    switch (type)
    {
    case EDITOR_LAYER_RASTER: return "Raster";
    case EDITOR_LAYER_TEXT: return "Text";
    case EDITOR_LAYER_ARROW: return "Arrow";
    case EDITOR_LAYER_RECT: return "Rectangle";
    case EDITOR_LAYER_ELLIPSE: return "Ellipse";
    case EDITOR_LAYER_PEN: return "Pen";
    case EDITOR_LAYER_HIGHLIGHTER: return "Highlighter";
    case EDITOR_LAYER_BLUR: return "Blur";
    case EDITOR_LAYER_PIXELATE: return "Pixelate";
    case EDITOR_LAYER_REDACT: return "Redact";
    case EDITOR_LAYER_ADJUSTMENT: return "Adjustment";
    case EDITOR_LAYER_GROUP: return "Group";
    default: return "Layer";
    }
}
