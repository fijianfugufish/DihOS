/* Rounded rectangles use horizontal runs. Only the two corner strips require
 * circle intersections; the interior remains a single accelerated rectangle. */
static int fx_inset(int radius,int depth)
{
    if (depth>=radius || radius<=0) return 0;
    int r=radius*16, y=r-depth*16-8;
    int area=r*r-y*y, lo=0, hi=r;
    while (lo<hi) {
        int mid=(lo+hi+1)/2;
        if (mid*mid<=area) lo=mid; else hi=mid-1;
    }
    return r-lo;
}

static void fx_run(int x,int y,int width,int inset,kcolor c,unsigned a)
{
    if (!a || width<=0) return;
    int whole=inset>>4, fraction=inset&15;
    x+=whole;
    width-=2*whole;
    if (fraction && width>=2) {
        uint8_t edge=(uint8_t)((a*(16-fraction)+8)/16);
        bb_hspan_blend(y,x,x,c.r,c.g,c.b,edge);
        bb_hspan_blend(y,x+width-1,x+width-1,c.r,c.g,c.b,edge);
        ++x; width-=2;
    }
    if (width>0) bb_hspan_blend(y,x,x+width-1,c.r,c.g,c.b,(uint8_t)a);
}

static void fx_fill(int x,int y,int w,int h,int radius,int top_only,kcolor c,uint8_t a)
{
    if (!a) return;
    int bottom=top_only ? 0 : radius;
    if (h>radius+bottom) bb_rect_clip(x,y+radius,w,h-radius-bottom,c,a);
    if (g_bb_clip.enabled && g_bb_clip.y0>=y+radius && g_bb_clip.y1<=y+h-bottom) return;
    for (int j=0;j<radius;++j) {
        int inset=fx_inset(radius,j);
        fx_run(x,y+j,w,inset,c,a);
        if (bottom) fx_run(x,y+h-1-j,w,inset,c,a);
    }
}

/* A ring never paints the interior. Translucent panels therefore sample the
 * desktop rather than an opaque copy of their border or shadow. */
static void fx_ring(int x,int y,int w,int h,int r,int t,kcolor c,uint8_t alpha)
{
    if (!t || !alpha) return;
    // Dirty runs through the middle only intersect the two vertical strips.
    const int middle=g_bb_clip.enabled && g_bb_clip.y0>=y+r && g_bb_clip.y1<=y+h-r;
    if (h>2*r) {
        bb_rect_clip(x-t,y+r,t,h-2*r,c,alpha);
        bb_rect_clip(x+w,y+r,t,h-2*r,c,alpha);
    }
    if (middle) return;
    for (int j=-t;j<r;++j) {
        if (g_bb_clip.enabled && (y+j<g_bb_clip.y0 || y+j>=g_bb_clip.y1) &&
            (y+h-1-j<g_bb_clip.y0 || y+h-1-j>=g_bb_clip.y1)) continue;
        int inset=fx_inset(r+t,j+t);
        if (j<0) {
            fx_run(x-t,y+j,w+2*t,inset,c,alpha);
            fx_run(x-t,y+h-1-j,w+2*t,inset,c,alpha);
        } else {
            int inner=(fx_inset(r,j)+8)/16;
            int left=x-t+(inset+8)/16;
            int count=x+inner-left;
            if (count<=0) continue;
            int right=x+w-inner;
            bb_rect_clip(left,y+j,count,1,c,alpha);
            bb_rect_clip(right,y+j,count,1,c,alpha);
            bb_rect_clip(left,y+h-1-j,count,1,c,alpha);
            bb_rect_clip(right,y+h-1-j,count,1,c,alpha);
        }
    }
}

/* A separable blur on screen-aligned dirty tiles. No framebuffer reads outside
 * the panel or the region freshly painted behind it. No heap allocation. */
