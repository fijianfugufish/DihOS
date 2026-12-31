#include "editor.h"

typedef struct ui_button
{
    uint32_t button;
    uint32_t root;
    uint32_t label;
    char text[64];
    char display_text[64]; // gfx_text_set retains this pointer until the next update.
} ui_button;

enum action_id
{
    ACTION_OPEN = 1,
    ACTION_SAVE,
    ACTION_SAVE_AS,
    ACTION_EXPORT,
    ACTION_COPY,
    ACTION_UNDO,
    ACTION_REDO,
    ACTION_ZOOM_OUT,
    ACTION_ZOOM_IN,
    ACTION_FIT,
    ACTION_ROTATE,
    ACTION_FLIP_X,
    ACTION_FLIP_Y,
    ACTION_RESIZE,
    ACTION_LAYER_UP,
    ACTION_LAYER_DOWN,
    ACTION_LAYER_VISIBLE,
    ACTION_LAYER_LOCK,
    ACTION_LAYER_DELETE,
    ACTION_OPACITY_DOWN,
    ACTION_OPACITY_UP,
    ACTION_STROKE_DOWN,
    ACTION_STROKE_UP,
    ACTION_BRIGHTNESS_DOWN,
    ACTION_BRIGHTNESS_UP,
    ACTION_CONTRAST_DOWN,
    ACTION_CONTRAST_UP,
    ACTION_SATURATION_DOWN,
    ACTION_SATURATION_UP,
    ACTION_GRAYSCALE,
    ACTION_COLOR_RED,
    ACTION_COLOR_YELLOW,
    ACTION_COLOR_WHITE,
    ACTION_COLOR_BLACK,
    ACTION_COLOR_CYAN,
    ACTION_MODAL_PRIMARY,
    ACTION_MODAL_SECONDARY,
    ACTION_MODAL_CANCEL,
    ACTION_TOOL_BASE = 100,
    ACTION_LAYER_ROW_BASE = 200,
};

enum dialog_purpose
{
    DIALOG_NONE = 0,
    DIALOG_OPEN,
    DIALOG_SAVE_PROJECT,
    DIALOG_EXPORT,
};

enum modal_mode
{
    MODAL_INFO=99,
    MODAL_EXPORT_SETTINGS=100,
    MODAL_RECOVER=101,
    MODAL_EFFECT=102,
    MODAL_TEXT=103,
    MODAL_NONE = 0,
    MODAL_CLOSE,
    MODAL_OVERWRITE_PROJECT,
    MODAL_OVERWRITE_EXPORT,
    MODAL_RESIZE,
};

enum resize_handle
{
    RESIZE_HANDLE_NONE = -1,
    RESIZE_HANDLE_TOP_LEFT = 0,
    RESIZE_HANDLE_TOP_RIGHT,
    RESIZE_HANDLE_BOTTOM_LEFT,
    RESIZE_HANDLE_BOTTOM_RIGHT,
    RESIZE_HANDLE_ARROW_START,
    RESIZE_HANDLE_ARROW_END,
};

static uint32_t g_window = 0u;
static int ui_fail(const char *stage);
static uint32_t g_root = 0u;
static uint32_t g_canvas = 0u;
static uint32_t g_image_obj = 0u;
static uint32_t g_view_image = 0u;
static uint32_t *g_view_pixels = 0;
static uint32_t g_view_stride = 0u;
static uint32_t g_view_alloc_w = 0u;
static uint32_t g_view_alloc_h = 0u;
static uint32_t g_view_base_image=0,*g_view_base_pixels=0,g_view_base_stride=0;
struct view_cache_key {editor_document *document;uint32_t version,width,height,scaled_w,scaled_h;int32_t x,y;bool edit,grid;};
static view_cache_key g_view_base_key={};
static bool g_view_base_valid=false;
static bool g_shape_preview=false;
static bool g_view_had_overlay=true;
static uint64_t g_view_resampled_pixels=0;
static uint32_t g_checker_image = 0u;
static uint32_t g_checker_obj = 0u;
static uint32_t g_selection = 0u;
static uint32_t g_selection_handles[4];
static uint32_t g_crop_dim[4];
static uint32_t g_status_text = 0u;
static uint32_t g_progress_track=0,g_progress_fill=0,g_progress_percent=~0u,g_progress_width=0,g_progress_height=0;
static bool g_loading_progress=false,g_progress_visible=false;
static char g_progress_stage[64];
static uint32_t g_zoom_text_obj = 0u;
static uint32_t g_layer_title = 0u;
static uint32_t g_property_text = 0u;
static uint32_t g_textbox = 0u;
static uint32_t g_textbox_root = 0u;

static ui_button g_top[15];
static ui_button g_tools[EDITOR_TOOL_COUNT];
static ui_button g_layer_rows[8];
static ui_button g_properties[17];
static ui_button g_colors[5];
static ui_button g_modal_buttons[3];

static uint32_t g_modal_panel = 0u;
static uint32_t g_modal_title = 0u;
static uint32_t g_modal_body = 0u;
static char g_modal_title_buf[64];
static char g_modal_body_buf[512];
static char g_modal_body_layout[1024],g_status_layout[192];
static uint32_t g_status_width=600;

static char g_status[192];
static char g_zoom_text[32];
static char g_property_buf[192];
static char g_title[192];
static char g_last_frame_title[192];
static uint32_t g_last_frame_title_width=0;
static char g_pending_raw[EDITOR_PATH_CAP];
static char g_pending_friendly[EDITOR_PATH_CAP];
static char g_pending_name[128];

static uint32_t g_pending_action = 0u;
static uint32_t g_dialog_purpose = DIALOG_NONE;
static uint32_t g_modal_mode = MODAL_NONE;
static uint32_t g_tool = EDITOR_TOOL_SELECT;
static uint32_t g_zoom_pct = 100u;
static uint32_t g_scaled_w = 1u;
static uint32_t g_scaled_h = 1u;
static uint32_t g_view_w = 1u;
static uint32_t g_view_h = 1u;
static int32_t g_view_screen_x = 0;
static int32_t g_view_screen_y = 0;
static int32_t g_image_x = 0;
static int32_t g_image_y = 0;
static uint8_t g_fit_mode = 1u;
static uint8_t g_dragging = 0u;
static uint8_t g_resizing = 0u;
static uint8_t g_drag_changed = 0u;
static uint8_t g_creating_layer = 0u;
static uint32_t g_tool_widths[EDITOR_TOOL_COUNT]={};
static uint16_t g_tool_alphas[EDITOR_TOOL_COUNT]={};
static void cancel_tool_drag(void);
static int32_t g_resize_handle = RESIZE_HANDLE_NONE;
static editor_layer g_drag_original_layer;
static editor_edit_scope g_drag_scope={};
static uint8_t g_panning = 0u;
static uint8_t g_pending_close_after_save = 0u;
static uint8_t g_export_busy = 0u;
static uint32_t g_export_progress = 0u;
static uint32_t g_busy_saved_cursor = SACX_MOUSE_CURSOR_ARROW;
static int32_t g_drag_start_doc_x = 0;
static int32_t g_drag_start_doc_y = 0;
static int32_t g_last_doc_x = 0;
static int32_t g_last_doc_y = 0;
static int32_t g_last_mouse_x = 0;
static int32_t g_last_mouse_y = 0;
static uint8_t g_previous_buttons = 0u;
static int32_t g_clone_x=0,g_clone_y=0,g_clone_dx=0,g_clone_dy=0;
static bool g_clone_set=false,g_new_canvas=false,g_canvas_resize=false,g_output_resize=false;
static editor_point g_lasso[1024];
static uint32_t g_lasso_count=0;
static int32_t g_polygon_hover_x=0,g_polygon_hover_y=0;
static uint32_t g_tool_icon_objects[EDITOR_TOOL_COUNT];
static bool g_pixel_grid=false;
static int32_t g_snap_x=-1,g_snap_y=-1;
static uint32_t g_crop_ratio=0;
static uint32_t g_export_format=SACX_IMG_FORMAT_PNG,g_export_quality=90,g_export_background=0xFFFFFFFF;
static uint32_t g_layer_row_base = 0u;
static uint32_t g_view_preview_version = 0u;
static uint32_t g_layout_w = 0u;
static uint32_t g_layout_h = 0u;
static uint32_t g_layout_modal = 0xffffffffu;
static uint32_t g_layout_layer_count = 0xffffffffu;
static int32_t g_layout_selected_type = -2;

static sacx_color rgb(uint8_t r, uint8_t g, uint8_t b)
{
    sacx_color color = {r, g, b};
    return color;
}

static int text_equal(const char *a, const char *b)
{
    if (!a)
        a = "";
    if (!b)
        b = "";
    while (*a && *b)
    {
        if (*a++ != *b++)
            return 0;
    }
    return *a == *b;
}

static int parse_dimensions(const char *text, uint32_t *out_w, uint32_t *out_h)
{
    uint64_t w = 0u;
    uint64_t h = 0u;
    if (!text || !out_w || !out_h)
        return -1;
    while (*text == ' ' || *text == '\t')
        ++text;
    if (*text < '0' || *text > '9')
        return -1;
    while (*text >= '0' && *text <= '9')
    {
        w = w * 10u + (uint32_t)(*text++ - '0');
        if (w > 8192u)
            return -1;
    }
    while (*text == ' ' || *text == '\t')
        ++text;
    if (*text=='x'||*text=='X')++text;
    else if((uint8_t)text[0]==0xC3u&&(uint8_t)text[1]==0x97u)text+=2;
    else return -1;
    while (*text == ' ' || *text == '\t')
        ++text;
    if (*text < '0' || *text > '9')
        return -1;
    while (*text >= '0' && *text <= '9')
    {
        h = h * 10u + (uint32_t)(*text++ - '0');
        if (h > 8192u)
            return -1;
    }
    while (*text == ' ' || *text == '\t')
        ++text;
    if (*text || !w || !h || w * h * 4ull > 256ull * 1024ull * 1024ull)
        return -1;
    *out_w = (uint32_t)w;
    *out_h = (uint32_t)h;
    return 0;
}

static uint32_t line_height(void)
{
    uint32_t base=g_api&&g_api->text_line_height?g_api->text_line_height(1u,0):16;
    uint32_t scale=base>22?(0x80000000u|(22u*1024u/base)):1u;
    return g_api&&g_api->text_line_height?g_api->text_line_height(scale,0):16;
}
static uint32_t ui_text_scale(uint32_t height=22)
{
    uint32_t base=g_api&&g_api->text_line_height?g_api->text_line_height(1u,0):16;
    return base>height?(0x80000000u|(height*1024u/base)):1u;
}
static uint32_t ui_text_width(const char *text,uint32_t scale)
{
    if(SACX_API_HAS(g_api,text_measure_line_px))return g_api->text_measure_line_px(text,scale,0);
    uint32_t n=0;while(text[n])++n;return n*8;
}
static void ui_fit_text(char *out,uint32_t cap,const char *text,uint32_t width,uint32_t scale)
{
    editor_copy_text(out,cap,text);
    if(ui_text_width(out,scale)<=width)return;
    uint32_t n=0;while(out[n])++n;
    while(n)
    {
        --n;while(n&&((uint8_t)out[n]&0xC0)==0x80)--n;
        out[n]=0;char candidate[256];editor_copy_text(candidate,sizeof(candidate),out);editor_append_text(candidate,sizeof(candidate),"...");
        if(ui_text_width(candidate,scale)<=width){editor_copy_text(out,cap,candidate);return;}
    }
}
static void ui_wrap_text(char *out,uint32_t cap,const char *text,uint32_t width)
{
    out[0]=0;char line[256]={};uint32_t used=0;
    for(const char *p=text;*p&&used+2<cap;)
    {
        if(*p=='\n'){out[used++]='\n';out[used]=0;line[0]=0;++p;continue;}
        char word[128]={};uint32_t n=0;while(*p&&*p!=' '&&*p!='\n'&&n+1<sizeof(word))word[n++]=*p++;
        char trial[384];editor_copy_text(trial,sizeof(trial),line);if(line[0])editor_append_text(trial,sizeof(trial)," ");editor_append_text(trial,sizeof(trial),word);
        if(line[0]&&ui_text_width(trial,ui_text_scale())>width){out[used++]='\n';line[0]=0;}
        else if(line[0]&&used+1<cap){out[used++]=' ';editor_append_text(line,sizeof(line)," ");}
        for(uint32_t i=0;i<n&&used+1<cap;)
        {
            uint32_t bytes=1;uint8_t lead=(uint8_t)word[i];if(lead>=0xF0)bytes=4;else if(lead>=0xE0)bytes=3;else if(lead>=0xC0)bytes=2;if(i+bytes>n)bytes=1;
            char glyph[5]={};for(uint32_t j=0;j<bytes;++j)glyph[j]=word[i+j];
            editor_copy_text(trial,sizeof(trial),line);editor_append_text(trial,sizeof(trial),glyph);
            if(line[0]&&ui_text_width(trial,ui_text_scale())>width){out[used++]='\n';line[0]=0;}
            for(uint32_t j=0;j<bytes&&used+1<cap;++j)out[used++]=word[i++];out[used]=0;editor_append_text(line,sizeof(line),glyph);
        }
        while(*p==' ')++p;
    }
}

static int32_t text_center_y(uint32_t h)
{
    uint32_t text_h = line_height();
    return h > text_h ? (int32_t)((h - text_h) / 2u) : 0;
}

static void set_status(const char *text)
{
    if(text_equal(g_status,text))return;
    editor_copy_text(g_status, sizeof(g_status), text);
    if (g_status_text)
    {ui_fit_text(g_status_layout,sizeof(g_status_layout),g_status,g_status_width,ui_text_scale());(void)g_api->gfx_text_set(g_status_text,g_status_layout);}
}

static void progress_hide(void)
{
    if(g_progress_visible){g_api->gfx_obj_set_visible(g_progress_track,0);g_api->gfx_obj_set_visible(g_progress_fill,0);}
    g_progress_visible=false;g_progress_percent=~0u;g_progress_stage[0]=0;
}
static void progress_show(const char *stage,uint32_t percent)
{
    if(!g_progress_track||!g_progress_fill)return;
    if(percent>100)percent=100;
    uint32_t w=g_layout_w?g_layout_w:1120,h=g_layout_h?g_layout_h:720;
    if(g_progress_visible&&g_progress_percent==percent&&g_progress_width==w&&g_progress_height==h&&text_equal(stage,g_progress_stage))return;
    uint32_t width=w>200?180:w>20?w-20:1;
    g_api->gfx_obj_set_rect(g_progress_track,10,(int32_t)h-6,width,3);
    g_api->gfx_obj_set_rect(g_progress_fill,10,(int32_t)h-6,width*percent/100,3);
    g_api->gfx_obj_set_visible(g_progress_track,1);g_api->gfx_obj_set_visible(g_progress_fill,percent!=0);
    g_progress_visible=true;g_progress_percent=percent;g_progress_width=w;g_progress_height=h;
    editor_copy_text(g_progress_stage,sizeof(g_progress_stage),stage);
    char caption[112]={};editor_append_text(caption,sizeof(caption),stage);editor_append_text(caption,sizeof(caption)," ");
    editor_append_uint(caption,sizeof(caption),percent);editor_append_text(caption,sizeof(caption),"%");set_status(caption);
}
static void loading_progress(const char *stage,uint32_t percent)
{if(g_loading_progress)progress_show(stage,percent);}

static void update_title(void)
{
    const char *path = g_doc.project_friendly[0] ? g_doc.project_friendly : g_doc.source_friendly;
    editor_copy_text(g_title, sizeof(g_title), "Dihcasso");
    if (path && path[0])
    {
        char directory[EDITOR_PATH_CAP],filename[EDITOR_PATH_CAP];editor_split_path(path,directory,sizeof(directory),filename,sizeof(filename));
        editor_append_text(g_title, sizeof(g_title), " - ");
        editor_append_text(g_title, sizeof(g_title), filename);
    }
    if (g_doc.dirty)
        editor_append_text(g_title, sizeof(g_title), " *");
    uint32_t width=g_layout_w?g_layout_w:1120;
    if(width==g_last_frame_title_width&&text_equal(g_title,g_last_frame_title))return;
    editor_copy_text(g_last_frame_title,sizeof(g_last_frame_title),g_title);g_last_frame_title_width=width;
    char fitted[192];
    ui_fit_text(fitted,sizeof(fitted),g_title,width>160?width-160:0,2);
    (void)g_api->window_set_title(g_window, fitted);
}

static uint32_t clamp_zoom(uint32_t zoom)
{
    if (zoom < 1u)
        return 1u;
    if (zoom > 3200u)
        return 3200u;
    return zoom;
}

static uint32_t display_width(void){uint32_t w=g_doc.canvas_w,h=g_doc.canvas_h;if(!g_doc.edit_mode)document_output_size(&w,&h);return w;}
static uint32_t display_height(void){uint32_t w=g_doc.canvas_w,h=g_doc.canvas_h;if(!g_doc.edit_mode)document_output_size(&w,&h);return h;}

static uint32_t fit_zoom(void)
{
    uint32_t by_w = 100u;
    uint32_t by_h = 100u;
    uint32_t fit = 100u;
    if (!g_doc.canvas_w || !g_doc.canvas_h)
        return 100u;
    by_w = g_view_w * 100u / display_width();
    by_h = g_view_h * 100u / display_height();
    fit = by_w < by_h ? by_w : by_h;
    if (!fit)
        fit = 1u;
    return clamp_zoom(fit);
}

static void clamp_pan(void)
{
    if (g_scaled_w <= g_view_w)
        g_image_x = (int32_t)((g_view_w - g_scaled_w) / 2u);
    else
    {
        int32_t minimum = (int32_t)g_view_w - (int32_t)g_scaled_w;
        if (g_image_x > 0)
            g_image_x = 0;
        if (g_image_x < minimum)
            g_image_x = minimum;
    }
    if (g_scaled_h <= g_view_h)
        g_image_y = (int32_t)((g_view_h - g_scaled_h) / 2u);
    else
    {
        int32_t minimum = (int32_t)g_view_h - (int32_t)g_scaled_h;
        if (g_image_y > 0)
            g_image_y = 0;
        if (g_image_y < minimum)
            g_image_y = minimum;
    }
}

static uint32_t sample_preview_nearest(uint32_t sx, uint32_t sy)
{
    if (!g_doc.preview_pixels || !g_doc.canvas_w || !g_doc.canvas_h)
        return 0u;
    if (sx >= g_doc.canvas_w)
        sx = g_doc.canvas_w - 1u;
    if (sy >= g_doc.canvas_h)
        sy = g_doc.canvas_h - 1u;
    return g_doc.preview_pixels[(uint64_t)sy * g_doc.preview_stride + sx];
}

static int ensure_view_image(void)
{
    if (!g_api || !g_view_w || !g_view_h)
        return -1;

    if (g_view_image && g_view_alloc_w == g_view_w && g_view_alloc_h == g_view_h && g_view_pixels)
        return 0;

    if (g_image_obj)
    {
        (void)g_api->gfx_obj_destroy(g_image_obj);
        g_image_obj = 0u;
    }
    if (g_view_image)
    {
        (void)g_api->img_destroy(g_view_image);
        g_view_image = 0u;
    }
    if(g_view_base_image)g_api->img_destroy(g_view_base_image);
    g_view_base_image=0;g_view_base_pixels=0;g_view_base_stride=0;g_view_base_valid=false;
    g_view_pixels = 0;
    g_view_stride = 0u;
    g_view_alloc_w = 0u;
    g_view_alloc_h = 0u;

    if (g_api->img_create(g_view_w, g_view_h, 0xFF1F2226u, &g_view_image) != 0 ||
        g_api->img_pixels(g_view_image, &g_view_pixels, &g_view_stride) != 0 ||
        g_api->gfx_obj_add_image_from_img(g_view_image, 0, 0, &g_image_obj) != 0)
        return -1;

    g_view_alloc_w = g_view_w;
    g_view_alloc_h = g_view_h;
    // Optional bounded cache: failure keeps the original rendering path usable.
    if(!g_api->img_create(g_view_w,g_view_h,0,&g_view_base_image)&&
       g_api->img_pixels(g_view_base_image,&g_view_base_pixels,&g_view_base_stride))
    {g_api->img_destroy(g_view_base_image);g_view_base_image=0;g_view_base_pixels=0;}
    (void)g_api->gfx_obj_set_parent(g_image_obj, g_canvas);
    (void)g_api->gfx_obj_set_clip_to_parent(g_image_obj, 1u);
    (void)g_api->gfx_obj_set_z(g_image_obj, 1);
    (void)g_api->gfx_image_set_sample_mode(g_image_obj, SACX_GFX_IMAGE_SAMPLE_NEAREST);
    return 0;
}

