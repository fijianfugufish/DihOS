// Application workspace. Rendering/document code has no dependency on these UI objects.
enum { ACTION_MODE=300, ACTION_PREVIOUS, ACTION_NEXT, ACTION_INFO, ACTION_FILM,
       ACTION_SLIDESHOW, ACTION_NEW, ACTION_CLOSE_TAB, ACTION_PANEL, ACTION_NEW_LAYER,
       ACTION_DUPLICATE, ACTION_MASK, ACTION_MASK_EDIT, ACTION_DESELECT, ACTION_INVERT,
       ACTION_BLEND, ACTION_HELP, ACTION_ACTUAL, ACTION_SELECTION_ALL,
       ACTION_TAB_BASE=400, ACTION_MENU_BASE=420, ACTION_MENU_ITEM_BASE=440,
       ACTION_THUMB_BASE=470, ACTION_RECENT_BASE=490 };
enum { MAX_TABS=8, MAX_FOLDER=2048, FILM_COUNT=7 };
struct workspace_tab { editor_document *document; uint32_t zoom; uint8_t fit; int32_t x,y; char recovery[EDITOR_PATH_CAP]; uint64_t recovery_tick_ms; uint32_t recovered_version; };
static workspace_tab g_tabs[MAX_TABS];
static uint32_t g_tab_count=1,g_active_tab=0,g_close_scope=0;
static ui_button g_tab_buttons[MAX_TABS],g_workspace[13],g_menus[8],g_menu_items[16],g_film_buttons[FILM_COUNT];
static ui_button g_recent_buttons[6],g_play_buttons[2],g_recent_colour_buttons[8];
static uint32_t g_menu_actions[16],g_menu_count=0,g_open_menu=0;
static uint8_t g_menu_previous_buttons=0;
static int32_t g_menu_x=0,g_menu_y=98;
static uint32_t g_menu_width=240,g_menu_row_height=28;
static uint32_t g_heading=0,g_info_text=0,g_welcome=0,g_panel_heading=0;
static char g_heading_text[256];
static char g_info_buf[768];
enum { FIELD_COUNT=17 };
static uint32_t g_fields[FIELD_COUNT],g_field_roots[FIELD_COUNT],g_field_labels[FIELD_COUNT],g_field_tracks[FIELD_COUNT];
static int32_t g_field_x[FIELD_COUNT],g_field_y[FIELD_COUNT];
static int32_t g_field_track_y[FIELD_COUNT];
static uint32_t g_field_width[FIELD_COUNT];
static int32_t g_panel_scroll[4],g_panel_max_scroll[4],g_tools_y=172,g_tools_pitch=32;
static int32_t g_panel_left=0,g_panel_top=0,g_panel_bottom=0;
static bool g_field_visible[FIELD_COUNT];
static ui_button g_panel_tabs[4];
static uint32_t g_panel_page=2;
static uint32_t g_panel_scroll_track=0,g_panel_scroll_thumb=0;
static bool g_panel_bar_drag=false;static int32_t g_panel_bar_grab=0;
static uint32_t g_picker_image=0,g_picker_object=0,g_hue_image=0,g_hue_object=0,g_picker_hue=190;
static int32_t g_picker_x=0,g_picker_y=0,g_slider=-1;
static uint32_t g_picker_drag=0;
static uint32_t g_picker_start_color,g_picker_saved_s,g_picker_saved_v;
static int32_t g_picker_last_x=-1,g_picker_last_y=-1;
static char g_slider_initial[32],g_slider_display[32];
static uint32_t g_colour_target=0,g_colour_marker=0,g_colour_hue_marker=0,g_colour_labels[2]={};
static ui_button g_colour_targets[3];
static uint32_t colour_value(void);
static bool colour_apply(uint32_t color);
static void colour_sync(void);
static void picker_redraw(void);
static uint32_t hsv_color(uint32_t h,uint32_t s,uint32_t v);

static ui_button g_edit_text_button;
static uint32_t g_text_lines[8],g_text_line_roots[8],g_font_dropdown=0,g_font_root=0,g_align_dropdown=0,g_align_root=0,g_text_face=0,g_text_align=0;
static uint32_t g_size_dropdown=0,g_size_root=0;
static const uint32_t g_size_w[11]={0,1920,1280,854,640,1080,1080,64,32,16,8},g_size_h[11]={0,1080,720,480,360,1080,1920,64,32,16,8};
static uint32_t g_export_dropdown=0,g_export_dropdown_root=0,g_quality_box=0,g_quality_root=0,g_background_box=0,g_background_root=0;
static uint32_t g_modal_field_labels[3];
static uint32_t g_film_images[FILM_COUNT],g_film_objects[FILM_COUNT],g_film_indices[FILM_COUNT];
static char (*g_folder)[256]=0;
static uint32_t g_folder_count=0,g_folder_dir=0,g_folder_index=0;
static char g_folder_path[EDITOR_PATH_CAP],g_recent[6][EDITOR_PATH_CAP];
static char g_recovery_path[EDITOR_PATH_CAP];
static uint32_t g_close_accepted=0;
static editor_layer g_effect_original;
static int32_t g_effect_index=-1,g_effect_previous_selection=-1;
static bool g_effect_new=false;
static editor_edit_scope g_effect_scope={};
static ui_button g_deselect_button;
static bool g_show_info=false,g_show_film=false,g_show_panel=true,g_slideshow=false,g_fields_focus=false;
static uint64_t g_slide_tick=0;
static uint32_t g_recovery_scan=0;
static char g_field_text[FIELD_COUNT][96];
static uint32_t g_recent_colours[8],g_recent_colour_count=0;
static uint32_t g_swatches[5]={0xFFFF3B30,0xFFFFD60A,0xFFFFFFFF,0xFF000000,0xFF32D6FF};
static int load_path(const char *,const char *);
static int attach_preview(void);
static void refresh_properties(void);
static void update_selection_overlay(void);
static void show_modal(uint32_t,const char *,const char *,const char *,const char *,const char *);
static void begin_dialog(uint32_t);
static void hide_modal(void);
static void workspace_refresh(void);
static void workspace_recovery_allocate(void);
static void workspace_offer_recovery(void);
static void workspace_clear_recovery(void);
static int workspace_open(const char *,const char *,bool);

