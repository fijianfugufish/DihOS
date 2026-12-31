// Each app keeps its logical visibility, geometry and z order. Only roots
// on the active desktop participate in rendering and pointer hit testing.
unsigned kwindow_desktop_current(void){return desktop_current;}
unsigned kwindow_desktop_count(void){return desktop_count;}

static void desktop_refresh_roots(void)
{
    last_title.idx=-1;
    kgfx_obj *preview=kgfx_obj_ref(snap_preview);
    if(preview)preview->visible=0;
    for(int i=0;i<KWINDOW_MAX;++i){
        kwindow_slot *slot=&G_windows[i];
        if(!slot->used)continue;
        kwindow_motion_step(slot,1);
        slot->dragging=slot->resizing=slot->resize_edges=0;
        if(slot->popup)slot->visible=0;
        kgfx_obj *root=kgfx_obj_ref(slot->root);
        if(root)root->visible=slot->visible && on_desktop(slot);
        slot->theme_revision=UINT32_MAX;
    }
    kwindow_refresh_theme();
}

int kwindow_desktop_select(unsigned index)
{
    if(index>=desktop_count)return -1;
    if(index==desktop_current)return 0;
    desktop_current=index;
    desktop_refresh_roots();
    return 0;
}

int kwindow_desktop_create(void)
{
    if(desktop_count>=KWIN_DESKTOP_LIMIT)return -1;
    ++desktop_count;
    return kwindow_desktop_select(desktop_count-1);
}

int kwindow_desktop_move(kwindow_handle window,unsigned index)
{
    if(index>=desktop_count || !kwindow_handle_valid(window) ||
       G_windows[window.idx].popup || !on_desktop(&G_windows[window.idx]))return -1;
    if(index==desktop_current)return 0;
    // Collect and validate the entire modal chain before moving any member.
    kwindow_handle owner=window;
    for(unsigned depth=0;depth<KWINDOW_MAX;++depth){
        kwindow_handle parent=kwindow_modal_parent(owner);
        if(parent.idx<0)break;
        owner=parent;
    }
    if(kwindow_modal_parent(owner).idx>=0)return -1;
    int chain[KWINDOW_MAX];
    unsigned n=0;
    for(kwindow_handle h=owner;h.idx>=0;h=kwindow_modal_child(h)){
        if(n==KWINDOW_MAX || G_windows[h.idx].popup)return -1;
        chain[n++]=h.idx;
    }
    for(unsigned i=0;i<n;++i)G_windows[chain[i]].desktop=index;
    kwindow_desktop_select(index);
    for(unsigned i=0;i<n;++i)kwindow_raise_to_front(chain[i]);
    kwindow_refresh_theme();
    return 0;
}

int kwindow_desktop_close(void)
{
    if(desktop_count==1)return -1;
    unsigned old=desktop_current;
    unsigned destination=old?old-1:0;
    kwindow_handle front=kwindow_front_window();
    for(unsigned i=0;i<KWINDOW_MAX;++i){
        kwindow_slot *slot=&G_windows[i];
        if(!slot->used || slot->popup)continue;
        if(slot->desktop==old)slot->desktop=destination;
        else if(slot->desktop>old)--slot->desktop;
    }
    --desktop_count;
    desktop_current=destination;
    desktop_refresh_roots();
    if(front.idx>=0)kwindow_raise_to_front(front.idx);
    kwindow_refresh_theme();
    return 0;
}
