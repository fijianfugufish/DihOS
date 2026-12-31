// Shared 20 px artboard, 1.5 px round strokes, 8x area sampling.
struct icon_segment {uint8_t ax,ay,bx,by;};
static const icon_segment icon_paths[EDITOR_TOOL_COUNT][10]={
 {{4,3,4,16},{4,3,15,12},{4,16,8,12},{8,12,11,17}},
 {{6,3,6,14},{6,14,17,14},{3,6,14,6},{14,6,14,17}},
 {{4,4,16,4},{10,4,10,16}},
 {{4,16,16,4},{9,4,16,4},{16,4,16,11}},
 {{4,4,16,4},{16,4,16,16},{16,16,4,16},{4,16,4,4}}, {},
 {{4,15,14,5},{14,5,16,7},{16,7,6,17},{4,15,4,17},{4,17,6,17}},
 {{4,13,12,5},{12,5,16,9},{16,9,8,17},{4,13,8,17},{4,17,8,17}},
 {{10,3,5,12},{5,12,5,15},{5,15,8,17},{8,17,12,17},{12,17,15,15},{15,15,15,12},{15,12,10,3}},
 {{4,4,16,4},{16,4,16,16},{16,16,4,16},{4,16,4,4},{10,4,10,16},{4,10,16,10}},
 {{4,6,16,6},{4,10,16,10},{4,14,16,14}},
 {{4,5,16,5},{4,10,16,10},{4,15,16,15},{7,3,7,7},{13,8,13,12},{8,13,8,17}},
 {{4,14,13,5},{13,5,16,8},{16,8,7,17},{4,14,3,17},{3,17,7,17}},
 {{4,12,12,4},{12,4,17,9},{17,9,9,17},{9,17,4,12},{8,16,16,16}},
 {{4,10,10,4},{10,4,16,10},{16,10,10,16},{10,16,4,10},{4,17,16,17}},
 {{4,4,16,4},{16,4,16,16},{16,16,4,16},{4,16,4,4}},
 {{5,13,12,6},{12,6,15,9},{15,9,8,16},{5,13,4,17},{4,17,8,16},{11,4,17,10}},
 {{4,4,7,4},{13,4,16,4},{16,4,16,7},{16,13,16,16},{16,16,13,16},{7,16,4,16},{4,16,4,13},{4,7,4,4}}, {},
 {{4,16,13,7},{11,5,15,9},{6,4,6,6},{5,5,7,5},{15,3,15,5},{14,4,16,4}},
 {{7,10,13,10},{7,10,7,14},{13,10,13,14},{4,14,16,14},{4,14,4,17},{4,17,16,17},{16,17,16,14},{10,4,10,10}},
 {{5,5,12,4},{12,4,16,9},{16,9,13,14},{13,14,6,15},{6,15,4,10},{4,10,5,5},{6,15,6,18}},
 {{4,5,15,4},{15,4,16,15},{16,15,5,16},{5,16,4,5}},
 {{4,12,12,4},{12,4,16,8},{16,8,8,16},{8,16,4,12},{8,8,12,12},{10,6,14,10}}
};
static bool icon_sample(uint32_t tool,int x,int y)
{
    if(tool==EDITOR_TOOL_ELLIPSE||tool==EDITOR_TOOL_ELLIPSE_SELECT)
    {
        int dx=x-160,dy=y-160,r2=dx*dx+dy*dy;
        bool ink=r2>=84*84&&r2<=108*108;
        if(tool==EDITOR_TOOL_ELLIPSE_SELECT&&((dx>-20&&dx<20)||(dy>-20&&dy<20)))ink=false;
        return ink;
    }
    for(uint32_t i=0;i<10;++i)
    {
        icon_segment s=icon_paths[tool][i];if(!s.ax&&!s.ay&&!s.bx&&!s.by)break;
        int ax=s.ax*16,ay=s.ay*16,dx=s.bx*16-ax,dy=s.by*16-ay,px=x-ax,py=y-ay;
        int len=dx*dx+dy*dy,dot=px*dx+py*dy;
        if(dot<=0){if(px*px+py*py<=144)return true;}
        else if(dot>=len){px=x-s.bx*16;py=y-s.by*16;if(px*px+py*py<=144)return true;}
        else {int64_t cross=px*dy-py*dx;if(cross*cross<=(int64_t)144*len)return true;}
    }
    return false;
}
static void render_tool_icon(uint32_t tool,uint32_t *pixels,uint32_t stride)
{
    for(uint32_t y=0;y<20;++y)for(uint32_t x=0;x<20;++x)
    {
        uint32_t coverage=0;for(int sy=0;sy<8;++sy)for(int sx=0;sx<8;++sx)
            coverage+=icon_sample(tool,(int)x*16+sx*2+1,(int)y*16+sy*2+1);
        uint32_t color=((coverage*255+32)/64)<<24|0xE3EAF2;
        if(tool==EDITOR_TOOL_GRADIENT&&x>=5&&x<15&&y>=5&&y<15){uint32_t v=50+(x-5)*21;color=0xFF000000|v*0x010101;}
        pixels[(uint64_t)y*stride+x]=color;
    }
}
static int create_tool_icons(void)
{
    for(uint32_t i=0;i<EDITOR_TOOL_COUNT;++i)
    {
        uint32_t image=0,*pixels=0,stride=0,obj=0;
        if(g_api->img_create(20,20,0,&image)||g_api->img_pixels(image,&pixels,&stride))return -1;
        render_tool_icon(i,pixels,stride);g_api->img_touch(image);
        if(g_api->gfx_obj_add_image_from_img(image,11,4,&obj))return -1;
        g_tool_icon_objects[i]=obj;g_api->gfx_obj_set_parent(obj,g_tools[i].root);g_api->gfx_obj_set_z(obj,2);
        g_api->gfx_image_set_sample_mode(obj,SACX_GFX_IMAGE_SAMPLE_BILINEAR);
    }
    return 0;
}