struct view_damage_box {int32_t x0,y0,x1,y1;bool valid;};
static view_damage_box g_view_overlay_box={};
static uint64_t g_view_copied_pixels=0;
static void view_damage_add(view_damage_box &box,int32_t x0,int32_t y0,int32_t x1,int32_t y1)
{
    if(x0<0)x0=0;if(y0<0)y0=0;if(x1>(int32_t)g_view_w)x1=g_view_w;if(y1>(int32_t)g_view_h)y1=g_view_h;
    if(x0>=x1||y0>=y1)return;
    if(!box.valid){box={x0,y0,x1,y1,true};return;}
    if(x0<box.x0)box.x0=x0;if(y0<box.y0)box.y0=y0;if(x1>box.x1)box.x1=x1;if(y1>box.y1)box.y1=y1;
}
static void view_overlay_line(int32_t x0,int32_t y0,int32_t x1,int32_t y1,uint32_t color)
{
    view_damage_add(g_view_overlay_box,x0<x1?x0:x1,y0<y1?y0:y1,(x0>x1?x0:x1)+1,(y0>y1?y0:y1)+1);
    int32_t dx=x1>x0?x1-x0:x0-x1,dy=y1>y0?y1-y0:y0-y1,sx=x0<x1?1:-1,sy=y0<y1?1:-1,err=dx-dy;
    for(;;)
    {
        if(x0>=0&&y0>=0&&x0<(int32_t)g_view_w&&y0<(int32_t)g_view_h)g_view_pixels[(uint64_t)y0*g_view_stride+x0]=color;
        if(x0==x1&&y0==y1)break;int32_t twice=err*2;if(twice> -dy){err-=dy;x0+=sx;}if(twice<dx){err+=dx;y0+=sy;}
    }
}
static void document_guide_line(int32_t ax,int32_t ay,int32_t bx,int32_t by,uint32_t color=0xFF32D6FF)
{
    view_overlay_line(g_image_x+(int32_t)((int64_t)ax*g_scaled_w/g_doc.canvas_w),g_image_y+(int32_t)((int64_t)ay*g_scaled_h/g_doc.canvas_h),
                      g_image_x+(int32_t)((int64_t)bx*g_scaled_w/g_doc.canvas_w),g_image_y+(int32_t)((int64_t)by*g_scaled_h/g_doc.canvas_h),color);
}
static void copy_view_row(uint32_t *dst,const uint32_t *src,uint32_t count)
{g_view_copied_pixels+=count;for(uint32_t i=0;i<count;++i)dst[i]=src[i];}

static void redraw_view_image(void)
{
    if(g_doc.preview_incomplete)return; // Keep the last complete display during cooperative rendering.
    const uint32_t bg_a = 0xFF252B30u;
    const uint32_t bg_b = 0xFF394047u;

    if (ensure_view_image() != 0 || !g_view_pixels || !g_view_stride)
        return;

    uint32_t *selection=0,selection_stride=0;
    if(g_doc.edit_mode&&g_doc.selection)g_api->img_pixels(g_doc.selection,&selection,&selection_stride);
    view_cache_key key={g_active_document,g_doc.preview_version,g_view_w,g_view_h,g_scaled_w,g_scaled_h,g_image_x,g_image_y,g_doc.edit_mode!=0,g_pixel_grid};
    bool same_content=g_view_base_valid&&g_view_base_key.document==key.document&&g_view_base_key.version==key.version&&
        g_view_base_key.width==key.width&&g_view_base_key.height==key.height&&g_view_base_key.scaled_w==key.scaled_w&&g_view_base_key.scaled_h==key.scaled_h&&g_view_base_key.edit==key.edit&&g_view_base_key.grid==key.grid;
    bool patched=g_view_base_valid&&key.edit&&g_view_base_key.document==key.document&&g_view_base_key.version==g_doc.preview_base_version&&g_view_base_key.version!=key.version&&
        g_view_base_key.width==key.width&&g_view_base_key.height==key.height&&g_view_base_key.scaled_w==key.scaled_w&&g_view_base_key.scaled_h==key.scaled_h&&g_view_base_key.edit==key.edit&&g_view_base_key.grid==key.grid&&g_view_base_key.x==key.x&&g_view_base_key.y==key.y;
    bool cached=same_content&&g_view_base_key.x==key.x&&g_view_base_key.y==key.y;
    view_damage_box old_overlay=g_view_overlay_box,patch={};
    // Erase only pixels occupied by the previous overlay. The rest of the
    // viewport is already the cached base, including during shape drags.
    if(cached||patched)
    {
        if(g_view_had_overlay&&!old_overlay.valid)old_overlay={0,0,(int32_t)g_view_w,(int32_t)g_view_h,true};
        if(old_overlay.valid)for(int32_t y=old_overlay.y0;y<old_overlay.y1;++y)
            copy_view_row(g_view_pixels+(uint64_t)y*g_view_stride+old_overlay.x0,g_view_base_pixels+(uint64_t)y*g_view_base_stride+old_overlay.x0,old_overlay.x1-old_overlay.x0);
    }
    g_view_overlay_box={};
    int32_t dx=key.x-g_view_base_key.x,dy=key.y-g_view_base_key.y;
    bool translated=same_content&&!cached&&dx>-(int32_t)g_view_w&&dx<(int32_t)g_view_w&&dy>-(int32_t)g_view_h&&dy<(int32_t)g_view_h;
    int32_t overlap_x0=dx>0?dx:0,overlap_y0=dy>0?dy:0;
    int32_t overlap_x1=dx<0?(int32_t)g_view_w+dx:(int32_t)g_view_w,overlap_y1=dy<0?(int32_t)g_view_h+dy:(int32_t)g_view_h;
    if(!cached)
    {
    if(!patched)for (uint32_t y = 0u; y < g_view_h; ++y)
    {
        uint32_t *dst = g_view_pixels + (uint64_t)y * g_view_stride;
        for (uint32_t x = 0u; x < g_view_w; ++x)
            dst[x] = 0xFF24272Du;
    }
    if(translated)for(int32_t y=overlap_y0;y<overlap_y1;++y)
        copy_view_row(g_view_pixels+(uint64_t)y*g_view_stride+overlap_x0,g_view_base_pixels+(uint64_t)(y-dy)*g_view_base_stride+overlap_x0-dx,overlap_x1-overlap_x0);

    if (g_doc.preview_pixels && g_doc.canvas_w && g_doc.canvas_h && g_scaled_w && g_scaled_h)
    {
        int32_t dst_x0 = g_image_x;
        int32_t dst_y0 = g_image_y;
        int32_t dst_x1 = g_image_x + (int32_t)g_scaled_w;
        int32_t dst_y1 = g_image_y + (int32_t)g_scaled_h;
        if(patched)
        {
            dst_x0=g_image_x+(int32_t)((int64_t)g_doc.preview_x0*g_scaled_w/g_doc.canvas_w)-2;
            dst_y0=g_image_y+(int32_t)((int64_t)g_doc.preview_y0*g_scaled_h/g_doc.canvas_h)-2;
            dst_x1=g_image_x+(int32_t)(((int64_t)(g_doc.preview_x1+1)*g_scaled_w+g_doc.canvas_w-1)/g_doc.canvas_w)+2;
            dst_y1=g_image_y+(int32_t)(((int64_t)(g_doc.preview_y1+1)*g_scaled_h+g_doc.canvas_h-1)/g_doc.canvas_h)+2;
            if(dst_x0<g_image_x)dst_x0=g_image_x;if(dst_y0<g_image_y)dst_y0=g_image_y;
            if(dst_x1>g_image_x+(int32_t)g_scaled_w)dst_x1=g_image_x+g_scaled_w;if(dst_y1>g_image_y+(int32_t)g_scaled_h)dst_y1=g_image_y+g_scaled_h;
        }
        if (dst_x0 < 0)
            dst_x0 = 0;
        if (dst_y0 < 0)
            dst_y0 = 0;
        if (dst_x1 > (int32_t)g_view_w)
            dst_x1 = (int32_t)g_view_w;
        if (dst_y1 > (int32_t)g_view_h)
            dst_y1 = (int32_t)g_view_h;
        view_damage_add(patch,dst_x0,dst_y0,dst_x1,dst_y1);

        for (int32_t y = dst_y0; y < dst_y1; ++y)
        {
            uint32_t sy = (uint32_t)(((int64_t)(y - g_image_y) * display_height()) / g_scaled_h);
            uint32_t *dst = g_view_pixels + (uint64_t)(uint32_t)y * g_view_stride;
            for (int32_t x = dst_x0; x < dst_x1; ++x)
            {
                if(translated&&x>=overlap_x0&&x<overlap_x1&&y>=overlap_y0&&y<overlap_y1)continue;
                uint32_t sx = (uint32_t)(((int64_t)(x - g_image_x) * display_width()) / g_scaled_w);
                uint32_t bg=(((sx/16u)+(sy/16u))&1u)?bg_b:bg_a;
                uint32_t sample=g_doc.edit_mode?sample_preview_nearest(sx,sy):document_sample_output((uint32_t)(x-g_image_x),(uint32_t)(y-g_image_y),g_scaled_w,g_scaled_h);
                ++g_view_resampled_pixels;
                uint32_t color=editor_blend(bg,sample,255,0);
                if(g_doc.edit_mode&&g_pixel_grid&&g_zoom_pct>=800&&((x>g_image_x&&sx!=(uint32_t)((int64_t)(x-1-g_image_x)*g_doc.canvas_w/g_scaled_w))||(y>g_image_y&&sy!=(uint32_t)((int64_t)(y-1-g_image_y)*g_doc.canvas_h/g_scaled_h))))color=editor_blend(color,0xFF768392,100,0);
                dst[(uint32_t)x]=color;
            }
        }
    }
    if(g_view_base_pixels)
    {
        if(patched)
        {if(patch.valid)for(int32_t y=patch.y0;y<patch.y1;++y)copy_view_row(g_view_base_pixels+(uint64_t)y*g_view_base_stride+patch.x0,g_view_pixels+(uint64_t)y*g_view_stride+patch.x0,patch.x1-patch.x0);}
        else for(uint32_t y=0;y<g_view_h;++y)copy_view_row(g_view_base_pixels+(uint64_t)y*g_view_base_stride,g_view_pixels+(uint64_t)y*g_view_stride,g_view_w);
        g_view_base_key=key;g_view_base_valid=true;
    }
    }

    // Project the mask first, then trace every selected/unselected transition
    // at display resolution. Testing adjacent document pixels misses boundaries
    // when a zoomed-out view skips those pixels, and makes zoomed-in edges thick.
    if(selection&&g_scaled_w&&g_scaled_h)
    {
        auto selected=[&](int32_t x,int32_t y){
            int64_t px=(int64_t)x-g_image_x,py=(int64_t)y-g_image_y;
            if(px<0||py<0||px>=g_scaled_w||py>=g_scaled_h)return false;
            uint32_t sx=(uint32_t)(px*g_doc.canvas_w/g_scaled_w),sy=(uint32_t)(py*g_doc.canvas_h/g_scaled_h);
            return (selection[(uint64_t)sy*selection_stride+sx]&255)>=128;
        };
        int32_t x0=g_image_x<0?0:g_image_x,y0=g_image_y<0?0:g_image_y;
        int32_t x1=g_image_x+(int32_t)g_scaled_w,y1=g_image_y+(int32_t)g_scaled_h;
        if(x1>(int32_t)g_view_w)x1=g_view_w;if(y1>(int32_t)g_view_h)y1=g_view_h;
        view_damage_add(g_view_overlay_box,x0,y0,x1,y1);
        for(int32_t y=y0;y<y1;++y)for(int32_t x=x0;x<x1;++x)
            if(selected(x,y)&&(!selected(x-1,y)||!selected(x+1,y)||!selected(x,y-1)||!selected(x,y+1)))
                g_view_pixels[(uint64_t)y*g_view_stride+x]=((x+y)/5)&1?0xFF101820:0xFFE7F5FF;
    }

    if(g_doc.edit_mode&&g_doc.canvas_w&&g_doc.canvas_h)
    {
        if(g_snap_x>=0){int32_t x=g_image_x+(int32_t)((int64_t)g_snap_x*g_scaled_w/g_doc.canvas_w);if(x>=0&&x<(int32_t)g_view_w)view_overlay_line(x,0,x,(int32_t)g_view_h-1,0xFF32D6FF);}
        if(g_snap_y>=0){int32_t y=g_image_y+(int32_t)((int64_t)g_snap_y*g_scaled_h/g_doc.canvas_h);if(y>=0&&y<(int32_t)g_view_h)view_overlay_line(0,y,(int32_t)g_view_w-1,y,0xFF32D6FF);}
        if((g_tool==EDITOR_TOOL_LASSO||g_tool==EDITOR_TOOL_POLYGON)&&g_lasso_count>1)
        {
            for(uint32_t i=1;i<g_lasso_count;++i)
            {editor_point a=g_lasso[i-1],b=g_lasso[i];view_overlay_line(g_image_x+(int32_t)((int64_t)a.x*g_scaled_w/g_doc.canvas_w),g_image_y+(int32_t)((int64_t)a.y*g_scaled_h/g_doc.canvas_h),g_image_x+(int32_t)((int64_t)b.x*g_scaled_w/g_doc.canvas_w),g_image_y+(int32_t)((int64_t)b.y*g_scaled_h/g_doc.canvas_h),0xFF32D6FF);}
        }
        if(g_tool==EDITOR_TOOL_POLYGON&&g_lasso_count)
        {
            editor_point last=g_lasso[g_lasso_count-1],first=g_lasso[0];
            document_guide_line(last.x,last.y,g_polygon_hover_x,g_polygon_hover_y);
            if(g_lasso_count>1)document_guide_line(g_polygon_hover_x,g_polygon_hover_y,first.x,first.y,0xFFA7EDFF);
        }
        if(g_tool==EDITOR_TOOL_LASSO&&g_dragging&&g_lasso_count>2)
            document_guide_line(g_last_doc_x,g_last_doc_y,g_lasso[0].x,g_lasso[0].y,0xFFA7EDFF);
        if(g_dragging&&(g_tool==EDITOR_TOOL_RECT_SELECT||g_tool==EDITOR_TOOL_ELLIPSE_SELECT||g_tool==EDITOR_TOOL_GRADIENT||g_tool==EDITOR_TOOL_BLUR||g_tool==EDITOR_TOOL_PIXELATE||g_tool==EDITOR_TOOL_REDACT))
        {
            int32_t ax=g_drag_start_doc_x,ay=g_drag_start_doc_y,bx=g_last_doc_x,by=g_last_doc_y;
            if(g_tool==EDITOR_TOOL_RECT_SELECT||g_tool==EDITOR_TOOL_BLUR||g_tool==EDITOR_TOOL_PIXELATE||g_tool==EDITOR_TOOL_REDACT)
            {document_guide_line(ax,ay,bx,ay);document_guide_line(bx,ay,bx,by);document_guide_line(bx,by,ax,by);document_guide_line(ax,by,ax,ay);}
            else if(g_tool==EDITOR_TOOL_GRADIENT)document_guide_line(ax,ay,bx,by);
            else
            {
                int32_t previous_x=bx,previous_y=(ay+by)/2;
                for(int32_t angle=1;angle<=360;++angle)
                {
                    int32_t x=(ax+bx)/2+(int32_t)((int64_t)(bx-ax)*editor_sine(angle+90)/131072);
                    int32_t y=(ay+by)/2+(int32_t)((int64_t)(by-ay)*editor_sine(angle)/131072);
                    document_guide_line(previous_x,previous_y,x,y);previous_x=x;previous_y=y;
                }
            }
        }
    }
    int publish_rc=0;
    if((cached||patched)&&SACX_API_HAS(g_api,img_publish_region))
    {
        view_damage_box damage=patch;
        if(old_overlay.valid)view_damage_add(damage,old_overlay.x0,old_overlay.y0,old_overlay.x1,old_overlay.y1);
        if(g_view_overlay_box.valid)view_damage_add(damage,g_view_overlay_box.x0,g_view_overlay_box.y0,g_view_overlay_box.x1,g_view_overlay_box.y1);
        if(damage.valid)publish_rc=g_api->img_publish_region(g_view_image,g_view_pixels,g_view_stride,damage.x0,damage.y0,damage.x1-damage.x0,damage.y1-damage.y0);
    }
    else publish_rc=g_api->img_touch(g_view_image);
    if(publish_rc!=0){g_view_base_valid=false;return;}
    g_view_had_overlay=g_view_overlay_box.valid;
    g_view_preview_version=g_doc.preview_version;
    (void)g_api->gfx_image_set_pos(g_image_obj, 0, 0);
}

static void sync_image_layout(void)
{
    if (!g_doc.canvas_w || !g_doc.canvas_h)
        return;
    if (g_fit_mode)
        g_zoom_pct = fit_zoom();
    g_scaled_w = (uint32_t)((uint64_t)display_width() * g_zoom_pct / 100u);
    g_scaled_h = (uint32_t)((uint64_t)display_height() * g_zoom_pct / 100u);
    if (!g_scaled_w)
        g_scaled_w = 1u;
    if (!g_scaled_h)
        g_scaled_h = 1u;
    if (g_fit_mode)
    {
        g_image_x = g_scaled_w < g_view_w ? (int32_t)((g_view_w - g_scaled_w) / 2u) : 0;
        g_image_y = g_scaled_h < g_view_h ? (int32_t)((g_view_h - g_scaled_h) / 2u) : 0;
    }
    clamp_pan();
    redraw_view_image();
    g_zoom_text[0] = 0;
    editor_append_uint(g_zoom_text, sizeof(g_zoom_text), g_zoom_pct);
    editor_append_text(g_zoom_text, sizeof(g_zoom_text), "%");
    if (g_zoom_text_obj)
        (void)g_api->gfx_text_set(g_zoom_text_obj, g_zoom_text);
}

static int create_button(ui_button *item, const char *text, uint32_t action)
{
    sacx_button_style style = sacx_button_style_default();
    if (!item)
        return -1;
    *item = (ui_button){0};
    editor_copy_text(item->text, sizeof(item->text), text);
    style.fill = rgb(42, 46, 54);
    style.hover_fill = rgb(55, 74, 88);
    style.pressed_fill = rgb(75, 103, 120);
    style.outline = rgb(67, 75, 86);
    style.outline_width = 1u;
    if (g_api->button_add_rect(0, 0, 40, 28, 4, &style,
                               [](uint32_t button, void *user)
                               {
                                   (void)button;
                                   g_pending_action = (uint32_t)(uintptr_t)user;
                               },
                               (void *)(uintptr_t)action, &item->button) != 0 ||
        g_api->button_root(item->button, &item->root) != 0 ||
        g_api->gfx_obj_add_text(item->text, 0, 0, 1, rgb(235, 242, 246), 255u, 1u,
                                0, 0, SACX_TEXT_ALIGN_CENTER, 1u, &item->label) != 0)
        return -1;
    (void)g_api->gfx_obj_set_parent(item->root, g_root);
    (void)g_api->gfx_obj_set_parent(item->label, item->root);
    (void)g_api->gfx_text_set_scale(item->label,ui_text_scale());
    return 0;
}

static void layout_button(ui_button *item, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (!item || !item->root)
        return;
    (void)g_api->gfx_obj_set_rect(item->root, x, y, w, h);
    uint32_t scale=ui_text_scale();
    if(ui_text_width(item->text,scale)>w-8)scale=ui_text_scale(20);
    ui_fit_text(item->display_text,sizeof(item->display_text),item->text,w>8?w-8:0,scale);g_api->gfx_text_set(item->label,item->display_text);g_api->gfx_text_set_scale(item->label,scale);
    (void)g_api->gfx_obj_set_clip_to_parent(item->label,1);
    uint32_t text_h=g_api->text_line_height(scale,0);
    (void)g_api->gfx_text_set_pos(item->label, (int32_t)(w / 2u), h>text_h?(h-text_h)/2:0);
}

static void set_button_text(ui_button *item, const char *text)
{
    if (!item)
        return;
    editor_copy_text(item->text, sizeof(item->text), text);
    (void)g_api->gfx_text_set(item->label, item->text);
}

static void show_button(ui_button *item, uint8_t visible)
{
    if (!item)
        return;
    (void)g_api->gfx_obj_set_visible(item->root, visible);
    (void)g_api->gfx_obj_set_visible(item->label, visible);
    (void)g_api->button_set_enabled(item->button, visible);
}

