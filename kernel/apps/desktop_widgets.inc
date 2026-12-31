unsigned DesktopShell::DockValue(unsigned field)
{
    switch(field){
    case 0:return appearance_.edge;
    case 1:return appearance_.bar_size;
    case 2:return appearance_.dock_mode;
    case 3:return appearance_.alignment;
    case 4:return appearance_.wallpaper_fit;
    case 5:return appearance_.options>>1;
    default:{auto rule=ThemeRule(false);return rule?rule->accent:0;}
    }
}

const char *DesktopShell::DockOption(unsigned field,unsigned index)
{
    static const char *items[][5]={
        {"Bottom","Top","Left","Right"},
        {"Standard","Compact","Large"},
        {"Icons and names","Icons only","Names only"},
        {"Start","Centre","End"},
        {"Fill","Fit","Stretch"},
        {"Off","1 minute","5 minutes","15 minutes","1 hour"},
        {"Inherit","Blue","Mint","Orange","Violet"}
    };
    return items[field][index];
}

const char *DesktopShell::DockLabel(unsigned field)
{
    static const char *labels[][5]={
        {"Edge: Bottom ...","Edge: Top ...","Edge: Left ...","Edge: Right ..."},
        {"Size: Standard ...","Size: Compact ...","Size: Large ..."},
        {"Show: Icons and names ...","Show: Icons only ...","Show: Names only ..."},
        {"Alignment: Start ...","Alignment: Centre ...","Alignment: End ..."},
        {"Wallpaper: Fill ...","Wallpaper: Fit ...","Wallpaper: Stretch ..."},
        {"Slideshow: Off ...","Slideshow: 1 min ...","Slideshow: 5 min ...","Slideshow: 15 min ...","Slideshow: 1 hour ..."},
        {"App accent: Inherit ...","App accent: Blue ...","App accent: Mint ...","App accent: Orange ...","App accent: Violet ..."}
    };
    if(field==1 && appearance_.custom.bar)return "Size: Custom ...";
    if(field==6){
        auto rule=ThemeRule(false);
        if(rule && (appearance_.custom.colors[1+(rule-appearance_.rules)].mask&(1u<<6)))return "App accent: Custom ...";
    }
    return labels[field][DockValue(field)];
}

bool DesktopShell::DockChoice(kbutton_handle button)
{
    DesktopControl *fields[]={&edge_button_,&size_button_,&mode_button_,&align_button_,&fit_button_,&rotate_,&override_button_};
    static const unsigned counts[]={4,3,3,3,3,5,5};
    for(unsigned i=0;i<7;i++)if(button.idx==fields[i]->button.idx){
        if(choice_.count && choice_field_==i)choice_={};
        else{
            choice_field_=i;
            sacx_ui_choice_open(&choice_,counts[i],DockValue(i));
        }
        LayoutSettings(false);
        for(unsigned j=0;j<nav_count_;j++)if(navigation_[j]==fields[i])settings_focus_=j;
        return true;
    }
    for(unsigned j=0;j<choice_.count;j++)if(button.idx==options_[j].button.idx){
        choice_={};
        auto current=choice_field_==6?ThemeRule(false):nullptr;
        bool custom=current && (appearance_.custom.colors[1+(current-appearance_.rules)].mask&(1u<<6));
        if(!custom && DockValue(choice_field_)==j && !(choice_field_==1 && appearance_.custom.bar)){
            LayoutSettings(false);return true;
        }
        if(!confirm_deadline_)previous_appearance_=appearance_;
        switch(choice_field_){
        case 0:appearance_.edge=j;break;
        case 1:appearance_.bar_size=j;appearance_.custom.bar=0;break;
        case 2:appearance_.dock_mode=j;break;
        case 3:appearance_.alignment=j;break;
        case 4:appearance_.wallpaper_fit=j;break;
        case 5:appearance_.options=(appearance_.options&1)|(j<<1);break;
        case 6:{
            auto rule=ThemeRule(true);
            if(!rule){LayoutSettings(false);kgfx_text_set(feedback_,"All 16 app overrides are in use");return true;}
            rule->accent=j;
            appearance_.custom.colors[1+(rule-appearance_.rules)].mask&=~(1u<<6);
            break;
        }
        }
        confirm_deadline_=dihos_time_monotonic_ms()+15000;
        settings_focus_=0;
        ApplyAppearance();
        Layout();
        UpdateSettings();
        return true;
    }
    if(choice_.count){choice_={};LayoutSettings(false);}
    return false;
}

bool DesktopShell::ChoiceHit()
{
    auto root=kgfx_obj_ref(kwindow_root(settings_));
    if(!root)return false;
    int x=kmouse_x()-root->u.rect.x,y=kmouse_y()-root->u.rect.y;
    auto hit=[&](const DesktopControl &item){
        auto obj=kgfx_obj_ref(kbutton_root(item.button));
        if(!obj || !obj->visible)return false;
        const auto &r=obj->u.rect;
        return x>=r.x && y>=r.y && x-r.x<(int)r.w && y-r.y<(int)r.h;
    };
    for(auto &item:options_)if(hit(item))return true;
    return hit(edge_button_) || hit(size_button_) || hit(mode_button_) || hit(align_button_) ||
           hit(fit_button_) || hit(rotate_) || hit(override_button_);
}

bool DesktopShell::ChoiceKeys()
{
    if(!choice_.count)return false;
    const uint8_t keys[]={KEY_ESCAPE,KEY_UP,KEY_DOWN,KEY_HOME,KEY_END,KEY_ENTER,KEY_KP_ENTER,KEY_SPACE,KEY_TAB};
    for(auto k:keys)if(kinput_key_pressed(k)){
        kinput_consume_key(k);
        if(k==KEY_ENTER || k==KEY_KP_ENTER || k==KEY_SPACE)
            return DockChoice(options_[choice_.cursor].button);
        if(k==KEY_ESCAPE || k==KEY_TAB)choice_={};
        else if(k==KEY_HOME)choice_.cursor=0;
        else if(k==KEY_END)choice_.cursor=choice_.count-1;
        else sacx_ui_choice_step(&choice_,k==KEY_UP);
        LayoutSettings(false);
        break;
    }
    return true;
}

void DesktopShell::PollSliders()
{
    bool down=!!(kmouse_buttons()&1),start=down && !slider_down_;
    slider_down_=down;
    auto root=kgfx_obj_ref(kwindow_root(settings_));
    if(!root || !kwindow_focused(settings_)){
        if(slider_drag_){slider_drag_=0;LayoutSettings(true);}
        return;
    }
    int mx=kmouse_x(),my=kmouse_y(),x=mx-root->u.rect.x,y=my-root->u.rect.y;
    if(start && kwindow_point_can_receive_input(settings_,mx,my)){
        for(unsigned i=0;i<EditCount();i++)if(sliders_[i].hit(x,y)){
            if(FieldsChanged()){PreviewFields();if(FieldsChanged())return;}
            slider_drag_=i+1;
            preview_at_=0;
            break;
        }
    }
    if(!slider_drag_)return;
    unsigned i=slider_drag_-1;
    if(!down){
        slider_drag_=0;
        PreviewFields();
        return;
    }
    auto &slider=sliders_[i];
    if(!slider.w){slider_drag_=0;LayoutSettings(true);return;}
    int v=slider.value(x);
    slider.paint(v);
    char value[16]={};uint32_t n=0;
    append_decimal(value,sizeof value,&n,v);
    if(strcmp(value,ktextbox_text(edits_[i])))ktextbox_set_text(edits_[i],value);
}