static uint8_t fold_char(char c){return c>='A'&&c<='Z'?(uint8_t)(c+32):(uint8_t)c;}
static int natural_compare(const char *a,const char *b)
{
    while(*a&&*b)
    {
        if(*a>='0'&&*a<='9'&&*b>='0'&&*b<='9')
        {
            const char *aa=a,*bb=b;while(*aa=='0')++aa;while(*bb=='0')++bb;
            const char *ae=aa,*be=bb;while(*ae>='0'&&*ae<='9')++ae;while(*be>='0'&&*be<='9')++be;
            if(ae-aa!=be-bb)return ae-aa<be-bb?-1:1;
            for(const char *p=aa,*q=bb;p<ae;++p,++q)if(*p!=*q)return *p<*q?-1:1;
            a=ae;b=be;continue;
        }
        uint8_t ac=fold_char(*a++),bc=fold_char(*b++);if(ac!=bc)return ac<bc?-1:1;
    }
    if(*a||*b)return *a?1:-1;return 0;
}
static bool viewer_file(const char *p)
{
    return editor_path_has_extension(p,".png")||editor_path_has_extension(p,".jpg")||editor_path_has_extension(p,".jpeg")||
           editor_path_has_extension(p,".bmp")||editor_path_has_extension(p,".webp")||editor_path_has_extension(p,".gif")||editor_path_has_extension(p,".svg");
}
static void film_clear(void)
{
    for(uint32_t i=0;i<FILM_COUNT;++i)
    {
        if(g_film_objects[i])g_api->gfx_obj_destroy(g_film_objects[i]);
        if(g_film_images[i])g_api->img_destroy(g_film_images[i]);
        g_film_objects[i]=g_film_images[i]=0;g_film_indices[i]=~0u;
    }
}
static void folder_start(void)
{
    if(g_folder_dir)g_api->dir_close(g_folder_dir);g_folder_dir=0;g_folder_count=0;g_folder_index=0;film_clear();
    if(!g_doc.source_raw[0]||!SACX_API_HAS(g_api,dir_open))return;
    if(!g_folder)g_folder=(char (*)[256])editor_alloc(MAX_FOLDER*256);if(!g_folder)return;
    char name[256];editor_split_path(g_doc.source_raw,g_folder_path,sizeof(g_folder_path),name,sizeof(name));
    g_api->dir_open(g_folder_path,&g_folder_dir);
}
static void tab_store_view(void)
{
    workspace_tab *t=&g_tabs[g_active_tab];t->zoom=g_zoom_pct;t->fit=g_fit_mode;t->x=g_image_x;t->y=g_image_y;
}
static void tab_activate(uint32_t index)
{
    if(index>=g_tab_count||g_dragging)return;g_api->textbox_clear_focus();
    tab_store_view();g_active_tab=index;g_active_document=g_tabs[index].document;
    g_zoom_pct=g_tabs[index].zoom?g_tabs[index].zoom:100;g_fit_mode=g_tabs[index].fit;
    g_image_x=g_tabs[index].x;g_image_y=g_tabs[index].y;
    reset_document_view();g_layout_w=0;g_previous_buttons=0;
    set_editor_controls_enabled(!export_locks_active());
    g_slideshow=false;g_clone_set=false;g_lasso_count=0;folder_start();refresh_properties();workspace_refresh();sync_image_layout();
}
static void recent_add(const char *path)
{
    if(!path||!path[0])return;
    const char *recovery_prefix="0:/Documents/Dihcasso/Recovery/";uint32_t prefix=0;while(recovery_prefix[prefix]&&path[prefix]==recovery_prefix[prefix])++prefix;if(!recovery_prefix[prefix])return;
    char stable_path[EDITOR_PATH_CAP];editor_copy_text(stable_path,sizeof(stable_path),path);path=stable_path;
    uint32_t index=5;for(uint32_t i=0;i<6;++i)if(text_equal(g_recent[i],path)){index=i;break;}
    for(uint32_t i=index;i>0;--i)editor_copy_text(g_recent[i],sizeof(g_recent[i]),g_recent[i-1]);
    editor_copy_text(g_recent[0],sizeof(g_recent[0]),path);
    if(SACX_API_HAS(g_api,file_mkdir))g_api->file_mkdir("0:/Documents");
    uint32_t f=0,written=0;
    if(g_api->file_open("0:/Documents/Dihcasso.recents",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f)==0)
    {g_api->file_write(f,g_recent,sizeof(g_recent),&written);g_api->file_close(f);}
}
static int workspace_open(const char *raw,const char *friendly,bool replace)
{
    if(g_dragging)return -1;
    // A dirty folder image is retained in its tab. Other opens create a tab.
    bool reuse=(!g_doc.canvas_w)||(replace&&!g_doc.dirty&&!export_locks_active());
    if(!reuse&&g_tab_count>=MAX_TABS){set_status("Eight documents are open. Close a tab before opening another.");return -1;}
    editor_document *old=g_active_document,*candidate=(editor_document *)editor_alloc(sizeof(editor_document));
    if(!candidate){set_status("Not enough memory to open another document.");return -1;}
    tab_store_view();g_active_document=candidate;document_reset();
    if(load_path(raw,friendly)!=0){document_dispose(candidate);editor_free(candidate);g_active_document=old;g_layout_w=0;workspace_refresh();return -1;}
    if(reuse)
    {
        workspace_clear_recovery();document_dispose(old);*old=*candidate;editor_free(candidate);g_active_document=old;
    }
    else{g_active_tab=g_tab_count++;g_tabs[g_active_tab].document=candidate;}
    g_tabs[g_active_tab].fit=1;g_fit_mode=1;g_layout_w=0;g_slideshow=false;
    workspace_recovery_allocate();folder_start();recent_add(raw);workspace_refresh();return 0;
}
static void workspace_new(uint32_t w,uint32_t h)
{
    bool reuse=!g_doc.canvas_w;if(!reuse&&g_tab_count>=MAX_TABS){set_status("Close a tab before creating a document.");return;}
    editor_document *old=g_active_document,*candidate=(editor_document *)editor_alloc(sizeof(editor_document));if(!candidate)return;
    tab_store_view();g_active_document=candidate;document_reset();
    if(document_new(w,h,0)!=0){document_dispose(candidate);editor_free(candidate);g_active_document=old;set_status("Unable to create canvas.");return;}
    if(reuse){document_dispose(old);*old=*candidate;editor_free(candidate);g_active_document=old;}
    else{g_active_tab=g_tab_count++;g_tabs[g_active_tab].document=candidate;}
    if(w<=64&&h<=64){g_doc.brush_size=1;g_doc.brush_spacing=1;g_doc.brush_smoothing=0;g_doc.brush_hardness=100;g_doc.resample=0;g_pixel_grid=true;}
    workspace_recovery_allocate();g_fit_mode=1;g_layout_w=0;attach_preview();folder_start();refresh_properties();workspace_refresh();
}
static bool any_dirty(void){for(uint32_t i=0;i<g_tab_count;++i)if(g_tabs[i].document->dirty)return true;return false;}
static void workspace_close_continue(void)
{
    if(g_close_scope==2)
    {
        for(uint32_t i=0;i<g_tab_count;++i)if(g_tabs[i].document->dirty&&!(g_close_accepted&(1u<<i)))
        {tab_activate(i);show_modal(MODAL_CLOSE,"Unsaved Dihcasso project","Save this document before closing?","Save","Discard","Cancel");return;}
        for(uint32_t i=0;i<g_tab_count;++i)if(g_tabs[i].recovery[0])g_api->file_unlink(g_tabs[i].recovery);
        g_api->window_close_accept(g_window);return;
    }
    workspace_clear_recovery();document_reset();
    if(g_tab_count>1)
    {
        editor_document *removed=g_active_document;
        for(uint32_t i=g_active_tab;i+1<g_tab_count;++i)g_tabs[i]=g_tabs[i+1];
        --g_tab_count;if(g_active_tab>=g_tab_count)g_active_tab=g_tab_count-1;
        g_active_document=g_tabs[g_active_tab].document;
        // The initial document is static, the rest are task-owned allocations.
        extern editor_document *editor_initial_document(void);
        if(removed!=editor_initial_document())editor_free(removed);
    }
    g_close_scope=0;g_layout_w=0;folder_start();refresh_properties();workspace_refresh();attach_preview();
}
static void folder_navigate(int direction)
{
    if(g_folder_dir||!g_folder_count)return;
    int32_t index=(int32_t)g_folder_index+direction;if(index<0||index>=(int32_t)g_folder_count){g_slideshow=false;return;}
    char path[EDITOR_PATH_CAP];editor_copy_text(path,sizeof(path),g_folder_path);
    uint32_t n=0;while(path[n])++n;if(n&&path[n-1]!='/')editor_append_text(path,sizeof(path),"/");
    uint32_t len=0;while(g_folder[index][len])++len;if(n+len+2>sizeof(path)){set_status("Image path is too long.");return;}
    editor_append_text(path,sizeof(path),g_folder[index]);bool slide=g_slideshow;
    workspace_open(path,path,true);g_slideshow=slide;
}
static void folder_step(void)
{
    if(!g_folder_dir)return;
    for(uint32_t n=0;n<64;++n)
    {
        sacx_dirent e={};int rc=g_api->dir_next(g_folder_dir,&e);
        if(rc<=0||g_folder_count==MAX_FOLDER)
        {
            g_api->dir_close(g_folder_dir);g_folder_dir=0;
            char dir[256],name[256];editor_split_path(g_doc.source_raw,dir,sizeof(dir),name,sizeof(name));
            for(uint32_t i=0;i<g_folder_count;++i)if(text_equal(name,g_folder[i]))g_folder_index=i;
            g_layout_w=0;return;
        }
        if(e.is_dir||!viewer_file(e.name))continue;
        uint32_t i=g_folder_count++;
        while(i&&natural_compare(e.name,g_folder[i-1])<0){editor_copy_text(g_folder[i],256,g_folder[i-1]);--i;}
        editor_copy_text(g_folder[i],256,e.name);
    }
}
static void film_step(void)
{
    if(!g_show_film||g_doc.edit_mode||g_folder_dir||!g_folder_count)return;
    uint32_t first=g_folder_index>3?g_folder_index-3:0;
    for(uint32_t i=0;i<FILM_COUNT&&first+i<g_folder_count;++i)
    {
        if(g_film_indices[i]==first+i)continue;
        g_film_indices[i]=first+i;uint32_t source=0,w=0,h=0,*p=0,s=0,*dst=0,ds=0;
        char path[256];editor_copy_text(path,sizeof(path),g_folder_path);editor_append_text(path,sizeof(path),"/");editor_append_text(path,sizeof(path),g_folder[first+i]);
        if(g_api->img_load(path,&source)!=0)return;
        if(g_api->img_size(source,&w,&h)!=0||!w||!h||g_api->img_pixels(source,&p,&s)!=0){g_api->img_destroy(source);return;}
        uint32_t tw=80,th=(uint32_t)((uint64_t)h*80/w);if(th>54){th=54;tw=(uint32_t)((uint64_t)w*54/h);}if(!tw)tw=1;if(!th)th=1;
        if(g_api->img_create(tw,th,0,&g_film_images[i])==0&&g_api->img_pixels(g_film_images[i],&dst,&ds)==0)
        {
            for(uint32_t y=0;y<th;++y)for(uint32_t x=0;x<tw;++x)dst[(uint64_t)y*ds+x]=p[(uint64_t)(y*(uint64_t)h/th)*s+x*(uint64_t)w/tw];
            g_api->img_touch(g_film_images[i]);
            if(g_api->gfx_obj_add_image_from_img(g_film_images[i],4,3,&g_film_objects[i])==0)
            {g_api->gfx_obj_set_parent(g_film_objects[i],g_film_buttons[i].root);g_api->gfx_obj_set_z(g_film_objects[i],2);}
        }
        g_api->img_destroy(source);return; // one decode per update
    }
}
static bool parse_number(const char *text,int32_t *out)
{
    bool negative=*text=='-';if(negative)++text;if(!*text)return false;
    int64_t n=0;while(*text){if(*text<'0'||*text>'9')return false;n=n*10+*text++-'0';if(n>(negative?2147483648LL:2147483647LL))return false;}*out=(int32_t)(negative?-n:n);return true;
}
static void recent_colour_add(uint32_t color)
{
    uint32_t index=g_recent_colour_count<8?g_recent_colour_count:7;
    for(uint32_t i=0;i<g_recent_colour_count;++i)if(g_recent_colours[i]==color){index=i;break;}
    for(uint32_t i=index;i>0;--i)g_recent_colours[i]=g_recent_colours[i-1];g_recent_colours[0]=color;
    if(index==g_recent_colour_count&&g_recent_colour_count<8)++g_recent_colour_count;
    if(SACX_API_HAS(g_api,file_mkdir))g_api->file_mkdir("0:/Documents");uint32_t f=0,w=0,values[9]={g_recent_colour_count};for(uint32_t i=0;i<8;++i)values[i+1]=g_recent_colours[i];
    if(!g_api->file_open("0:/Documents/Dihcasso.colors",SACX_FILE_WRITE|SACX_FILE_CREATE|SACX_FILE_TRUNC,&f)){g_api->file_write(f,values,sizeof(values),&w);g_api->file_close(f);}
}
#include "properties.inc"
#include "colour.inc"
static void field_set(uint32_t field,const char *text)
{
    if(!g_api->textbox_focused(g_fields[field]))g_api->textbox_set_text(g_fields[field],text);
}
static void workspace_refresh(void)
{
    colour_sync();
    g_layout_w=0;
    const char *current=g_doc.project_friendly[0]?g_doc.project_friendly:g_doc.source_friendly;
    char dir[256],name[256];editor_split_path(current,dir,sizeof(dir),name,sizeof(name));
    editor_copy_text(g_heading_text,sizeof(g_heading_text),name[0]?name:"Dihcasso");g_api->gfx_text_set(g_heading,g_heading_text);
    for(uint32_t i=0;i<g_recent_colour_count;++i){sacx_button_style sw=sacx_button_style_default();sw.fill=rgb((uint8_t)(g_recent_colours[i]>>16),(uint8_t)(g_recent_colours[i]>>8),(uint8_t)g_recent_colours[i]);sw.hover_fill=sw.pressed_fill=sw.fill;g_api->button_set_style(g_recent_colour_buttons[i].button,&sw);}
    for(uint32_t i=0;i<g_tab_count;++i)
    {
        char label[32]={};editor_document *d=g_tabs[i].document;
        char td[256],tn[256];editor_split_path(d->project_friendly[0]?d->project_friendly:d->source_friendly,td,256,tn,256);
        editor_append_text(label,32,i==g_active_tab?"> ":"");editor_append_text(label,32,tn[0]?tn:"Untitled");if(d->dirty)editor_append_text(label,32," *");set_button_text(&g_tab_buttons[i],label);
    }
    set_button_text(&g_workspace[0],g_doc.edit_mode?"Done":"Edit");
    set_button_text(&g_menus[6],g_doc.edit_mode?"View":"...");
    if(g_show_info&&!g_doc.edit_mode)
    {
    char (&info)[768]=g_info_buf;info[0]=0;editor_append_text(info,sizeof(info),"Image information\n\n");
    editor_append_uint(info,sizeof(info),g_doc.canvas_w);editor_append_text(info,sizeof(info)," x ");editor_append_uint(info,sizeof(info),g_doc.canvas_h);editor_append_text(info,sizeof(info)," pixels\n");
    const char *path=g_doc.project_raw[0]?g_doc.project_raw:g_doc.source_raw;
    char parent[256],filename[256];editor_split_path(path,parent,sizeof(parent),filename,sizeof(filename));
    const char *extension=0;for(const char *p=filename;*p;++p)if(*p=='.')extension=p+1;
    if(extension&&*extension){editor_append_text(info,sizeof(info),extension);editor_append_text(info,sizeof(info)," format\n");}
    uint32_t f=0;if(path[0]&&g_api->file_open(path,SACX_FILE_READ,&f)==0){uint64_t bytes=g_api->file_size(f);g_api->file_close(f);editor_append_uint(info,sizeof(info),(uint32_t)(bytes/1024));editor_append_text(info,sizeof(info)," KB\n");}
    editor_append_text(info,sizeof(info),g_doc.project_raw[0]?"Editable Dihcasso project":"Source image");editor_append_text(info,sizeof(info),"\n\n");editor_append_text(info,sizeof(info),path);g_api->gfx_text_set(g_info_text,info);
    }

    uint32_t width_slot=tool_width_slot(g_tool);char num[32]={};editor_append_uint(num,32,width_slot<EDITOR_TOOL_COUNT?tool_width_value(width_slot):g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&layer_uses_size(g_doc.layers[g_doc.selected_layer].type)?g_doc.layers[g_doc.selected_layer].stroke:g_doc.brush_size);field_set(0,num);g_api->gfx_text_set(g_field_labels[0],width_slot<EDITOR_TOOL_COUNT?"Tool width":"Size");num[0]=0;editor_append_uint(num,32,(width_slot<EDITOR_TOOL_COUNT?tool_alpha_value(width_slot):g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0?g_doc.layers[g_doc.selected_layer].opacity:g_doc.brush_opacity)*100/255);field_set(1,num);
    const char *hex="0123456789ABCDEF";uint32_t toolbar_color=g_panel_page==1?colour_value():g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&layer_uses_color(g_doc.layers[g_doc.selected_layer].type)?g_doc.layers[g_doc.selected_layer].color:g_doc.foreground;for(uint32_t i=0;i<8;++i)num[i]=hex[(toolbar_color>>(28-i*4))&15];num[8]=0;field_set(2,num);g_api->gfx_text_set(g_field_labels[2],g_panel_page==1&&g_colour_target==2?"Fill ARGB":g_panel_page==1?g_colour_target==1?"Stroke ARGB":"Drawing ARGB":g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&layer_uses_color(g_doc.layers[g_doc.selected_layer].type)?"Stroke ARGB":"Drawing ARGB");
    {num[0]=0;int32_t angle=g_doc.selected_layer>=0?g_doc.layers[g_doc.selected_layer].angle:0;if(angle<0)editor_append_text(num,32,"-");editor_append_uint(num,32,angle<0?-angle:angle);field_set(10,num);}
    num[0]=0;editor_append_uint(num,32,g_doc.brush_spacing);field_set(11,num);num[0]=0;editor_append_uint(num,32,g_doc.brush_smoothing);field_set(12,num);
    field_set(3,g_doc.selected_layer>=0?g_doc.layers[g_doc.selected_layer].name:"");num[0]=0;editor_append_uint(num,32,g_doc.brush_hardness);field_set(4,num);
    for(uint32_t i=5;i<=8;++i){num[0]=0;int32_t value=0;if(g_doc.selected_layer>=0){editor_layer *l=&g_doc.layers[g_doc.selected_layer];value=i==5?l->brightness:i==6?l->contrast:i==7?l->saturation:(int32_t)l->effect_strength;}if(value<0)editor_append_text(num,32,"-");editor_append_uint(num,32,value<0?-value:value);field_set(i,num);}
    for(uint32_t i=0;i<8;++i)num[i]=hex[(g_doc.background>>(28-i*4))&15];num[8]=0;field_set(9,num);
    for(uint32_t i=0;i<6;++i){char rd[256],rn[256];editor_split_path(g_recent[i],rd,256,rn,256);set_button_text(&g_recent_buttons[i],rn);}
    for(uint32_t i=3;i<FIELD_COUNT;++i)
    {
        property_spec s;if(!element_property(i,&s))continue;g_api->gfx_text_set(g_field_labels[i],s.name);
        if(i==3)continue;
        if(i==15){uint32_t c=g_panel_page==1?colour_value():(uint32_t)s.value;for(uint32_t k=0;k<8;++k)num[k]=hex[(c>>(28-k*4))&15];num[8]=0;}
        else{num[0]=0;if(s.value<0)editor_append_text(num,sizeof(num),"-");editor_append_uint(num,sizeof(num),s.value<0?0u-(uint32_t)s.value:(uint32_t)s.value);}
        field_set(i,num);
    }
    if(g_panel_page==1){char hex_value[9];const char *digits="0123456789ABCDEF";uint32_t c=colour_value();for(uint32_t i=0;i<8;++i)hex_value[i]=digits[(c>>(28-i*4))&15];hex_value[8]=0;field_set(15,hex_value);g_api->gfx_text_set(g_field_labels[15],g_colour_target==2?"Shape fill ARGB":g_colour_target==1?"Object stroke ARGB":"Drawing colour ARGB");}
}
static void effect_open(uint32_t kind)
{
    if(!g_doc.edit_mode||kind<1||kind>15)return;
    g_effect_previous_selection=g_doc.selected_layer;g_effect_new=true;
    g_effect_scope={};
    if(g_doc.selected_layer>=0&&g_doc.layers[g_doc.selected_layer].type==EDITOR_LAYER_ADJUSTMENT&&g_doc.layers[g_doc.selected_layer].effect_kind==kind)
    {if(document_begin_scoped_edit(&g_effect_scope)){set_status("Cannot constrain this filter edit to the selection.");return;}g_effect_new=false;g_effect_index=g_doc.selected_layer;g_effect_original=g_doc.layers[g_effect_index];}
    else
    {g_effect_index=document_add_layer(EDITOR_LAYER_ADJUSTMENT);if(g_effect_index<0)return;editor_layer *l=&g_doc.layers[g_effect_index];l->effect_kind=kind;if(kind==4)l->parameters[1]=255;if(kind==5){l->parameters[1]=64;l->parameters[2]=128;l->parameters[3]=192;l->parameters[4]=255;}if(kind==7)l->parameters[0]=50;if(kind==8)l->parameters[0]=10;if(kind==9||kind==15)l->parameters[0]=100;if(kind==10)l->parameters[0]=4;if(kind==11||kind==12)l->parameters[0]=128;if(kind==14)l->parameters[0]=75;}
    const char *names[15]={"Exposure","Hue","Colour balance","Levels","Curves","Invert","Sharpen","Noise","Sepia","Posterize","Threshold","Solarize","Rainbow","Vignette","Grayscale"};
    const char *hints[15]={"Exposure in hundredths of a stop (100 = one stop)","Hue rotation in degrees; wraps around the colour wheel","Red Green Blue: three signed amounts","Black White Midtones: three signed values","Five outputs for input 0/64/128/192/255. Raise middle values to brighten; lower to darken.","Invert RGB; alpha is preserved","Sharpen amount; negative values soften","Noise amount; larger values intensify the effect","Sepia amount: 100 gives warm vintage colours","Number of colour levels; try 2, 4, or 8","Brightness cutoff; try 128 for black and white","Invert channels above the threshold; try 128","Rainbow hue offset in degrees","Edge darkness amount; negative values brighten the edges","Grayscale amount; 100 removes colour, negative values exaggerate it"};
    editor_layer *l=&g_doc.layers[g_effect_index];editor_copy_text(l->name,48,names[kind-1]);
    char text[96]={};uint32_t count=kind==3||kind==4?3:kind==5?5:1;
    for(uint32_t i=0;i<count;++i){if(i)editor_append_text(text,sizeof(text)," ");int32_t n=l->parameters[i];if(n<0)editor_append_text(text,sizeof(text),"-");editor_append_uint(text,sizeof(text),n<0?0u-(uint32_t)n:(uint32_t)n);}
    show_modal(MODAL_EFFECT,names[kind-1],hints[kind-1],"Preview","Apply","Cancel");
    g_api->gfx_obj_set_visible(g_textbox_root,1);g_api->textbox_set_enabled(g_textbox,1);g_api->textbox_set_text(g_textbox,text);g_api->textbox_set_focus(g_textbox,1);
}
static void effect_modal_action(uint32_t action)
{
    if(g_effect_index<0)return;
    if(action==ACTION_MODAL_CANCEL)
    {
        if(g_effect_new)--g_doc.layer_count;else {g_doc.layers[g_effect_index]=g_effect_original;document_cancel_scoped_edit(&g_effect_scope);}
        g_doc.selected_layer=g_effect_previous_selection;g_effect_index=-1;hide_modal();document_request_render();refresh_properties();return;
    }
    if(action!=ACTION_MODAL_PRIMARY&&action!=ACTION_MODAL_SECONDARY)return;
    char text[96];g_api->textbox_text_copy(g_textbox,text,sizeof(text));const char *p=text;int32_t values[8]={};uint32_t count=0;
    while(*p)
    {
        while(*p==' '||*p==',')++p;if(!*p)break;if(count==8){set_status("Too many values.");return;}
        char token[16]={};uint32_t n=0;while(*p&&*p!=' '&&*p!=','){if(n>=15){set_status("Invalid parameter.");return;}token[n++]=*p++;}
        if(!parse_number(token,&values[count++])){set_status("Enter space-separated numbers.");return;}
    }
    editor_layer *l=&g_doc.layers[g_effect_index];uint32_t kind=l->effect_kind,expected=kind==3||kind==4?3:kind==5?5:1;
    if(count!=expected){set_status("Enter the number of values shown above.");return;}
    for(uint32_t i=0;i<8;++i)l->parameters[i]=values[i];document_request_render();
    if(action==ACTION_MODAL_SECONDARY){document_commit();g_effect_scope.split=0;g_effect_index=-1;g_panel_page=2;hide_modal();refresh_properties();}
}