static void fx_backdrop(int x,int y,int w,int h)
{
    if (g_gpu_ui_capture || !BB_ptr || w<=0 || h<=0) return;
    kgfx_clip_rect area={x,y,x+w,y+h,1},screen=fb_clip_rect();
    if (!clip_intersect(&area,&screen) || !clip_intersect(&area,&g_bb_clip)) return;
    static uint32_t scratch[64][64];
    for (int by=area.y0;by<area.y1;) {
        int end_y=(by|63)+1;
        if (end_y>area.y1) end_y=area.y1;
        for (int bx=area.x0;bx<area.x1;) {
            int end_x=(bx|63)+1;
            if (end_x>area.x1) end_x=area.x1;
            int rows=end_y-by,cols=end_x-bx;
            for (int pass=0;pass<2;++pass) {
                int lines=pass ? cols : rows,len=pass ? rows : cols;
                for (int line=0;line<lines;++line) {
                    unsigned red_sum=0,green_sum=0,blue_sum=0;
                    uint32_t *base=(uint32_t *)(BB_ptr+(by+(pass?0:line))*BB_stride)+bx+(pass?line:0);
                    for (int k=-3;k<len;++k) {
                        int add=k+3,drop=k-4;
                        uint8_t cr,cg,cb;
                        if (add<len) {
                            unpack_rgb(pass?scratch[add][line]:base[add],&cr,&cg,&cb);
                            red_sum+=cr; green_sum+=cg; blue_sum+=cb;
                        }
                        if (drop>=0) {
                            unpack_rgb(pass?scratch[drop][line]:base[drop],&cr,&cg,&cb);
                            red_sum-=cr; green_sum-=cg; blue_sum-=cb;
                        }
                        if (k<0) continue;
                        unsigned samples=(add<len?add+1:len)-(drop>=0?drop+1:0);
                        uint32_t value=pack_rgb(red_sum/samples,green_sum/samples,blue_sum/samples);
                        if (pass) *(uint32_t *)((uint8_t *)base+k*BB_stride)=value;
                        else scratch[line][k]=value;
                    }
                }
            }
            bx=end_x;
        }
        by=end_y;
    }
}

static void fx_draw_rect(const kgfx_obj *o,int x,int y)
{
    int w=o->u.rect.w,h=o->u.rect.h,r=o->u.rect.radius;
    if (w<=0 || h<=0) return;
    if (r>w/2) r=w/2;
    if (r>h/2) r=h/2;
    // An interior tile needs one quad. Skip every shadow band and corner.
    if (g_bb_clip.enabled && !o->u.rect.blur &&
        g_bb_clip.x0>=x && g_bb_clip.x1<=x+w && g_bb_clip.y0>=y && g_bb_clip.y1<=y+h &&
        ((g_bb_clip.x0>=x+r && g_bb_clip.x1<=x+w-r) ||
         (g_bb_clip.y0>=y+r && g_bb_clip.y1<=y+h-r))) {
        bb_rect_clip(x,y,w,h,o->fill,o->alpha);
        return;
    }
    int outline=o->outline_alpha ? o->outline_width : 0;
    int spread=o->u.rect.shadow;
    // Adjacent bands with quadratic falloff, bounded by the damage padding.
    for (int d=0;d<spread;) {
        int step=spread>12 ? 3 : 2;
        if (step>spread-d) step=spread-d;
        int p=outline+d;
        unsigned a=84*(spread-d)*(spread-d)/(spread*spread);
        fx_ring(x-p,y-p,w+2*p,h+2*p,r+p,step,(kcolor){0,0,0},a);
        d+=step;
    }
    if (o->u.rect.blur && o->alpha<255 && !g_layer_alpha) fx_backdrop(x,y+r,w,h-2*r);
    if (outline) fx_ring(x,y,w,h,r,outline,o->outline,o->outline_alpha);
    fx_fill(x,y,w,h,r,o->u.rect.top_only,o->fill,o->alpha);
}
