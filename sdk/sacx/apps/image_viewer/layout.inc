// All measurements are logical pixels; SACX applies the display scale once.
static uint32_t ui_max(uint32_t a,uint32_t b){return a>b?a:b;}
static bool panel_fits(int32_t y,uint32_t height){return y>=g_panel_top&&y+(int32_t)height<=g_panel_bottom;}
static uint32_t text_lines(const char *s){uint32_t n=1;for(;*s;++s)if(*s=='\n')++n;return n;}
static void limit_text_lines(char *text,uint32_t max_lines)
{uint32_t line=1;for(char *p=text;*p;++p)if(*p=='\n'&&++line>max_lines){*p=0;return;}}
static void workspace_layout(void)
{
    int32_t rx=0,ry=0;uint32_t w=0,h=0;if(g_api->gfx_obj_get_rect(g_root,&rx,&ry,&w,&h))return;
    if(w<400)w=400;if(h<300)h=300;
    bool edit=g_doc.edit_mode&&g_doc.canvas_w,panels=edit&&g_show_panel;
    bool tabs=edit||g_tab_count>1;
    bool selected=g_doc.selection||g_lasso_count;static bool last_selection=false;
    uint32_t th=line_height(),bh=ui_max(28,th+10),input_h=th+10,field_h=th+4+input_h+12;
    uint32_t tab_y=42,menu_y=tab_y+bh+6,toolbar_y=menu_y+bh+6;
    uint32_t cy=edit?toolbar_y+field_h+8:(tabs?tab_y+bh+10:44)+bh+10;
    uint32_t left=panels?100:10,right=(edit?panels:g_show_info)?228:0;
    uint32_t footer=edit?bh+4:th+bh+12,film=!edit&&g_show_film?104:0;
    int32_t viewer_y=tabs?(int32_t)(tab_y+bh+8):44;
    g_view_screen_x=rx+(int32_t)left;g_view_screen_y=ry+(int32_t)cy;
    if(g_layout_w==w&&g_layout_h==h&&g_layout_modal==g_modal_mode&&g_layout_layer_count==g_doc.layer_count&&g_layout_selected_type==g_doc.selected_layer&&selected==last_selection)return;
    last_selection=selected;
    if(g_open_menu&&g_layout_w&&(g_layout_w!=w||g_layout_h!=h)){for(ui_button &item:g_menu_items)show_button(&item,0);g_open_menu=0;}
    uint32_t oldw=g_view_w,oldh=g_view_h;
    g_view_w=w>left+right+20?w-left-right-20:1;
    g_view_h=h>cy+film+footer+8?h-cy-film-footer-8:1;
    g_api->gfx_obj_set_rect(g_canvas,left,cy,g_view_w,g_view_h);
    g_api->gfx_image_set_pos(g_checker_obj,0,0);g_api->gfx_image_set_size(g_checker_obj,g_view_w,g_view_h);
    g_api->gfx_obj_set_visible(g_canvas,g_doc.canvas_w!=0);g_api->gfx_obj_set_visible(g_checker_obj,g_doc.canvas_w!=0);
    for(uint32_t i=0;i<MAX_TABS;++i){uint32_t tw=(w-20)/g_tab_count;show_button(&g_tab_buttons[i],tabs&&i<g_tab_count);layout_button(&g_tab_buttons[i],10+i*tw,tab_y,tw-4,bh);}
    for(uint32_t i=0;i<8;++i){show_button(&g_menus[i],edit);layout_button(&g_menus[i],10+i*66,menu_y,62,bh);}
    for(uint32_t i=0;i<15;++i)show_button(&g_top[i],0);
    for(uint32_t i=0;i<13;++i)show_button(&g_workspace[i],0);
    g_api->gfx_obj_set_visible(g_heading,!edit&&g_doc.canvas_w);
    g_api->gfx_text_set_pos(g_heading,16,viewer_y+(bh-g_api->text_line_height(ui_text_scale(22),0))/2);
    char path_dir[256],name[256];editor_split_path(g_doc.project_friendly[0]?g_doc.project_friendly:g_doc.source_friendly,path_dir,sizeof(path_dir),name,sizeof(name));
    ui_fit_text(g_heading_text,sizeof(g_heading_text),name,w>440?w-440:0,ui_text_scale(22));g_api->gfx_text_set(g_heading,g_heading_text);
    const uint32_t edit_top[5]={0,1,2,4,5};
    uint32_t context_x=10;
    if(edit)for(uint32_t i=0;i<5;++i){ui_button &button=g_top[edit_top[i]];uint32_t width=ui_max(56,ui_text_width(button.text,ui_text_scale())+16);show_button(&button,1);layout_button(&button,context_x,toolbar_y,width,bh);context_x+=width+4;}
    else if(g_doc.canvas_w){show_button(&g_top[0],1);layout_button(&g_top[0],w-358,viewer_y,54,bh);show_button(&g_top[2],1);layout_button(&g_top[2],w-298,viewer_y,64,bh);}
    context_x+=16;
    show_button(&g_deselect_button,edit&&selected);layout_button(&g_deselect_button,w-96,toolbar_y,86,bh);
    show_button(&g_workspace[0],g_doc.canvas_w!=0);layout_button(&g_workspace[0],w-78,edit?menu_y:viewer_y,66,bh);
    if(!g_doc.canvas_w)
    {
        show_button(&g_top[0],1);show_button(&g_workspace[6],1);
        layout_button(&g_top[0],w/2-170,h/2,160,bh+6);layout_button(&g_workspace[6],w/2+10,h/2,160,bh+6);
    }
    if(!edit&&g_doc.canvas_w)
    {
        show_button(&g_workspace[3],1);layout_button(&g_workspace[3],w-228,viewer_y,56,bh);
        show_button(&g_menus[6],1);layout_button(&g_menus[6],w-166,viewer_y,82,bh);
        for(uint32_t i=1;i<=2;++i){show_button(&g_workspace[i],g_folder_count>1);layout_button(&g_workspace[i],left+(i==1?8:g_view_w-44),cy+g_view_h/2-18,36,36);}
        show_button(&g_workspace[5],1);layout_button(&g_workspace[5],10,h-bh-4,92,bh);
    }
    show_button(&g_workspace[8],edit);layout_button(&g_workspace[8],w-166,menu_y,82,bh);
    g_tools_y=cy;g_tools_pitch=32;
    if(h>cy+footer+12&&12*32>h-cy-footer-12)g_tools_pitch=(h-cy-footer-12)/12;
    if(g_tools_pitch<24)g_tools_pitch=24;
    g_tools_pitch&=~1;
    for(uint32_t i=0;i<EDITOR_TOOL_COUNT;++i)
    {
        bool visible=panels&&cy+(i/2+1)*g_tools_pitch<h-footer;
        show_button(&g_tools[i],visible);g_api->gfx_obj_set_visible(g_tools[i].label,0);
        uint32_t tool_h=g_tools_pitch-4;layout_button(&g_tools[i],8+(i%2)*44,cy+(i/2)*g_tools_pitch,42,tool_h);
        g_api->gfx_image_set_pos(g_tool_icon_objects[i],11,(int32_t)(tool_h-20)/2);
    }
    int32_t px=(int32_t)w-226;uint32_t pw=212;
    g_panel_left=px;g_panel_top=cy+bh+8;g_panel_bottom=(int32_t)h-footer-8;
    uint32_t tab_widths[4],tab_total=12;
    for(uint32_t i=0;i<4;++i){tab_widths[i]=ui_text_width(g_panel_tabs[i].text,ui_text_scale())+8;tab_total+=tab_widths[i];}
    uint32_t tab_extra=pw>tab_total?pw-tab_total:0;int32_t tab_x=px;
    for(uint32_t i=0;i<4;++i){uint32_t width=tab_widths[i]+tab_extra/4+(i==3?tab_extra%4:0);show_button(&g_panel_tabs[i],panels);layout_button(&g_panel_tabs[i],tab_x,cy,width,bh);tab_x+=width+4;}
    g_api->gfx_obj_set_visible(g_layer_title,0);
    uint32_t colour_head=th+4+bh+8,colour_recent=colour_head+128+8,colour_saved=colour_recent+th+16+8,colour_fields=colour_saved+th+bh+16;
    uint32_t content_h=g_panel_page==0?6*(bh+4)+8+3*(bh+4)+12+2*(bh+4)+3*(th+2):g_panel_page==1?colour_fields+5*field_h:8*(bh+4);
    bool text_layer=edit&&g_doc.selected_layer>=0&&g_doc.layers[g_doc.selected_layer].type==EDITOR_LAYER_TEXT;
    static char props[512];ui_wrap_text(props,sizeof(props),g_property_buf,pw);uint32_t props_h=text_lines(props)*(th+2);
    if(g_panel_page==2){uint32_t fields=0;for(uint32_t i=3;i<FIELD_COUNT;++i){property_spec s;if(element_property(i,&s))++fields;}content_h=fields*field_h+(text_layer?bh+12:0)+8;}
    int32_t max_scroll=(int32_t)content_h-(g_panel_bottom-g_panel_top);if(max_scroll<0)max_scroll=0;
    g_panel_max_scroll[g_panel_page]=max_scroll;if(g_panel_scroll[g_panel_page]>max_scroll)g_panel_scroll[g_panel_page]=max_scroll;
    bool scrollbar=panels&&max_scroll>0;g_api->gfx_obj_set_visible(g_panel_scroll_track,scrollbar);g_api->gfx_obj_set_visible(g_panel_scroll_thumb,scrollbar);
    uint32_t available=g_panel_bottom>g_panel_top?g_panel_bottom-g_panel_top:1,thumb=content_h?available*available/content_h:available;if(thumb<24)thumb=24;if(thumb>available)thumb=available;
    int32_t bar_width=sacx_ui_scroll_width(g_theme.scrollbar_width);
    int32_t bar_x=(int32_t)w-9-bar_width;
    g_api->gfx_obj_set_rect(g_panel_scroll_track,bar_x,g_panel_top,bar_width,available);
    g_api->gfx_obj_set_rect(g_panel_scroll_thumb,bar_x,g_panel_top+sacx_ui_map(g_panel_scroll[g_panel_page],max_scroll,0,available-thumb),bar_width,thumb);
    int32_t origin=g_panel_top-g_panel_scroll[g_panel_page];
    for(uint32_t i=0;i<8;++i)
    {
        int32_t y=origin+i*(bh+4);bool visible=panels&&panel_fits(y,bh)&&((g_panel_page==0&&i<6&&g_layer_row_base+i<g_doc.layer_count)||(g_panel_page==3&&i<g_doc.history_count));
        show_button(&g_layer_rows[i],visible);layout_button(&g_layer_rows[i],px,y,pw,bh);
        if(g_panel_page==3&&i<g_doc.history_count){char label[32]={};uint32_t index=g_doc.history_count>8?g_doc.history_count-8+i:i;editor_append_text(label,32,index==g_doc.history_pos?"> ":"  ");editor_append_text(label,32,index?"Change ":"Original ");editor_append_uint(label,32,index);set_button_text(&g_layer_rows[i],label);layout_button(&g_layer_rows[i],px,y,pw,bh);}
    }
    for(uint32_t i=0;i<17;++i)show_button(&g_properties[i],0);
    int32_t controls=origin+6*(bh+4)+8;
    for(uint32_t i=0;i<5;++i)
    {
        int32_t y=controls+(i/2)*(bh+4);
        show_button(&g_properties[i],panels&&g_panel_page==0&&g_doc.selected_layer>=0&&panel_fits(y,bh));layout_button(&g_properties[i],px+(i%2)*108,y,i==4?pw:104,bh);
        y=origin+colour_saved+th;show_button(&g_colors[i],panels&&g_panel_page==1&&panel_fits(y,bh));layout_button(&g_colors[i],px+i*43,y,39,bh);
    }
    for(uint32_t i=9;i<13;++i){int32_t y=controls+3*(bh+4)+12+((i-9)/2)*(bh+4);show_button(&g_workspace[i],panels&&g_panel_page==0&&panel_fits(y,bh));layout_button(&g_workspace[i],px+((i-9)%2)*108,y,104,bh);}
    uint32_t property_rank=0;
    for(uint32_t i=0;i<FIELD_COUNT;++i)
    {
        bool visible=edit&&i<3;int32_t x=context_x+i*126,y=toolbar_y;uint32_t fw=116;
        if(i<3&&x+(int32_t)fw>(int32_t)w-10)visible=false;
        if(i<3&&selected&&x+(int32_t)fw+8>(int32_t)w-96)visible=false;
        if(i>=3)
        {
            x=px;fw=pw;visible=panels&&g_doc.selected_layer>=0;
            uint32_t type=g_doc.selected_layer>=0?g_doc.layers[g_doc.selected_layer].type:EDITOR_LAYER_GROUP;
            if(g_panel_page==2)
            {
                property_spec spec;visible=visible&&element_property(i,&spec);
                uint32_t rank=0;for(uint32_t other:property_order){if(other==i)break;property_spec s;if(element_property(other,&s))++rank;}
                y=origin+rank*field_h;if(visible)++property_rank;
            }
            else if(g_panel_page==1)
            {
                visible=panels&&(i==15||i==4||i==9||i==11||i==12);uint32_t rank=i==15?0:i==9?1:i==4?2:i==11?3:4;
                y=origin+colour_fields+rank*field_h;
            }
            else visible=false;
            visible=visible&&panel_fits(y,field_h-4);
        }
        g_field_x[i]=x;g_field_y[i]=y;g_field_width[i]=fw;g_field_track_y[i]=y+th+4+input_h+4;g_field_visible[i]=visible;
        g_api->gfx_obj_set_visible(g_field_roots[i],visible);g_api->textbox_set_enabled(g_fields[i],visible);g_api->gfx_obj_set_visible(g_field_labels[i],visible);
        g_api->gfx_text_set_pos(g_field_labels[i],x,y);g_api->textbox_set_bounds(g_fields[i],x,y+th+4,fw,input_h);
        bool numeric=i!=2&&i!=3&&i!=9&&i!=15;g_api->gfx_obj_set_visible(g_field_tracks[i],visible&&numeric);g_api->gfx_obj_set_rect(g_field_tracks[i],x,g_field_track_y[i],fw,4);
    }
    int32_t property_y=g_panel_page==0?controls+3*(bh+4)+12+2*(bh+4)+12:origin+property_rank*field_h+(text_layer?bh+12:0);
    g_api->gfx_text_set(g_property_text,props);g_api->gfx_text_set_pos(g_property_text,px,property_y);
    g_api->gfx_obj_set_visible(g_property_text,panels&&g_panel_page==0&&panel_fits(property_y,props_h));
    int32_t edit_text_y=origin+property_rank*field_h;
    show_button(&g_edit_text_button,panels&&g_panel_page==2&&text_layer&&panel_fits(edit_text_y,bh));layout_button(&g_edit_text_button,px,edit_text_y,pw,bh);
    if(g_modal_mode!=MODAL_RESIZE&&g_modal_mode!=MODAL_EFFECT){g_api->gfx_obj_set_visible(g_textbox_root,0);g_api->textbox_set_enabled(g_textbox,0);}
    g_api->gfx_obj_set_z(g_textbox_root,g_modal_mode==MODAL_RESIZE||g_modal_mode==MODAL_EFFECT?25:5);
    g_picker_x=px;g_picker_y=origin+(int32_t)colour_head;
    bool picker=panels&&g_panel_page==1&&panel_fits(g_picker_y,128);
    g_api->gfx_obj_set_visible(g_picker_object,picker);g_api->gfx_obj_set_visible(g_hue_object,picker);
    g_api->gfx_image_set_pos(g_picker_object,px,g_picker_y);g_api->gfx_image_set_pos(g_hue_object,px+176,g_picker_y);
    g_api->gfx_obj_set_visible(g_colour_marker,picker);g_api->gfx_obj_set_visible(g_colour_hue_marker,picker);
    for(uint32_t i=0;i<3;++i){int32_t y=origin+(int32_t)th+4;show_button(&g_colour_targets[i],panels&&g_panel_page==1&&panel_fits(y,bh));layout_button(&g_colour_targets[i],px+i*72,y,68,bh);}
    for(uint32_t i=0;i<2;++i){int32_t y=origin+(i?colour_saved:colour_recent);g_api->gfx_obj_set_visible(g_colour_labels[i],panels&&g_panel_page==1&&panel_fits(y,th));g_api->gfx_text_set_pos(g_colour_labels[i],px,y);}
    for(uint32_t i=0;i<8;++i){int32_t y=origin+colour_recent+th;show_button(&g_recent_colour_buttons[i],panels&&g_panel_page==1&&i<g_recent_colour_count&&panel_fits(y,16));layout_button(&g_recent_colour_buttons[i],px+i*27,y,23,16);}
    g_api->gfx_obj_set_visible(g_panel_heading,panels&&g_panel_page==1&&panel_fits(origin,th));g_api->gfx_text_set_scale(g_panel_heading,ui_text_scale());g_api->gfx_text_set(g_panel_heading,"Change colour of:");g_api->gfx_text_set_pos(g_panel_heading,px,origin);colour_sync();
    // Keep status text clear of zoom controls, playback, and the panel hint.
    g_status_width=edit?w-246:w-20;g_api->gfx_text_set_pos(g_status_text,10,edit?h-bh-4+(bh-th)/2:h-footer+2);set_status(g_status);
    if(panels&&max_scroll>0)g_status_width=w-246;
    g_api->gfx_obj_set_visible(g_info_text,!edit&&g_show_info&&g_doc.canvas_w);g_api->gfx_text_set_pos(g_info_text,px,cy+8);
    static char info[1024];ui_wrap_text(info,sizeof(info),g_info_buf,pw);uint32_t info_lines=(h-footer>cy+8)?(h-footer-cy-8)/(th+4):1;limit_text_lines(info,info_lines?info_lines:1);g_api->gfx_text_set(g_info_text,info);
    g_api->gfx_obj_set_visible(g_welcome,!g_doc.canvas_w);g_api->gfx_text_set_pos(g_welcome,w/2-260,112);
    for(uint32_t i=0;i<6;++i){int32_t y=h/2+bh+18+i*(bh+4);show_button(&g_recent_buttons[i],!g_doc.canvas_w&&g_recent[i][0]&&y+(int32_t)bh<(int32_t)h-footer);layout_button(&g_recent_buttons[i],w/2-170,y,340,bh);}
    for(uint32_t i=0;i<FILM_COUNT;++i)
    {
        uint32_t first=g_folder_index>3?g_folder_index-3:0;int32_t y=h-footer-film;
        bool visible=film&&first+i<g_folder_count&&12+i*90+86<w;
        show_button(&g_film_buttons[i],visible);layout_button(&g_film_buttons[i],12+i*90,y,86,92);
        if(visible){ui_button &button=g_film_buttons[i];ui_fit_text(button.display_text,sizeof(button.display_text),g_folder[first+i],78,ui_text_scale());g_api->gfx_text_set(button.label,button.display_text);g_api->gfx_text_set_pos(button.label,43,60);}
    }
    if(g_doc.canvas_w){uint32_t ids[4]={6,7,8,14},widths[4]={32,32,44,62};int32_t x=w-202;for(uint32_t i=0;i<4;++i){show_button(&g_top[ids[i]],1);layout_button(&g_top[ids[i]],x,h-bh-4,widths[i],bh);x+=widths[i]+4;}}
    for(uint32_t i=0;i<2;++i){show_button(&g_play_buttons[i],!edit&&g_doc.animation);layout_button(&g_play_buttons[i],110+i*116,h-bh-4,110,bh);}
    if(oldw!=g_view_w||oldh!=g_view_h||!g_view_image||g_scaled_w!=(uint64_t)display_width()*g_zoom_pct/100||g_scaled_h!=(uint64_t)display_height()*g_zoom_pct/100)sync_image_layout();
    bool editing_text=g_modal_mode==MODAL_TEXT,exporting=g_modal_mode==MODAL_EXPORT_SETTINGS;
    for(uint32_t obj:g_modal_field_labels)g_api->gfx_obj_set_visible(obj,editing_text||exporting);
    for(uint32_t i=0;i<8;++i){g_api->gfx_obj_set_visible(g_text_line_roots[i],editing_text);g_api->textbox_set_enabled(g_text_lines[i],editing_text);}
    g_api->gfx_obj_set_visible(g_font_root,editing_text);g_api->gfx_obj_set_visible(g_align_root,editing_text);
    g_api->gfx_obj_set_visible(g_size_root,g_modal_mode==MODAL_RESIZE);
    g_api->gfx_obj_set_visible(g_export_dropdown_root,exporting);g_api->gfx_obj_set_visible(g_quality_root,exporting||editing_text);g_api->gfx_obj_set_visible(g_background_root,exporting);
    g_api->textbox_set_enabled(g_quality_box,exporting||editing_text);g_api->textbox_set_enabled(g_background_box,exporting);
    if(g_modal_mode!=MODAL_NONE)
    {
        uint32_t mw=w>600?560:w-32,inner=mw-36,title_h=g_api->text_line_height(ui_text_scale(22),0);
        ui_wrap_text(g_modal_body_layout,sizeof(g_modal_body_layout),exporting?"Choose format, JPEG quality, and background RGB hex.":g_modal_body_buf,inner);
        uint32_t body_h=text_lines(g_modal_body_layout)*(th+2),drop_h=g_api->text_line_height(1u,0)+10;
        uint32_t content_y=18+title_h+12+body_h+12;
        uint32_t content_h=editing_text?8*(input_h+4)+12+th+4+drop_h:exporting?th+4+drop_h+th+16+input_h:g_modal_mode==MODAL_RESIZE?drop_h+12+input_h:g_modal_mode==MODAL_EFFECT?input_h:0;
        uint32_t mh=content_y+content_h+18+bh+18;
        int32_t mx=(w-mw)/2,my=(int32_t)(h-mh)/2;if(my<42)my=42;
        g_api->gfx_obj_set_rect(g_modal_panel,mx,my,mw,mh);g_api->gfx_text_set_pos(g_modal_title,mx+18,my+18);
        g_api->gfx_text_set(g_modal_body,g_modal_body_layout);g_api->gfx_text_set_pos(g_modal_body,mx+18,my+18+title_h+12);
        bool single=text_equal(g_modal_buttons[0].text,g_modal_buttons[1].text)&&text_equal(g_modal_buttons[1].text,g_modal_buttons[2].text);
        bool secondary=!text_equal(g_modal_buttons[1].text,g_modal_buttons[2].text);
        for(uint32_t i=0;i<3;++i)
        {
            show_button(&g_modal_buttons[i],i==0||(i==1?secondary&&!single:!single));
            uint32_t slot=i==0?(single?2:secondary?0:1):i;
            layout_button(&g_modal_buttons[i],mx+18+slot*((inner+8)/3),my+mh-bh-18,(inner-16)/3,bh);
        }
        int32_t y=my+content_y;
        if(g_modal_mode==MODAL_RESIZE){g_api->gfx_obj_set_rect(g_size_root,mx+18,y,inner,drop_h);y+=drop_h+12;}
        if(g_modal_mode==MODAL_RESIZE||g_modal_mode==MODAL_EFFECT)g_api->textbox_set_bounds(g_textbox,mx+18,y,inner,input_h);
        if(editing_text)
        {
            for(uint32_t i=0;i<8;++i)g_api->textbox_set_bounds(g_text_lines[i],mx+18,y+i*(input_h+4),inner,input_h);
            y+=8*(input_h+4)+12;
            const char *labels[3]={"Font","Alignment","Size (px)"};
            for(uint32_t i=0;i<3;++i){g_api->gfx_text_set(g_modal_field_labels[i],labels[i]);g_api->gfx_text_set_pos(g_modal_field_labels[i],mx+18+i*inner/3,y);}
            y+=th+4;g_api->gfx_obj_set_rect(g_font_root,mx+18,y,inner/3-8,drop_h);g_api->gfx_obj_set_rect(g_align_root,mx+18+inner/3,y,inner/3-8,drop_h);g_api->textbox_set_bounds(g_quality_box,mx+18+inner*2/3,y+(drop_h-input_h)/2,inner/3,input_h);
        }
        if(exporting)
        {
            g_api->gfx_text_set(g_modal_field_labels[0],"Format");g_api->gfx_text_set_pos(g_modal_field_labels[0],mx+18,y);y+=th+4;
            g_api->gfx_obj_set_rect(g_export_dropdown_root,mx+18,y,inner,drop_h);y+=drop_h+12;
            g_api->gfx_text_set(g_modal_field_labels[1],"JPEG quality");g_api->gfx_text_set_pos(g_modal_field_labels[1],mx+18,y);
            g_api->gfx_text_set(g_modal_field_labels[2],"Background RGB");g_api->gfx_text_set_pos(g_modal_field_labels[2],mx+18+inner/2,y);
            y+=th+4;g_api->textbox_set_bounds(g_quality_box,mx+18,y,100,input_h);g_api->textbox_set_bounds(g_background_box,mx+18+inner/2,y,inner/2,input_h);
        }
    }
    g_layout_w=w;g_layout_h=h;g_layout_modal=g_modal_mode;g_layout_layer_count=g_doc.layer_count;g_layout_selected_type=g_doc.selected_layer;
}