static void text_open(void)
{
    if(g_doc.selected_layer<0||g_doc.layers[g_doc.selected_layer].type!=EDITOR_LAYER_TEXT)return;
    editor_layer *l=&g_doc.layers[g_doc.selected_layer];const char *cursor=l->text;
    for(uint32_t i=0;i<8;++i)
    {
        char line[EDITOR_TEXT_CAP]={};uint32_t n=0;while(*cursor&&*cursor!='\n'&&n+1<sizeof(line))line[n++]=*cursor++;if(*cursor=='\n')++cursor;g_api->textbox_set_text(g_text_lines[i],line);
    }
    if(*cursor){set_status("This text has more than eight lines; preserve it or create another text layer.");return;}
    g_text_face=l->font_face;g_text_align=l->text_align;
    if(g_font_dropdown)g_api->ui_dropdown_set_selected(g_font_dropdown,g_text_face);if(g_align_dropdown)g_api->ui_dropdown_set_selected(g_align_dropdown,g_text_align);
    char size[16]={};editor_append_uint(size,sizeof(size),l->font_size?l->font_size:24);g_api->textbox_set_text(g_quality_box,size);
    show_modal(MODAL_TEXT,"Edit text","Eight lines; font, alignment, and pixel size below.","Apply","Cancel","Cancel");g_api->textbox_set_focus(g_text_lines[0],1);
}
static void text_modal_action(uint32_t action)
{
    if(action!=ACTION_MODAL_PRIMARY){hide_modal();refresh_properties();return;}
    char text[EDITOR_TEXT_CAP]={},line[EDITOR_TEXT_CAP],size[16];uint32_t length=0;
    for(uint32_t i=0;i<8;++i)
    {
        g_api->textbox_text_copy(g_text_lines[i],line,sizeof(line));uint32_t n=0;while(line[n])++n;
        if(length+n+(i?1:0)>=sizeof(text)){set_status("Text is limited to 255 bytes; use another text layer for more.");return;}
        if(i)text[length++]='\n';for(uint32_t k=0;k<n;++k)text[length++]=line[k];
    }
    while(length&&text[length-1]=='\n')text[--length]=0;
    g_api->textbox_text_copy(g_quality_box,size,sizeof(size));int32_t pixels=0;if(!parse_number(size,&pixels)||pixels<6||pixels>256){set_status("Font size must be 6 to 256 pixels.");return;}
    if(g_doc.selected_layer>=0){if(!prepare_element_edit())return;editor_layer *l=&g_doc.layers[g_doc.selected_layer];editor_copy_text(l->text,sizeof(l->text),text);l->font_size=(uint32_t)pixels;l->font_face=g_text_face;l->text_align=g_text_align;document_commit();}
    hide_modal();refresh_properties();
}