static void set_editor_controls_enabled(uint32_t enabled)
{
    for (uint32_t i = 0u; i < 15u; ++i)
        (void)g_api->button_set_enabled(g_top[i].button, enabled);
    for (uint32_t i = 0u; i < EDITOR_TOOL_COUNT; ++i)
        (void)g_api->button_set_enabled(g_tools[i].button, enabled);
    for (uint32_t i = 0u; i < 8u; ++i)
        (void)g_api->button_set_enabled(g_layer_rows[i].button, enabled);
    for (uint32_t i = 0u; i < 17u; ++i)
        (void)g_api->button_set_enabled(g_properties[i].button, enabled);
    for (uint32_t i = 0u; i < 5u; ++i)
        (void)g_api->button_set_enabled(g_colors[i].button, enabled);
    for (uint32_t i = 0u; i < 3u; ++i)
        (void)g_api->button_set_enabled(g_modal_buttons[i].button, enabled);
    (void)g_api->textbox_set_enabled(g_textbox, enabled);
}

#include "sacx_ui_metrics.h"
static sacx_theme g_theme = {};

static sacx_color theme_rgb(uint32_t color)
{
    return rgb((uint8_t)(color >> 16), (uint8_t)(color >> 8), (uint8_t)color);
}

static sacx_button_style theme_button(bool selected)
{
    sacx_button_style style = sacx_button_style_default();
    style.fill = theme_rgb(selected ? g_theme.selected : g_theme.button);
    style.hover_fill = theme_rgb(g_theme.hover);
    style.pressed_fill = theme_rgb(g_theme.pressed);
    style.outline = theme_rgb(selected ? g_theme.accent : g_theme.border);
    style.outline_width = selected ? 2u : g_theme.border_width;
    return style;
}

static void refresh_tool_styles(void)
{
    for (uint32_t i = 0u; i < EDITOR_TOOL_COUNT; ++i)
    {
        sacx_button_style style = sacx_button_style_default();
        uint8_t active = i == g_tool;
        style.fill = active ? rgb(22, 103, 132) : rgb(35, 45, 55);
        style.hover_fill = active ? rgb(31, 126, 158) : rgb(55, 74, 88);
        style.pressed_fill = rgb(50, 151, 184);
        style.outline = active ? rgb(72, 218, 255) : rgb(112, 145, 162);
        style.outline_width = active ? 2u : 1u;
        if (g_theme.version)
            style = theme_button(active);
        if (SACX_API_HAS(g_api, button_set_theme_locks))
            g_api->button_set_theme_locks(g_tools[i].button, active ? SACX_LOCK_FILL | SACX_LOCK_OUTLINE : 0u);
        (void)g_api->button_set_style(g_tools[i].button, &style);
    }
}

static int layer_uses_color(uint32_t type)
{
    return type == EDITOR_LAYER_TEXT || type == EDITOR_LAYER_ARROW ||
           type == EDITOR_LAYER_RECT || type == EDITOR_LAYER_ELLIPSE ||
           type == EDITOR_LAYER_PEN || type == EDITOR_LAYER_HIGHLIGHTER;
}

static int layer_uses_size(uint32_t type)
{
    return layer_uses_color(type) || type == EDITOR_LAYER_BLUR ||
           type == EDITOR_LAYER_PIXELATE;
}

static int layer_previews_live(uint32_t type)
{
    return type == EDITOR_LAYER_ARROW || type == EDITOR_LAYER_RECT ||
           type == EDITOR_LAYER_ELLIPSE || type == EDITOR_LAYER_PEN ||
           type == EDITOR_LAYER_HIGHLIGHTER;
}

static void reset_document_view(void)
{
    g_view_base_valid=false;
    g_view_preview_version=~g_doc.preview_version;
    if(g_doc.preview_incomplete&&g_view_pixels)
    {
        for(uint32_t y=0;y<g_view_alloc_h;++y)for(uint32_t x=0;x<g_view_alloc_w;++x)g_view_pixels[(uint64_t)y*g_view_stride+x]=0xFF24272D;
        g_api->img_touch(g_view_image);
    }
}

static void layout(void);
static bool export_locks_active(void){return g_export_busy&&project_export_document()==g_active_document;}
#include "workspace.inc"

static void theme_fill(uint32_t object, uint32_t color)
{
    if (!object)
        return;
    const sacx_color c = theme_rgb(color);
    g_api->gfx_obj_set_fill_rgb(object, c.r, c.g, c.b);
}

template <unsigned N>
static void theme_buttons(ui_button (&items)[N])
{
    const sacx_button_style style = theme_button(false);
    for (const ui_button &item : items)
    {
        if (item.button)
            g_api->button_set_style(item.button, &style);
        theme_fill(item.label, g_theme.text);
    }
}

static void refresh_theme(bool initial)
{
    if (!SACX_API_HAS(g_api, theme_read))
        return;
    sacx_theme next = {};
    if (g_api->theme_read(&next, sizeof(next)) != 0 || next.version != SACX_THEME_VERSION ||
        next.bytes != sizeof(next) || (!initial && next.revision == g_theme.revision))
        return;
    g_theme = next;
    if (!g_window)
        return;
    g_layout_w = 0;
    if (SACX_API_HAS(g_api, button_set_theme_locks))
    {
        for (auto &swatch : g_colors)
            g_api->button_set_theme_locks(swatch.button, SACX_LOCK_FILLS);
        for (auto &swatch : g_recent_colour_buttons)
            g_api->button_set_theme_locks(swatch.button, SACX_LOCK_FILLS);
    }
    // Paint only workspace chrome. Colour wells, the document and thumbnails
    // contain image data and retain their own colours under either policy.
    theme_buttons(g_top);
    theme_buttons(g_properties);
    theme_buttons(g_modal_buttons);
    theme_buttons(g_layer_rows);
    theme_buttons(g_workspace);
    theme_buttons(g_panel_tabs);
    theme_buttons(g_menus);
    theme_buttons(g_menu_items);
    theme_buttons(g_recent_buttons);
    theme_buttons(g_play_buttons);
    theme_buttons(g_tab_buttons);
    theme_buttons(g_film_buttons);
    refresh_tool_styles();
    theme_fill(g_modal_panel, g_theme.surface);
    theme_fill(g_panel_scroll_track, g_theme.track);
    theme_fill(g_panel_scroll_thumb, g_theme.thumb);
    theme_fill(g_progress_track, g_theme.track);
    theme_fill(g_progress_fill, g_theme.accent);
    theme_fill(g_heading, g_theme.text);
    theme_fill(g_panel_heading, g_theme.text);
    theme_fill(g_status_text, g_theme.muted);
    for (uint32_t track : g_field_tracks)
        theme_fill(track, g_theme.accent);
    const bool enforced = (g_theme.flags & SACX_THEME_ENFORCE) != 0;
    theme_fill(g_canvas, enforced ? g_theme.surface : 0x1f2226u);
    const sacx_color edge = theme_rgb(enforced ? g_theme.accent : 0x4a5e6au);
    g_api->gfx_obj_set_outline_rgb(g_canvas, edge.r, edge.g, edge.b);
}
static void layout(void) { workspace_layout(); }

static int attach_preview(void)
{
    if (!g_doc.preview || !g_doc.preview_pixels)
        return -1;
    g_fit_mode = 1u;
    reset_document_view();
    sync_image_layout();
    return 0;
}

static void refresh_layer_rows(void)
{
    if(g_doc.selected_layer>=0&&((uint32_t)g_doc.selected_layer<g_layer_row_base||(uint32_t)g_doc.selected_layer>=g_layer_row_base+6))g_layer_row_base=(uint32_t)g_doc.selected_layer>5?(uint32_t)g_doc.selected_layer-5:0;
    for (uint32_t i = 0u; i < 8u; ++i)
    {
        uint32_t index = g_layer_row_base + i;
        if (index < g_doc.layer_count)
        {
            char text[32];
            text[0] = 0;
            editor_append_text(text, sizeof(text), (int32_t)index == g_doc.selected_layer ? "> " : "  ");
            editor_append_uint(text, sizeof(text), index + 1u);
            editor_append_text(text, sizeof(text), " ");
            editor_append_text(text, sizeof(text), g_doc.layers[index].name[0]?g_doc.layers[index].name:document_layer_name(g_doc.layers[index].type));
            if (!g_doc.layers[index].visible)
                editor_append_text(text, sizeof(text), " [off]");
            set_button_text(&g_layer_rows[i], text);
            show_button(&g_layer_rows[i], 1u);
        }
        else
        {
            show_button(&g_layer_rows[i], 0u);
        }
    }
}

static void refresh_properties(void)
{
    for (uint32_t i = 0u; i < 17u; ++i)
        show_button(&g_properties[i], 0u);
    for (uint32_t i = 0u; i < 5u; ++i)
        show_button(&g_colors[i], 0u);
    if (g_textbox_root && g_modal_mode != MODAL_RESIZE)
        (void)g_api->gfx_obj_set_visible(g_textbox_root, 0u);

    g_property_buf[0] = 0;
    if (g_doc.edit_mode && g_doc.selected_layer >= 0 && (uint32_t)g_doc.selected_layer < g_doc.layer_count)
    {
        editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
        for (uint32_t i = 0u; i <= 6u; ++i)
            show_button(&g_properties[i], 1u);
        editor_append_text(g_property_buf, sizeof(g_property_buf), document_layer_name(layer->type));
        editor_append_text(g_property_buf, sizeof(g_property_buf), "\nopacity ");
        editor_append_uint(g_property_buf, sizeof(g_property_buf), layer->opacity * 100u / 255u);
        editor_append_text(g_property_buf, sizeof(g_property_buf), "%");
        if (layer->type == EDITOR_LAYER_BLUR)
        {
            editor_append_text(g_property_buf, sizeof(g_property_buf), "  radius ");
            editor_append_uint(g_property_buf, sizeof(g_property_buf), layer->effect_strength);
            set_button_text(&g_properties[7], "Radius -");
            set_button_text(&g_properties[8], "Radius +");
        }
        else if (layer->type == EDITOR_LAYER_PIXELATE)
        {
            editor_append_text(g_property_buf, sizeof(g_property_buf), "  block ");
            editor_append_uint(g_property_buf, sizeof(g_property_buf), layer->effect_strength);
            set_button_text(&g_properties[7], "Block -");
            set_button_text(&g_properties[8], "Block +");
        }
        else if (layer_uses_size(layer->type))
        {
            editor_append_text(g_property_buf, sizeof(g_property_buf), "  size ");
            editor_append_uint(g_property_buf, sizeof(g_property_buf), layer->stroke);
            set_button_text(&g_properties[7], "Size -");
            set_button_text(&g_properties[8], "Size +");
        }
        if (layer_uses_size(layer->type))
        {
            show_button(&g_properties[7], 1u);
            show_button(&g_properties[8], 1u);
        }
        if (layer_uses_color(layer->type))
            for (uint32_t i = 0u; i < 5u; ++i)
                show_button(&g_colors[i], 1u);
        if (layer->type == EDITOR_LAYER_ADJUSTMENT)
        {
            for (uint32_t i = 9u; i <= 15u; ++i)
                show_button(&g_properties[i], 1u);
            editor_append_text(g_property_buf, sizeof(g_property_buf), "\nB ");
            if (layer->brightness < 0)
                editor_append_text(g_property_buf, sizeof(g_property_buf), "-");
            editor_append_uint(g_property_buf, sizeof(g_property_buf),
                               layer->brightness < 0 ? (uint32_t)-layer->brightness : (uint32_t)layer->brightness);
            editor_append_text(g_property_buf, sizeof(g_property_buf), " C ");
            if (layer->contrast < 0)
                editor_append_text(g_property_buf, sizeof(g_property_buf), "-");
            editor_append_uint(g_property_buf, sizeof(g_property_buf),
                               layer->contrast < 0 ? (uint32_t)-layer->contrast : (uint32_t)layer->contrast);
            editor_append_text(g_property_buf, sizeof(g_property_buf), " S ");
            if (layer->saturation < 0)
                editor_append_text(g_property_buf, sizeof(g_property_buf), "-");
            editor_append_uint(g_property_buf, sizeof(g_property_buf),
                               layer->saturation < 0 ? (uint32_t)-layer->saturation : (uint32_t)layer->saturation);
        }
        if (layer->type == EDITOR_LAYER_TEXT)
        {
            (void)g_api->textbox_set_text(g_textbox, layer->text);
            (void)g_api->textbox_set_enabled(g_textbox, 1u);
            (void)g_api->gfx_obj_set_visible(g_textbox_root, 1u);
        }
        else
        {
            (void)g_api->textbox_set_enabled(g_textbox, 0u);
        }
    }
    else
    {
        editor_append_text(g_property_buf, sizeof(g_property_buf), "No layer selected");
        (void)g_api->textbox_set_enabled(g_textbox, 0u);
    }
    (void)g_api->gfx_text_set(g_property_text, g_property_buf);
    refresh_layer_rows();
    workspace_refresh();
    update_title();
    layout();
}

struct overlay_state {uint32_t handle,w,h;int32_t x,y;uint8_t rect_valid,visibility_valid,visible;};
static overlay_state g_overlay_state[9];
static overlay_state *overlay_cached(uint32_t handle)
{
    if(!handle)return 0;
    for(auto &s:g_overlay_state)if(s.handle==handle)return &s;
    for(auto &s:g_overlay_state)if(!s.handle){s.handle=handle;return &s;}
    return 0;
}
static int overlay_set_visible(uint32_t handle,uint32_t visible)
{
    overlay_state *s=overlay_cached(handle);
    if(s&&s->visibility_valid&&s->visible==(visible!=0))return 0;
    int rc=g_api->gfx_obj_set_visible(handle,visible);
    if(!rc&&s){s->visible=visible!=0;s->visibility_valid=1;}
    return rc;
}
static int overlay_set_rect(uint32_t handle,int32_t x,int32_t y,uint32_t w,uint32_t h)
{
    overlay_state *s=overlay_cached(handle);
    if(s&&s->rect_valid&&s->x==x&&s->y==y&&s->w==w&&s->h==h)return 0;
    int rc=g_api->gfx_obj_set_rect(handle,x,y,w,h);
    if(!rc&&s){s->x=x;s->y=y;s->w=w;s->h=h;s->rect_valid=1;}
    return rc;
}
static void hide_selection_overlay(void)
{
    (void)overlay_set_visible(g_selection, 0u);
    for (uint32_t i = 0u; i < 4u; ++i)
        (void)overlay_set_visible(g_selection_handles[i], 0u);
}

static void hide_crop_dim(void)
{
    for (uint32_t i = 0u; i < 4u; ++i)
        (void)overlay_set_visible(g_crop_dim[i], 0u);
}

static void set_crop_dim_rect(uint32_t index, int32_t x, int32_t y, uint32_t w, uint32_t h)
{
    if (index >= 4u || !w || !h)
    {
        if (index < 4u)
            (void)overlay_set_visible(g_crop_dim[index], 0u);
        return;
    }
    (void)overlay_set_rect(g_crop_dim[index], x, y, w, h);
    (void)overlay_set_visible(g_crop_dim[index], 1u);
}

static int32_t document_to_canvas_x(int32_t x)
{
    return g_image_x + (int32_t)((int64_t)x * g_scaled_w / g_doc.canvas_w);
}

static int32_t document_to_canvas_y(int32_t y)
{
    return g_image_y + (int32_t)((int64_t)y * g_scaled_h / g_doc.canvas_h);
}

static void update_crop_overlay(void)
{
    int32_t x0 = g_doc.crop_x;
    int32_t y0 = g_doc.crop_y;
    int32_t x1 = g_doc.crop_x + (int32_t)g_doc.crop_w - 1;
    int32_t y1 = g_doc.crop_y + (int32_t)g_doc.crop_h - 1;
    if (g_dragging)
    {
        x0 = g_drag_start_doc_x < g_last_doc_x ? g_drag_start_doc_x : g_last_doc_x;
        y0 = g_drag_start_doc_y < g_last_doc_y ? g_drag_start_doc_y : g_last_doc_y;
        x1 = g_drag_start_doc_x > g_last_doc_x ? g_drag_start_doc_x : g_last_doc_x;
        y1 = g_drag_start_doc_y > g_last_doc_y ? g_drag_start_doc_y : g_last_doc_y;
    }
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 >= (int32_t)g_doc.canvas_w) x1 = (int32_t)g_doc.canvas_w - 1;
    if (y1 >= (int32_t)g_doc.canvas_h) y1 = (int32_t)g_doc.canvas_h - 1;
    if (x1 < x0 || y1 < y0)
    {
        hide_selection_overlay();
        hide_crop_dim();
        return;
    }

    int32_t sx = document_to_canvas_x(x0);
    int32_t sy = document_to_canvas_y(y0);
    int32_t ex = document_to_canvas_x(x1 + 1);
    int32_t ey = document_to_canvas_y(y1 + 1);
    uint32_t sw = ex > sx ? (uint32_t)(ex - sx) : 1u;
    uint32_t sh = ey > sy ? (uint32_t)(ey - sy) : 1u;
    (void)overlay_set_rect(g_selection, sx, sy, sw, sh);
    (void)overlay_set_visible(g_selection, 1u);
    for (uint32_t i = 0u; i < 4u; ++i)
        (void)overlay_set_visible(g_selection_handles[i], 0u);

    int32_t image_right = g_image_x + (int32_t)g_scaled_w;
    int32_t image_bottom = g_image_y + (int32_t)g_scaled_h;
    set_crop_dim_rect(0u, g_image_x, g_image_y, g_scaled_w,
                      sy > g_image_y ? (uint32_t)(sy - g_image_y) : 0u);
    set_crop_dim_rect(1u, g_image_x, ey, g_scaled_w,
                      image_bottom > ey ? (uint32_t)(image_bottom - ey) : 0u);
    set_crop_dim_rect(2u, g_image_x, sy,
                      sx > g_image_x ? (uint32_t)(sx - g_image_x) : 0u, sh);
    set_crop_dim_rect(3u, ex, sy,
                      image_right > ex ? (uint32_t)(image_right - ex) : 0u, sh);
}

