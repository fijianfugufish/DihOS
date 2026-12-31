void DesktopShell::DrawOverview(const kmouse_state &m)
{
    auto &v=view_;
    const auto fb=kgfx_info();
    if(!fb){CloseOverview();return;}
    sacx_theme t;
    ui_theme_get(0,&t);
    int w=fb->width,h=fb->height;
    auto px=[](int n){return kwindow_ui_scale_i32(n);};
    int gap=px(12),line=ktext_line_height(font_,kwindow_ui_text_scale(1),0);
    int bh=line+px(18),width=w-4*gap;
    if(width>px(1190))width=px(1190);
    int left=(w-width)/2;
    int cw=(width-2*gap)/3,ch=(h-4*bh-8*gap)/2;
    if(ch>px(300))ch=px(300);
    int top=(h-4*bh-2*ch-6*gap)/2;
    if(cw<gap*3 || ch<bh+gap){CloseOverview();return;}
    if(v.root.idx<0){
        v.root=kgfx_obj_add_rect(0,0,w,h,1000004,ui_rgb(t.background),0);
        if(v.root.idx<0){CloseOverview();return;}
        auto label=[&](kgfx_obj_handle parent,int z){
            auto o=kgfx_obj_add_text(font_,"",0,0,z,ui_rgb(t.text),255,
                kwindow_ui_text_scale(1),0,0,KTEXT_ALIGN_CENTER,1);
            kgfx_obj_set_parent(o,parent);
            kgfx_obj_set_clip_to_parent(o,1);
            return o;
        };
        v.heading=label(v.root,3);
        v.ghost=label(v.root,8);
        auto frame=[&](){
            auto o=kgfx_obj_add_rect(0,0,1,1,1,ui_rgb(t.title),0);
            kgfx_obj_set_parent(o,v.root);
            return o;
        };
        for(auto &a:v.tiles){a.frame=frame();a.label=label(a.frame,3);}
        for(auto &c:v.cards){
            c.frame=frame();c.label=label(c.frame,3);c.target.idx=-1;
            c.image=kgfx_obj_add_image(c.pixels,180,108,0,0,180);
            kgfx_obj_set_parent(c.image,c.frame);
            kgfx_image_set_opaque_hint(c.image,1);
            if(auto o=kgfx_obj_ref(c.image))o->z=2;
        }
    }
    auto root=kgfx_obj_ref(v.root);
    if(!root){CloseOverview();return;}
    root->visible=1;root->fill=ui_rgb(t.background);
    root->u.rect.w=w;root->u.rect.h=h;
    auto caption=[&](kgfx_obj_handle obj,int x,int y,const char *s){
        if(auto o=kgfx_obj_ref(obj)){
            o->visible=1;o->u.text.x=x;o->u.text.y=y;
            o->fill=ui_rgb(t.text);
            kgfx_text_set(obj,s);
        }
    };
    auto box=[&](kgfx_obj_handle obj,int x,int y,int width,int height,bool selected){
        if(auto o=kgfx_obj_ref(obj)){
            auto &r=o->u.rect;
            r.x=x;r.y=y;r.w=width;r.h=height;r.radius=ui_visuals.control_radius;
            bool hover=m.x>=x && m.x<x+width && m.y>=y && m.y<y+height;
            o->visible=1;o->fill=ui_rgb(selected||hover?t.selected:t.title);
            o->outline=ui_rgb(selected||hover?t.accent:t.border);
            o->outline_alpha=255;o->outline_width=selected?px(3):hover?px(2):1;
        }
    };
    uint32_t n=0;
    append_text(v.title,sizeof v.title,&n,v.editing?"Desktop name    ":v.assist?
        (v.assist==KWIN_LEFT?"Choose a window for the left":"Choose a window for the right"):
        v.count?"Task view":"No open windows");
    if(v.editing){
        append_text(v.title,sizeof v.title,&n,v.edit);
        append_text(v.title,sizeof v.title,&n,"_");
    }else if(v.count){
        append_text(v.title,sizeof v.title,&n,"     ");
        append_decimal(v.title,sizeof v.title,&n,v.selected+1);
        append_text(v.title,sizeof v.title,&n," / ");
        append_decimal(v.title,sizeof v.title,&n,v.count);
    }
    v.title[n]=0;
    caption(v.heading,w/2,top+(bh-line)/2,v.title);
    int y=top+bh+gap;
    static const char *const actions[]={"New desktop","Rename","Close desktop","Previous","Next","Done"};
    for(unsigned i=0;i<14;i++){
        auto &a=v.tiles[i];
        if((i<8 && i>=kwindow_desktop_count()) || (v.assist && i<11) ||
           (i==8 && kwindow_desktop_count()==8) || (i==10 && kwindow_desktop_count()==1) ||
           ((i==11 || i==12) && v.count<=6)){
            SetObjectVisible(a.frame,0);continue;
        }
        int tw=i<8?(width-3*gap)/4:(width-5*gap)/6;
        int tx=left+(i<8?i%4:i-8)*(tw+gap);
        int ty=i<8?y+(i/4)*(bh+gap):y+2*(bh+gap)+2*(ch+gap);
        box(a.frame,tx,ty,tw,bh,i==v.desktop);
        if(i>=8)copy_text(a.text,sizeof a.text,v.assist && i==13?"Skip":actions[i-8]);
        else if(v.names[i][0])copy_text(a.text,sizeof a.text,v.names[i]);
        else{
            n=0;append_text(a.text,sizeof a.text,&n,"Desktop ");
            append_decimal(a.text,sizeof a.text,&n,i+1);a.text[n]=0;
        }
        caption(a.label,tw/2,(bh-line)/2,a.text);
    }
    y+=v.assist?bh+gap:2*(bh+gap);
    int iw=cw-2*gap,ih=ch-bh-gap;
    if(iw*3>ih*5)iw=ih*5/3;else ih=iw*3/5;
    uint64_t now=dihos_time_monotonic_ms();
    for(unsigned j=0;j<6;j++){
        auto &c=v.cards[j];
        unsigned index=v.selected/6*6+j;
        if(index>=v.count){SetObjectVisible(c.frame,0);continue;}
        auto target=switch_dialog(v.items[index]);
        int x=left+(j%3)*(cw+gap);
        box(c.frame,x,y+(j/3)*(ch+gap),cw,ch,index==v.selected);
        bool changed=!switch_same(c.target,target);
        if(changed){c.target=target;c.version=0;}
        if(changed || now>=v.refresh){
            int result=kgfx_window_thumbnail(kwindow_root(target),c.pixels,180,108,&c.version);
            if(result>0)kgfx_image_touch(c.image);
            if(result<0)c.version=0;
        }
        SetObjectVisible(c.image,c.version!=0);
        if(auto image=kgfx_obj_ref(c.image)){
            image->u.image.x=(cw-iw)/2;image->u.image.y=(ch-bh-ih+gap)/2;
            kgfx_image_set_size(c.image,iw,ih);
        }
        const char *name=kwindow_title(target);
        copy_text(c.title,sizeof c.title,name && *name?name:"Window");
        caption(c.label,cw/2,(c.version?ch-bh:0)+(c.version?bh-line:ch-line)/2,c.title);
    }
    if(now>=v.refresh)v.refresh=now+160;
    if(v.drag && switch_valid(v.held))caption(v.ghost,m.x,m.y+gap,kwindow_title(v.held));
    else SetObjectVisible(v.ghost,0);
}
