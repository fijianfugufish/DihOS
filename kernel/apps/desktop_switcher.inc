bool DesktopShell::SwitchInput()
{
    bool alt=kinput_key_down(KEY_LALT) || kinput_key_down(KEY_RALT);
    bool step=alt && kinput_key_pressed(KEY_TAB);
    if(!step && !switcher_.active)return false;
    uint64_t now=dihos_time_monotonic_ms();
    if(step)kinput_consume_key(KEY_TAB);
    kmouse_state m={};
    kmouse_get_state(&m);
    bool escape=kinput_key_pressed(KEY_ESCAPE);
    if(escape)kinput_consume_key(KEY_ESCAPE);
    if(escape || m.buttons || kwindow_has_active_modal(launcher_) || !alt){
        if(switcher_.active){
            switch_finish(&switcher_,!alt && !escape && !m.buttons && !kwindow_has_active_modal(launcher_),now);
            SetObjectVisible(switch_root_,0);
            dock_poll_=0;
        }
        return true;
    }
    if(step){
        if(!switcher_.active)HidePopups();
        switch_step(&switcher_,kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT),now);
    } else switch_prune(&switcher_);
    if(!switcher_.count){
        switch_finish(&switcher_,0,now);
        SetObjectVisible(switch_root_,0);
    } else if(step || now>=switch_refresh_){
        DrawSwitcher();
        switch_refresh_=now+120;
    }
    return true;
}

void DesktopShell::DrawSwitcher()
{
    const kfb *fb=kgfx_info();
    if(!fb || !font_)return;
    sacx_theme t;
    ui_theme_get(0,&t);
    auto px=[](int v){return kwindow_ui_scale_i32(v);};
    int gap=px(12),width=px(204),height=px(156);
    unsigned count=switcher_.count<3?switcher_.count:3;
    while(count>1 && count*(width+gap)+gap>fb->width)--count;
    int w=count*(width+gap)+gap,h=height+px(60);
    if(w>(int)fb->width || h>(int)fb->height)return;
    unsigned selected=count==3?1:count==2?switcher_.selected:0;
    if(switch_root_.idx<0){
        switch_root_=kgfx_obj_add_rect(0,0,w,h,1000002,ui_rgb(t.background),0);
        if(switch_root_.idx<0)return;
        auto text=[&](kgfx_obj_handle parent,int x,int y){
            auto label=kgfx_obj_add_text(font_,"",x,y,3,ui_rgb(t.text),255,
                kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_CENTER,1);
            kgfx_obj_set_parent(label,parent);
            kgfx_obj_set_clip_to_parent(label,1);
            return label;
        };
        switch_caption_=text(switch_root_,w/2,px(13));
        for(auto &card:switch_cards_){
            card.target.idx=-1;
            card.frame=kgfx_obj_add_rect(0,px(46),width,height,1,ui_rgb(t.title),0);
            if(card.frame.idx<0)continue;
            kgfx_obj_set_parent(card.frame,switch_root_);
            card.label=text(card.frame,width/2,px(127));
            card.image=kgfx_obj_add_image(card.pixels,180,108,gap,gap,180);
            kgfx_obj_set_parent(card.image,card.frame);
            kgfx_image_set_size(card.image,px(180),px(108));
            kgfx_image_set_opaque_hint(card.image,1);
            if(auto image=kgfx_obj_ref(card.image))image->z=2;
        }
    }
    auto root=kgfx_obj_ref(switch_root_);
    if(!root)return;
    root->visible=1;
    root->u.rect.x=(fb->width-w)/2;root->u.rect.y=(fb->height-h)/2;
    root->u.rect.w=w;root->u.rect.h=h;
    root->u.rect.radius=ui_visuals.window_radius;
    root->u.rect.shadow=ui_visuals.shadow;
    root->fill=ui_rgb(t.background);
    uint32_t n=0;
    append_decimal(switch_title_,sizeof(switch_title_),&n,switcher_.selected+1);
    append_text(switch_title_,sizeof(switch_title_),&n," / ");
    append_decimal(switch_title_,sizeof(switch_title_),&n,switcher_.count);
    append_text(switch_title_,sizeof(switch_title_),&n,"    ");
    append_text(switch_title_,sizeof(switch_title_),&n,kwindow_title(switcher_.items[switcher_.selected]));
    switch_title_[n]=0;
    if(auto caption=kgfx_obj_ref(switch_caption_)){
        caption->u.text.x=w/2;caption->fill=ui_rgb(t.text);
        kgfx_text_set(switch_caption_,switch_title_);
    }
    for(unsigned i=0;i<3;++i){
        auto &card=switch_cards_[i];
        auto frame=kgfx_obj_ref(card.frame);
        if(!frame)continue;
        frame->visible=i<count;
        if(!frame->visible)continue;
        unsigned index=(switcher_.selected+switcher_.count+i-selected)%switcher_.count;
        kwindow_handle target=switch_dialog(switcher_.items[index]);
        frame->u.rect.x=gap+i*(width+gap);
        frame->u.rect.radius=ui_visuals.control_radius;
        frame->fill=ui_rgb(i==selected?t.selected:t.title);
        frame->outline=ui_rgb(i==selected?t.accent:t.border);
        frame->outline_width=px(i==selected?3:1);
        frame->outline_alpha=255;
        if(!switch_same(target,card.target)){
            card.target=target;
            card.version=0;
            SetObjectVisible(card.image,0);
        }
        int result=kgfx_window_thumbnail(kwindow_root(target),card.pixels,180,108,&card.version);
        if(result>0)kgfx_image_touch(card.image);
        if(result<0)card.version=0;
        SetObjectVisible(card.image,card.version!=0);
        const char *title=kwindow_title(target);
        copy_text(card.title,sizeof(card.title),title && *title?title:"Window");
        if(auto label=kgfx_obj_ref(card.label)){
            label->fill=ui_rgb(t.text);
            label->u.text.y=card.version?px(127):px(68);
            kgfx_text_set(card.label,card.title);
        }
    }
}
