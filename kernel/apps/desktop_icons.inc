static const char *const desk_config[]={"0:/OS/System/icons-a.cfg","0:/OS/System/icons-b.cfg"};
static int desk_px(int n){return kwindow_ui_scale_i32(n);}
static int desk_icon_side(unsigned spacing){return desk_px(spacing==0?40:spacing==1?64:96);}

void DesktopShell::InitDesk()
{
    auto &d=desk_;
    EnsureCatalog();
    d.layout.version=1;
    d.layout.spacing=1;
    for(int i=0;i<2;++i){
        KFile f;
        if(kfile_open(&f,desktop_profile_path(desk_config[i]),KFILE_READ))continue;
        DeskLayout next;
        uint32_t n=0;
        bool ok=kfile_size(&f)==sizeof next && !kfile_read(&f,&next,sizeof next,&n);
        kfile_close(&f);
        if(ok && n==sizeof next && next.valid() && (next.sequence&1)==(unsigned)i &&
           next.sequence>d.layout.sequence)d.layout=next;
    }
    if(!d.layout.sequence){
        const unsigned defaults[]={1,0,2,4};
        for(unsigned i:defaults)if(i<catalog_count_)d.layout.toggle(catalog_[i].key);
    }
    if(kfile_storage_writable() && f_stat(desk_dir(false),nullptr)==FR_NO_FILE)
        kfile_mkdir(desk_dir(false));
    const char *paths[]={"0:/OS/System/Images/Desktop/bin.bmp",
        "0:/OS/System/Images/Desktop/folder.bmp","0:/OS/System/Images/Desktop/file.bmp"};
    for(int i=0;i<3;++i)load_first_bmp(&d.art[i],paths[i],nullptr,nullptr);
    for(auto &t:d.tiles)t.base.idx=t.icon.idx=t.badge.idx=t.mark.idx=t.caption.idx=t.shadow.idx=-1;
    d.marquee=kgfx_obj_add_rect(0,0,1,1,-10,rgb(72,142,245),0);
    if(auto r=kgfx_obj_ref(d.marquee)){
        r->alpha=50;r->outline=rgb(136,196,255);r->outline_alpha=240;r->outline_width=1;
    }
    d.buttons=kmouse_buttons();
    d.preview.idx=d.preview_window.idx=-1;
    d.ready=true;
    ScanDesk();
}

void DesktopShell::SaveDesk()
{
    auto &d=desk_;
    for(auto &p:d.layout.places)p={};
    for(int i=0;i<d.count;++i)d.layout.places[i]={d.ids[i],
        (uint16_t)d.grid.col(d.cells[i]),(uint16_t)d.grid.row(d.cells[i])};
    DeskLayout next=d.layout;
    next.version=2;
    ++next.sequence;
    next.checksum=next.sum();
    KFile f;
    if(kfile_storage_writable() && !kfile_open(&f,desktop_profile_path(desk_config[next.sequence&1]),KFILE_WRITE|KFILE_CREATE|KFILE_TRUNC)){
        uint32_t n=0;
        bool ok=!kfile_write(&f,&next,sizeof next,&n);
        if(f_close(&f.fil)==FR_OK && ok && n==sizeof next){d.layout=next;return;}
    }
    ShowDesktopNumber("Layout not saved",false);
}

void DesktopShell::ScanDesk()
{
    auto &d=desk_;
    d.refresh=false;
    d.edge=appearance_.edge;d.bar=BarThickness();
    d.screen_w=last_screen_w_;d.screen_h=last_screen_h_;
    int gap=desk_px(12),w=desk_px(114+16*d.layout.spacing),h=desk_px(94+14*d.layout.spacing);
    int min_h=desk_icon_side(d.layout.spacing)+3*desk_px(6)+ktext_line_height(font_,kwindow_ui_text_scale(1),0)+1;
    if(h<min_h)h=min_h;
    int cols=(d.screen_w-gap*2-(d.edge>=2?d.bar:0))/w;
    int rows=(d.screen_h-gap*2-(d.edge<2?d.bar:0))/h;
    d.grid={gap+(d.edge==2?d.bar:0),gap+(d.edge==1?d.bar:0),w,h,
            cols>0?cols:1,rows>0?rows:1,!!(d.layout.across&DeskLayout::Rows)};
    d.count=0;d.hover=d.last=d.anchor=d.cursor=-1;
    d.selected=0;d.tracking=d.drag=d.overflow=false;
    SetObjectVisible(d.marquee,0);
    auto add=[&](DeskKind kind,const char *name,int app,uint32_t id){
        if(d.count>=48 || d.count>=d.grid.cols*d.grid.rows){d.overflow=true;return;}
        int i=d.count++;
        d.ids[i]=id;
        auto &item=d.items[i];
        item.kind=kind;item.app=app;
        copy_text(item.name,sizeof item.name,name);
    };
    add(Bin,"Recycle Bin",-1,1);
    for(auto key:d.layout.apps)if(key)
        for(unsigned j=0;j<catalog_count_;++j)if(catalog_[j].key==key){
            add(Shortcut,catalog_[j].name,j,key);
            break;
        }
    KDir dir;
    if(!kdir_open(&dir,desk_dir(false))){
        kdirent e;
        while(kdir_next(&dir,&e)==1){
            if(!desk_leaf(e.name)){d.overflow=true;continue;}
            add(e.is_dir?Folder:Document,e.name,-1,ui_theme_key(e.name)^0x80000000u);
            if(d.overflow)break;
        }
        kdir_close(&dir);
    }
    d.layout.arrange(d.grid,d.ids,d.cells,d.count);
    DrawDesk();
    if(d.overflow)ShowDesktopNumber("More items in Files",false);
}