static void update_selection_overlay(void)
{
    editor_layer *layer = 0;
    int32_t x0 = 0;
    int32_t y0 = 0;
    int32_t x1 = 0;
    int32_t y1 = 0;
    if (!g_doc.edit_mode || (g_tool!=EDITOR_TOOL_SELECT&&g_tool!=EDITOR_TOOL_CROP) || !g_image_obj || g_modal_mode != MODAL_NONE)
    {
        hide_selection_overlay();
        hide_crop_dim();
        return;
    }
    if (g_tool == EDITOR_TOOL_CROP)
    {
        update_crop_overlay();
        return;
    }
    hide_crop_dim();
    if (g_doc.selected_layer < 0 || (uint32_t)g_doc.selected_layer >= g_doc.layer_count)
    {
        hide_selection_overlay();
        return;
    }
    layer = &g_doc.layers[g_doc.selected_layer];
    if (g_creating_layer && layer_previews_live(layer->type))
    {
        hide_selection_overlay();
        return;
    }
    x0 = layer->x0 < layer->x1 ? layer->x0 : layer->x1;
    y0 = layer->y0 < layer->y1 ? layer->y0 : layer->y1;
    x1 = layer->x0 > layer->x1 ? layer->x0 : layer->x1;
    y1 = layer->y0 > layer->y1 ? layer->y0 : layer->y1;
    if ((layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER) && layer->point_count)
    {
        x0 = x1 = g_doc.points[layer->point_start].x;
        y0 = y1 = g_doc.points[layer->point_start].y;
        for (uint32_t i = 1u; i < layer->point_count; ++i)
        {
            editor_point *point = &g_doc.points[layer->point_start + i];
            if (point->x < x0) x0 = point->x;
            if (point->x > x1) x1 = point->x;
            if (point->y < y0) y0 = point->y;
            if (point->y > y1) y1 = point->y;
        }
    }
    if(layer->type==EDITOR_LAYER_PEN||layer->type==EDITOR_LAYER_HIGHLIGHTER){x0+=layer->point_dx;x1+=layer->point_dx;y0+=layer->point_dy;y1+=layer->point_dy;}
    if(g_dragging&&g_tool==EDITOR_TOOL_SELECT&&g_drag_original_layer.bounds_valid)
    {
        const editor_layer &o=g_drag_original_layer;
        auto mx=[&](int32_t v){return layer->x0+(int32_t)((int64_t)(v-o.x0)*(layer->x1-layer->x0)/(o.x1!=o.x0?o.x1-o.x0:1));};
        auto my=[&](int32_t v){return layer->y0+(int32_t)((int64_t)(v-o.y0)*(layer->y1-layer->y0)/(o.y1!=o.y0?o.y1-o.y0:1));};
        x0=o.x1!=o.x0?mx(o.visible_x0):o.visible_x0+layer->x0-o.x0;x1=o.x1!=o.x0?mx(o.visible_x1):o.visible_x1+layer->x0-o.x0;
        y0=o.y1!=o.y0?my(o.visible_y0):o.visible_y0+layer->y0-o.y0;y1=o.y1!=o.y0?my(o.visible_y1):o.visible_y1+layer->y0-o.y0;
        if(x1<x0){int32_t t=x0;x0=x1;x1=t;}if(y1<y0){int32_t t=y0;y0=y1;y1=t;}
    }
    else if(!document_visible_bounds(layer,&x0,&y0,&x1,&y1)){hide_selection_overlay();return;}
    int32_t sx = document_to_canvas_x(x0);
    int32_t sy = document_to_canvas_y(y0);
    int32_t ex = document_to_canvas_x(x1 + 1);
    int32_t ey = document_to_canvas_y(y1 + 1);
    uint32_t sw = ex > sx ? (uint32_t)(ex - sx) : 1u;
    uint32_t sh = ey > sy ? (uint32_t)(ey - sy) : 1u;
    (void)overlay_set_rect(g_selection, sx, sy, sw, sh);
    (void)overlay_set_visible(g_selection, 1u);
    if(document_layer_locked(layer))
    {for(uint32_t i=0;i<4;++i)(void)overlay_set_visible(g_selection_handles[i],0);return;}
    if (layer->type == EDITOR_LAYER_ARROW&&!layer->clip)
    {
        for(uint32_t i=2;i<4;++i)(void)overlay_set_visible(g_selection_handles[i],0);
        int32_t hx[2] = {document_to_canvas_x(layer->x0), document_to_canvas_x(layer->x1)};
        int32_t hy[2] = {document_to_canvas_y(layer->y0), document_to_canvas_y(layer->y1)};
        for (uint32_t i = 0u; i < 2u; ++i)
        {
            (void)overlay_set_rect(g_selection_handles[i], hx[i] - 5, hy[i] - 5, 10u, 10u);
            (void)overlay_set_visible(g_selection_handles[i], 1u);
        }
    }
    else if(layer->type!=EDITOR_LAYER_TEXT)
    {
        const int32_t hx[4] = {sx - 5, sx + (int32_t)sw - 5, sx - 5, sx + (int32_t)sw - 5};
        const int32_t hy[4] = {sy - 5, sy - 5, sy + (int32_t)sh - 5, sy + (int32_t)sh - 5};
        for (uint32_t i = 0u; i < 4u; ++i)
        {
            (void)overlay_set_rect(g_selection_handles[i], hx[i], hy[i], 10u, 10u);
            (void)overlay_set_visible(g_selection_handles[i], 1u);
        }
    }
    else for(uint32_t i=0;i<4;++i)(void)overlay_set_visible(g_selection_handles[i],0);
}

static int point_in_canvas(int32_t x, int32_t y)
{
    if (x < g_view_screen_x || y < g_view_screen_y ||
        x >= g_view_screen_x + (int32_t)g_view_w ||
        y >= g_view_screen_y + (int32_t)g_view_h)
        return 0;
    return g_api->window_point_can_receive_input(g_window, x, y) ? 1 : 0;
}

static int screen_to_document(int32_t x, int32_t y, int32_t *doc_x, int32_t *doc_y)
{
    int32_t local_x = x - g_view_screen_x - g_image_x;
    int32_t local_y = y - g_view_screen_y - g_image_y;
    if (!g_doc.canvas_w || !g_doc.canvas_h || local_x < 0 || local_y < 0 ||
        local_x >= (int32_t)g_scaled_w || local_y >= (int32_t)g_scaled_h)
        return 0;
    *doc_x = (int32_t)((int64_t)local_x * g_doc.canvas_w / g_scaled_w);
    *doc_y = (int32_t)((int64_t)local_y * g_doc.canvas_h / g_scaled_h);
    return 1;
}

static int screen_to_document_clamped(int32_t x, int32_t y, int32_t *doc_x, int32_t *doc_y)
{
    int32_t local_x = x - g_view_screen_x - g_image_x;
    int32_t local_y = y - g_view_screen_y - g_image_y;
    if (!g_doc.canvas_w || !g_doc.canvas_h || !g_scaled_w || !g_scaled_h)
        return 0;
    int64_t dx=(int64_t)local_x*g_doc.canvas_w/g_scaled_w,dy=(int64_t)local_y*g_doc.canvas_h/g_scaled_h;
    if(dx< -8192)dx=-8192;if(dx>16383)dx=16383;if(dy< -8192)dy=-8192;if(dy>16383)dy=16383;
    *doc_x=(int32_t)dx;*doc_y=(int32_t)dy;
    return 1;
}

static uint32_t selection_tolerance(void)
{
    uint32_t tx = g_scaled_w ? (10u * g_doc.canvas_w + g_scaled_w - 1u) / g_scaled_w : 6u;
    uint32_t ty = g_scaled_h ? (10u * g_doc.canvas_h + g_scaled_h - 1u) / g_scaled_h : 6u;
    uint32_t tolerance = tx > ty ? tx : ty;
    if (tolerance < 3u)
        tolerance = 3u;
    return tolerance;
}

static int point_near(int32_t x, int32_t y, int32_t target_x, int32_t target_y, uint32_t tolerance)
{
    return x >= target_x - (int32_t)tolerance && x <= target_x + (int32_t)tolerance &&
           y >= target_y - (int32_t)tolerance && y <= target_y + (int32_t)tolerance;
}

static int32_t selected_resize_handle_at(int32_t doc_x, int32_t doc_y)
{
    if (g_doc.selected_layer < 0 || (uint32_t)g_doc.selected_layer >= g_doc.layer_count)
        return RESIZE_HANDLE_NONE;
    editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
    if (document_layer_locked(layer) || layer->type==EDITOR_LAYER_TEXT)
        return RESIZE_HANDLE_NONE;
    uint32_t tolerance = selection_tolerance();
    if (layer->type == EDITOR_LAYER_ARROW&&!layer->clip)
    {
        if (point_near(doc_x, doc_y, layer->x0, layer->y0, tolerance))
            return RESIZE_HANDLE_ARROW_START;
        if (point_near(doc_x, doc_y, layer->x1, layer->y1, tolerance))
            return RESIZE_HANDLE_ARROW_END;
        return RESIZE_HANDLE_NONE;
    }
    int32_t x0 = layer->x0 < layer->x1 ? layer->x0 : layer->x1;
    int32_t y0 = layer->y0 < layer->y1 ? layer->y0 : layer->y1;
    int32_t x1 = layer->x0 > layer->x1 ? layer->x0 : layer->x1;
    int32_t y1 = layer->y0 > layer->y1 ? layer->y0 : layer->y1;
    if(!document_visible_bounds(layer,&x0,&y0,&x1,&y1))return RESIZE_HANDLE_NONE;
    if (point_near(doc_x, doc_y, x0, y0, tolerance))
        return RESIZE_HANDLE_TOP_LEFT;
    if (point_near(doc_x, doc_y, x1, y0, tolerance))
        return RESIZE_HANDLE_TOP_RIGHT;
    if (point_near(doc_x, doc_y, x0, y1, tolerance))
        return RESIZE_HANDLE_BOTTOM_LEFT;
    if (point_near(doc_x, doc_y, x1, y1, tolerance))
        return RESIZE_HANDLE_BOTTOM_RIGHT;
    return RESIZE_HANDLE_NONE;
}

static uint32_t cursor_for_resize_handle(int32_t handle)
{
    // The packaged size2.cur is NW/SE; size1.cur is NE/SW.
    if (handle == RESIZE_HANDLE_TOP_LEFT || handle == RESIZE_HANDLE_BOTTOM_RIGHT)
        return SACX_MOUSE_CURSOR_SIZE2;
    if (handle == RESIZE_HANDLE_TOP_RIGHT || handle == RESIZE_HANDLE_BOTTOM_LEFT)
        return SACX_MOUSE_CURSOR_SIZE1;
    if (handle == RESIZE_HANDLE_ARROW_START || handle == RESIZE_HANDLE_ARROW_END)
        return SACX_MOUSE_CURSOR_CROSS;
    return SACX_MOUSE_CURSOR_ARROW;
}

static void zoom_about(int32_t screen_x, int32_t screen_y, uint32_t new_zoom)
{
    int32_t local_x = screen_x - g_view_screen_x;
    int32_t local_y = screen_y - g_view_screen_y;
    int64_t rel_x = local_x - g_image_x;
    int64_t rel_y = local_y - g_image_y;
    uint32_t old_w = g_scaled_w;
    uint32_t old_h = g_scaled_h;
    if (!old_w || !old_h)
        return;
    g_fit_mode = 0u;
    g_zoom_pct = clamp_zoom(new_zoom);
    g_scaled_w = (uint32_t)((uint64_t)display_width() * g_zoom_pct / 100u);
    g_scaled_h = (uint32_t)((uint64_t)display_height() * g_zoom_pct / 100u);
    g_image_x = local_x - (int32_t)(rel_x * g_scaled_w / old_w);
    g_image_y = local_y - (int32_t)(rel_y * g_scaled_h / old_h);
    clamp_pan();
    sync_image_layout();
}

static int ctrl_down(void)
{
    return g_api->input_key_down(SACX_KEY_LCTRL) || g_api->input_key_down(SACX_KEY_RCTRL);
}

static int shift_down(void)
{
    return g_api->input_key_down(SACX_KEY_LSHIFT) || g_api->input_key_down(SACX_KEY_RSHIFT);
}

static int space_down(void)
{
    return g_api->input_key_down(SACX_KEY_SPACE);
}

static int path_exists(const char *path)
{
    uint32_t file = 0u;
    if (!path || !path[0])
        return 0;
    if (g_api->file_open(path, SACX_FILE_READ, &file) != 0)
        return 0;
    g_api->file_close(file);
    return 1;
}

static void show_modal(uint32_t mode, const char *title, const char *body,
                       const char *primary, const char *secondary, const char *cancel)
{
    g_modal_mode = mode;
    editor_copy_text(g_modal_title_buf, sizeof(g_modal_title_buf), title);
    editor_copy_text(g_modal_body_buf, sizeof(g_modal_body_buf), body);
    (void)g_api->gfx_text_set(g_modal_title, g_modal_title_buf);
    (void)g_api->gfx_text_set(g_modal_body, g_modal_body_buf);
    set_button_text(&g_modal_buttons[0], primary);
    set_button_text(&g_modal_buttons[1], secondary);
    set_button_text(&g_modal_buttons[2], cancel);
    (void)g_api->gfx_obj_set_visible(g_modal_panel, 1u);
    (void)g_api->gfx_obj_set_visible(g_modal_title, 1u);
    (void)g_api->gfx_obj_set_visible(g_modal_body, 1u);
    for (uint32_t i = 0u; i < 3u; ++i)
        show_button(&g_modal_buttons[i], 1u);
    if (g_textbox_root && mode != MODAL_RESIZE && mode != MODAL_EFFECT)
        (void)g_api->gfx_obj_set_visible(g_textbox_root, 0u);
    (void)g_api->textbox_clear_focus();
    layout();
}

static void hide_modal(void)
{
    g_modal_mode = MODAL_NONE;
    for(uint32_t obj:g_modal_field_labels)g_api->gfx_obj_set_visible(obj,0);
    g_layout_w=0;
    g_api->gfx_obj_set_visible(g_size_root,0);g_api->gfx_obj_set_visible(g_export_dropdown_root,0);g_api->gfx_obj_set_visible(g_quality_root,0);g_api->gfx_obj_set_visible(g_background_root,0);
    (void)g_api->gfx_obj_set_visible(g_modal_panel, 0u);
    (void)g_api->gfx_obj_set_visible(g_modal_title, 0u);
    (void)g_api->gfx_obj_set_visible(g_modal_body, 0u);
    for (uint32_t i = 0u; i < 3u; ++i)
        show_button(&g_modal_buttons[i], 0u);
}

static void show_resize_modal(void)
{
    char dimensions[32];
    uint32_t width = g_doc.resize_w;
    uint32_t height = g_doc.resize_h;
    if (!width || !height)
    {
        width = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_h : g_doc.crop_w;
        height = (g_doc.rotation == 90u || g_doc.rotation == 270u) ? g_doc.crop_w : g_doc.crop_h;
    }
    if(!g_output_resize){width=g_doc.canvas_w;height=g_doc.canvas_h;}
    dimensions[0] = 0;
    editor_append_uint(dimensions, sizeof(dimensions), width);
    editor_append_text(dimensions, sizeof(dimensions), " x ");
    editor_append_uint(dimensions, sizeof(dimensions), height);
    show_modal(MODAL_RESIZE,g_output_resize?"Export size":g_canvas_resize?"Canvas size":"Resize image",
               g_output_resize?"Set export dimensions; editing canvas stays the same.":g_canvas_resize?"Change canvas dimensions; keep layer positions.":"Scale the editable image and its layers. Enter Width x Height.",
               "Apply", g_output_resize?"Native":"Cancel", "Cancel");
    g_api->ui_dropdown_set_selected(g_size_dropdown,0);
    (void)g_api->gfx_obj_set_visible(g_textbox_root, 1u);
    (void)g_api->textbox_set_enabled(g_textbox, 1u);
    (void)g_api->textbox_set_text(g_textbox, dimensions);
    (void)g_api->textbox_set_focus(g_textbox, 1u);
}

static int apply_resize_text(void)
{
    char text[64];
    uint32_t width = 0u;
    uint32_t height = 0u;
    if (g_api->textbox_text_copy(g_textbox, text, sizeof(text)) < 0 ||
        parse_dimensions(text, &width, &height) != 0)
    {
        set_status("Enter dimensions such as 16x16 or 1280 x 720 (1 to 8192).");
        return -1;
    }
    if(g_new_canvas){g_new_canvas=false;hide_modal();workspace_new(width,height);return 0;}
    if(g_canvas_resize){g_canvas_resize=false;hide_modal();if(document_canvas_resize(width,height))set_status("Canvas resize failed: not enough image memory.");refresh_properties();sync_image_layout();return 0;}
    if(!g_output_resize){hide_modal();if(document_resize_image(width,height))set_status("Image resize failed: not enough image memory.");refresh_properties();g_fit_mode=1;sync_image_layout();return 0;}
    g_doc.resize_w = width;
    g_doc.resize_h = height;
    document_commit();
    hide_modal();
    layout();
    refresh_properties();
    set_status("document resize updated");
    return 0;
}

static void open_dialog_callback(int accepted, const char *raw_path, const char *friendly_path, void *user)
{
    (void)user;
    if (!accepted || !raw_path || !raw_path[0])
    {
        g_dialog_purpose = DIALOG_NONE;
        set_status("dialog cancelled");
        return;
    }
    editor_copy_text(g_pending_raw, sizeof(g_pending_raw), raw_path);
    editor_copy_text(g_pending_friendly, sizeof(g_pending_friendly), friendly_path ? friendly_path : raw_path);
}

static void begin_dialog(uint32_t purpose)
{
    char dir[EDITOR_PATH_CAP];
    char name[128];
    const char *current = g_doc.project_raw[0] ? g_doc.project_raw : g_doc.source_raw;
    editor_split_path(current[0] ? current : "/", dir, sizeof(dir), name, sizeof(name));
    g_dialog_purpose = purpose;
    g_pending_raw[0] = 0;
    g_pending_friendly[0] = 0;
    if (purpose == DIALOG_OPEN)
    {
        if (g_api->dialog_open_file(dir, name[0] ? name : 0, open_dialog_callback, 0) != 0)
            g_dialog_purpose = DIALOG_NONE;
    }
    else
    {
        uint32_t dot=0;for(uint32_t i=0;name[i];++i)if(name[i]=='.')dot=i;if(dot)name[dot]=0;
        if (purpose == DIALOG_SAVE_PROJECT)
        {
            editor_copy_text(g_pending_name, sizeof(g_pending_name), name[0] ? name : "untitled.dihc");
            if (!editor_path_has_extension(g_pending_name, ".dihc"))
                editor_append_text(g_pending_name, sizeof(g_pending_name), ".dihc");
        }
        else
        {
            editor_copy_text(g_pending_name,sizeof(g_pending_name),name[0]?name:"Untitled");editor_append_text(g_pending_name,sizeof(g_pending_name),g_export_format==SACX_IMG_FORMAT_JPEG?"_edited.jpg":g_export_format==SACX_IMG_FORMAT_BMP?"_edited.bmp":"_edited.png");
        }
        if (g_api->dialog_save_file(dir, g_pending_name, open_dialog_callback, 0) != 0)
            g_dialog_purpose = DIALOG_NONE;
    }
}

static int load_path(const char *raw, const char *friendly)
{
    g_loading_progress=true;progress_show("Loading",0);
    if(SACX_API_HAS(g_api,app_checkpoint))(void)g_api->app_checkpoint();
    uint32_t image = 0u;
    int rc = -1;
    if (editor_path_has_extension(raw, ".dimg") || editor_path_has_extension(raw, ".dihc"))
        rc = project_load(raw, friendly);
    else {int animated=animation_open(raw,friendly);
        if(animated>0)rc=0;
        else if(animated==0 && g_api->img_load(raw, &image) == 0)rc = document_open_image(image, raw, friendly);}
    if (rc == 0 && attach_preview() == 0)
    {
        refresh_properties();
        if(!g_doc.render_pending){g_loading_progress=false;progress_hide();set_status("opened");}
        else progress_show("Rendering image",0);
        return 0;
    }
    if(image&&rc!=0)g_api->img_destroy(image);
    g_loading_progress=false;progress_hide();set_status("unable to open image or project");
    return -1;
}

static uint32_t export_format_for_path(const char *path)
{
    if (editor_path_has_extension(path, ".jpg") || editor_path_has_extension(path, ".jpeg"))
        return SACX_IMG_FORMAT_JPEG;
    if (editor_path_has_extension(path, ".bmp"))
        return SACX_IMG_FORMAT_BMP;
    return SACX_IMG_FORMAT_PNG;
}

static void execute_project_save(const char *raw, const char *friendly)
{
    set_status("Saving editable project...");
    if (project_save(raw, friendly) == 0)
    {
        animation_freeze();
        workspace_clear_recovery();
        recent_add(raw);
        workspace_refresh();
        set_status("project saved");
        update_title();
        if (g_pending_close_after_save)
        {
            g_pending_close_after_save = 0u;
            workspace_close_continue();
        }
    }
    else
    {
        g_pending_close_after_save = 0u;
        set_status("project save failed");
    }
}

static void execute_export(const char *raw)
{
    g_loading_progress=false;
    project_export_background(g_export_background);
    if (project_export_begin_async(raw, export_format_for_path(raw), g_export_quality) != 0)
    {
        set_status(project_export_error()[0] ? project_export_error() : "Unable to start export.");
        return;
    }
    g_export_busy = 1u;
    g_export_progress = 0u;
    g_busy_saved_cursor = g_api->mouse_current_cursor();
    set_editor_controls_enabled(0u);
    hide_selection_overlay();
    set_status("Exporting... 0%");
    progress_show("Exporting",0);
}

static void update_export_job(void)
{
    uint32_t progress = g_export_progress;
    int rc = project_export_step_async(16u, &progress);
    progress_show(project_export_stage(),progress);

    if(export_locks_active())(void)g_api->mouse_set_cursor(SACX_MOUSE_CURSOR_WAIT);

    if (progress != g_export_progress)
    {
        char status[64];
        status[0] = 0;
        editor_append_text(status, sizeof(status), project_export_stage());
        editor_append_text(status, sizeof(status), " ");
        editor_append_uint(status, sizeof(status), progress);
        editor_append_text(status, sizeof(status), "%");
        set_status(status);
        progress_show(project_export_stage(),progress);
        g_export_progress = progress;
    }
    if (rc > 0)
        return;

    g_export_busy = 0u;
    progress_hide();
    set_editor_controls_enabled(1u);
    (void)g_api->mouse_set_cursor(g_busy_saved_cursor);
    refresh_properties();
    set_status(rc == 0 ? "Image exported. Editable project is unchanged." : project_export_error());
}