static uint32_t hsv_color(uint32_t h,uint32_t s,uint32_t v)
{
    h%=360;uint32_t region=h/60,fraction=(h%60)*255/60;
    uint32_t p=v*(255-s)/255,q=v*(255-s*fraction/255)/255,t=v*(255-s*(255-fraction)/255)/255;
    uint32_t r=0,g=0,b=0;
    switch(region){case 0:r=v;g=t;b=p;break;case 1:r=q;g=v;b=p;break;case 2:r=p;g=v;b=t;break;case 3:r=p;g=q;b=v;break;case 4:r=t;g=p;b=v;break;default:r=v;g=p;b=q;}
    return 0xFF000000|(r<<16)|(g<<8)|b;
}
static void picker_redraw(void)
{
    uint32_t *p=0,stride=0;if(g_api->img_pixels(g_picker_image,&p,&stride))return;
    for(uint32_t y=0;y<128;++y)for(uint32_t x=0;x<160;++x)p[(uint64_t)y*stride+x]=hsv_color(g_picker_hue,x*255/159,(127-y)*255/127);
    g_api->img_touch(g_picker_image);
    if(g_api->img_pixels(g_hue_image,&p,&stride))return;
    for(uint32_t y=0;y<128;++y)for(uint32_t x=0;x<16;++x)p[(uint64_t)y*stride+x]=hsv_color(y*359/127,255,255);
    g_api->img_touch(g_hue_image);
}
static bool workspace_mouse(const sacx_mouse_state &mouse)
{
    if(!g_doc.edit_mode||g_modal_mode!=MODAL_NONE||g_open_menu||export_locks_active())return false;
    int32_t rx=0,ry=0;uint32_t w=0,h=0;g_api->gfx_obj_get_rect(g_root,&rx,&ry,&w,&h);
    int32_t x=mouse.x-rx,y=mouse.y-ry;bool left=(mouse.buttons&1)!=0,pressed=left&&!(g_previous_buttons&1);
    if(g_show_panel&&g_panel_max_scroll[g_panel_page]>0&&pressed&&x>=(int32_t)w-10-sacx_ui_scroll_width(g_theme.scrollbar_width)&&x<=(int32_t)w-9&&y>=g_panel_top&&y<g_panel_bottom)
    {
        int32_t tx=0,ty=0;uint32_t tw=0,th=0;g_api->gfx_obj_get_rect(g_panel_scroll_thumb,&tx,&ty,&tw,&th);
        g_panel_bar_drag=true;g_panel_bar_grab=y>=ty&&y<ty+(int32_t)th?y-ty:(int32_t)th/2;
    }
    if(g_panel_bar_drag)
    {
        int32_t tx=0,ty=0;uint32_t tw=0,th=0;g_api->gfx_obj_get_rect(g_panel_scroll_thumb,&tx,&ty,&tw,&th);
        int32_t range=g_panel_bottom-g_panel_top-(int32_t)th,pos=y-g_panel_top-g_panel_bar_grab;if(range<1)range=1;if(pos<0)pos=0;if(pos>range)pos=range;
        int32_t next=sacx_ui_map(pos,range,0,g_panel_max_scroll[g_panel_page]);
        if(next!=g_panel_scroll[g_panel_page]){g_panel_scroll[g_panel_page]=next;g_layout_w=0;}
        if(!left)g_panel_bar_drag=false;return true;
    }
    if(g_show_panel&&mouse.wheel&&x>=g_panel_left&&y>=g_panel_top&&y<g_panel_bottom)
    {
        int32_t &scroll=g_panel_scroll[g_panel_page],before=scroll;scroll-=mouse.wheel*48;
        if(scroll<0)scroll=0;if(scroll>g_panel_max_scroll[g_panel_page])scroll=g_panel_max_scroll[g_panel_page];
        if(scroll!=before)g_layout_w=0;return true;
    }

    if(g_slider>=0)
    {
        uint32_t i=(uint32_t)g_slider;int32_t pos=x-g_field_x[i],width=(int32_t)g_field_width[i];if(pos<0)pos=0;if(pos>width)pos=width;
        int32_t low=i==10?-180:i>=5&&i<=7?-100: i==0||i==8?1:0,high=i==12?95:i==10?180:i==0?512:i==8?64:100;
        property_spec spec;if(g_panel_page==2&&i>=3&&element_property(i,&spec)){low=spec.low;high=spec.high;}
        int32_t value=sacx_ui_map(pos,width,low,high);char text[32]={};if(value<0)editor_append_text(text,32,"-");editor_append_uint(text,32,value<0?-value:value);
        if(!text_equal(g_slider_display,text)){g_api->textbox_set_text(g_fields[i],text);editor_copy_text(g_slider_display,sizeof(g_slider_display),text);}
        if(!left){g_slider=-1;if(!text_equal(g_slider_initial,text))field_submit(g_fields[i],text,(void *)(uintptr_t)i);}
        return true;
    }
    if(pressed)for(uint32_t i=0;i<FIELD_COUNT;++i)if(g_field_visible[i]&&i!=2&&i!=3&&i!=9&&i!=15&&x>=g_field_x[i]&&x<g_field_x[i]+(int32_t)g_field_width[i]&&y>=g_field_track_y[i]-3&&y<g_field_track_y[i]+7)
    {g_slider=(int32_t)i;g_api->textbox_text_copy(g_fields[i],g_slider_initial,sizeof(g_slider_initial));editor_copy_text(g_slider_display,sizeof(g_slider_display),g_slider_initial);return true;}
    if(g_show_panel&&g_panel_page==1&&g_api->gfx_obj_visible(g_picker_object))
    {
        if(pressed&&y>=g_picker_y&&y<g_picker_y+128&&((x>=g_picker_x&&x<g_picker_x+160)||(x>=g_picker_x+176&&x<g_picker_x+192)))
        {
            g_picker_start_color=colour_value();g_doc.foreground=g_picker_start_color;g_picker_drag=x<g_picker_x+160?1:2;
            uint32_t h;colour_hsv(g_picker_start_color,&h,&g_picker_saved_s,&g_picker_saved_v);g_picker_last_x=g_picker_last_y=-1;
        }
        if(g_picker_drag)
        {
            int32_t py=y-g_picker_y;if(py<0)py=0;if(py>127)py=127;
            int32_t px=x-g_picker_x;if(px<0)px=0;if(px>159)px=159;if(g_picker_drag==2)px=0;
            bool moved=px!=g_picker_last_x||py!=g_picker_last_y;
            if(moved)
            {
                uint32_t alpha=g_picker_start_color&0xFF000000;
                if(g_picker_drag==2){uint32_t hue=(uint32_t)py*359/127;if(hue!=g_picker_hue){g_picker_hue=hue;picker_redraw();}g_doc.foreground=alpha|(hsv_color(g_picker_hue,g_picker_saved_s,g_picker_saved_v)&0xFFFFFF);}
                else g_doc.foreground=alpha|(hsv_color(g_picker_hue,(uint32_t)px*255/159,(127-(uint32_t)py)*255/127)&0xFFFFFF);
                g_picker_last_x=px;g_picker_last_y=py;
            }
            if(!left){if(g_doc.foreground!=g_picker_start_color)colour_apply(g_doc.foreground);g_picker_drag=0;workspace_refresh();}
            else if(moved)workspace_refresh();return true;
        }
    }
    if(mouse.wheel&&g_show_panel&&g_panel_page==0&&x>=g_picker_x&&g_doc.layer_count>6)
    {
        if(mouse.wheel>0&&g_layer_row_base) --g_layer_row_base;
        if(mouse.wheel<0&&g_layer_row_base+6<g_doc.layer_count) ++g_layer_row_base;
        for(uint32_t i=0;i<8;++i){uint32_t index=g_layer_row_base+i;if(index<g_doc.layer_count)set_button_text(&g_layer_rows[i],g_doc.layers[index].name);}
        g_layout_w=0;return true;
    }
    return false;
}
 #include "icons.inc"

