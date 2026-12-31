// Hit testing and composition use the physical z. Focus and Alt+Tab use
// the order within the combined stack before pin and popup offsets.
static int32_t focus_order(int idx,const kgfx_obj *root)
{
    return root->z-G_windows[idx].stack_offset;
}

static int stack_owner(int idx)
{
    for(unsigned i=0;i<KWINDOW_MAX;++i){
        int parent=G_windows[idx].modal_parent_idx;
        if(parent<0 || parent>=KWINDOW_MAX || !G_windows[parent].used)return idx;
        idx=parent;
    }
    return -1;
}

static void refresh_stack_offsets(void)
{
    for(int i=0;i<KWINDOW_MAX;++i){
        kwindow_slot *s=&G_windows[i];
        if(!s->used)continue;
        int owner=stack_owner(i);
        if(owner<0)continue;
        kwindow_slot *parent=&G_windows[owner];
        int offset=parent->popup?600000:parent->topmost?300000:0;
        if(offset==s->stack_offset)continue;
        kgfx_obj *root=kgfx_obj_ref(s->root);
        if(!root)continue;
        root->z=focus_order(i,root)+offset;
        s->stack_offset=offset;
    }
}

int kwindow_topmost(kwindow_handle window)
{
    if(!kwindow_handle_valid(window))return 0;
    int owner=stack_owner(window.idx);
    return owner>=0 && G_windows[owner].topmost;
}

int kwindow_toggle_topmost(kwindow_handle window)
{
    if(!kwindow_handle_valid(window) || !G_windows[window.idx].visible ||
       !on_desktop(&G_windows[window.idx]))return -1;
    int owner=stack_owner(window.idx);
    if(owner<0 || G_windows[owner].popup)return -1;
    G_windows[owner].topmost^=1;
    refresh_stack_offsets();
    return G_windows[owner].topmost;
}