static void process_dialog_result(void)
{
    if (!g_dialog_purpose || !g_pending_raw[0])
        return;
    uint32_t purpose = g_dialog_purpose;
    g_dialog_purpose = DIALOG_NONE;
    if (purpose == DIALOG_OPEN)
    {
        (void)workspace_open(g_pending_raw, g_pending_friendly, false);
    }
    else if (purpose == DIALOG_SAVE_PROJECT)
    {
        if (path_exists(g_pending_raw) &&
            (!g_doc.project_raw[0] || !text_equal(g_doc.project_raw, g_pending_raw)))
            show_modal(MODAL_OVERWRITE_PROJECT, "Replace file?",
                       "A file already exists at this path.", "Replace", "Cancel", "Cancel");
        else
            execute_project_save(g_pending_raw, g_pending_friendly);
    }
    else if (purpose == DIALOG_EXPORT)
    {
        if (path_exists(g_pending_raw))
            show_modal(MODAL_OVERWRITE_EXPORT, "Replace image?",
                       "An image already exists at this path.", "Replace", "Cancel", "Cancel");
        else
            execute_export(g_pending_raw);
    }
}

static void copy_flattened(void)
{
    uint32_t image = 0u;
    if (document_export_flattened(&image) == 0)
    {
        if (g_api->img_clipboard_set(image) == 0)
            set_status("copied flattened image");
        else
            set_status("image clipboard failed");
        g_api->img_destroy(image);
    }
}

static void paste_raster(void)
{
    uint32_t image = 0u;
    if (!SACX_API_HAS(g_api, img_clipboard_get) || g_api->img_clipboard_get(&image) != 0)
    {
        set_status("image clipboard is empty");
        return;
    }
    if (document_add_raster(image, 0, 0,1) != 0)
    {
        g_api->img_destroy(image);
        set_status("cannot add another raster layer");
        return;
    }
    document_commit();
    document_render_now();
    refresh_properties();
    set_status("pasted image layer");
}

static void apply_property_delta(uint32_t action)
{
    if(action>=ACTION_COLOR_RED&&action<=ACTION_COLOR_CYAN)
    {
        uint32_t index=action-ACTION_COLOR_RED;
        if(ctrl_down())
        {
            if(g_panel_page==1)g_doc.foreground=colour_value();
            g_swatches[index]=g_doc.foreground;if(SACX_API_HAS(g_api,file_mkdir))g_api->file_mkdir("0:/Documents");
            uint32_t f=0,w=0;if(!g_api->file_open("0:/Documents/Dihcasso.palette",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f)){g_api->file_write(f,g_swatches,sizeof(g_swatches),&w);g_api->file_close(f);}
            sacx_button_style sw=sacx_button_style_default();sw.fill=rgb((uint8_t)(g_doc.foreground>>16),(uint8_t)(g_doc.foreground>>8),(uint8_t)g_doc.foreground);sw.hover_fill=sw.pressed_fill=sw.fill;g_api->button_set_style(g_colors[index].button,&sw);set_status("Swatch saved. Click to use; Ctrl-click to replace.");
        }
        else
        {
            colour_apply(g_swatches[index]);
        }
        workspace_refresh();return;
    }
    if (g_doc.selected_layer < 0 || (uint32_t)g_doc.selected_layer >= g_doc.layer_count)
        return;
    if(action==ACTION_LAYER_UP||action==ACTION_LAYER_DOWN)
    {
        int32_t index=g_doc.selected_layer;if((action==ACTION_LAYER_UP&&(uint32_t)index+1>=g_doc.layer_count)||(action==ACTION_LAYER_DOWN&&index==0))return;
        editor_edit_scope scope;if(document_begin_scoped_edit(&scope)){set_status("Cannot reorder this layer within the selection.");return;}
        document_move_selected(action==ACTION_LAYER_UP?1:scope.split?-2:-1);document_render_now();refresh_properties();return;
    }
    if((action>=ACTION_OPACITY_DOWN&&action<=ACTION_GRAYSCALE)||action==ACTION_LAYER_VISIBLE)
        if(!prepare_element_edit())return;
    editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
    switch (action)
    {
    case ACTION_LAYER_UP:
        document_move_selected(1);
        document_render_now();
        refresh_properties();
        return;
    case ACTION_LAYER_DOWN:
        document_move_selected(-1);
        document_render_now();
        refresh_properties();
        return;
    case ACTION_LAYER_DELETE:
        document_delete_selected();
        document_render_now();
        refresh_properties();
        return;
    case ACTION_LAYER_VISIBLE: layer->visible = !layer->visible; break;
    case ACTION_LAYER_LOCK: layer->locked = !layer->locked; break;
    case ACTION_OPACITY_DOWN: layer->opacity = layer->opacity > 16u ? (uint8_t)(layer->opacity - 16u) : 0u; break;
    case ACTION_OPACITY_UP: layer->opacity = layer->opacity < 239u ? (uint8_t)(layer->opacity + 16u) : 255u; break;
    case ACTION_STROKE_DOWN:
        if (layer->type == EDITOR_LAYER_BLUR)
        {
            if (layer->effect_strength > 1u) --layer->effect_strength;
        }
        else if (layer->type == EDITOR_LAYER_PIXELATE)
        {
            if (layer->effect_strength > 2u) --layer->effect_strength;
        }
        else if (layer->stroke > 1u)
            --layer->stroke;
        break;
    case ACTION_STROKE_UP:
        if (layer->type == EDITOR_LAYER_BLUR)
        {
            if (layer->effect_strength < 32u) ++layer->effect_strength;
        }
        else if (layer->type == EDITOR_LAYER_PIXELATE)
        {
            if (layer->effect_strength < 64u) ++layer->effect_strength;
        }
        else if (layer->stroke < 64u)
            ++layer->stroke;
        break;
    case ACTION_BRIGHTNESS_DOWN: if (layer->brightness > -100) layer->brightness -= 10; break;
    case ACTION_BRIGHTNESS_UP: if (layer->brightness < 100) layer->brightness += 10; break;
    case ACTION_CONTRAST_DOWN: if (layer->contrast > -100) layer->contrast -= 10; break;
    case ACTION_CONTRAST_UP: if (layer->contrast < 100) layer->contrast += 10; break;
    case ACTION_SATURATION_DOWN: if (layer->saturation > -100) layer->saturation -= 10; break;
    case ACTION_SATURATION_UP: if (layer->saturation < 100) layer->saturation += 10; break;
    case ACTION_GRAYSCALE: layer->grayscale = !layer->grayscale; break;
    case ACTION_COLOR_RED: g_doc.foreground = layer->color = 0xFFFF3B30u; break;
    case ACTION_COLOR_YELLOW: g_doc.foreground = layer->color = 0xFFFFD60Au; break;
    case ACTION_COLOR_WHITE: g_doc.foreground = layer->color = 0xFFFFFFFFu; break;
    case ACTION_COLOR_BLACK: g_doc.foreground = layer->color = 0xFF000000u; break;
    case ACTION_COLOR_CYAN: g_doc.foreground = layer->color = 0xFF32D6FFu; break;
    default: return;
    }
    document_commit();
    document_render_now();
    refresh_properties();
}

static void process_modal_action(uint32_t action)
{
    if(g_modal_mode==MODAL_INFO){hide_modal();return;}
    if(g_modal_mode==MODAL_EFFECT){effect_modal_action(action);return;}
    if(g_modal_mode==MODAL_TEXT){text_modal_action(action);return;}
    if(g_modal_mode==MODAL_EXPORT_SETTINGS)
    {
        if(action==ACTION_MODAL_CANCEL){hide_modal();refresh_properties();return;}
        if(action!=ACTION_MODAL_PRIMARY){hide_modal();refresh_properties();return;}
        char quality[16],background[16];int32_t q=0;
        g_api->textbox_text_copy(g_quality_box,quality,sizeof(quality));g_api->textbox_text_copy(g_background_box,background,sizeof(background));
        if(!parse_number(quality,&q)||q<1||q>100){set_status("JPEG quality must be 1 to 100.");return;}
        uint32_t color=0;const char *p=background;if(*p=='#')++p;uint32_t count=0;
        while(*p){uint8_t c=fold_char(*p++);uint32_t digit=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:99;if(digit>15||count++>=6){set_status("Background must be six hex digits.");return;}color=color*16+digit;}
        if(count!=6){set_status("Background must be six hex digits.");return;}
        g_export_quality=(uint32_t)q;g_export_background=0xFF000000|color;
        hide_modal();begin_dialog(DIALOG_EXPORT);return;
    }
    if(g_modal_mode==MODAL_RECOVER)
    {
        hide_modal();
        if(action==ACTION_MODAL_PRIMARY)
        {
            if(workspace_open(g_recovery_path,g_recovery_path,false)==0)
            {
                editor_copy_text(g_tabs[g_active_tab].recovery,EDITOR_PATH_CAP,g_recovery_path);
                g_doc.project_raw[0]=g_doc.project_friendly[0]=0;editor_copy_text(g_doc.source_friendly,EDITOR_PATH_CAP,"Recovered artwork");g_doc.dirty=1;workspace_refresh();
            }
            else{if(g_recovery_scan)g_api->dir_close(g_recovery_scan);g_recovery_scan=0;return;}
        }
        else if(action==ACTION_MODAL_SECONDARY)g_api->file_unlink(g_recovery_path);
        else{if(g_recovery_scan)g_api->dir_close(g_recovery_scan);g_recovery_scan=0;return;}
        workspace_offer_recovery();return;
    }

    if (action == ACTION_MODAL_CANCEL ||
        ((g_modal_mode == MODAL_OVERWRITE_PROJECT || g_modal_mode == MODAL_OVERWRITE_EXPORT) &&
         action == ACTION_MODAL_SECONDARY))
    {
        uint32_t closed_mode = g_modal_mode;
        g_pending_close_after_save = 0u;
        g_close_scope=0;
        g_new_canvas=false;g_canvas_resize=false;
        hide_modal();
        if (closed_mode == MODAL_RESIZE)
        {
            layout();
            refresh_properties();
        }
        if (g_api->window_close_requested(g_window))
            (void)g_api->window_close_cancel(g_window);
        return;
    }
    if (g_modal_mode == MODAL_RESIZE)
    {
        if (action == ACTION_MODAL_PRIMARY)
            (void)apply_resize_text();
        else if (action == ACTION_MODAL_SECONDARY)
        {
            if(g_new_canvas){g_new_canvas=false;hide_modal();workspace_new(1280,720);return;}
            if(g_canvas_resize||!g_output_resize){g_canvas_resize=false;hide_modal();return;}
            g_doc.resize_w = 0u;
            g_doc.resize_h = 0u;
            document_commit();
            hide_modal();
            layout();
            refresh_properties();
            set_status("native export size restored");
        }
        return;
    }
    if (g_modal_mode == MODAL_CLOSE)
    {
        if (action == ACTION_MODAL_PRIMARY)
        {
            hide_modal();
            g_pending_close_after_save = 1u;
            if (g_doc.project_raw[0] && !editor_path_has_extension(g_doc.project_raw,".dimg"))
                execute_project_save(g_doc.project_raw, g_doc.project_friendly);
            else
                begin_dialog(DIALOG_SAVE_PROJECT);
        }
        else if (action == ACTION_MODAL_SECONDARY)
        {
            hide_modal();
            if(g_close_scope==2)g_close_accepted|=1u<<g_active_tab;
            else {workspace_clear_recovery();g_doc.dirty=0;}
            workspace_close_continue();
        }
    }
    else if (g_modal_mode == MODAL_OVERWRITE_PROJECT && action == ACTION_MODAL_PRIMARY)
    {
        hide_modal();
        execute_project_save(g_pending_raw, g_pending_friendly);
    }
    else if (g_modal_mode == MODAL_OVERWRITE_EXPORT && action == ACTION_MODAL_PRIMARY)
    {
        hide_modal();
        execute_export(g_pending_raw);
    }
}

static void process_action(uint32_t action)
{
    if (!action || (g_dragging&&action!=ACTION_UNDO&&action!=ACTION_REDO))
        return;
    if(export_locks_active()&&!(action>=ACTION_TAB_BASE&&action<ACTION_TAB_BASE+MAX_TABS)&&action!=ACTION_OPEN&&action!=ACTION_NEW)return;
    if (g_modal_mode != MODAL_NONE)
    {
        process_modal_action(action);
        return;
    }
    if(g_open_menu && !(action>=ACTION_MENU_BASE&&action<ACTION_MENU_BASE+8) && !(action>=ACTION_MENU_ITEM_BASE&&action<ACTION_MENU_ITEM_BASE+g_menu_count))workspace_menu(g_open_menu-1);
    if(action>=ACTION_MENU_ITEM_BASE&&action<ACTION_MENU_ITEM_BASE+g_menu_count)
    {
        action=g_menu_actions[action-ACTION_MENU_ITEM_BASE];
        for(uint32_t i=0;i<16;++i)show_button(&g_menu_items[i],0);g_open_menu=0;g_menu_count=0;
    }
    if(action>=600&&action<600+g_recent_colour_count){colour_apply(g_recent_colours[action-600]);workspace_refresh();return;}
    if(action>=630&&action<633){if(colour_target_available(action-630))g_colour_target=action-630;g_picker_drag=0;g_layout_w=0;workspace_refresh();return;}
    if(action>=550&&action<553){g_doc.brush_size=action==552?1:16;g_doc.brush_hardness=action==551?0:100;if(action==552){g_doc.brush_smoothing=0;g_doc.brush_spacing=1;g_doc.brush_opacity=255;}g_tool=EDITOR_TOOL_BRUSH;refresh_tool_styles();workspace_refresh();return;}
    if(action==560){g_pixel_grid=!g_pixel_grid;redraw_view_image();return;}
    if(action==581){workspace_new(1080,1080);return;}
    if(action==582){workspace_new(1080,1920);return;}
    if(action>=583&&action<=585){g_crop_ratio=action-583;g_tool=EDITOR_TOOL_CROP;refresh_tool_styles();set_status(g_crop_ratio==1?"Crop: square":g_crop_ratio==2?"Crop: 16:9":"Crop: free aspect");return;}
    if(action==594){g_doc.resample=!g_doc.resample;document_commit();set_status(g_doc.resample?"Resize sampling: smooth bilinear":"Resize sampling: nearest neighbour");return;}
    if(action==591){if(document_merge_down())set_status("Merge needs two adjacent normal paint/annotation layers. Use Flatten for effects or other blends.");refresh_properties();return;}
    if(action==592){if(document_flatten_visible())set_status("Not enough image memory to flatten.");refresh_properties();return;}
    if(action==593){if(g_doc.selected_layer>=0){uint32_t type=g_doc.layers[g_doc.selected_layer].type;if(type==EDITOR_LAYER_RECT||type==EDITOR_LAYER_ELLIPSE){if(!prepare_element_edit())return;editor_layer *l=&g_doc.layers[g_doc.selected_layer];l->filled=!l->filled;l->fill_color=g_doc.foreground;document_commit();refresh_properties();}}return;}
    if(action==590){bool dirty=g_doc.dirty;document_history_reset();g_doc.saved_history_pos=dirty?~0u:0;refresh_properties();set_status("Undo history cleared; artwork is unchanged.");return;}
    if(action==580){g_canvas_resize=true;g_output_resize=false;show_resize_modal();return;}
    if(action==647){effect_open(15);return;}
    if(action==646){g_output_resize=true;g_canvas_resize=false;show_resize_modal();return;}
    if(action==570){text_open();return;}
    if(action==530){document_add_group();refresh_properties();return;}
    if(action==531){document_select_feather(3);redraw_view_image();return;}
    if(action==532){document_select_morph(1,1);redraw_view_image();return;}
    if(action==533){document_select_morph(1,0);redraw_view_image();return;}
    if(action==534){document_select_polygon(g_lasso,g_lasso_count,shift_down()?(ctrl_down()?3:1):(ctrl_down()?2:0));g_lasso_count=0;redraw_view_image();return;}
    if(action==620){workspace_menu(8);return;}
    if(action>=640&&action<646){effect_open(action-631);return;}
    if(action>=540&&action<548){effect_open(action-539);return;}
    if(action>=520&&action<524){g_panel_page=action-520;if(g_panel_page==1)g_colour_target=colour_target_available(1)?1:0;refresh_properties();return;}
    if(action>=ACTION_TAB_BASE&&action<ACTION_TAB_BASE+MAX_TABS){tab_activate(action-ACTION_TAB_BASE);return;}
    if(action>=ACTION_MENU_BASE&&action<ACTION_MENU_BASE+8){workspace_menu(action-ACTION_MENU_BASE);return;}

    if(action>=ACTION_RECENT_BASE&&action<ACTION_RECENT_BASE+6){workspace_open(g_recent[action-ACTION_RECENT_BASE],g_recent[action-ACTION_RECENT_BASE],false);return;}
    if(action>=ACTION_THUMB_BASE&&action<ACTION_THUMB_BASE+FILM_COUNT)
    {
        uint32_t first=g_folder_index>3?g_folder_index-3:0;
        folder_navigate((int)(first+action-ACTION_THUMB_BASE)-(int)g_folder_index);return;
    }
    switch(action)
    {
    case ACTION_MODE:if(!g_doc.edit_mode)animation_freeze();else if(g_doc.render_pending)document_render_now();g_doc.edit_mode=!g_doc.edit_mode;g_slideshow=false;g_api->textbox_clear_focus();refresh_properties();return;
    case ACTION_PREVIOUS:folder_navigate(-1);return;
    case ACTION_NEXT:folder_navigate(1);return;
    case ACTION_INFO:g_show_info=!g_show_info;workspace_refresh();return;
    case ACTION_FILM:g_show_film=!g_show_film;g_layout_w=0;return;
    case ACTION_SLIDESHOW:g_slideshow=!g_slideshow;g_slide_tick=editor_now_ms();set_status(g_slideshow?"Slideshow: 5 seconds per image":"Slideshow paused");return;
    case ACTION_NEW:
        g_new_canvas=true;g_canvas_resize=g_output_resize=false;g_api->ui_dropdown_set_selected(g_size_dropdown,0);show_modal(MODAL_RESIZE,"New canvas","Choose a preset, or type Width x Height (1 to 8192).","Create","Cancel","Cancel");
        g_api->gfx_obj_set_visible(g_textbox_root,1);g_api->textbox_set_enabled(g_textbox,1);g_api->textbox_set_text(g_textbox,"1280 x 720");g_api->textbox_set_focus(g_textbox,1);return;
    case ACTION_CLOSE_TAB:g_close_scope=1;g_close_accepted=0;if(g_doc.dirty)show_modal(MODAL_CLOSE,"Unsaved Dihcasso project","Save this document before closing?","Save","Discard","Cancel");else workspace_close_continue();return;
    case ACTION_PANEL:g_show_panel=!g_show_panel;g_layout_w=0;return;
    case ACTION_NEW_LAYER:document_new_raster();refresh_properties();return;
    case ACTION_DUPLICATE:if(document_duplicate_layer())set_status("Unable to duplicate: layer or image memory limit reached.");refresh_properties();return;
    case ACTION_MASK:if(document_add_mask())set_status("Select an unlocked raster layer to add a mask.");refresh_properties();return;
    case ACTION_MASK_EDIT:g_doc.mask_edit=!g_doc.mask_edit;set_status(g_doc.mask_edit?"Painting mask: white reveals, black hides":"Painting layer pixels");return;
    case ACTION_BLEND:if(g_doc.selected_layer>=0){if(!prepare_element_edit())return;editor_layer *l=&g_doc.layers[g_doc.selected_layer];l->blend_mode=(l->blend_mode+1)%EDITOR_BLEND_COUNT;document_commit();refresh_properties();}return;
    case ACTION_DESELECT:g_lasso_count=0;document_select_none();redraw_view_image();set_status("Selection cleared.");return;
    case ACTION_INVERT:document_select_invert();redraw_view_image();set_status("Selection inverted");return;
    case ACTION_SELECTION_ALL:document_select_shape(0,0,g_doc.canvas_w-1,g_doc.canvas_h-1,0,0);redraw_view_image();return;
    case ACTION_ACTUAL:g_zoom_pct=100;g_fit_mode=0;sync_image_layout();return;
    case ACTION_HELP:show_modal(MODAL_INFO,"Dihcasso shortcuts","B brush / E eraser / M selection / W wand\nShift + gradient: radial; hold through release\nShift + brush: horizontal/vertical strokes\nShift + resize: keep proportions\nCtrl + move: grid and centre snapping\nSelection: Shift adds, Ctrl subtracts, both intersect\nSpace-drag pans; Alt-click sets clone source","Close","Close","Close");return;
    case 512:if(SACX_API_HAS(g_api,window_set_fullscreen)&&SACX_API_HAS(g_api,window_fullscreen))g_api->window_set_fullscreen(g_window,!g_api->window_fullscreen(g_window));return;
    case 510:animation_toggle();return;
    case 511:animation_step(1);return;
    case 500:animation_freeze();g_doc.edit_mode=1;paste_raster();return;
    }
    if(!g_doc.edit_mode && action!=ACTION_OPEN && action!=ACTION_EXPORT && action!=ACTION_COPY && action!=ACTION_FIT && action!=ACTION_ZOOM_IN && action!=ACTION_ZOOM_OUT && action!=ACTION_SAVE && action!=ACTION_SAVE_AS)return;
    if (action >= ACTION_TOOL_BASE && action < ACTION_TOOL_BASE + EDITOR_TOOL_COUNT)
    {
        if(g_tool!=action-ACTION_TOOL_BASE&&g_lasso_count){g_lasso_count=0;redraw_view_image();}
        g_tool = action - ACTION_TOOL_BASE;
        g_api->textbox_clear_focus();
        refresh_tool_styles();
        if (g_tool == EDITOR_TOOL_SELECT)
            set_status("Select: drag a layer or one of its handles");
        else if (g_tool == EDITOR_TOOL_CROP)
            set_status("Crop: drag the area to keep");
        else if (g_tool == EDITOR_TOOL_ADJUSTMENT)
            set_status("Adjust: click the image, then use the controls");
        else if(g_tool==EDITOR_TOOL_GRADIENT)
            set_status("Gradient creates a layer. Drag for linear; hold Shift through release for radial.");
        else if(g_tool>=EDITOR_TOOL_BRUSH)
            set_status("Paint on an unlocked raster layer. Use + Layer for separate artwork.");
        else
            set_status("Drag on the image to create the layer");
        workspace_refresh();
        update_selection_overlay();
        return;
    }
    if (action >= ACTION_LAYER_ROW_BASE && action < ACTION_LAYER_ROW_BASE + 8u)
    {
        uint32_t index = g_layer_row_base + action - ACTION_LAYER_ROW_BASE;
        if(g_panel_page==3)
        {
            index=(g_doc.history_count>8?g_doc.history_count-8:0)+action-ACTION_LAYER_ROW_BASE;
            if(index<g_doc.history_count){while(g_doc.history_pos>index)document_undo();while(g_doc.history_pos<index)document_redo();document_render_now();g_view_base_valid=false;sync_image_layout();update_selection_overlay();refresh_properties();}return;
        }
        if (index < g_doc.layer_count)
        {
            g_doc.selected_layer = (int32_t)index;
            refresh_properties();
        }
        return;
    }
    switch (action)
    {
    case ACTION_OPEN: begin_dialog(DIALOG_OPEN); break;
    case ACTION_SAVE:
        if (g_doc.project_raw[0] && !editor_path_has_extension(g_doc.project_raw,".dimg"))
            execute_project_save(g_doc.project_raw, g_doc.project_friendly);
        else
            begin_dialog(DIALOG_SAVE_PROJECT);
        break;
    case ACTION_SAVE_AS: begin_dialog(DIALOG_SAVE_PROJECT); break;
    case ACTION_EXPORT:
        {char quality[16]={};editor_append_uint(quality,sizeof(quality),g_export_quality);g_api->textbox_set_text(g_quality_box,quality);}
        show_modal(MODAL_EXPORT_SETTINGS,"Export image","Format\n\n\n\n\nJPEG quality       Background (RGB hex)","Export...","Cancel","Cancel");break;
    case ACTION_COPY: copy_flattened(); break;
    case ACTION_UNDO:
        if(g_dragging){cancel_tool_drag();return;}
        if(document_undo()){document_render_now();g_view_base_valid=false;sync_image_layout();update_selection_overlay();}
        refresh_properties();
        break;
    case ACTION_REDO:
        if(g_dragging){cancel_tool_drag();return;}
        if(document_redo()){document_render_now();g_view_base_valid=false;sync_image_layout();update_selection_overlay();}
        refresh_properties();
        break;
    case ACTION_ZOOM_OUT:
        g_fit_mode = 0u; g_zoom_pct = clamp_zoom(g_zoom_pct * 80u / 100u); sync_image_layout(); break;
    case ACTION_ZOOM_IN:
        g_fit_mode = 0u; g_zoom_pct = clamp_zoom(g_zoom_pct * 125u / 100u); sync_image_layout(); break;
    case ACTION_FIT: g_fit_mode = 1u; sync_image_layout(); break;
    case ACTION_ROTATE:
        g_doc.rotation = (g_doc.rotation + 90u) % 360u; document_commit(); break;
    case ACTION_FLIP_X:
        g_doc.flip_x = !g_doc.flip_x; document_commit(); break;
    case ACTION_FLIP_Y:
        g_doc.flip_y = !g_doc.flip_y; document_commit(); break;
    case ACTION_RESIZE:
        g_canvas_resize=g_output_resize=false;show_resize_modal(); break;
    default:
        apply_property_delta(action);
        break;
    }
}