static void size_preset_changed(uint32_t,int32_t value,void *)
{
    if(value<1||value>10)return;char text[32]={};editor_append_uint(text,sizeof(text),g_size_w[value]);editor_append_text(text,sizeof(text)," x ");editor_append_uint(text,sizeof(text),g_size_h[value]);g_api->textbox_set_text(g_textbox,text);g_api->textbox_set_focus(g_textbox,1);
}

static int workspace_create(void)
{
    if(create_tool_icons())return ui_fail("Dihcasso UI: tool icon allocation failed");
    g_tabs[0].document=g_active_document;g_tabs[0].fit=1;workspace_recovery_allocate();
    const char *labels[13]={"Edit","<",">","Info","Filmstrip","Slideshow","New","Close tab","Panels","+ Layer","Duplicate","Mask","Paint mask"};
    for(uint32_t i=0;i<13;++i)if(create_button(&g_workspace[i],labels[i],ACTION_MODE+i))return ui_fail("Dihcasso UI: workspace button allocation failed");
    for(uint32_t i=0;i<MAX_TABS;++i)if(create_button(&g_tab_buttons[i],"",ACTION_TAB_BASE+i))return ui_fail("Dihcasso UI: document tab allocation failed");
    const char *menus[8]={"File","Edit","Image","Layer","Select","Filter","View","Help"};
    for(uint32_t i=0;i<8;++i)if(create_button(&g_menus[i],menus[i],ACTION_MENU_BASE+i))return -1;
    for(uint32_t i=0;i<16;++i){if(create_button(&g_menu_items[i],"",ACTION_MENU_ITEM_BASE+i))return -1;g_api->gfx_obj_set_z(g_menu_items[i].root,30);show_button(&g_menu_items[i],0);}
    for(uint32_t i=0;i<FILM_COUNT;++i){g_film_indices[i]=~0u;if(create_button(&g_film_buttons[i],"",ACTION_THUMB_BASE+i))return -1;}
    for(uint32_t i=0;i<6;++i)if(create_button(&g_recent_buttons[i],"",ACTION_RECENT_BASE+i))return -1;
    for(uint32_t i=0;i<8;++i)if(create_button(&g_recent_colour_buttons[i]," ",600+i))return -1;
    if(create_button(&g_play_buttons[0],"Play / pause",510)||create_button(&g_play_buttons[1],"Next frame",511))return -1;
    if(g_api->gfx_obj_add_text("Dihcasso",16,50,2,rgb(237,240,244),255,2,0,0,SACX_TEXT_ALIGN_LEFT,1,&g_heading)||
       g_api->gfx_obj_add_text("",0,0,2,rgb(190,199,211),255,1,0,4,SACX_TEXT_ALIGN_LEFT,0,&g_info_text)||
       g_api->gfx_obj_add_text("Dihcasso\n\nOpen an image to view it.\nChoose Edit when inspiration strikes.\n\nNew offers canvas presets and custom dimensions.",0,0,2,rgb(210,218,228),255,2,0,6,SACX_TEXT_ALIGN_LEFT,0,&g_welcome)||
       g_api->gfx_obj_add_text("",0,0,2,rgb(190,199,211),255,1,0,3,SACX_TEXT_ALIGN_LEFT,0,&g_panel_heading))return ui_fail("Dihcasso UI: workspace heading allocation failed");
    uint32_t objects[4]={g_heading,g_info_text,g_welcome,g_panel_heading};for(uint32_t i=0;i<4;++i)g_api->gfx_obj_set_parent(objects[i],g_root);
    const char *names[FIELD_COUNT]={"Size","Opacity %","Colour (ARGB)","Layer name","Hardness %","Brightness","Contrast","Saturation","Effect strength","Gradient end ARGB","Angle degrees","Brush spacing %","Smoothing %","Stroke width (px)","Opacity %","Colour (ARGB)","Softness %"};
    sacx_textbox_style st=sacx_textbox_style_default();st.fill=rgb(26,29,35);st.focus_fill=rgb(34,40,49);st.outline=rgb(65,73,84);st.focus_outline=rgb(50,214,255);st.text_color=rgb(235,240,246);
    st.text_scale=ui_text_scale();st.padding_y=4;
    for(uint32_t i=0;i<FIELD_COUNT;++i)
    {
        if(g_api->textbox_add_rect(0,0,90,26,5,&st,field_submit,(void *)(uintptr_t)i,&g_fields[i])||g_api->textbox_root(g_fields[i],&g_field_roots[i])||
           g_api->gfx_obj_add_text(names[i],0,0,3,rgb(174,185,201),255,1,0,0,SACX_TEXT_ALIGN_LEFT,0,&g_field_labels[i]))return ui_fail("Dihcasso UI: property field allocation failed");
        g_api->gfx_obj_set_parent(g_field_roots[i],g_root);g_api->gfx_obj_set_parent(g_field_labels[i],g_root);
        if(g_api->gfx_obj_add_rect(0,0,100,4,6,rgb(50,150,180),0,&g_field_tracks[i]))return -1;g_api->gfx_obj_set_parent(g_field_tracks[i],g_root);
    }
    const char *panel_names[4]={"Layer","Colour","Props","Undo"};
    for(uint32_t i=0;i<4;++i)if(create_button(&g_panel_tabs[i],panel_names[i],520+i))return -1;
    if(g_api->img_create(160,128,0,&g_picker_image)||g_api->img_create(16,128,0,&g_hue_image)||
       g_api->gfx_obj_add_image_from_img(g_picker_image,0,0,&g_picker_object)||g_api->gfx_obj_add_image_from_img(g_hue_image,0,0,&g_hue_object))return ui_fail("Dihcasso UI: colour picker allocation failed");
    g_api->gfx_obj_set_parent(g_picker_object,g_root);g_api->gfx_obj_set_parent(g_hue_object,g_root);
    picker_redraw();
    const char *targets[3]={"Drawing","Stroke","Fill"};for(uint32_t i=0;i<3;++i)if(create_button(&g_colour_targets[i],targets[i],630+i))return -1;
    if(g_api->gfx_obj_add_rect(0,0,7,7,8,rgb(0,0,0),0,&g_colour_marker)||g_api->gfx_obj_add_rect(0,0,20,3,8,rgb(255,255,255),0,&g_colour_hue_marker))return -1;
    g_api->gfx_obj_set_parent(g_colour_marker,g_root);g_api->gfx_obj_set_parent(g_colour_hue_marker,g_root);g_api->gfx_obj_set_alpha(g_colour_marker,0);g_api->gfx_obj_set_outline_rgb(g_colour_marker,255,255,255);g_api->gfx_obj_set_outline_width(g_colour_marker,2);
    const char *colour_labels[2]={"Recent colours","Saved (Ctrl-click saves)"};for(uint32_t i=0;i<2;++i){if(g_api->gfx_obj_add_text(colour_labels[i],0,0,3,rgb(174,185,201),255,ui_text_scale(),0,0,SACX_TEXT_ALIGN_LEFT,0,&g_colour_labels[i]))return -1;g_api->gfx_obj_set_parent(g_colour_labels[i],g_root);}
    if(create_button(&g_edit_text_button,"Edit text...",570))return -1;
    if(create_button(&g_deselect_button,"Deselect",ACTION_DESELECT))return ui_fail("Dihcasso UI: deselect control allocation failed");
    for(uint32_t i=0;i<8;++i){if(g_api->textbox_add_rect(0,0,390,26,25,&st,0,0,&g_text_lines[i])||g_api->textbox_root(g_text_lines[i],&g_text_line_roots[i]))return -1;g_api->gfx_obj_set_parent(g_text_line_roots[i],g_root);g_api->gfx_obj_set_visible(g_text_line_roots[i],0);if(SACX_API_HAS(g_api,textbox_set_max_len))g_api->textbox_set_max_len(g_text_lines[i],255);}
    const char *fonts[3]={"Sans","Serif","Mono"},*aligns[3]={"Left","Centre","Right"};
    if(SACX_API_HAS(g_api,ui_dropdown_create))
    {
        if(g_api->ui_dropdown_create(g_root,0,0,130,28,25,fonts,3,0,[](uint32_t,int32_t v,void *){if(v>=0&&v<3)g_text_face=(uint32_t)v;},0,&g_font_dropdown,&g_font_root)||
           g_api->ui_dropdown_create(g_root,0,0,120,28,25,aligns,3,0,[](uint32_t,int32_t v,void *){if(v>=0&&v<3)g_text_align=(uint32_t)v;},0,&g_align_dropdown,&g_align_root))return -1;
        g_api->gfx_obj_set_visible(g_font_root,0);g_api->gfx_obj_set_visible(g_align_root,0);
    }
    const char *sizes[11]={"Custom dimensions","1080p - 1920 x 1080","720p - 1280 x 720","480p - 854 x 480","360p - 640 x 360","Square - 1080 x 1080","Portrait - 1080 x 1920","Pixel art - 64 x 64","Pixel art - 32 x 32","Pixel art - 16 x 16","Pixel art - 8 x 8"};
    if(g_api->ui_dropdown_create(g_root,0,0,250,28,25,sizes,11,0,size_preset_changed,0,&g_size_dropdown,&g_size_root))return -1;g_api->gfx_obj_set_visible(g_size_root,0);
    const char *formats[3]={"PNG (transparency)","JPEG","BMP"};
    if(SACX_API_HAS(g_api,ui_dropdown_create))
    {
        if(g_api->ui_dropdown_create(g_root,0,0,190,28,25,formats,3,0,
           [](uint32_t,int32_t value,void *){if(value>=0&&value<3)g_export_format=(uint32_t)value+1;},0,&g_export_dropdown,&g_export_dropdown_root))return -1;
        g_api->gfx_obj_set_visible(g_export_dropdown_root,0);
    }
    if(g_api->textbox_add_rect(0,0,80,28,25,&st,0,0,&g_quality_box)||g_api->textbox_root(g_quality_box,&g_quality_root)||
       g_api->textbox_add_rect(0,0,120,28,25,&st,0,0,&g_background_box)||g_api->textbox_root(g_background_box,&g_background_root))return -1;
    g_api->gfx_obj_set_parent(g_quality_root,g_root);g_api->gfx_obj_set_parent(g_background_root,g_root);
    g_api->gfx_obj_set_visible(g_quality_root,0);g_api->gfx_obj_set_visible(g_background_root,0);
    g_api->textbox_set_text(g_quality_box,"90");g_api->textbox_set_text(g_background_box,"FFFFFF");
    uint32_t f=0,read=0;
    if(g_api->file_open("0:/Documents/Dihcasso.colors",SACX_FILE_READ,&f)==0){uint32_t values[9];if(!g_api->file_read(f,values,sizeof(values),&read)&&read==sizeof(values)&&values[0]<=8){g_recent_colour_count=values[0];for(uint32_t i=0;i<8;++i)g_recent_colours[i]=values[i+1];}g_api->file_close(f);}
    if(g_api->file_open("0:/Documents/Dihcasso.palette",SACX_FILE_READ,&f)==0){uint32_t colors[5];if(!g_api->file_read(f,colors,sizeof(colors),&read)&&read==sizeof(colors))for(uint32_t i=0;i<5;++i)g_swatches[i]=colors[i];g_api->file_close(f);}
    for(uint32_t i=0;i<5;++i){sacx_button_style sw=sacx_button_style_default();sw.fill=rgb((uint8_t)(g_swatches[i]>>16),(uint8_t)(g_swatches[i]>>8),(uint8_t)g_swatches[i]);sw.hover_fill=sw.fill;sw.pressed_fill=sw.fill;g_api->button_set_style(g_colors[i].button,&sw);set_button_text(&g_colors[i]," ");}
    if(g_api->file_open("0:/Documents/Dihcasso.recents",SACX_FILE_READ,&f)==0)
    {g_api->file_read(f,g_recent,sizeof(g_recent),&read);g_api->file_close(f);if(read!=sizeof(g_recent))editor_zero_memory(g_recent,sizeof(g_recent));for(uint32_t i=0;i<6;++i)g_recent[i][EDITOR_PATH_CAP-1]=0;}
    uint32_t text_objects[]={g_status_text,g_layer_title,g_property_text,g_modal_body,g_info_text,g_panel_heading};
    for(uint32_t obj:text_objects)g_api->gfx_text_set_scale(obj,ui_text_scale());
    g_api->gfx_text_set_scale(g_modal_title,ui_text_scale(22));g_api->gfx_text_set_scale(g_heading,ui_text_scale(22));g_api->gfx_text_set_scale(g_welcome,ui_text_scale(20));
    for(uint32_t obj:g_field_labels)g_api->gfx_text_set_scale(obj,ui_text_scale());
    for(uint32_t &obj:g_modal_field_labels)
    {
        if(g_api->gfx_obj_add_text("",0,0,26,rgb(190,199,211),255,ui_text_scale(),0,0,SACX_TEXT_ALIGN_LEFT,0,&obj))return ui_fail("Dihcasso UI: dialog field label allocation failed");
        g_api->gfx_obj_set_parent(obj,g_root);
    }
    if(g_api->gfx_obj_add_rect(0,0,3,1,6,rgb(49,59,70),0,&g_panel_scroll_track)||g_api->gfx_obj_add_rect(0,0,3,1,7,rgb(72,169,196),0,&g_panel_scroll_thumb))return ui_fail("Dihcasso UI: panel scrollbar allocation failed");
    g_api->gfx_obj_set_parent(g_panel_scroll_track,g_root);g_api->gfx_obj_set_parent(g_panel_scroll_thumb,g_root);
    workspace_refresh();return 0;
}