void DesktopShell::DrawDesk()
{
    auto &d=desk_;
    auto &g=d.grid;
    int gap=desk_px(6),size=desk_icon_side(d.layout.spacing),w=g.width-2*gap,h=g.height-2*gap;
    sacx_theme theme;ui_theme_get(0,&theme);
    if(auto r=kgfx_obj_ref(d.marquee))r->fill=r->outline=ui_rgb(theme.accent);
    uint32_t scale=kwindow_ui_text_scale(1);
    for(int i=0;i<48;++i){
        auto &t=d.tiles[i];
        if(i>=d.count || d.layout.hidden()){SetObjectVisible(t.base,0);continue;}
        auto &item=d.items[i];
        if(t.base.idx<0){
            t.base=kgfx_obj_add_rect(0,0,w,h,-30,rgb(62,108,162),1);
            if(t.base.idx<0)continue;
            t.badge=kgfx_obj_add_rect(0,0,1,1,1,white,1);
            auto text=[&](int z,kcolor colour){
                auto o=kgfx_obj_add_text(font_,"",0,0,z,colour,255,scale,0,0,KTEXT_ALIGN_CENTER,1);
                kgfx_obj_set_parent(o,t.base);
                return o;
            };
            kgfx_obj_set_parent(t.badge,t.base);
            t.mark=text(3,white);t.shadow=text(4,black);t.caption=text(5,white);
        }
        auto base=kgfx_obj_ref(t.base);
        if(!base)continue;
        base->visible=1;
        base->u.rect.x=g.x(d.cells[i])+gap;base->u.rect.y=g.y(d.cells[i])+gap;
        base->u.rect.w=w;base->u.rect.h=h;base->u.rect.radius=ui_visuals.control_radius;
        base->fill=ui_rgb(theme.selected);
        bool selected=(d.selected>>i)&1;
        base->alpha=selected?170:d.hover==i?96:0;
        base->outline_width=1;base->outline=ui_rgb(theme.accent);
        base->outline_alpha=selected?205:d.hover==i?120:0;
        const kimg *img=nullptr;
        const char *glyph="";
        kcolor colour=rgb(67,118,197);
        if(item.kind==Shortcut){
            auto &app=catalog_[item.app];LoadDockIcon(app);img=&app.icon;
            glyph="App";
            if(item.app==0)colour=rgb(29,38,52);
            if(item.app==4)colour=rgb(90,105,130);
        }else if(item.kind==Bin){img=&d.art[0];glyph="Bin";colour=rgb(53,120,122);}
        else if(item.kind==Folder){img=&d.art[1];glyph="/";colour=rgb(199,135,44);}
        else {img=&d.art[2];glyph="Aa";colour=rgb(81,102,150);}
        bool picture=img && img->px;
        if(auto o=kgfx_obj_ref(t.icon);o && (!picture || o->u.image.argb!=img->px)){
            kgfx_obj_destroy(t.icon);t.icon.idx=-1;
        }
        int x=(w-size)/2,y=(h-size-(int)ktext_line_height(font_,scale,0)-gap)/2;
        if(!d.layout.labels())y=(h-size)/2;
        if(y<0)y=0;
        if(picture && t.icon.idx<0){
            t.icon=kgfx_obj_add_image(img->px,img->w,img->h,x,y,img->w);
            kgfx_obj_set_parent(t.icon,t.base);
        }
        if(auto o=kgfx_obj_ref(t.icon)){
            auto fit=desk_icon_size(img->w,img->h,size);
            int iw=fit.w,ih=fit.h;
            kgfx_image_set_sample_mode(t.icon,KGFX_IMAGE_SAMPLE_SHARP);
            o->u.image.x=(w-iw)/2;o->u.image.y=y+(size-ih)/2;o->z=2;
            kgfx_image_set_size(t.icon,iw,ih);
        }
        if(auto b=kgfx_obj_ref(t.badge)){
            b->visible=t.icon.idx<0;b->fill=colour;b->u.rect.radius=ui_visuals.control_radius;
            b->u.rect.x=x;b->u.rect.y=y;b->u.rect.w=b->u.rect.h=size;
            b->outline=white;b->outline_alpha=75;b->outline_width=1;
        }
        auto label=[&](kgfx_obj_handle handle,int dx,int dy,const char *s){
            if(auto a=kgfx_obj_ref(handle)){
                a->u.text.x=w/2+dx;a->u.text.y=dy;
                kgfx_text_set(handle,s);
            }
        };
        SetObjectVisible(t.mark,t.icon.idx<0);
        label(t.mark,0,y+(size-(int)ktext_line_height(font_,scale,0))/2,glyph);
        uint32_t n=0;append_text(t.label,sizeof t.label,&n,item.name);t.label[n]=0;
        if(item.name[n] || ktext_measure_line_px(font_,t.label,scale,0)>(unsigned)(w-4)){
            unsigned dots=ktext_measure_line_px(font_,"...",scale,0);
            do {
                while(n && ((unsigned char)t.label[n]&192)==128)--n;
                if(n)--n;
                while(n && ((unsigned char)t.label[n]&192)==128)--n;
                t.label[n]=0;
            }while(n && (n>92 || ktext_measure_line_px(font_,t.label,scale,0)+dots>(unsigned)(w-4)));
            append_text(t.label,sizeof t.label,&n,"...");t.label[n]=0;
        }
        label(t.shadow,1,y+size+gap+1,t.label);
        label(t.caption,0,y+size+gap,t.label);
        SetObjectVisible(t.caption,d.layout.labels());
        SetObjectVisible(t.shadow,d.layout.labels() && ui_visuals.shadow);
    }
}
#include "desktop_actions.inc"