static void text_submit(uint32_t textbox, const char *text, void *user)
{
    if(project_io_active())return;
    (void)textbox;
    (void)user;
    if(g_modal_mode==MODAL_EFFECT){effect_modal_action(ACTION_MODAL_PRIMARY);return;}
    if (g_modal_mode == MODAL_RESIZE)
    {
        (void)apply_resize_text();
        return;
    }
    if(g_modal_mode!=MODAL_NONE)return;
    if (g_doc.selected_layer >= 0 && (uint32_t)g_doc.selected_layer < g_doc.layer_count &&
        g_doc.layers[g_doc.selected_layer].type == EDITOR_LAYER_TEXT)
    {
        if(!prepare_element_edit())return;
        editor_copy_text(g_doc.layers[g_doc.selected_layer].text,
                         sizeof(g_doc.layers[g_doc.selected_layer].text), text);
        document_commit();
        document_render_now();
        refresh_properties();
    }
}

static void cancel_tool_drag(void)
{
    document_cancel_pixels();
    if(g_creating_layer&&g_doc.selected_layer==(int32_t)g_doc.layer_count-1)
    {
        editor_layer *l=&g_doc.layers[g_doc.selected_layer];
        editor_layer removed=*l;
        if(l->type==EDITOR_LAYER_PEN||l->type==EDITOR_LAYER_HIGHLIGHTER)g_doc.point_count=l->point_start;
        --g_doc.layer_count;g_doc.selected_layer=g_doc.layer_count?(int32_t)g_doc.layer_count-1:-1;
        document_release_layer_assets(&removed);
    }
    else if(g_tool==EDITOR_TOOL_SELECT&&g_doc.selected_layer>=0)g_doc.layers[g_doc.selected_layer]=g_drag_original_layer;
    document_cancel_scoped_edit(&g_drag_scope);
    g_dragging=g_resizing=g_drag_changed=g_creating_layer=g_panning=0;g_lasso_count=0;g_snap_x=g_snap_y=-1;
    g_resize_handle=RESIZE_HANDLE_NONE;document_request_render();document_render_now();refresh_properties();redraw_view_image();
}

static void handle_shortcuts(void)
{
    if (g_modal_mode != MODAL_NONE || g_open_menu || (g_api->dialog_active && g_api->dialog_active()))
        return;
    if(g_api->textbox_focused(g_textbox))return;
    for(uint32_t i=0;i<FIELD_COUNT;++i)if(g_api->textbox_focused(g_fields[i]))return;
    if(g_dragging&&g_api->input_key_pressed(SACX_KEY_ESCAPE)){cancel_tool_drag();return;}
    if (ctrl_down())
    {
        if(g_api->input_key_pressed(SACX_KEY_W))g_pending_action=ACTION_CLOSE_TAB;
        else if(g_api->input_key_pressed(SACX_KEY_N))g_pending_action=ACTION_NEW;
        else if(g_api->input_key_pressed(SACX_KEY_A)&&g_doc.edit_mode)g_pending_action=ACTION_SELECTION_ALL;
        else if(g_api->input_key_pressed(SACX_KEY_D)&&g_doc.edit_mode)g_pending_action=ACTION_DESELECT;
        else if (g_api->input_key_pressed(SACX_KEY_O)) g_pending_action = ACTION_OPEN;
        else if (g_api->input_key_pressed(SACX_KEY_S)) g_pending_action = shift_down() ? ACTION_SAVE_AS : ACTION_SAVE;
        else if (g_api->input_key_pressed(SACX_KEY_E)) g_pending_action = ACTION_EXPORT;
        else if (g_api->input_key_pressed(SACX_KEY_Z)) g_pending_action = shift_down()?ACTION_REDO:ACTION_UNDO;
        else if (g_api->input_key_pressed(SACX_KEY_Y)) g_pending_action = ACTION_REDO;
        else if (g_api->input_key_pressed(SACX_KEY_C)) g_pending_action = ACTION_COPY;
        else if (g_api->input_key_pressed(SACX_KEY_V)) g_pending_action=500;
        return;
    }
    if(!g_doc.edit_mode)
    {
        if(g_api->input_key_pressed(SACX_KEY_LEFT))g_pending_action=ACTION_PREVIOUS;
        if(g_api->input_key_pressed(SACX_KEY_RIGHT))g_pending_action=ACTION_NEXT;
        if(g_api->input_key_pressed(SACX_KEY_E))g_pending_action=ACTION_MODE;
        if(g_api->input_key_pressed(SACX_KEY_SPACE))g_pending_action=510;
    }
    else
    {
        if(g_api->input_key_pressed(SACX_KEY_ENTER)&&g_tool==EDITOR_TOOL_POLYGON)g_pending_action=534;
        if(g_api->input_key_pressed(SACX_KEY_B))g_pending_action=ACTION_TOOL_BASE+EDITOR_TOOL_BRUSH;
        if(g_api->input_key_pressed(SACX_KEY_E))g_pending_action=ACTION_TOOL_BASE+EDITOR_TOOL_ERASER;
        if(g_api->input_key_pressed(SACX_KEY_M))g_pending_action=ACTION_TOOL_BASE+EDITOR_TOOL_RECT_SELECT;
        if(g_api->input_key_pressed(SACX_KEY_W))g_pending_action=ACTION_TOOL_BASE+EDITOR_TOOL_WAND;
        if(g_api->input_key_pressed(SACX_KEY_I))g_pending_action=ACTION_TOOL_BASE+EDITOR_TOOL_EYEDROPPER;
        if(g_api->input_key_pressed(SACX_KEY_TAB))g_pending_action=ACTION_PANEL;
        if(g_api->input_key_pressed(SACX_KEY_DELETE))g_pending_action=ACTION_LAYER_DELETE;
    }
    if(g_api->input_key_pressed(SACX_KEY_F11))g_pending_action=512;
    if(g_api->input_key_pressed(SACX_KEY_ESCAPE)){if(SACX_API_HAS(g_api,window_set_fullscreen))g_api->window_set_fullscreen(g_window,0);g_slideshow=false;g_lasso_count=0;if(g_doc.edit_mode)g_pending_action=ACTION_DESELECT;}
    if(g_api->input_key_pressed(SACX_KEY_1))g_pending_action=ACTION_ACTUAL;
    if (g_api->input_key_pressed(SACX_KEY_F))
        g_pending_action = ACTION_FIT;
    if (g_api->input_key_pressed(SACX_KEY_EQUAL) || g_api->input_key_pressed(SACX_KEY_KP_PLUS))
        g_pending_action = ACTION_ZOOM_IN;
    if (g_api->input_key_pressed(SACX_KEY_MINUS) || g_api->input_key_pressed(SACX_KEY_KP_MINUS))
        g_pending_action = ACTION_ZOOM_OUT;
}

static void begin_tool_drag(int32_t doc_x, int32_t doc_y)
{
    g_shape_preview=false;
    g_drag_scope={};
    g_snap_x=g_snap_y=-1;
    g_drag_start_doc_x = g_last_doc_x = doc_x;
    g_drag_start_doc_y = g_last_doc_y = doc_y;
    g_resizing = 0u;
    g_drag_changed = 0u;
    g_creating_layer = 0u;
    g_resize_handle = RESIZE_HANDLE_NONE;
    if(g_tool>=EDITOR_TOOL_BRUSH)
    {
        if(g_tool==EDITOR_TOOL_LASSO){g_lasso_count=1;g_lasso[0]=(editor_point){doc_x,doc_y};g_dragging=1;return;}
        if(g_tool==EDITOR_TOOL_POLYGON){if(g_lasso_count<1024)g_lasso[g_lasso_count++]=(editor_point){doc_x,doc_y};g_polygon_hover_x=doc_x;g_polygon_hover_y=doc_y;redraw_view_image();set_status("Polygon selection: click corners, then press Enter.");return;}
        if(g_tool==EDITOR_TOOL_EYEDROPPER){document_render_now();g_doc.foreground=g_doc.preview_pixels[(uint64_t)doc_y*g_doc.preview_stride+doc_x];recent_colour_add(g_doc.foreground);workspace_refresh();return;}
        if(g_tool==EDITOR_TOOL_FILL){if(document_fill(doc_x,doc_y,24))set_status("Fill failed: select a raster layer or reduce document size.");refresh_properties();return;}
        if(g_tool==EDITOR_TOOL_WAND){document_wand(doc_x,doc_y,24);redraw_view_image();set_status("Contiguous colour selected");return;}
        if((g_tool==EDITOR_TOOL_CLONE||g_tool==EDITOR_TOOL_HEAL))
        {
            if(g_api->input_key_down(SACX_KEY_LALT)||g_api->input_key_down(SACX_KEY_RALT)){g_clone_x=doc_x;g_clone_y=doc_y;g_clone_set=true;set_status("Clone source set");return;}
            if(!g_clone_set){set_status("Alt-click to choose the clone source first.");return;}
            g_clone_dx=g_clone_x-doc_x;g_clone_dy=g_clone_y-doc_y;
        }
        g_dragging=1;g_drag_changed=1;
        if(g_tool==EDITOR_TOOL_BRUSH||g_tool==EDITOR_TOOL_ERASER||(g_tool==EDITOR_TOOL_CLONE||g_tool==EDITOR_TOOL_HEAL))
        {if(document_paint(doc_x,doc_y,doc_x,doc_y,g_tool==EDITOR_TOOL_ERASER,g_clone_dx,g_clone_dy,g_tool==EDITOR_TOOL_HEAL?2:g_tool==EDITOR_TOOL_CLONE?1:0)){g_dragging=0;set_status("Unable to paint: select an unlocked raster layer.");}}
        return;
    }
    if (g_tool == EDITOR_TOOL_SELECT)
    {
        int32_t handle = selected_resize_handle_at(doc_x, doc_y);
        if (handle != RESIZE_HANDLE_NONE)
        {
            if(document_layer_locked(&g_doc.layers[g_doc.selected_layer])){set_status("Unlock the layer or its parent group before transforming it.");return;}
            if(document_begin_scoped_edit(&g_drag_scope)){set_status("Unable to transform within the selection.");return;}
            g_dragging = 1u;
            g_resizing = 1u;
            g_resize_handle = handle;
            g_drag_original_layer = g_doc.layers[g_doc.selected_layer];
            return;
        }
        g_doc.selected_layer = document_hit_test(doc_x, doc_y);
        refresh_properties();
        g_dragging = g_doc.selected_layer >= 0 &&
                     !document_layer_locked(&g_doc.layers[g_doc.selected_layer]);
        if (g_dragging)
        {if(document_begin_scoped_edit(&g_drag_scope)){g_dragging=0;set_status("Unable to move within the selection.");return;}g_drag_original_layer = g_doc.layers[g_doc.selected_layer];g_panel_page=2;}
        return;
    }
    if (g_tool == EDITOR_TOOL_CROP)
    {
        g_dragging = 1u;
        return;
    }
    if (g_tool == EDITOR_TOOL_ADJUSTMENT)
    {
        if (document_add_layer(EDITOR_LAYER_ADJUSTMENT) >= 0)
        {
            document_commit();
            document_render_now();
        }
        refresh_properties();
        return;
    }
    uint32_t layer_type = EDITOR_LAYER_RECT;
    switch (g_tool)
    {
    case EDITOR_TOOL_TEXT: layer_type = EDITOR_LAYER_TEXT; break;
    case EDITOR_TOOL_ARROW: layer_type = EDITOR_LAYER_ARROW; break;
    case EDITOR_TOOL_RECT: layer_type = EDITOR_LAYER_RECT; break;
    case EDITOR_TOOL_ELLIPSE: layer_type = EDITOR_LAYER_ELLIPSE; break;
    case EDITOR_TOOL_PEN: layer_type = EDITOR_LAYER_PEN; break;
    case EDITOR_TOOL_HIGHLIGHTER: layer_type = EDITOR_LAYER_HIGHLIGHTER; break;
    case EDITOR_TOOL_BLUR: layer_type = EDITOR_LAYER_BLUR; break;
    case EDITOR_TOOL_PIXELATE: layer_type = EDITOR_LAYER_PIXELATE; break;
    case EDITOR_TOOL_REDACT: layer_type = EDITOR_LAYER_REDACT; break;
    default: return;
    }
    int index = document_add_layer(layer_type);
    if (index < 0)
        return;
    g_panel_page=2;g_panel_scroll[2]=0;
    editor_layer *layer = &g_doc.layers[index];
    if(tool_width_slot(g_tool)<EDITOR_TOOL_COUNT){layer->stroke=tool_width_value(g_tool);layer->opacity=tool_alpha_value(g_tool);}
    if(layer_uses_color(layer_type))layer->color=g_doc.foreground;
    g_creating_layer = 1u;
    layer->x0 = layer->x1 = doc_x;
    layer->y0 = layer->y1 = doc_y;
    if (layer_type == EDITOR_LAYER_TEXT)
    {
        layer->x1 = doc_x + 120;
        layer->y1 = doc_y + 32;
        document_commit();
        document_render_now();
        refresh_properties();
        text_open();
        g_creating_layer = 0u;
        return;
    }
    if (layer_type == EDITOR_LAYER_PEN || layer_type == EDITOR_LAYER_HIGHLIGHTER)
    {
        if (g_doc.point_count >= EDITOR_MAX_POINTS)
        {
            --g_doc.layer_count;
            g_doc.selected_layer = g_doc.layer_count ? (int32_t)g_doc.layer_count - 1 : -1;
            return;
        }
        layer->point_start = g_doc.point_count;
        layer->point_count = 1u;
        g_doc.points[g_doc.point_count++] = (editor_point){doc_x, doc_y};
    }
    g_dragging = 1u;
    g_shape_preview=document_begin_shape_preview()!=0;
    refresh_properties();
}

static void request_drag_damage(const editor_layer &before,const editor_layer &after,int32_t ax,int32_t ay,int32_t bx,int32_t by)
{
    if(after.type==EDITOR_LAYER_TEXT||after.type==EDITOR_LAYER_ARROW||after.angle){document_request_render_rect(0,0,g_doc.canvas_w,g_doc.canvas_h);return;}
    int32_t x0=0,y0=0,x1=0,y1=0;int32_t pad=(int32_t)(before.stroke>after.stroke?before.stroke:after.stroke)+3;
    if(g_creating_layer&&(after.type==EDITOR_LAYER_PEN||after.type==EDITOR_LAYER_HIGHLIGHTER))
    {x0=ax<bx?ax:bx;x1=ax>bx?ax:bx;y0=ay<by?ay:by;y1=ay>by?ay:by;}
    else
    {
        auto bounds=[&](const editor_layer &l,int32_t &a,int32_t &b,int32_t &c,int32_t &d){
            const editor_layer &o=g_drag_original_layer;
            if(g_tool==EDITOR_TOOL_SELECT&&o.bounds_valid){
                auto mx=[&](int32_t v){return o.x1!=o.x0?l.x0+(int32_t)((int64_t)(v-o.x0)*(l.x1-l.x0)/(o.x1-o.x0)):v+l.x0-o.x0;};
                auto my=[&](int32_t v){return o.y1!=o.y0?l.y0+(int32_t)((int64_t)(v-o.y0)*(l.y1-l.y0)/(o.y1-o.y0)):v+l.y0-o.y0;};
                a=mx(o.visible_x0);c=mx(o.visible_x1);b=my(o.visible_y0);d=my(o.visible_y1);
            }else{a=l.x0;b=l.y0;c=l.x1;d=l.y1;}
            if(a>c){int32_t t=a;a=c;c=t;}if(b>d){int32_t t=b;b=d;d=t;}
        };
        int32_t a,b,c,d;bounds(before,x0,y0,x1,y1);bounds(after,a,b,c,d);if(a<x0)x0=a;if(b<y0)y0=b;if(c>x1)x1=c;if(d>y1)y1=d;
    }
    document_request_render_rect(x0-pad,y0-pad,(uint32_t)(x1-x0+1+2*pad),(uint32_t)(y1-y0+1+2*pad));
}