static void workspace_recovery_allocate(void)
{
    workspace_tab *tab=&g_tabs[g_active_tab];tab->recovery_tick_ms=editor_now_ms();tab->recovered_version=~0u;
    editor_copy_text(tab->recovery,sizeof(tab->recovery),"0:/Documents/Dihcasso/Recovery/doc");
    editor_append_uint(tab->recovery,sizeof(tab->recovery),(uint32_t)g_api->time_ticks());editor_append_text(tab->recovery,sizeof(tab->recovery),"_");
    editor_append_uint(tab->recovery,sizeof(tab->recovery),(uint32_t)((uintptr_t)tab->document>>4));editor_append_text(tab->recovery,sizeof(tab->recovery),".dihc");
}
static void workspace_clear_recovery(void)
{
    if(g_tabs[g_active_tab].recovery[0])g_api->file_unlink(g_tabs[g_active_tab].recovery);
}
static void workspace_offer_recovery(void)
{
    if(!g_recovery_scan&&g_api->dir_open("0:/Documents/Dihcasso/Recovery",&g_recovery_scan))return;
    sacx_dirent entry={};
    while(g_api->dir_next(g_recovery_scan,&entry)>0)
    {
        if(entry.is_dir||!editor_path_has_extension(entry.name,".dihc"))continue;
        editor_copy_text(g_recovery_path,sizeof(g_recovery_path),"0:/Documents/Dihcasso/Recovery/");editor_append_text(g_recovery_path,sizeof(g_recovery_path),entry.name);
        uint32_t f=0,read=0,magic=0;if(g_api->file_open(g_recovery_path,SACX_FILE_READ,&f))continue;
        int rc=g_api->file_read(f,&magic,4,&read);g_api->file_close(f);if(rc||read!=4||magic!=0x43484944)continue;
        show_modal(MODAL_RECOVER,"Recover artwork?","Dihcasso found an automatic recovery snapshot.","Recover","Delete","Later");return;
    }
    g_api->dir_close(g_recovery_scan);g_recovery_scan=0;
}
static sacx_mouse_state g_recovery_mouse;
static bool g_recovery_had_focus=false,g_recovery_interrupted=false;
static sacx_mouse_state g_recovery_observed_mouse;
static uint64_t g_recovery_last_input_ms;
static bool g_recovery_observed_valid=false;
static int recovery_interrupted(void)
{
    bool focused=g_api->window_focused(g_window)!=0;sacx_mouse_state mouse={};
    if(g_api->mouse_get_state(&mouse))return 0;
    if(focused&&(!g_recovery_had_focus||mouse.x!=g_recovery_mouse.x||mouse.y!=g_recovery_mouse.y||mouse.buttons||mouse.wheel))
        g_recovery_interrupted=true;
    if(focused&&SACX_API_HAS(g_api,input_key_down))
    {
        for(uint32_t key=4;key<0x74&&!g_recovery_interrupted;++key)if(g_api->input_key_down((uint8_t)key))g_recovery_interrupted=true;
        for(uint32_t key=0xE0;key<0xE8&&!g_recovery_interrupted;++key)if(g_api->input_key_down((uint8_t)key))g_recovery_interrupted=true;
    }
    return g_recovery_interrupted?1:0;
}
static void workspace_recovery_step(void)
{
    uint64_t now=editor_now_ms();sacx_mouse_state observed={};
    if(!g_api->mouse_get_state(&observed))
    {
        if(!g_recovery_observed_valid||observed.x!=g_recovery_observed_mouse.x||observed.y!=g_recovery_observed_mouse.y||observed.buttons||observed.wheel||g_dragging)
            g_recovery_last_input_ms=now;
        g_recovery_observed_mouse=observed;g_recovery_observed_valid=true;
    }
    if(project_io_active()||g_export_busy||g_dragging||g_modal_mode!=MODAL_NONE)return;
    uint32_t index=MAX_TABS;
    for(uint32_t i=0;i<g_tab_count;++i)
    {
        workspace_tab *candidate=&g_tabs[i];editor_document *d=candidate->document;
        if(i!=g_active_tab&&d->dirty&&d->render_pending)
        {
            // A tab switched away before its last render finished still needs
            // to become recoverable. Advance it without a synchronous drain.
            editor_document *active=g_active_document;g_active_document=d;
            (void)document_render_step(64);g_active_document=active;return;
        }
        if(d->dirty&&d->canvas_w&&!d->render_pending&&!d->preview_incomplete&&now>=d->last_edit_ms+5000&&now>=g_recovery_last_input_ms+5000&&now>=candidate->recovery_tick_ms+60000&&
           candidate->recovered_version!=d->preview_version){index=i;break;}
    }
    if(index==MAX_TABS)return;
    workspace_tab *tab=&g_tabs[index];
    g_recovery_mouse={};g_api->mouse_get_state(&g_recovery_mouse);
    g_recovery_had_focus=g_api->window_focused(g_window)!=0;g_recovery_interrupted=false;
    if(recovery_interrupted()){g_recovery_last_input_ms=now;return;}
    tab->recovery_tick_ms=now;
    if(SACX_API_HAS(g_api,file_mkdir))
    {g_api->file_mkdir("0:/Documents");g_api->file_mkdir("0:/Documents/Dihcasso");g_api->file_mkdir("0:/Documents/Dihcasso/Recovery");}
    if(!tab->recovery[0])return;
    editor_document *active=g_active_document;g_active_document=tab->document;
    char raw[EDITOR_PATH_CAP],friendly[EDITOR_PATH_CAP];
    editor_copy_text(raw,sizeof(raw),g_doc.project_raw);editor_copy_text(friendly,sizeof(friendly),g_doc.project_friendly);
    uint32_t saved=g_doc.saved_history_pos;
    uint64_t started=SACX_API_HAS(g_api,time_monotonic_ms)?g_api->time_monotonic_ms():0;
    project_set_io_cancel_callback(recovery_interrupted);
    int rc=native_project_save(tab->recovery,tab->recovery);
    project_set_io_cancel_callback(0);
    tab->recovery_tick_ms=editor_now_ms();
    editor_copy_text(g_doc.project_raw,sizeof(g_doc.project_raw),raw);editor_copy_text(g_doc.project_friendly,sizeof(g_doc.project_friendly),friendly);
    g_doc.dirty=1;g_doc.saved_history_pos=saved;
    if(!rc)tab->recovered_version=g_doc.preview_version;
    else if(g_api->log&&!g_recovery_interrupted)g_api->log("Dihcasso: recovery snapshot could not be saved");
    if(g_api->log&&SACX_API_HAS(g_api,time_monotonic_ms)&&g_api->time_monotonic_ms()-started>=2000)
    {char message[96]="Dihcasso: slow recovery ms=";editor_append_uint(message,sizeof(message),(uint32_t)(g_api->time_monotonic_ms()-started));g_api->log(message);}
    g_active_document=active;
}

