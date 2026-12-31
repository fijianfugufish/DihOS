#pragma once

#include <stddef.h>
#include <stdint.h>
#include "sacx_api.h"

#define EDITOR_MAX_LAYERS 128u
#define EDITOR_MAX_RASTER_LAYERS 16u
#define EDITOR_MAX_POINTS 32768u
#define EDITOR_MAX_HISTORY 100u
#define EDITOR_TEXT_CAP 256u
#define EDITOR_PATH_CAP 256u

#ifndef SACX_API_HAS
#define SACX_API_HAS(api, member) \
    ((api) && (api)->struct_size >= offsetof(sacx_api, member) + sizeof((api)->member) && (api)->member)
#endif

enum editor_layer_type
{
    EDITOR_LAYER_RASTER = 1,
    EDITOR_LAYER_TEXT,
    EDITOR_LAYER_ARROW,
    EDITOR_LAYER_RECT,
    EDITOR_LAYER_ELLIPSE,
    EDITOR_LAYER_PEN,
    EDITOR_LAYER_HIGHLIGHTER,
    EDITOR_LAYER_BLUR,
    EDITOR_LAYER_PIXELATE,
    EDITOR_LAYER_REDACT,
    EDITOR_LAYER_ADJUSTMENT,
    EDITOR_LAYER_GROUP,
};

enum editor_tool
{
    EDITOR_TOOL_SELECT = 0,
    EDITOR_TOOL_CROP,
    EDITOR_TOOL_TEXT,
    EDITOR_TOOL_ARROW,
    EDITOR_TOOL_RECT,
    EDITOR_TOOL_ELLIPSE,
    EDITOR_TOOL_PEN,
    EDITOR_TOOL_HIGHLIGHTER,
    EDITOR_TOOL_BLUR,
    EDITOR_TOOL_PIXELATE,
    EDITOR_TOOL_REDACT,
    EDITOR_TOOL_ADJUSTMENT,
    EDITOR_TOOL_BRUSH,
    EDITOR_TOOL_ERASER,
    EDITOR_TOOL_FILL,
    EDITOR_TOOL_GRADIENT,
    EDITOR_TOOL_EYEDROPPER,
    EDITOR_TOOL_RECT_SELECT,
    EDITOR_TOOL_ELLIPSE_SELECT,
    EDITOR_TOOL_WAND,
    EDITOR_TOOL_CLONE,
    EDITOR_TOOL_LASSO,
    EDITOR_TOOL_POLYGON,
    EDITOR_TOOL_HEAL,
    EDITOR_TOOL_COUNT,
};

typedef struct editor_point
{
    int32_t x;
    int32_t y;
} editor_point;

typedef struct editor_layer
{
    uint32_t type;
    uint32_t image;
    uint32_t *pixels;
    uint32_t stride;
    uint32_t raster_w;
    uint32_t raster_h;
    int32_t x0;
    int32_t y0;
    int32_t x1;
    int32_t y1;
    uint32_t point_start;
    uint32_t point_count;
    uint32_t color;
    uint32_t stroke;
    int32_t brightness;
    int32_t contrast;
    int32_t saturation;
    uint32_t effect_strength;
    uint8_t visible;
    uint8_t locked;
    uint8_t opacity;
    uint8_t grayscale;
    char text[EDITOR_TEXT_CAP];
    uint32_t id;
    uint32_t blend_mode;
    uint32_t mask;
    char name[48];
    uint32_t effect_kind;
    int32_t parameters[8];
    uint32_t parent_id;
    uint32_t font_face,font_size,text_align;
    int32_t angle,point_dx,point_dy;
    uint32_t fill_color,filled;
    uint32_t clip,clip_w,clip_h,softness;
    uint32_t clip_local;
    int32_t clip_x0,clip_y0,clip_x1,clip_y1;
    uint32_t point_local,bounds_valid;
    int32_t visible_x0,visible_y0,visible_x1,visible_y1;
} editor_layer;
struct editor_edit_scope {editor_layer original;int32_t index;uint32_t split;};
int document_begin_scoped_edit(editor_edit_scope *scope);
void document_cancel_scoped_edit(editor_edit_scope *scope);
int document_image_referenced(uint32_t image);
void document_release_layer_assets(const editor_layer *layer);
uint32_t document_render_coverage(int32_t x,int32_t y);
int editor_clone_image(uint32_t image,uint32_t *copy);
void document_anchor_clip(editor_layer *layer);
int document_visible_bounds(const editor_layer *layer,int32_t *x0,int32_t *y0,int32_t *x1,int32_t *y1);
void document_record_visible(int32_t x,int32_t y);

