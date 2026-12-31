void DesktopShell::ApplyAccent()
{
    auto &p=appearance_.custom.colors[0];
    const auto picked=accent_pad_.colour.rgb;
    if(!confirm_deadline_)previous_appearance_=appearance_;
    if(picked==UI_DIHOS_BLUE){
        appearance_.accent=UI_DEFAULT_ACCENT;
        p.mask&=~(1u<<6);
    }else{
        p.rgb[6]=picked;
        p.mask|=1u<<6;
    }
    field_error_=nullptr;
    preview_at_=0;
    confirm_deadline_=dihos_time_monotonic_ms()+15000;
    accent_pad_.paint();
    kgfx_image_touch(accent_image_);
    for(unsigned i=0;i<4;i++){
        char value[16]={};
        uint32_t n=0;
        if(!i)setting_hex(value,picked);
        else append_decimal(value,sizeof value,&n,(picked>>(8*(3-i)))&255);
        if(strcmp(ktextbox_text(edits_[i]),value))ktextbox_set_text(edits_[i],value);
        copy_text(observed_[i],17,value);
        copy_text(applied_[i],17,value);
    }
    ApplyAppearance();
}

void DesktopShell::ReadAccent()
{
    if(!FieldsChanged())return;
    uint32_t picked=0;
    const char *hex=ktextbox_text(edits_[0]);
    if(strcmp(hex,applied_[0])){
        for(unsigned i=1;i<=3;i++)if(strcmp(ktextbox_text(edits_[i]),applied_[i])){
            field_error_="Edit either hex or RGB at a time.";
            LayoutSettings(false);
            return;
        }
        if(!*hex || !parse_setting(hex,true,0,picked)){
            field_error_="Enter six hex digits.";
            LayoutSettings(false);
            return;
        }
    }else{
        for(unsigned i=1;i<=3;i++){
            unsigned v;
            if(!AccentColour::channel(ktextbox_text(edits_[i]),v)){
                field_error_="RGB values must be between 0 and 255.";
                LayoutSettings(false);
                return;
            }
            picked=(picked<<8)|v;
        }
    }
    accent_pad_.colour.set(picked);
    ApplyAccent();
}

void DesktopShell::PollAccent()
{
    auto &pad=accent_pad_;
    bool down=(kmouse_buttons()&1)!=0;
    bool start=down && !pad.down;
    pad.down=down;
    auto root=kgfx_obj_ref(kwindow_root(settings_));
    auto panel=kgfx_obj_ref(accent_image_);
    if(!down || !root || !panel || !kwindow_focused(settings_)){pad.drag=0;return;}
    auto &im=panel->u.image;
    int mx=kmouse_x(),my=kmouse_y();
    int x=mx-root->u.rect.x-im.x,y=my-root->u.rect.y-im.y;
    if(!im.w || !im.h)return;
    if(start && (x<0 || y<0 || x>=(int)im.w || y>=(int)im.h ||
                 !kwindow_point_can_receive_input(settings_,mx,my)))return;
    x=x*AccentPad::Width/(int)im.w;
    y=y*AccentPad::Height/(int)im.h;
    if(start)pad.drag=AccentPad::region(x,y);
    if(!pad.drag)return;
    auto old=pad.colour;
    pad.pick(x,y);
    if(pad.drag==3)pad.drag=0;
    if(!start && old.rgb==pad.colour.rgb && old.hue==pad.colour.hue &&
       old.saturation==pad.colour.saturation)return;
    ApplyAccent();
}