static void update_tool_drag(int32_t doc_x, int32_t doc_y)
{
    if (!g_dragging)
        return;
    if(g_tool<EDITOR_TOOL_BRUSH&&doc_x==g_last_doc_x&&doc_y==g_last_doc_y)return;
    editor_layer before={};if(g_doc.selected_layer>=0)before=g_doc.layers[g_doc.selected_layer];
    int32_t previous_x=g_last_doc_x,previous_y=g_last_doc_y;
    if(g_tool==EDITOR_TOOL_CROP&&(g_crop_ratio||shift_down()))
    {
        int32_t dx=doc_x-g_drag_start_doc_x,dy=doc_y-g_drag_start_doc_y;
        int32_t aw=dx<0?-dx:dx,ah=dy<0?-dy:dy;uint32_t rw=g_crop_ratio==2?16:1,rh=g_crop_ratio==2?9:1;
        if((int64_t)aw*rh>(int64_t)ah*rw)aw=(int32_t)((int64_t)ah*rw/rh);else ah=(int32_t)((int64_t)aw*rh/rw);
        doc_x=g_drag_start_doc_x+(dx<0?-aw:aw);doc_y=g_drag_start_doc_y+(dy<0?-ah:ah);
    }
    if (doc_x != g_last_doc_x || doc_y != g_last_doc_y)
        g_drag_changed = 1u;
    if(g_tool>=EDITOR_TOOL_BRUSH)
    {
        if(g_tool==EDITOR_TOOL_LASSO&&g_lasso_count&&g_lasso_count<1024)
        {
            editor_point previous=g_lasso[g_lasso_count-1];
            if(previous.x!=doc_x||previous.y!=doc_y)g_lasso[g_lasso_count++]=(editor_point){doc_x,doc_y};
        }
        if(g_tool==EDITOR_TOOL_BRUSH||g_tool==EDITOR_TOOL_ERASER||(g_tool==EDITOR_TOOL_CLONE||g_tool==EDITOR_TOOL_HEAL))
        {
            if(shift_down())
            {
                int32_t dx=doc_x-g_drag_start_doc_x,dy=doc_y-g_drag_start_doc_y;
                if((dx<0?-dx:dx)>(dy<0?-dy:dy))doc_y=g_drag_start_doc_y;else doc_x=g_drag_start_doc_x;
            }
            uint32_t smoothing=g_doc.brush_smoothing;
            int32_t nx=(int32_t)(((int64_t)g_last_doc_x*smoothing+(int64_t)doc_x*(100-smoothing))/100);
            int32_t ny=(int32_t)(((int64_t)g_last_doc_y*smoothing+(int64_t)doc_y*(100-smoothing))/100);
            if(nx==g_last_doc_x&&doc_x!=nx)nx+=doc_x>nx?1:-1;
            if(ny==g_last_doc_y&&doc_y!=ny)ny+=doc_y>ny?1:-1;
            doc_x=nx;doc_y=ny;
            if(document_paint(g_last_doc_x,g_last_doc_y,doc_x,doc_y,g_tool==EDITOR_TOOL_ERASER,g_clone_dx,g_clone_dy,g_tool==EDITOR_TOOL_HEAL?2:g_tool==EDITOR_TOOL_CLONE?1:0))
            {g_dragging=0;set_status("Stroke cancelled: pixel history is full or memory is unavailable.");}
        }
        g_last_doc_x=doc_x;g_last_doc_y=doc_y;
        if(g_tool==EDITOR_TOOL_LASSO||g_tool==EDITOR_TOOL_RECT_SELECT||g_tool==EDITOR_TOOL_ELLIPSE_SELECT||g_tool==EDITOR_TOOL_GRADIENT)redraw_view_image();return;
    }
    if (g_tool == EDITOR_TOOL_SELECT)
    {
        editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
        if (g_resizing)
        {
            if (g_resize_handle == RESIZE_HANDLE_ARROW_START)
            {
                layer->x0 = doc_x;
                layer->y0 = doc_y;
            }
            else if (g_resize_handle == RESIZE_HANDLE_ARROW_END)
            {
                layer->x1 = doc_x;
                layer->y1 = doc_y;
            }
            else
            {
                int32_t x0 = g_drag_original_layer.x0 < g_drag_original_layer.x1
                                 ? g_drag_original_layer.x0 : g_drag_original_layer.x1;
                int32_t y0 = g_drag_original_layer.y0 < g_drag_original_layer.y1
                                 ? g_drag_original_layer.y0 : g_drag_original_layer.y1;
                int32_t x1 = g_drag_original_layer.x0 > g_drag_original_layer.x1
                                 ? g_drag_original_layer.x0 : g_drag_original_layer.x1;
                int32_t y1 = g_drag_original_layer.y0 > g_drag_original_layer.y1
                                 ? g_drag_original_layer.y0 : g_drag_original_layer.y1;
                document_visible_bounds(&g_drag_original_layer,&x0,&y0,&x1,&y1);
                if (g_resize_handle == RESIZE_HANDLE_TOP_LEFT)
                {
                    layer->x0 = doc_x; layer->y0 = doc_y;
                    layer->x1 = x1; layer->y1 = y1;
                }
                else if (g_resize_handle == RESIZE_HANDLE_TOP_RIGHT)
                {
                    layer->x0 = x0; layer->y0 = doc_y;
                    layer->x1 = doc_x; layer->y1 = y1;
                }
                else if (g_resize_handle == RESIZE_HANDLE_BOTTOM_LEFT)
                {
                    layer->x0 = doc_x; layer->y0 = y0;
                    layer->x1 = x1; layer->y1 = doc_y;
                }
                else
                {
                    layer->x0 = x0; layer->y0 = y0;
                    layer->x1 = doc_x; layer->y1 = doc_y;
                }
                if(shift_down())
                {
                    int32_t ow=x1-x0+1,oh=y1-y0+1;
                    int32_t nw=layer->x1-layer->x0+1;if(ow>0&&oh>0&&nw>0)layer->y1=layer->y0+(int32_t)((int64_t)nw*oh/ow)-1;
                }
                int32_t nx0=layer->x0,ny0=layer->y0,nx1=layer->x1,ny1=layer->y1;
                auto mx=[&](int32_t v){return nx0+(int32_t)((int64_t)(v-x0)*(nx1-nx0)/(x1!=x0?x1-x0:1));};
                auto my=[&](int32_t v){return ny0+(int32_t)((int64_t)(v-y0)*(ny1-ny0)/(y1!=y0?y1-y0:1));};
                layer->x0=mx(g_drag_original_layer.x0);layer->x1=mx(g_drag_original_layer.x1);layer->y0=my(g_drag_original_layer.y0);layer->y1=my(g_drag_original_layer.y1);
                if(layer->type==EDITOR_LAYER_PEN||layer->type==EDITOR_LAYER_HIGHLIGHTER){int64_t sx=(int64_t)(nx1-nx0)*65536/(x1!=x0?x1-x0:1),sy=(int64_t)(ny1-ny0)*65536/(y1!=y0?y1-y0:1);if(sx<0)sx=-sx;if(sy<0)sy=-sy;uint32_t width=(uint32_t)(g_drag_original_layer.stroke*(sx+sy)/131072);layer->stroke=width<1?1:width>512?512:width;}
            }
        }
        else
        {
            int32_t dx = doc_x - g_last_doc_x;
            int32_t dy = doc_y - g_last_doc_y;
            g_snap_x=g_snap_y=-1;
            if(ctrl_down())
            {
                dx=((layer->x0+dx+4)/8)*8-layer->x0;dy=((layer->y0+dy+4)/8)*8-layer->y0;
                int32_t cx=(layer->x0+layer->x1)/2,cy=(layer->y0+layer->y1)/2;
                int32_t ex=cx+dx-(int32_t)g_doc.canvas_w/2,ey=cy+dy-(int32_t)g_doc.canvas_h/2;
                if(ex>=-4&&ex<=4){dx=(int32_t)g_doc.canvas_w/2-cx;g_snap_x=(int32_t)g_doc.canvas_w/2;}
                if(ey>=-4&&ey<=4){dy=(int32_t)g_doc.canvas_h/2-cy;g_snap_y=(int32_t)g_doc.canvas_h/2;}
            }
            layer->x0 += dx; layer->x1 += dx;
            layer->y0 += dy; layer->y1 += dy;
            if (layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER)
            {layer->point_dx+=dx;layer->point_dy+=dy;}

        }
    }
    else if (g_tool == EDITOR_TOOL_CROP)
    {
        g_last_doc_x = doc_x;
        g_last_doc_y = doc_y;
        update_selection_overlay();
        return;
    }
    else if (g_doc.selected_layer >= 0)
    {
        editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
        layer->x1 = doc_x;
        layer->y1 = doc_y;
        if ((layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER) &&
            g_doc.point_count < EDITOR_MAX_POINTS)
        {
            editor_point *last = &g_doc.points[layer->point_start + layer->point_count - 1u];
            if (last->x != doc_x || last->y != doc_y)
            {
                g_doc.points[g_doc.point_count++] = (editor_point){doc_x, doc_y};
                ++layer->point_count;
            }
        }
    }
    g_last_doc_x = doc_x;
    g_last_doc_y = doc_y;
    if(g_doc.selected_layer>=0&&(g_tool==EDITOR_TOOL_SELECT||layer_previews_live(g_doc.layers[g_doc.selected_layer].type)))
    {
        if(g_shape_preview&&!g_doc.render_pending)document_update_shape_preview(&before);
        else
        {
            g_shape_preview=false;
            request_drag_damage(before,g_doc.layers[g_doc.selected_layer],previous_x,previous_y,doc_x,doc_y);
            (void)document_render_step(128u);
        }
    }
    update_selection_overlay();
    if(g_tool==EDITOR_TOOL_SELECT||g_creating_layer)redraw_view_image();
}

static void finish_tool_drag(int32_t doc_x, int32_t doc_y)
{
    if (!g_dragging)
        return;
    if(g_tool>=EDITOR_TOOL_BRUSH)
    {
        uint32_t smoothing=g_doc.brush_smoothing;g_doc.brush_smoothing=0;update_tool_drag(doc_x,doc_y);g_doc.brush_smoothing=smoothing;
        if(g_tool==EDITOR_TOOL_LASSO){document_select_polygon(g_lasso,g_lasso_count,shift_down()?(ctrl_down()?3:1):(ctrl_down()?2:0));g_lasso_count=0;}
        else if(g_tool==EDITOR_TOOL_RECT_SELECT||g_tool==EDITOR_TOOL_ELLIPSE_SELECT)
            document_select_shape(g_drag_start_doc_x,g_drag_start_doc_y,doc_x,doc_y,g_tool==EDITOR_TOOL_ELLIPSE_SELECT,shift_down()?(ctrl_down()?3:1):(ctrl_down()?2:0));
        else if(g_tool==EDITOR_TOOL_GRADIENT){if(document_gradient(g_drag_start_doc_x,g_drag_start_doc_y,doc_x,doc_y,shift_down()))set_status("Gradient failed: not enough image memory or layer capacity.");else {g_panel_page=0;set_status(shift_down()?"Radial gradient layer created.":"Linear gradient layer created.");}}
        else if(g_doc.pending_patches){document_commit(1);}
        g_dragging=0;g_drag_changed=0;refresh_properties();redraw_view_image();return;
    }
    update_tool_drag(doc_x, doc_y);
    g_snap_x=g_snap_y=-1;
    if(g_tool==EDITOR_TOOL_CROP){doc_x=g_last_doc_x;doc_y=g_last_doc_y;}
    if (!g_drag_changed)
    {
        document_cancel_scoped_edit(&g_drag_scope);
        if (g_creating_layer && g_doc.layer_count &&
            g_doc.selected_layer == (int32_t)g_doc.layer_count - 1)
        {
            editor_layer *layer = &g_doc.layers[g_doc.selected_layer];
            if ((layer->type == EDITOR_LAYER_PEN || layer->type == EDITOR_LAYER_HIGHLIGHTER) &&
                layer->point_start <= g_doc.point_count)
                g_doc.point_count = layer->point_start;
            --g_doc.layer_count;
            g_doc.selected_layer = g_doc.layer_count ? (int32_t)g_doc.layer_count - 1 : -1;
        }
        g_dragging = 0u;
        g_resizing = 0u;
        g_creating_layer = 0u;
        g_resize_handle = RESIZE_HANDLE_NONE;
        refresh_properties();
        return;
    }
    if (g_tool == EDITOR_TOOL_CROP)
    {
        int32_t x0 = g_drag_start_doc_x < doc_x ? g_drag_start_doc_x : doc_x;
        int32_t y0 = g_drag_start_doc_y < doc_y ? g_drag_start_doc_y : doc_y;
        int32_t x1 = g_drag_start_doc_x > doc_x ? g_drag_start_doc_x : doc_x;
        int32_t y1 = g_drag_start_doc_y > doc_y ? g_drag_start_doc_y : doc_y;
        if (x0 < 0) x0 = 0;
        if (y0 < 0) y0 = 0;
        if (x1 >= (int32_t)g_doc.canvas_w) x1 = (int32_t)g_doc.canvas_w - 1;
        if (y1 >= (int32_t)g_doc.canvas_h) y1 = (int32_t)g_doc.canvas_h - 1;
        if (x1 > x0 && y1 > y0)
        {
            g_doc.crop_x = x0;
            g_doc.crop_y = y0;
            g_doc.crop_w = (uint32_t)(x1 - x0 + 1);
            g_doc.crop_h = (uint32_t)(y1 - y0 + 1);
            document_commit();
            document_render_now();
            char crop_status[64];
            crop_status[0] = 0;
            editor_append_text(crop_status, sizeof(crop_status), "crop ");
            editor_append_uint(crop_status, sizeof(crop_status), g_doc.crop_w);
            editor_append_text(crop_status, sizeof(crop_status), " x ");
            editor_append_uint(crop_status, sizeof(crop_status), g_doc.crop_h);
            set_status(crop_status);
        }
    }
    else
    {
        // Live tools already requested their damage. Region effects intentionally
        // show only a guide during the drag and start composition on release.
        if(g_doc.selected_layer>=0&&!layer_previews_live(g_doc.layers[g_doc.selected_layer].type)&&g_tool!=EDITOR_TOOL_SELECT)
        {
            const editor_layer &l=g_doc.layers[g_doc.selected_layer];
            request_drag_damage(l,l,l.x0,l.y0,l.x1,l.y1);
        }
        document_commit(1);
        if (g_doc.selected_layer >= 0 && (uint32_t)g_doc.selected_layer < g_doc.layer_count)
        {
            uint32_t type = g_doc.layers[g_doc.selected_layer].type;
            if (type == EDITOR_LAYER_BLUR)
                set_status("blur applied");
            else if (type == EDITOR_LAYER_PIXELATE)
                set_status("pixelate applied");
            else if (type == EDITOR_LAYER_REDACT)
                set_status("redaction applied");
        }
    }
    g_dragging = 0u;
    g_resizing = 0u;
    g_drag_changed = 0u;
    g_creating_layer = 0u;
    g_resize_handle = RESIZE_HANDLE_NONE;
    g_drag_scope.split=0;
    refresh_properties();
}

static void handle_mouse(void)
{
    sacx_mouse_state mouse;
    if (!g_doc.canvas_w || g_open_menu || g_modal_mode != MODAL_NONE ||
        (g_api->dialog_active && g_api->dialog_active()) ||
        g_api->mouse_get_state(&mouse) != 0)
        return;
    if(workspace_mouse(mouse)){g_previous_buttons=mouse.buttons;return;}
    uint8_t left = mouse.buttons & 0x01u;
    uint8_t middle = mouse.buttons & 0x04u;
    uint8_t old_left = g_previous_buttons & 0x01u;
    uint8_t old_middle = g_previous_buttons & 0x04u;
    int inside = point_in_canvas(mouse.x, mouse.y);

    if (mouse.wheel && inside)
        zoom_about(mouse.x, mouse.y, mouse.wheel > 0 ? g_zoom_pct * 125u / 100u : g_zoom_pct * 80u / 100u);

    if ((middle && !old_middle && inside) || (left && !old_left && inside && (space_down() || !g_doc.edit_mode)))
    {
        g_panning = 1u;
        g_last_mouse_x = mouse.x;
        g_last_mouse_y = mouse.y;
        (void)g_api->mouse_set_cursor(SACX_MOUSE_CURSOR_MOVE);
    }
    if (g_panning && (middle || (left && (space_down() || !g_doc.edit_mode))))
    {
        g_fit_mode = 0u;
        g_image_x += mouse.x - g_last_mouse_x;
        g_image_y += mouse.y - g_last_mouse_y;
        g_last_mouse_x = mouse.x;
        g_last_mouse_y = mouse.y;
        clamp_pan();
        sync_image_layout();
    }
    else if (g_panning)
    {
        g_panning = 0u;
        (void)g_api->mouse_set_cursor(SACX_MOUSE_CURSOR_ARROW);
    }

    if (!g_panning && g_doc.edit_mode)
    {
        int32_t doc_x = 0;
        int32_t doc_y = 0;
        int have_doc = screen_to_document(mouse.x, mouse.y, &doc_x, &doc_y);
        if(!have_doc&&inside&&g_tool!=EDITOR_TOOL_SELECT&&g_tool!=EDITOR_TOOL_CROP&&g_tool!=EDITOR_TOOL_EYEDROPPER&&g_tool!=EDITOR_TOOL_FILL&&g_tool!=EDITOR_TOOL_WAND)have_doc=screen_to_document_clamped(mouse.x,mouse.y,&doc_x,&doc_y);
        if(g_tool==EDITOR_TOOL_POLYGON&&g_lasso_count&&have_doc&&(doc_x!=g_polygon_hover_x||doc_y!=g_polygon_hover_y))
        {g_polygon_hover_x=doc_x;g_polygon_hover_y=doc_y;redraw_view_image();}
        if (left && !old_left && have_doc)
            begin_tool_drag(doc_x, doc_y);
        else if (left && g_dragging)
        {
            if (screen_to_document_clamped(mouse.x, mouse.y, &doc_x, &doc_y))
                update_tool_drag(doc_x, doc_y);
        }
        else if (!left && old_left && g_dragging)
        {
            if (!screen_to_document_clamped(mouse.x, mouse.y, &doc_x, &doc_y))
            {
                doc_x = g_last_doc_x;
                doc_y = g_last_doc_y;
            }
            finish_tool_drag(doc_x, doc_y);
        }
        if (inside && !left)
        {
            uint32_t cursor = SACX_MOUSE_CURSOR_CROSS;
            if (g_tool == EDITOR_TOOL_SELECT)
            {
                int32_t handle = have_doc ? selected_resize_handle_at(doc_x, doc_y) : RESIZE_HANDLE_NONE;
                cursor = cursor_for_resize_handle(handle);
                if (handle == RESIZE_HANDLE_NONE && have_doc &&
                    document_hit_test(doc_x, doc_y) == g_doc.selected_layer)
                    cursor = SACX_MOUSE_CURSOR_MOVE;
            }
            (void)g_api->mouse_set_cursor(cursor);
        }
    }
    g_previous_buttons = mouse.buttons;
}

static void handle_close_request(void)
{
    if (g_export_busy || g_dragging || !g_api->window_close_requested(g_window) || g_modal_mode != MODAL_NONE)
        return;
    if(g_close_scope!=2)g_close_accepted=0;
    g_close_scope=2;
    workspace_close_continue();
}

static const char *g_ui_failure = "Dihcasso UI: initialization failed";
static int ui_fail(const char *stage)
{
    g_ui_failure=stage;
    if (g_api && g_api->log)
        g_api->log(stage);
    return -1;
}