enum { EDITOR_BLEND_NORMAL, EDITOR_BLEND_MULTIPLY, EDITOR_BLEND_SCREEN,
       EDITOR_BLEND_OVERLAY, EDITOR_BLEND_DARKEN, EDITOR_BLEND_LIGHTEN,
       EDITOR_BLEND_DIFFERENCE, EDITOR_BLEND_COUNT };

struct editor_pixel_patch;

typedef struct editor_snapshot
{
    uint32_t canvas_w,canvas_h;
    uint32_t resample;
    editor_layer layers[EDITOR_MAX_LAYERS];
    uint32_t layer_count;
    int32_t selected_layer;
    uint32_t point_count;
    int32_t crop_x;
    int32_t crop_y;
    uint32_t crop_w;
    uint32_t crop_h;
    uint32_t resize_w;
    uint32_t resize_h;
    uint32_t rotation;
    uint8_t flip_x;
    uint8_t flip_y;
    editor_pixel_patch *patches;
} editor_snapshot;

typedef struct editor_document
{
    editor_layer layers[EDITOR_MAX_LAYERS];
    editor_point points[EDITOR_MAX_POINTS];
    editor_snapshot history[EDITOR_MAX_HISTORY];
    uint32_t layer_count;
    int32_t selected_layer;
    uint32_t point_count;
    uint32_t canvas_w;
    uint32_t canvas_h;
    int32_t crop_x;
    int32_t crop_y;
    uint32_t crop_w;
    uint32_t crop_h;
    uint32_t resize_w;
    uint32_t resize_h;
    uint32_t rotation;
    uint8_t flip_x;
    uint8_t flip_y;
    uint32_t preview;
    uint32_t scratch;
    uint32_t *preview_pixels;
    uint32_t *scratch_pixels;
    uint32_t preview_stride;
    uint32_t scratch_stride;
    uint32_t render_layer;
    uint32_t render_row;
    uint32_t preview_version;
    uint32_t preview_base_version;
    int32_t preview_x0,preview_y0,preview_x1,preview_y1;
    uint64_t render_pixels;
    uint64_t history_layer_copies;
    int32_t dirty_x0;
    int32_t dirty_y0;
    int32_t dirty_x1;
    int32_t dirty_y1;
    uint8_t dirty_bounds_valid;
    uint8_t render_pending;
    uint8_t dirty;
    uint32_t history_count;
    uint32_t history_pos;
    char project_raw[EDITOR_PATH_CAP];
    char project_friendly[EDITOR_PATH_CAP];
    char source_raw[EDITOR_PATH_CAP];
    char source_friendly[EDITOR_PATH_CAP];
    uint32_t next_layer_id;
    uint32_t saved_history_pos;
    uint32_t selection;
    editor_pixel_patch *pending_patches;
    editor_pixel_patch *pending_tiles[8192];
    uint32_t history_bytes;
    uint32_t foreground;
    uint32_t background;
    uint32_t brush_size;
    uint32_t brush_opacity;
    uint32_t brush_hardness;
    uint32_t brush_spacing,brush_smoothing;
    uint32_t resample;
    uint8_t edit_mode;
    uint8_t mask_edit;
    void *animation;
    uint8_t render_again;
    uint8_t render_error;
    uint8_t preview_incomplete;
    uint8_t queued_damage;
    int32_t queued_x0,queued_y0,queued_x1,queued_y1;
    uint32_t effect_phase,effect_cursor;
    editor_layer effect_layer;
    uint64_t last_edit_ms;
} editor_document;

extern const sacx_api *g_api;
extern editor_document *g_active_document;
uint64_t editor_now_ms(void);
#define g_doc (*g_active_document)

void editor_copy_text(char *dst, uint32_t cap, const char *src);
void editor_zero_memory(void *memory, uint64_t size);
void editor_append_text(char *dst, uint32_t cap, const char *src);
void editor_append_uint(char *dst, uint32_t cap, uint32_t value);
int editor_path_has_extension(const char *path, const char *extension);
void editor_split_path(const char *path, char *dir, uint32_t dir_cap, char *name, uint32_t name_cap);