static void workspace_menu(uint32_t menu)
{
    bool close=g_open_menu==menu+1;g_open_menu=0;g_menu_count=0;
    for(uint32_t i=0;i<16;++i)show_button(&g_menu_items[i],0);
    if(close)return;g_open_menu=menu+1;
    int32_t root_x=0,root_y=0;uint32_t root_w=0,root_h=0;g_api->gfx_obj_get_rect(g_root,&root_x,&root_y,&root_w,&root_h);
    g_menu_x=!g_doc.edit_mode&&menu==6?(int32_t)root_w-252:12+(int32_t)menu*60;
    g_menu_y=!g_doc.edit_mode&&g_tab_count==1?74:98;
    sacx_mouse_state mouse={};g_api->mouse_get_state(&mouse);g_menu_previous_buttons=mouse.buttons;
    struct item{const char *label;uint32_t action;};
    const item lists[9][16]={
      {{"Open...  Ctrl+O",ACTION_OPEN},{"New canvas",ACTION_NEW},{"Save project  Ctrl+S",ACTION_SAVE},{"Save project as...",ACTION_SAVE_AS},{"Export image  Ctrl+E",ACTION_EXPORT},{"New square 1080",581},{"New portrait 1080 x 1920",582},{"Close tab  Ctrl+W",ACTION_CLOSE_TAB}},
      {{"Undo  Ctrl+Z",ACTION_UNDO},{"Redo  Ctrl+Shift+Z",ACTION_REDO},{"Copy composite  Ctrl+C",ACTION_COPY},{"Paste as layer  Ctrl+V",500},{"Hard round brush",550},{"Soft round brush",551},{"Pixel pencil",552},{"Clear undo history",590}},
      {{"Canvas size...",580},{"Resize image...",ACTION_RESIZE},{"Export size...",646},{"Rotate clockwise",ACTION_ROTATE},{"Flip horizontally",ACTION_FLIP_X},{"Flip vertically",ACTION_FLIP_Y},{"Crop free",583},{"Crop square",584},{"Crop 16:9",585},{"Smooth / nearest resize",594}},
      {{"New paint layer",ACTION_NEW_LAYER},{"New group",530},{"Duplicate layer",ACTION_DUPLICATE},{"Add white mask",ACTION_MASK},{"Edit mask / pixels",ACTION_MASK_EDIT},{"Next blend mode",ACTION_BLEND},{"Raise",ACTION_LAYER_UP},{"Lower",ACTION_LAYER_DOWN},{"Show / hide",ACTION_LAYER_VISIBLE},{"Lock / unlock",ACTION_LAYER_LOCK},{"Delete",ACTION_LAYER_DELETE},{"Merge down",591},{"Flatten visible",592},{"Toggle shape fill",593}},
      {{"Rectangle  M",ACTION_TOOL_BASE+EDITOR_TOOL_RECT_SELECT},{"Ellipse",ACTION_TOOL_BASE+EDITOR_TOOL_ELLIPSE_SELECT},{"Magic wand  W",ACTION_TOOL_BASE+EDITOR_TOOL_WAND},{"Select all  Ctrl+A",ACTION_SELECTION_ALL},{"Deselect  Ctrl+D",ACTION_DESELECT},{"Invert selection",ACTION_INVERT},{"Lasso",ACTION_TOOL_BASE+EDITOR_TOOL_LASSO},{"Polygon lasso",ACTION_TOOL_BASE+EDITOR_TOOL_POLYGON},{"Feather 3 px",531},{"Grow 1 px",532},{"Shrink 1 px",533}},
      {{"Adjustment layer",ACTION_TOOL_BASE+EDITOR_TOOL_ADJUSTMENT},{"Blur region",ACTION_TOOL_BASE+EDITOR_TOOL_BLUR},{"Pixelate region",ACTION_TOOL_BASE+EDITOR_TOOL_PIXELATE},{"Redact region",ACTION_TOOL_BASE+EDITOR_TOOL_REDACT},{"Exposure...",540},{"Hue...",541},{"Colour balance...",542},{"Levels...",543},{"Curves...",544},{"Invert...",545},{"Sharpen...",546},{"Noise...",547},{"Grayscale...",647},{"More fun filters...",620}},
      {{"Fit  F",ACTION_FIT},{"Actual size  1",ACTION_ACTUAL},{"Zoom in  +",ACTION_ZOOM_IN},{"Zoom out  -",ACTION_ZOOM_OUT},{"Filmstrip",ACTION_FILM},{"Image information",ACTION_INFO},{"Slideshow",ACTION_SLIDESHOW},{"Pixel grid",560},{"Fullscreen  F11",512},{"Show / hide panels  Tab",ACTION_PANEL}},
      {{"Tools and shortcuts",ACTION_HELP}},
      {{"Sepia...",640},{"Posterize...",641},{"Threshold...",642},{"Solarize...",643},{"Rainbow...",644},{"Vignette...",645}}
    };
    g_menu_row_height=line_height()+10;if(g_menu_row_height<28)g_menu_row_height=28;g_menu_width=240;
    uint32_t count=0;for(;count<16&&lists[menu][count].label;++count){uint32_t width=ui_text_width(lists[menu][count].label,ui_text_scale())+24;if(width>g_menu_width)g_menu_width=width;}
    if(g_menu_width>root_w-20)g_menu_width=root_w-20;
    int32_t anchor_x=0,anchor_y=0;uint32_t anchor_w=0,anchor_h=0;
    g_api->gfx_obj_get_rect(g_menus[menu==8?5:menu].root,&anchor_x,&anchor_y,&anchor_w,&anchor_h);g_menu_x=anchor_x;g_menu_y=anchor_y+anchor_h+2;
    if(g_menu_x+(int32_t)g_menu_width>(int32_t)root_w-10)g_menu_x=root_w-g_menu_width-10;
    if(g_menu_y+(int32_t)(count*g_menu_row_height)>(int32_t)root_h-8)g_menu_y=root_h-count*g_menu_row_height-8;
    for(uint32_t i=0;i<16&&lists[menu][i].label;++i)
    {
        set_button_text(&g_menu_items[i],lists[menu][i].label);g_menu_actions[i]=lists[menu][i].action;
        layout_button(&g_menu_items[i],g_menu_x,g_menu_y+(int32_t)i*g_menu_row_height,g_menu_width,g_menu_row_height);
        g_api->gfx_text_set_align(g_menu_items[i].label,SACX_TEXT_ALIGN_LEFT);g_api->gfx_text_set_pos(g_menu_items[i].label,10,text_center_y(g_menu_row_height));
        show_button(&g_menu_items[i],1);++g_menu_count;
    }
}
static bool workspace_menu_input(void)
{
    if(!g_open_menu)return false;
    sacx_mouse_state mouse={};if(g_api->mouse_get_state(&mouse))return true;
    int32_t rx=0,ry=0;uint32_t w=0,h=0;g_api->gfx_obj_get_rect(g_root,&rx,&ry,&w,&h);
    int32_t x=mouse.x-rx,y=mouse.y-ry,mx=g_menu_x;
    bool pressed=(mouse.buttons&1)&&!(g_menu_previous_buttons&1);
    bool outside=!(x>=mx&&x<mx+(int32_t)g_menu_width&&y>=g_menu_y&&y<g_menu_y+(int32_t)(g_menu_count*g_menu_row_height))&&!(y>=g_menu_y-(int32_t)g_menu_row_height&&y<g_menu_y);
    if(g_api->input_key_pressed(SACX_KEY_ESCAPE)||(pressed&&outside))workspace_menu(g_open_menu-1);
    g_menu_previous_buttons=mouse.buttons;g_previous_buttons=mouse.buttons;return true;
}
#include "layout.inc"
