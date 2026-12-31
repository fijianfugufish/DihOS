// The session screen draws directly into the CPU buffer. No desktop widgets
// or cached app layers participate while a password is being entered.
static bool name_field(){return screen==Create || screen==Rename || screen==ConfirmRemove;}
static int line,left,top,step,width;
struct Hit {int x,y,w,h,key;};
static Hit hits[10];
static unsigned hit_count;
static int pointer_x,pointer_y,held;
static bool mouse_down;
static int hit(){
    for(unsigned i=0;i<hit_count;++i){
        auto &r=hits[i];
        if(pointer_x>=r.x && pointer_x<r.x+r.w && pointer_y>=r.y && pointer_y<r.y+r.h)return r.key;
    }
    return 0;
}
static int pointer(){
    if(booting)return 0;
    kmouse_state m={};kmouse_get_state(&m);
    if(m.x!=pointer_x || m.y!=pointer_y){pointer_x=m.x;pointer_y=m.y;dirty=true;}
    bool down=m.buttons&1;
    if(down==mouse_down)return 0;
    dirty=true;mouse_down=down;
    if(down){held=hit();return 0;}
    int action=held;held=0;
    return action==hit()?action:0;
}
static sacx_theme theme;
static unsigned scale;
static int px(int n){return kwindow_ui_scale_i32(n);}
static int measure(const char *s){return (int)ktext_measure_line_px(font,s,scale,0);}
static void label(int x,int y,const char *s,uint32_t tint){
    ktext_draw_str_align(font,left+x,top+y+(step-line)/2,s,ui_rgb(tint),255,scale,0,0,KTEXT_ALIGN_LEFT);
}
static void control(int x,int y,int w,int key,bool active){
    hits[hit_count++]={left+x,top+y,w,step-px(6),key};
    kbutton_session_draw(left+x,top+y,w,step-px(6),active,!booting && hit()==key,held==key);
}
static void button(int x,int y,int w,const char *text,int key){
    control(x,y,w,key,false);
    label(x+(w-measure(text))/2,y-px(3),text,theme.text);
}
static void begin(const char *title,int rows){
    hit_count=0;
    ui_theme_get(0,&theme);
    auto fb=kgfx_info();
    scale=kwindow_ui_text_scale(1);
    line=ktext_line_height(font,scale,0);
    step=line+px(20);
    width=px(520);
    left=((int)fb->width-width)/2;
    top=((int)fb->height-rows*step)/2;
    kgfx_session_clear(ui_rgb(theme.background));
    kgfx_session_rect(left,top,width,rows*step,ui_rgb(theme.surface),ui_rgb(theme.border),
                      1,ui_visuals.window_radius,ui_visuals.shadow);
    label(px(20),step/4,title,theme.text);
}
static void end(){
    if(!booting){
        kmouse_set_cursor(KMOUSE_CURSOR_ARROW);
        kmouse_commit_cursor();
        kgfx_session_cursor(kmouse_cursor_object());
    }
    kgfx_present_backbuffer_cpu();
    gpu_compositor_show_session();
    dirty=false;
}
static void busy(const char *s){
    begin(s,2);
    end();
}
static void draw(){
    int x=px(20);
    if(screen==PowerMenu){
        begin("Power and accounts",power_count+2);
        int w=width-2*x;
        for(int i=0;i<power_count;i++){
            const auto &item=power_items[i];
            int y=step*(i+1)+step/4+(i==power_count-1?step/4:0);
            control(x,y,w,item.key,power_cursor==i);
            session_power_icon(i,left+x+px(6),top+y,step-px(6));
            label(x+step+px(10),y-px(3),item.text,theme.text);
            label(x+w-px(14)-measure(item.shortcut),y-px(3),item.shortcut,theme.muted);
        }
    }else if(screen==PowerConfirm){
        begin(signout_pending?"Sign out and restart":restart_pending?"Restart":"Shut down",5);
        label(x,step,"Unsaved changes will be lost.",theme.text);
        int w=width-2*x;
        control(x,step*2,w,KEY_ESCAPE,power_cursor==0);
        label(x+px(14),step*2-px(3),"Cancel",theme.text);
        control(x,step*3,w,KEY_F12,power_cursor==1);
        label(x+px(14),step*3-px(3),signout_pending?"Sign out and restart":
              restart_pending?"Close apps and restart":"Close apps and shut down",theme.text);
    }else if(screen==Review){
        begin(destination<users.count?users.names[destination]:restart_pending?
              (signout_pending?"Sign out":"Restart"):"Shut down",5);
        label(x,step,status,theme.text);
        label(x,step*2,"Unsaved changes will be lost.",theme.muted);
        int half=(width-2*x-px(8))/2;
        button(x,step*7/2,half,"Cancel",KEY_ESCAPE);
        button(width-x-half,step*7/2,half,destination<users.count?"Restart to switch":
               restart_pending?"Restart anyway":"Shut down anyway",KEY_ENTER);
    }else if(screen==Choose || screen==Manage || screen==SwitchUser){
        begin(booting?"Sign in":screen==SwitchUser?"Switch user":"Manage profiles",
              users.count+(screen==Manage?4:3));
        int w=width-2*x,y=step*5/4;
        for(unsigned i=0;i<users.count;++i,y+=step){
            control(x,y,w,KEY_1+(int)i,selected==i);
            const char *state=!booting && i==current?"Signed in":protected_user(i)?"Password":"No password";
            label(x+px(12),y-px(3),users.names[i],theme.text);
            label(x+w-px(12)-measure(state),y-px(3),state,selected==i?theme.text:theme.muted);
        }
        y+=step/4;
        if(booting){
            label(x,y,"Up / Down   Select       Enter   Sign in",theme.muted);
        }else{
            int half=(w-px(8))/2,right=x+w-half;
            if(screen==SwitchUser){
                if(selected!=current)button(x,y,half,"Switch user...",KEY_U);
                button(right,y,half,"Cancel",KEY_ESCAPE);
            }else if(selected==current){
                button(x,y,half,protected_user(current)?"Change password":"Set password",KEY_P);
                button(right,y,half,"Rename",KEY_R);
            }else{
                button(x,y,half,"Switch user...",KEY_U);
                if(selected)button(right,y,half,"Remove profile",KEY_DELETE);
            }
            if(screen==Manage){
                if(users.count<4)button(x,y+step,half,"New profile",KEY_N);
                button(right,y+step,half,"Close",KEY_ESCAPE);
            }
        }
    }else if(screen==Unavailable || screen==Notice){
        begin(screen==Unavailable?"Profile data unavailable":status,3);
        if(screen==Unavailable)label(x,step*3/2,"Check the USB and restart DIHOS.",theme.muted);
        else button(x,step*3/2,width-2*x,"Return to desktop",KEY_ENTER);
    }else{
        bool plain=name_field();
        begin(screen==Create?"New profile":target==users.count?name:users.names[target],6);
        int w=width-2*x,y=step*2;
        const char *prompt=screen==Create?"Profile name":screen==Rename?"New name":
            screen==ConfirmRemove?"Type the profile name to remove it":
            screen==AuthorizeRemove?"Password for this profile":screen==OldPassword?"Current password":
            screen==Repeat?"Confirm password":screen==Setup?"New password":"Password";
        label(x,step,prompt,theme.text);
        kgfx_session_rect(left+x,top+y,w,step,ui_rgb(theme.field_focus),ui_rgb(theme.accent),
                          1,ui_visuals.control_radius,0);
        char mask[PROFILE_MAX+1]={};
        for(unsigned i=0;i<length;++i)mask[i]='*';
        const char *value=plain?input:mask;
        while(*value && measure(value)>w-px(28))++value;
        label(x+px(10),y,value,theme.text);
        kgfx_session_rect(left+x+px(12)+measure(value),top+y+(step-line)/2,1,line,
                          ui_rgb(theme.text),ui_rgb(theme.text),0,0,0);
        y+=step;
        if(status && *status)label(x,y,status,theme.danger);
        else if(!plain && kinput_key_ascii(KEY_A,0)=='A')label(x,y,"Caps Lock is on",theme.text);
        else if(screen==Setup)label(x,y,"12-64 characters",theme.muted);
        else if(screen==ConfirmRemove)label(x,y,"Files and saved settings will be kept.",theme.muted);
        else if(plain)label(x,y,"Letters, numbers and spaces",theme.muted);
        y+=step*3/2;
        int half=(w-px(8))/2;
        if(booting)label(x,y,"Enter   Sign in        Esc   Profiles",theme.muted);
        else if(screen==Locked)button(x,y,w,"Unlock",KEY_ENTER);
        else{
            button(x,y,half,screen==ConfirmRemove?"Remove":"Continue",KEY_ENTER);
            button(x+w-half,y,half,"Cancel",KEY_ESCAPE);
        }
    }
    end();
}