void document_reset(void);
void document_dispose(editor_document *document);
int document_open_image(uint32_t image, const char *raw_path, const char *friendly_path);
int document_add_raster(uint32_t image, int32_t x, int32_t y,int capture_selection=0);
int document_add_layer(uint32_t type);
void document_delete_selected(void);
void document_move_selected(int direction);
void document_commit(int preview_current=0);
void document_history_reset(void);
int document_undo(void);
int document_redo(void);
void document_request_render(void);
void document_request_render_rect(int32_t x, int32_t y, uint32_t w, uint32_t h);
int document_begin_shape_preview(void);
void document_update_shape_preview(const editor_layer *before);
int document_render_step(uint32_t row_budget);
void document_render_now(void);
int document_export_flattened(uint32_t *out_image);
int document_export_begin(uint32_t *out_image, uint32_t *out_w, uint32_t *out_h);
int document_export_step(uint32_t image, uint32_t first_row, uint32_t row_count);
int document_hit_test(int32_t x, int32_t y);
uint32_t document_raster_count(void);
const char *document_layer_name(uint32_t type);

int project_save(const char *raw_path, const char *friendly_path);
int project_load(const char *raw_path, const char *friendly_path);
int project_export(const char *raw_path, uint32_t format, uint32_t quality);
int project_export_begin_async(const char *raw_path, uint32_t format, uint32_t quality);
int project_export_step_async(uint32_t row_budget, uint32_t *out_progress);
int project_export_active(void);
const char *project_export_error(void);
const char *project_export_stage(void);

void *editor_alloc(uint32_t bytes);
void editor_free(void *memory);
void document_pixel_history_clear(editor_document *document);
void document_pixel_history_commit(void);
void document_pixel_history_apply(editor_pixel_patch *patch, int redo);
void document_pixel_history_discard(editor_snapshot *snapshot);
int document_touch_tile(uint32_t image, uint32_t x, uint32_t y);
int document_new(uint32_t width, uint32_t height, uint32_t background);
int document_new_raster(void);
int document_duplicate_layer(void);
int document_add_mask(void);
uint32_t editor_blend(uint32_t destination, uint32_t source, uint8_t opacity, uint32_t mode);
void document_select_shape(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int ellipse, int operation);
void document_select_none(void);
void document_select_invert(void);
int document_wand(int32_t x, int32_t y, uint32_t tolerance);
int document_paint(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int erase,
                   int32_t clone_dx, int32_t clone_dy, int clone);
int document_fill(int32_t x, int32_t y, uint32_t tolerance);
int document_gradient(int32_t x0, int32_t y0, int32_t x1, int32_t y1, int radial);
int native_project_save(const char *raw, const char *friendly);
int native_project_load(const char *raw, const char *friendly);

void project_export_background(uint32_t color);
int animation_open(const char *raw, const char *friendly);
void animation_dispose(void *animation);
int animation_step(int force);
void animation_toggle(void);
void animation_freeze(void);
uint32_t document_adjust_pixel(const editor_layer *layer,uint32_t pixel,uint32_t x,uint32_t y);
int document_add_group(void);
void document_select_polygon(const editor_point *points,uint32_t count,int operation);
int document_select_feather(uint32_t radius);
int document_select_morph(uint32_t radius,int grow);
int document_draw_text(const editor_layer *layer);
int document_canvas_resize(uint32_t width,uint32_t height);
int document_resize_image(uint32_t width,uint32_t height);
int document_layer_coordinates(const editor_layer *layer,int32_t x,int32_t y,int32_t *sx,int32_t *sy);
int32_t editor_sine(int32_t degrees);
int document_flatten_visible(void);
int document_merge_down(void);
void document_cancel_pixels(void);
int project_io_active(void);
typedef void (*editor_progress_callback)(const char *stage,uint32_t percent);
void project_set_progress_callback(editor_progress_callback callback);
void project_report_progress(const char *stage,uint32_t percent);
void project_set_io_cancel_callback(int (*callback)(void));
int document_layer_locked(const editor_layer *layer);

void project_export_cancel(void);

void document_output_size(uint32_t *width,uint32_t *height);
uint32_t document_sample_output(uint32_t x,uint32_t y,uint32_t width,uint32_t height);

editor_document *project_export_document(void);
