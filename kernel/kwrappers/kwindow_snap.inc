/* Work-area coordinates are physical pixels, with odd remainders assigned
 * to the right/bottom. The same bounds drive preview and commit. */
static kgfx_obj_handle snap_preview={-1};
static int32_t drag_start_x,drag_start_y;
static uint8_t drag_moved;
static kwindow_handle last_title={-1};
static uint32_t last_title_ms;
static kwindow_handle assist_anchor={-1};

unsigned kwindow_snapped(kwindow_handle h)
{
    if(!kwindow_handle_valid(h))return 0;
    kwindow_slot *s=&G_windows[h.idx];
    return s->visible && on_desktop(s) && !s->fullscreen ? s->snap : 0;
}

unsigned kwindow_take_assist(kwindow_handle *anchor)
{
    *anchor=assist_anchor;
    assist_anchor.idx=-1;
    unsigned side=kwindow_snapped(*anchor);
    if(side!=KWIN_LEFT && side!=KWIN_RIGHT)return 0;
    unsigned other=side==KWIN_LEFT?KWIN_RIGHT:KWIN_LEFT;
    for(int i=0;i<KWINDOW_MAX;i++){
        kwindow_slot *s=&G_windows[i];
        if(s->used && s->visible && on_desktop(s) && !s->fullscreen && s->snap==other)return 0;
    }
    return other;
}

static int title_double_click(int idx,int x,int y)
{
    int tolerance=kwindow_ui_scale_u32(5);
    int dx=x-drag_start_x,dy=y-drag_start_y;
    if(idx==last_title.idx && kwindow_handle_valid(last_title) && !drag_moved &&
       ui_frame_ms-last_title_ms<=400u && dx>=-tolerance && dx<=tolerance &&
       dy>=-tolerance && dy<=tolerance){
        last_title.idx=-1;
        return 1;
    }
    last_title=(kwindow_handle){idx,G_window_generation[idx]};
    last_title_ms=ui_frame_ms;
    return 0;
}

kgfx_obj_handle kwindow_snap_preview(void){return snap_preview;}

static int split_bounds(kwindow_slot *slot,unsigned zone,int offset,kgfx_rect_data *out)
{
    const kfb *fb=kgfx_info();
    kgfx_obj *root=kgfx_obj_ref(slot->root);
    if(!fb || !root || zone<KWIN_LEFT || zone>KWIN_MAXIMIZE)return 0;
    int x=G_work_area_left_inset,y=G_work_area_top_inset;
    int w=(int)fb->width-x-(int)G_work_area_right_inset;
    int h=(int)fb->height-y-(int)G_work_area_bottom_inset;
    if(zone!=KWIN_MAXIMIZE){
        if(zone==KWIN_RIGHT || zone==KWIN_TOP_RIGHT || zone==KWIN_BOTTOM_RIGHT){
            int cut=w/2+offset;
            x+=cut;w-=cut;
        } else w=w/2+offset;
        if(zone==KWIN_TOP_LEFT || zone==KWIN_TOP_RIGHT)h/=2;
        if(zone==KWIN_BOTTOM_LEFT || zone==KWIN_BOTTOM_RIGHT){y+=h/2;h-=h/2;}
    }
    int pad=root->outline_alpha?root->outline_width:0;
    w-=2*pad;h-=2*pad;
    if(w<(int)kwindow_min_width_for_style(&slot->style) ||
       h<(int)kwindow_min_height_for_style(&slot->style))return 0;
    out->x=x+pad;out->y=y+pad;out->w=w;out->h=h;
    return 1;
}

// A replacement window should meet the existing divider, even after its
// previous partner has been moved away. Match the frontmost opposite half.
static int snap_offset(kwindow_slot *slot,unsigned zone)
{
    if(zone!=KWIN_LEFT && zone!=KWIN_RIGHT)return 0;
    kwindow_handle list[KWINDOW_MAX];
    unsigned n=kwindow_list_open(list,KWINDOW_MAX,0);
    for(unsigned i=0;i<n;i++){
        kwindow_slot *peer=&G_windows[list[i].idx];
        if(peer!=slot && !peer->fullscreen && peer->snap==(zone==KWIN_LEFT?KWIN_RIGHT:KWIN_LEFT))
            return peer->split_offset;
    }
    return 0;
}

static int snap_bounds(kwindow_slot *slot,unsigned zone,kgfx_rect_data *out)
{
    return split_bounds(slot,zone,snap_offset(slot,zone),out);
}

static void snap_set_rect(kwindow_slot *slot,kgfx_rect_data bounds)
{
    kgfx_rect_data *r=&kgfx_obj_ref(slot->root)->u.rect;
    r->x=bounds.x;r->y=bounds.y;r->w=bounds.w;r->h=bounds.h;
    kwindow_layout_controls(slot);
}

