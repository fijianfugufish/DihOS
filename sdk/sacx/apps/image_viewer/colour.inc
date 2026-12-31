static bool colour_target_available(uint32_t target)
{
    if(!target)return true;if(g_doc.selected_layer<0)return false;
    uint32_t type=g_doc.layers[g_doc.selected_layer].type;
    return target==1?layer_uses_color(type):(type==EDITOR_LAYER_RECT||type==EDITOR_LAYER_ELLIPSE);
}
static uint32_t colour_value(void)
{
    if(!g_colour_target||!colour_target_available(g_colour_target))return g_doc.foreground;
    editor_layer &l=g_doc.layers[g_doc.selected_layer];return g_colour_target==2&&l.filled?l.fill_color:l.color;
}
static bool colour_apply(uint32_t color)
{
    uint32_t target=g_panel_page==1?g_colour_target:(g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&layer_uses_color(g_doc.layers[g_doc.selected_layer].type)?1:0);
    if(target)
    {
        if(!colour_target_available(target)||!prepare_element_edit())return false;
        editor_layer &l=g_doc.layers[g_doc.selected_layer];if(target==2){l.fill_color=color;l.filled=1;}else l.color=color;
        document_commit();
    }
    g_doc.foreground=color;recent_colour_add(color);return true;
}
static void colour_hsv(uint32_t color,uint32_t *h,uint32_t *s,uint32_t *v)
{
    int32_t r=(color>>16)&255,g=(color>>8)&255,b=color&255,max=r>g?r:g,min=r<g?r:g;if(b>max)max=b;if(b<min)min=b;int32_t d=max-min,hue=(int32_t)g_picker_hue;
    if(d){if(max==r)hue=60*(g-b)/d;else if(max==g)hue=120+60*(b-r)/d;else hue=240+60*(r-g)/d;if(hue<0)hue+=360;}
    *h=(uint32_t)hue;*s=max?(uint32_t)(d*255/max):0;*v=(uint32_t)max;
}
static void colour_sync(void)
{
    if(!colour_target_available(g_colour_target))g_colour_target=0;
    uint32_t h,s,v;colour_hsv(g_picker_drag?g_doc.foreground:colour_value(),&h,&s,&v);
    if(!g_picker_drag&&g_picker_hue!=h){g_picker_hue=h;picker_redraw();}
    for(uint32_t i=0;i<3;++i)
    {
        sacx_button_style style=sacx_button_style_default();style.fill=i==g_colour_target?rgb(35,80,92):rgb(42,46,54);style.hover_fill=style.pressed_fill=style.fill;style.outline=i==g_colour_target?rgb(50,214,255):rgb(67,75,86);
        if(g_colour_targets[i].button){g_api->button_set_style(g_colour_targets[i].button,&style);g_api->button_set_enabled(g_colour_targets[i].button,colour_target_available(i));}
    }
    int32_t x=g_picker_x+(int32_t)(s*159/255)-3,y=g_picker_y+(int32_t)((255-v)*127/255)-3;
    if(x<g_picker_x)x=g_picker_x;if(x>g_picker_x+153)x=g_picker_x+153;if(y<g_picker_y)y=g_picker_y;if(y>g_picker_y+121)y=g_picker_y+121;
    if(g_colour_marker)g_api->gfx_obj_set_rect(g_colour_marker,x,y,7,7);
    if(g_colour_hue_marker)g_api->gfx_obj_set_rect(g_colour_hue_marker,g_picker_x+174,g_picker_y+(int32_t)(h*127/359),20,3);
}