static int create_ui(void)
{
    for(auto &state:g_overlay_state)state={};
    sacx_window_style style = sacx_window_style_default();
    sacx_textbox_style textbox_style = sacx_textbox_style_default();
    const char *top_names[15] = {"Open", "Save", "Export", "Copy", "Undo", "Redo", "-", "+",
                                 "Fit", "Rotate", "Flip X", "Flip Y", "Resize", "Save As", "100%"};
    const uint32_t top_actions[15] = {ACTION_OPEN, ACTION_SAVE, ACTION_EXPORT, ACTION_COPY, ACTION_UNDO,
                                      ACTION_REDO, ACTION_ZOOM_OUT, ACTION_ZOOM_IN, ACTION_FIT,
                                      ACTION_ROTATE, ACTION_FLIP_X, ACTION_FLIP_Y, ACTION_RESIZE,
                                      ACTION_SAVE_AS, ACTION_ACTUAL};
    const char *tool_names[EDITOR_TOOL_COUNT] = {"Move", "Crop", "Text", "Arrow", "Rect", "Oval",
                                                 "Pen", "Mark", "Blur", "Pixel", "Hide", "Adj",
                                                 "Brush", "Erase", "Fill", "Grad", "Pick", "Box", "Sel O", "Wand", "Clone", "Lasso", "Poly", "Heal"};
    const char *property_names[17] = {"Move up", "Move down", "Show / hide", "Lock / unlock", "Delete", "Opacity -",
                                      "Opacity +", "Size -", "Size +", "Bright -", "Bright +",
                                      "Contrast -", "Contrast +", "Saturate -", "Saturate +", "Grayscale", "Fit"};
    const uint32_t property_actions[17] = {ACTION_LAYER_UP, ACTION_LAYER_DOWN, ACTION_LAYER_VISIBLE,
                                           ACTION_LAYER_LOCK, ACTION_LAYER_DELETE, ACTION_OPACITY_DOWN,
                                           ACTION_OPACITY_UP, ACTION_STROKE_DOWN, ACTION_STROKE_UP,
                                           ACTION_BRIGHTNESS_DOWN, ACTION_BRIGHTNESS_UP, ACTION_CONTRAST_DOWN,
                                           ACTION_CONTRAST_UP, ACTION_SATURATION_DOWN, ACTION_SATURATION_UP,
                                           ACTION_GRAYSCALE, ACTION_FIT};
    const char *color_names[5] = {"Red", "Yellow", "White", "Black", "Cyan"};
    const uint32_t color_actions[5] = {ACTION_COLOR_RED, ACTION_COLOR_YELLOW, ACTION_COLOR_WHITE,
                                       ACTION_COLOR_BLACK, ACTION_COLOR_CYAN};

    style.body_fill = rgb(32, 35, 41);
    style.body_outline = rgb(64, 71, 83);
    style.titlebar_fill = rgb(25, 28, 34);
    style.title_color = rgb(238, 245, 248);
    style.titlebar_height = 38u;
    style.title_scale = 2u;
    style.close_glyph_scale = 2u;
    style.fullscreen_glyph_scale = 2u;
    if (g_api->window_create_ex(70, 55, 1120, 720, 30, "Dihcasso", &style, &g_window) != 0)
        return ui_fail("Dihcasso UI: window allocation failed");
    if (g_api->window_root(g_window, &g_root) != 0)
        return ui_fail("Dihcasso UI: window root registration failed");
    if(SACX_API_HAS(g_api,window_drop_configure) && SACX_API_HAS(g_api,window_drop_poll))
        g_api->window_drop_configure(g_window,SACX_DROP_FILE,"bmp,png,jpg,jpeg,gif,webp,dihc,dimg");

    if (g_api->gfx_obj_add_rect(136, 84, 700, 580, 1, rgb(31, 34, 38), 1u, &g_canvas) != 0)
        return ui_fail("Dihcasso UI: canvas allocation failed");
    (void)g_api->gfx_obj_set_parent(g_canvas, g_root);
    (void)g_api->gfx_obj_set_clip_to_parent(g_canvas, 1u);
    (void)g_api->gfx_obj_set_outline_rgb(g_canvas, 74, 94, 106);
    (void)g_api->gfx_obj_set_outline_width(g_canvas, 1u);

    {
        uint32_t *pixels = 0;
        uint32_t stride = 0u;
        if (g_api->img_create(512u, 512u, 0xFF22272Cu, &g_checker_image) != 0 ||
            g_api->img_pixels(g_checker_image, &pixels, &stride) != 0)
            return ui_fail("Dihcasso UI: checker image allocation failed");
        for (uint32_t y = 0u; y < 512u; ++y)
            for (uint32_t x = 0u; x < 512u; ++x)
            {
                uint32_t light = ((x / 16u) + (y / 16u)) & 1u;
                pixels[(uint64_t)y * stride + x] = light ? 0xFF394047u : 0xFF252B30u;
            }
        (void)g_api->img_touch(g_checker_image);
        if (g_api->gfx_obj_add_image_from_img(g_checker_image, 0, 0, &g_checker_obj) != 0)
            return ui_fail("Dihcasso UI: checker object allocation failed");
        (void)g_api->gfx_obj_set_parent(g_checker_obj, g_canvas);
        (void)g_api->gfx_obj_set_clip_to_parent(g_checker_obj, 1u);
        (void)g_api->gfx_obj_set_z(g_checker_obj, 0);
        (void)g_api->gfx_image_set_sample_mode(g_checker_obj, SACX_GFX_IMAGE_SAMPLE_NEAREST);
    }

    if (g_api->gfx_obj_add_rect(0, 0, 1, 1, 5, rgb(0, 0, 0), 0u, &g_selection) != 0)
        return ui_fail("Dihcasso UI: selection allocation failed");
    (void)g_api->gfx_obj_set_parent(g_selection, g_canvas);
    (void)g_api->gfx_obj_set_alpha(g_selection, 0u);
    (void)g_api->gfx_obj_set_outline_rgb(g_selection, 50, 214, 255);
    (void)g_api->gfx_obj_set_outline_width(g_selection, 2u);
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        if (g_api->gfx_obj_add_rect(0, 0, 1u, 1u, 4, rgb(0, 0, 0), 1u, &g_crop_dim[i]) != 0)
            return ui_fail("Dihcasso UI: crop overlay allocation failed");
        (void)g_api->gfx_obj_set_parent(g_crop_dim[i], g_canvas);
        (void)g_api->gfx_obj_set_alpha(g_crop_dim[i], 150u);
        (void)g_api->gfx_obj_set_visible(g_crop_dim[i], 0u);
    }
    for (uint32_t i = 0u; i < 4u; ++i)
    {
        if (g_api->gfx_obj_add_rect(0, 0, 8u, 8u, 6, rgb(50, 214, 255), 1u,
                                    &g_selection_handles[i]) != 0)
            return ui_fail("Dihcasso UI: selection handle allocation failed");
        (void)g_api->gfx_obj_set_parent(g_selection_handles[i], g_canvas);
        (void)g_api->gfx_obj_set_visible(g_selection_handles[i], 0u);
    }

    if (g_api->gfx_obj_add_text("Ready", 14, 680, 2, rgb(180, 202, 214), 255u, 1u, 0, 0,
                                SACX_TEXT_ALIGN_LEFT, 1u, &g_status_text) != 0 ||
        g_api->gfx_obj_add_text("Layers", 860, 84, 2, rgb(226, 237, 242), 255u, 2u, 0, 0,
                                SACX_TEXT_ALIGN_LEFT, 1u, &g_layer_title) != 0 ||
        g_api->gfx_obj_add_text("No layer selected", 860, 360, 2, rgb(169, 191, 202), 255u, 1u, 0, 2,
                                SACX_TEXT_ALIGN_LEFT, 1u, &g_property_text) != 0)
        return ui_fail("Dihcasso UI: static text allocation failed");
    (void)g_api->gfx_obj_set_parent(g_status_text, g_root);
    if(g_api->gfx_obj_add_rect(10,710,180,3,8,rgb(53,64,74),0,&g_progress_track)||
       g_api->gfx_obj_add_rect(10,710,1,3,9,rgb(50,214,255),0,&g_progress_fill))return ui_fail("Dihcasso UI: progress bar allocation failed");
    g_api->gfx_obj_set_parent(g_progress_track,g_root);g_api->gfx_obj_set_parent(g_progress_fill,g_root);
    project_set_progress_callback(loading_progress);
    (void)g_api->gfx_obj_set_parent(g_layer_title, g_root);
    (void)g_api->gfx_obj_set_parent(g_property_text, g_root);

    for (uint32_t i = 0u; i < 15u; ++i)
        if (create_button(&g_top[i], top_names[i], top_actions[i]) != 0)
            return ui_fail("Dihcasso UI: top button allocation failed");
    g_zoom_text_obj = g_top[14].label;
    for (uint32_t i = 0u; i < EDITOR_TOOL_COUNT; ++i)
        if (create_button(&g_tools[i], tool_names[i], ACTION_TOOL_BASE + i) != 0)
            return ui_fail("Dihcasso UI: tool button allocation failed");
    for (uint32_t i = 0u; i < 8u; ++i)
        if (create_button(&g_layer_rows[i], "", ACTION_LAYER_ROW_BASE + i) != 0)
            return ui_fail("Dihcasso UI: layer row allocation failed");
    for (uint32_t i = 0u; i < 17u; ++i)
        if (create_button(&g_properties[i], property_names[i], property_actions[i]) != 0)
            return ui_fail("Dihcasso UI: property button allocation failed");
    for (uint32_t i = 0u; i < 5u; ++i)
        if (create_button(&g_colors[i], color_names[i], color_actions[i]) != 0)
            return ui_fail("Dihcasso UI: color button allocation failed");

    textbox_style.fill = rgb(18, 24, 29);
    textbox_style.focus_fill = rgb(27, 37, 44);
    textbox_style.outline = rgb(84, 112, 128);
    textbox_style.focus_outline = rgb(50, 214, 255);
    textbox_style.text_color = rgb(240, 246, 248);
    textbox_style.text_scale=ui_text_scale();
    textbox_style.padding_y=4;
    if (g_api->textbox_add_rect(860, 650, 230, 30, 5, &textbox_style, text_submit, 0, &g_textbox) != 0 ||
        g_api->textbox_root(g_textbox, &g_textbox_root) != 0)
        return ui_fail("Dihcasso UI: textbox allocation failed");
    (void)g_api->gfx_obj_set_parent(g_textbox_root, g_root);
    (void)g_api->textbox_set_enabled(g_textbox, 0u);

    if (g_api->gfx_obj_add_rect(300, 230, 430, 190, 20, rgb(25, 32, 38), 0u, &g_modal_panel) != 0)
        return ui_fail("Dihcasso UI: modal panel allocation failed");
    if (g_api->gfx_obj_add_text("", 320, 250, 21, rgb(245, 248, 250), 255u, 2u, 0, 0,
                                SACX_TEXT_ALIGN_LEFT, 0u, &g_modal_title) != 0)
        return ui_fail("Dihcasso UI: modal title allocation failed");
    if (g_api->gfx_obj_add_text("", 320, 290, 21, rgb(187, 205, 214), 255u, 1u, 0, 2,
                                SACX_TEXT_ALIGN_LEFT, 0u, &g_modal_body) != 0)
        return ui_fail("Dihcasso UI: modal body allocation failed");
    (void)g_api->gfx_obj_set_parent(g_modal_panel, g_root);
    (void)g_api->gfx_obj_set_parent(g_modal_title, g_root);
    (void)g_api->gfx_obj_set_parent(g_modal_body, g_root);
    (void)g_api->gfx_obj_set_outline_rgb(g_modal_panel, 82, 121, 141);
    (void)g_api->gfx_obj_set_outline_width(g_modal_panel, 2u);
    if (create_button(&g_modal_buttons[0], "Save", ACTION_MODAL_PRIMARY) != 0 ||
        create_button(&g_modal_buttons[1], "Discard", ACTION_MODAL_SECONDARY) != 0 ||
        create_button(&g_modal_buttons[2], "Cancel", ACTION_MODAL_CANCEL) != 0)
        return ui_fail("Dihcasso UI: modal button allocation failed");
    for (uint32_t i = 0u; i < 3u; ++i)
        (void)g_api->gfx_obj_set_z(g_modal_buttons[i].root, 22);
    hide_modal();
    (void)g_api->window_set_close_deferred(g_window, 1u);
    (void)g_api->window_set_visible(g_window, 1u);
    g_ui_failure="Dihcasso UI: workspace allocation failed";
    if (workspace_create() != 0) return -1;
    refresh_tool_styles();
    refresh_properties();
    return 0;
}

static int load_startup_document(void)
{
    uint32_t startup_image = SACX_API_HAS(g_api, app_arg_image) ? g_api->app_arg_image() : 0u;
    const char *raw = sacx_app_arg_raw_path(g_api);
    const char *friendly = sacx_app_arg_friendly_path(g_api);
    if (startup_image)
    {
        if (document_open_image(startup_image, "", "Screenshot") == 0)
        {g_doc.edit_mode=1;g_doc.dirty=1;refresh_properties();workspace_refresh();return attach_preview();}
        return -1;
    }
    if (raw && raw[0])
        return workspace_open(raw, friendly && friendly[0] ? friendly : raw, true);
    workspace_refresh();
    return 0;
}

static void update_tooltip(uint64_t now)
{
    static const char *tips[EDITOR_TOOL_COUNT]={"Move: drag layers or handles","Crop: drag the area to retain","Text: click to add an editable label","Arrow: drag endpoints","Rectangle: drag to draw","Ellipse: drag to draw","Pen: draw an editable stroke","Highlighter: translucent markup","Blur: drag over an area","Pixelate: drag over an area","Redact: opaque coverage in exported images","Adjustment: click to add brightness/contrast/saturation","Brush (B): paint on a raster layer","Eraser (E): erase pixels or paint black on a mask","Fill: contiguous colour, tolerance 24","Gradient: new layer; hold Shift through release for radial","Eyedropper (I): sample composite colour","Rectangle selection (M): Shift adds, Ctrl subtracts","Ellipse selection: Shift adds, Ctrl subtracts","Magic wand (W): contiguous colour, tolerance 24","Clone: Alt-click source, then paint","Lasso: draw a closed selection","Polygon lasso: click corners, Enter finishes","Healing: Alt-click source, then paint"};
    static uint32_t panel, label, last = EDITOR_TOOL_COUNT;
    static uint64_t since;
    uint32_t index = EDITOR_TOOL_COUNT;
    if (now && g_doc.edit_mode && g_show_panel && !g_open_menu && !g_export_busy &&
        g_modal_mode == MODAL_NONE && g_api->window_focused(g_window))
        for (uint32_t i = 0; i < EDITOR_TOOL_COUNT; ++i)
            if (g_api->button_hovered(g_tools[i].button) && !g_api->button_pressed(g_tools[i].button))
            { index = i; break; }
    if (index != last)
    {
        last = index;
        since = now;
        if (panel) g_api->gfx_obj_set_visible(panel, 0);
    }
    if (index == EDITOR_TOOL_COUNT || now - since < (g_theme.version ? g_theme.tooltip_delay_ms : 500u))
        return;
    int32_t rx=0, ry=0;
    uint32_t w=0, h=0, len=0;
    g_api->gfx_obj_get_rect(g_root,&rx,&ry,&w,&h);
    while (tips[index][len]) ++len;
    uint32_t width = len * 8 + 16;
    if (w < width || h < 28)
    {
        if (panel) g_api->gfx_obj_set_visible(panel, 0);
        return;
    }
    if (!panel)
    {
        if (g_api->gfx_obj_add_rect(0,0,width,28,40,rgb(35,45,55),0,&panel)) return;
        g_api->gfx_obj_set_parent(panel,g_root);
    }
    if (!label)
    {
        if (g_api->gfx_obj_add_text("",8,6,1,rgb(235,242,246),255,1,0,0,SACX_TEXT_ALIGN_LEFT,1,&label)) return;
        g_api->gfx_obj_set_parent(label,panel);
    }
    int32_t y = g_tools_y + (int32_t)(index / 2) * g_tools_pitch;
    g_api->gfx_obj_set_rect(panel,sacx_ui_fit(100,width,w),sacx_ui_fit(y,28,h),width,28);
    g_api->gfx_text_set(label,tips[index]);
    if (g_theme.version) { theme_fill(panel,g_theme.surface); theme_fill(label,g_theme.text); }
    g_api->gfx_obj_set_visible(panel,1);
}

static int editor_update(const sacx_api *api)
{
    g_api = api;
    if (!api || !g_window)
        return -1;
    refresh_theme(false);
    uint64_t update_started=SACX_API_HAS(api,time_monotonic_ms)?api->time_monotonic_ms():0;
    layout();
    update_tooltip(update_started);
    folder_step();
    process_dialog_result();
    workspace_recovery_step();
    if (g_export_busy)
    {
        if(export_locks_active()&&api->input_key_pressed(SACX_KEY_ESCAPE))project_export_cancel();
        update_export_job();
        if(export_locks_active())
        {
            if(g_pending_action){uint32_t action=g_pending_action;g_pending_action=0;process_action(action);}
            if(export_locks_active()){set_editor_controls_enabled(0);update_title();return api->app_yield();}
        }
    }

    handle_close_request();
    if (!api->window_visible(g_window))
        return api->app_exit(0, "Dihcasso closed");
    if (!api->window_focused(g_window))
        return api->app_yield();

    if(SACX_API_HAS(api,window_drop_poll) && g_modal_mode==MODAL_NONE && !g_dialog_purpose &&
       !g_dragging && !g_pending_action && !g_close_scope && !g_doc.render_pending){
        char dropped[EDITOR_PATH_CAP];
        if(api->window_drop_poll(g_window,dropped,sizeof dropped)==SACX_DROP_FILE){
            workspace_open(dropped,dropped+2,false);
            return api->app_yield();
        }
    }

    if(!g_doc.edit_mode && !g_doc.render_pending && animation_step(0)<0)set_status("Animation stopped: a frame could not be decoded.");
    film_step();
    if(g_slideshow) { uint64_t now=editor_now_ms();if(now>=g_slide_tick+5000){g_slide_tick=now;folder_navigate(1);} }
    handle_shortcuts();
    if(g_modal_mode!=MODAL_NONE && api->input_key_pressed(SACX_KEY_ESCAPE))g_pending_action=ACTION_MODAL_CANCEL;
    if (g_pending_action)
    {
        uint32_t action = g_pending_action;
        g_pending_action = 0u;
        process_action(action);
    }
    if (export_locks_active())
        return api->app_yield();
    if(!workspace_menu_input())handle_mouse();
    if (g_doc.render_pending&&(!SACX_API_HAS(api,time_monotonic_ms)||api->time_monotonic_ms()-update_started<2))
        (void)document_render_step(64u);
    if(g_doc.render_error)set_status("Not enough image memory for this effect. Undo it or close another document.");
    if (g_doc.preview_version != g_view_preview_version)
    {
        redraw_view_image();
    }
    if(g_loading_progress)
    {
        if(g_doc.render_pending)
        {
            uint64_t rows=(uint64_t)(g_doc.layer_count+1)*g_doc.canvas_h;
            uint64_t done=(uint64_t)g_doc.render_layer*g_doc.canvas_h+g_doc.render_row;
            progress_show("Rendering image",rows?(uint32_t)(done*100/rows):0);
        }
        else{g_loading_progress=false;progress_hide();if(!g_doc.render_error)set_status("opened");}
    }
    update_selection_overlay();
    update_title();
    return api->app_yield();
}

extern "C" int sacx_main(const sacx_api *api)
{
    if (!api || api->abi_version != SACX_API_ABI_VERSION ||
        !SACX_API_HAS(api, img_create) || !SACX_API_HAS(api, img_pixels) ||
        !SACX_API_HAS(api, dialog_save_file) || !SACX_API_HAS(api, window_set_close_deferred))
        return -1;
    if(!SACX_API_HAS(api,img_save_cancel)||!SACX_API_HAS(api,window_set_fullscreen))
        return api->app_exit(-1,"Dihcasso needs the matching updated DihOS kernel.");
    g_api = api;
    refresh_theme(true);
    document_reset();
    (void)SACX_APP_NO_CONSOLE(api);
    if (create_ui() != 0)
    {
        if (api->log)
            api->log("Dihcasso: UI initialization failed");
        return api->app_exit(-1, g_ui_failure);
    }
    if (load_startup_document() != 0)
    {
        if (api->log)
            api->log("Dihcasso: startup document failed");
        set_status("unable to load startup image");
    }
    workspace_offer_recovery();
    refresh_theme(true);
    if (api->app_set_update(editor_update) != 0)
    {
        if (api->log)
            api->log("Dihcasso: update callback registration failed");
        return api->app_exit(-1, "Dihcasso update failed");
    }
    return 0;
}