// Only link the two facing edges. Corners and outside edges still unsnap.
static int resize_split(kwindow_slot *s,int dx)
{
    if(!((s->snap==KWIN_LEFT && s->resize_edges==KWINDOW_RESIZE_RIGHT) ||
         (s->snap==KWIN_RIGHT && s->resize_edges==KWINDOW_RESIZE_LEFT)))return 0;
    kwindow_handle list[KWINDOW_MAX];
    unsigned n=kwindow_list_open(list,KWINDOW_MAX,0);
    for(unsigned i=0;i<n;i++){
        kwindow_slot *peer=&G_windows[list[i].idx];
        if(peer->snap!=(s->snap==KWIN_LEFT?KWIN_RIGHT:KWIN_LEFT) ||
           peer->fullscreen || peer->split_offset!=s->split_offset ||
           peer->modal_parent_idx>=0 || kwindow_has_active_modal(list[i]))continue;
        if(!dx)return 1;
        // Limit the shared edge by both styles before updating either root.
        int offset=s->split_offset+dx;
        kgfx_rect_data a={0},b={0};
        if(!split_bounds(s,s->snap,offset,&a) || !split_bounds(peer,peer->snap,offset,&b)){
            int lo=0,hi=dx<0?-dx:dx;
            while(lo<hi){
                int mid=(lo+hi+1)/2;
                offset=s->split_offset+(dx<0?-mid:mid);
                if(split_bounds(s,s->snap,offset,&a) && split_bounds(peer,peer->snap,offset,&b))lo=mid;
                else hi=mid-1;
            }
            if(!lo)return 1;
            offset=s->split_offset+(dx<0?-lo:lo);
            split_bounds(s,s->snap,offset,&a);
            split_bounds(peer,peer->snap,offset,&b);
        }
        s->split_offset=peer->split_offset=offset;
        kwindow_motion_step(peer,1);
        snap_set_rect(s,a);
        snap_set_rect(peer,b);
        return 1;
    }
    return 0;
}

int kwindow_snap(kwindow_handle window,unsigned zone)
{
    if(!kwindow_handle_valid(window))return -1;
    kwindow_slot *slot=&G_windows[window.idx];
    kgfx_obj *root=kgfx_obj_ref(slot->root);
    if(!slot->visible || !on_desktop(slot) || slot->popup || !root || slot->modal_parent_idx>=0 ||
        kwindow_has_active_modal(window))return -1;
    kgfx_rect_data bounds={0};
    if(zone && !snap_bounds(slot,zone,&bounds))return -1;
    kwindow_motion_step(slot,1);
    if(zone==KWIN_MAXIMIZE)return kwindow_set_fullscreen(window,1);
    if(slot->fullscreen){
        kwindow_set_fullscreen(window,0);
        if(!zone)return 0;
        kwindow_motion_step(slot,1);
    }
    if(!zone && !slot->snap)return kwindow_minimize(window);
    if(!slot->snap)slot->floating=root->u.rect;
    if(!zone)bounds=slot->floating;
    slot->snap=zone;
    slot->split_offset=snap_offset(slot,zone);
    if(zone==KWIN_LEFT || zone==KWIN_RIGHT)assist_anchor=window;
    slot->dragging=slot->resizing=0;
    snap_set_rect(slot,bounds);
    return 0;
}

static unsigned snap_zone(int x,int y)
{
    const kfb *fb=kgfx_info();
    if(!fb)return 0;
    int edge=kwindow_ui_scale_u32(12),corner=kwindow_ui_scale_u32(52);
    int left=x-(int)G_work_area_left_inset,right=(int)fb->width-(int)G_work_area_right_inset-x-1;
    int top=y-(int)G_work_area_top_inset,bottom=(int)fb->height-(int)G_work_area_bottom_inset-y-1;
    if((left<edge && top<corner)||(left<corner && top<edge))return KWIN_TOP_LEFT;
    if((right<edge && top<corner)||(right<corner && top<edge))return KWIN_TOP_RIGHT;
    if((left<edge && bottom<corner)||(left<corner && bottom<edge))return KWIN_BOTTOM_LEFT;
    if((right<edge && bottom<corner)||(right<corner && bottom<edge))return KWIN_BOTTOM_RIGHT;
    if(left<edge)return KWIN_LEFT;
    if(right<edge)return KWIN_RIGHT;
    return top<edge?KWIN_MAXIMIZE:0;
}

static void snap_show(kwindow_slot *slot,unsigned zone)
{
    kgfx_rect_data bounds={0};
    if(!zone || slot->modal_parent_idx>=0 || !snap_bounds(slot,zone,&bounds))return;
    sacx_theme theme;ui_theme_get(0,&theme);
    if(!kgfx_obj_ref(snap_preview))
        snap_preview=kgfx_obj_add_rect(0,0,1,1,1000000,ui_rgb(theme.accent),1);
    kgfx_obj *o=kgfx_obj_ref(snap_preview);
    if(!o)return;
    o->visible=1;o->fill=o->outline=ui_rgb(theme.accent);
    o->alpha=48;o->outline_alpha=220;o->outline_width=kwindow_ui_scale_u32(2);
    o->u.rect=bounds;o->u.rect.radius=ui_visuals.window_radius;
}

static void snap_drag(kwindow_slot *slot,kgfx_obj *root,int x,int y,int dx,int dy)
{
    if(!drag_moved){
        int threshold=kwindow_ui_scale_u32(3);
        dx=x-drag_start_x;dy=y-drag_start_y;
        if(dx>-threshold && dx<threshold && dy>-threshold && dy<threshold)return;
        drag_moved=1;
        if(slot->fullscreen || slot->snap){
            int offset=drag_start_x-root->u.rect.x,bar_y=drag_start_y-root->u.rect.y;
            int width=root->u.rect.w;
            if(slot->fullscreen){kwindow_toggle_fullscreen(slot);kwindow_motion_step(slot,1);}
            if(slot->snap){snap_set_rect(slot,slot->floating);slot->snap=0;}
            slot->dragging=1;
            root->u.rect.x=x-(width?(int)((int64_t)offset*root->u.rect.w/width):0);
            root->u.rect.y=y-bar_y;
            dx=dy=0;
        }
    }
    root->u.rect.x+=dx;root->u.rect.y+=dy;
    snap_show(slot,snap_zone(x,y));
}
