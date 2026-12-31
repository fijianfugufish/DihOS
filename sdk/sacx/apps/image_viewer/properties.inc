struct property_spec {const char *name;int32_t low,high,value,param;};
static uint32_t tool_width_slot(uint32_t tool)
{
    if(tool==EDITOR_TOOL_PEN||tool==EDITOR_TOOL_HIGHLIGHTER||tool==EDITOR_TOOL_ARROW||tool==EDITOR_TOOL_RECT||tool==EDITOR_TOOL_ELLIPSE)return tool;
    if(tool==EDITOR_TOOL_SELECT&&g_doc.selected_layer>=0)
    {
        switch(g_doc.layers[g_doc.selected_layer].type){case EDITOR_LAYER_PEN:return EDITOR_TOOL_PEN;case EDITOR_LAYER_HIGHLIGHTER:return EDITOR_TOOL_HIGHLIGHTER;case EDITOR_LAYER_ARROW:return EDITOR_TOOL_ARROW;case EDITOR_LAYER_RECT:return EDITOR_TOOL_RECT;case EDITOR_LAYER_ELLIPSE:return EDITOR_TOOL_ELLIPSE;}
    }
    return EDITOR_TOOL_COUNT;
}
static uint32_t tool_width_value(uint32_t slot){return g_tool_widths[slot]?g_tool_widths[slot]:slot==EDITOR_TOOL_HIGHLIGHTER?32:4;}
static uint8_t tool_alpha_value(uint32_t slot){return g_tool_alphas[slot]?(uint8_t)(g_tool_alphas[slot]-1):slot==EDITOR_TOOL_HIGHLIGHTER?15:255;}
static const uint32_t property_order[]={3,13,16,5,6,7,8,10,14,15};
static bool element_property(uint32_t field,property_spec *s)
{
    if(g_doc.selected_layer<0)return false;editor_layer &l=g_doc.layers[g_doc.selected_layer];*s={"",0,100,0,-1};
    if(field==3){s->name="Layer name";return true;}
    if(field==14&&l.type!=EDITOR_LAYER_REDACT){s->name="Opacity %";s->value=(l.opacity*100+127)/255;return true;}
    if(field==15&&layer_uses_color(l.type)){s->name="Colour (ARGB)";s->value=(int32_t)l.color;return true;}
    if(field==13&&(layer_uses_color(l.type))){s->name=l.type==EDITOR_LAYER_TEXT?"Text size (px)":"Stroke width (px)";s->low=l.type==EDITOR_LAYER_TEXT?6:1;s->high=l.type==EDITOR_LAYER_TEXT?256:512;s->value=l.type==EDITOR_LAYER_TEXT?l.font_size:l.stroke;return true;}
    if(field==16&&(l.type==EDITOR_LAYER_PEN||l.type==EDITOR_LAYER_HIGHLIGHTER)){s->name="Softness %";s->value=l.softness;return true;}
    if(field==10&&l.type==EDITOR_LAYER_RASTER){s->name="Angle degrees";s->low=-180;s->high=180;s->value=l.angle;return true;}
    if(field==8&&(l.type==EDITOR_LAYER_BLUR||l.type==EDITOR_LAYER_PIXELATE)){s->name=l.type==EDITOR_LAYER_BLUR?"Blur radius (px)":"Pixel size (px)";s->low=l.type==EDITOR_LAYER_BLUR?1:2;s->high=l.type==EDITOR_LAYER_BLUR?32:128;s->value=l.effect_strength;return true;}
    if(l.type!=EDITOR_LAYER_ADJUSTMENT)return false;
    if(!l.effect_kind&&field>=5&&field<=7){s->name=field==5?"Brightness":field==6?"Contrast":"Saturation";s->low=-100;s->value=field==5?l.brightness:field==6?l.contrast:l.saturation;return true;}
    uint32_t k=field>=5&&field<=8?field-5:field==10?4:99,kind=l.effect_kind;
    uint32_t count=kind==3||kind==4?3:kind==5?5:kind==6?0:1;if(k>=count||kind>15||!kind)return false;
    static const char *names[16][5]={{},{"Exposure (1/100 EV)"},{"Hue degrees"},{"Red balance","Green balance","Blue balance"},{"Black point","White point","Midtones"},{"Curve at 0","Curve at 64","Curve at 128","Curve at 192","Curve at 255"},{},{"Sharpen amount %"},{"Noise amount %"},{"Sepia amount %"},{"Colour levels"},{"Brightness cutoff"},{"Solarize threshold"},{"Rainbow hue offset"},{"Edge darkness %"},{"Grayscale amount %"}};
    s->name=names[kind][k];s->param=(int32_t)k;s->value=l.parameters[k];
    s->low=kind==1?-400:kind==2?-180:kind==3||(kind==4&&k==2)?-100:0;
    s->high=kind==1?400:kind==2?180:kind==3||(kind==4&&k==2)?100:kind==7?200:kind==8?100:255;
    if(kind==9||kind==14){s->low=-100;s->high=200;}if(kind==10){s->low=2;s->high=32;}if(kind==13){s->low=-360;s->high=360;}return true;
}
static bool prepare_element_edit(void)
{
    editor_edit_scope scope;if(document_begin_scoped_edit(&scope)){set_status("Choose an unlocked layer.");return false;}return true;
}
static void set_element_number(uint32_t field,int32_t n,const property_spec &s)
{
    editor_layer &l=g_doc.layers[g_doc.selected_layer];
    if(s.param>=0)l.parameters[s.param]=n;
    else if(field==13){if(l.type==EDITOR_LAYER_TEXT)l.font_size=n;else l.stroke=n;}
    else if(field==14)l.opacity=(uint8_t)(n*255/100);
    else if(field==16)l.softness=n;
    else if(field==10)l.angle=n;
    else if(field==8)l.effect_strength=n;
    else if(field==5)l.brightness=n;else if(field==6)l.contrast=n;else if(field==7)l.saturation=n;
}
static void field_submit(uint32_t,const char *text,void *user)
{
    uint32_t field=(uint32_t)(uintptr_t)user;if(project_io_active()||g_dragging||g_modal_mode!=MODAL_NONE||export_locks_active()||!g_doc.edit_mode)return;
    int32_t n=0;property_spec spec={};
    if(field==2||field==9||field==15)
    {
        if(*text=='#')++text;uint32_t color=0,count=0;
        while(*text){uint8_t c=fold_char(*text++);uint32_t v=c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:99;if(v>15||count>=8){set_status("Use RRGGBB or AARRGGBB hex colour.");return;}color=(color<<4)|v;++count;}
        if(count!=6&&count!=8){set_status("Use six or eight hex digits.");return;}if(count==6)color|=0xFF000000;
        if(field==9)g_doc.background=color;
        else
        {
            if(g_panel_page==1){if(!colour_apply(color))return;g_api->textbox_clear_focus();workspace_refresh();refresh_properties();return;}
            bool element=field==15||(g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&layer_uses_color(g_doc.layers[g_doc.selected_layer].type));
            if(element){if(!prepare_element_edit())return;g_doc.layers[g_doc.selected_layer].color=color;document_commit();}
            if(field!=15||g_panel_page!=2)g_doc.foreground=color;recent_colour_add(color);
        }
    }
    else if(field==3){if(g_doc.selected_layer>=0){editor_copy_text(g_doc.layers[g_doc.selected_layer].name,48,text);document_commit();}}
    else if(!parse_number(text,&n)){set_status("Enter a number, then press Enter.");return;}
    else if(element_property(field,&spec)&&field>=5&&field!=9&&field!=11&&field!=12)
    {
        editor_layer &l=g_doc.layers[g_doc.selected_layer];
        bool filter=l.type==EDITOR_LAYER_ADJUSTMENT&&(spec.param>=0||(field>=5&&field<=7));
        bool spatial=field==8&&(l.type==EDITOR_LAYER_BLUR||l.type==EDITOR_LAYER_PIXELATE);
        if((!filter&&!spatial&&(n<spec.low||n>spec.high))||(spatial&&n<0)){set_status(spatial?"Pixel sizes must be zero or positive.":"Value outside the range for this property.");return;}
        if(!prepare_element_edit())return;set_element_number(field,n,spec);document_commit();
    }
    else if(field==0&&n>=1&&n<=512)
    {
        uint32_t slot=tool_width_slot(g_tool);if(slot<EDITOR_TOOL_COUNT)g_tool_widths[slot]=n;else g_doc.brush_size=n;
        if(g_tool<EDITOR_TOOL_BRUSH&&(slot>=EDITOR_TOOL_COUNT||tool_width_slot(EDITOR_TOOL_SELECT)==slot)&&element_property(13,&spec)){if(n>spec.high||n<spec.low||!prepare_element_edit())return;set_element_number(13,n,spec);document_commit();}
    }
    else if(field==1&&n>=0&&n<=100){uint8_t alpha=(uint8_t)(n*255/100);uint32_t slot=tool_width_slot(g_tool);if(slot<EDITOR_TOOL_COUNT)g_tool_alphas[slot]=(uint16_t)alpha+1;else g_doc.brush_opacity=alpha;if(g_tool<EDITOR_TOOL_BRUSH&&g_doc.selected_layer>=0&&(slot>=EDITOR_TOOL_COUNT||tool_width_slot(EDITOR_TOOL_SELECT)==slot)){if(!prepare_element_edit())return;g_doc.layers[g_doc.selected_layer].opacity=alpha;document_commit();}}
    else if(field==4&&n>=0&&n<=100)g_doc.brush_hardness=n;
    else if(field==11&&n>=1&&n<=100)g_doc.brush_spacing=n;
    else if(field==12&&n>=0&&n<=95)g_doc.brush_smoothing=n;
    else{set_status("Value outside the supported range.");return;}
    g_api->textbox_clear_focus();workspace_refresh();refresh_properties();
}
