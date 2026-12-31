#include "desktop_session.h"
extern "C" int disk_power_flush(void);
namespace session {
#include "desktop_accounts.inc"
static const kfont *font;
static bool native_usb,dirty,wait_release,booting,lock_after;
enum Screen {Off,Choose,Login,Manage,Create,Rename,OldPassword,Setup,Repeat,
             AuthorizeRemove,ConfirmRemove,Locked,Notice,Drain,Unavailable,SwitchUser,Review,
             PowerMenu,PowerConfirm};
static Screen screen;
static char input[PROFILE_MAX+1],pending[PROFILE_MAX+1],name[17];
static unsigned length,target,selected;
static const char *status;
static void wipe(char *p,unsigned size){volatile char *b=p;while(size--)*b++=0;}
static void show(Screen value,const char *message=""){
    wipe(input,sizeof input);length=0;
    if(value!=Repeat)wipe(pending,sizeof pending);
    screen=value;status=message;dirty=true;wait_release=true;
}
static bool protected_user(unsigned i){return accounts.passwords[i].rounds!=0;}
static void lock(){
    target=current;lock_after=true;
    show(protected_user(current)?Locked:Setup);
}
static void new_profile(){
    target=users.count;lock_after=false;
    if(users.count<4)show(Create);
    else show(Notice,"Profile limit reached");
}
static void manage(){
    selected=target=current;lock_after=false;show(Manage);
}
static void switch_user(){
    if(users.count<2){show(Notice,"No other profiles");return;}
    selected=(current+1)%users.count;
    show(SwitchUser);
}
static bool released(){
    if(kinput_mouse_buttons())return false;
    for(unsigned i=4;i<=231;++i)if(kinput_key_down(i))return false;
    return true;
}
// A one-boot selection hint only. It never grants access or changes the
// running account. Even a passwordless destination requires Enter at boot.
static const char *const hint_path="0:/OS/System/next-user.cfg";
struct BootChoice {uint32_t magic,id,sequence;};
static bool save_choice(unsigned index){
    BootChoice choice={0x31485544,index<users.count?accounts.id[index]:UINT32_MAX,users.sequence};
    KFile f;
    if(kfile_open(&f,hint_path,KFILE_WRITE|KFILE_CREATE|KFILE_TRUNC))return false;
    uint32_t n=0;
    bool ok=!kfile_write(&f,&choice,sizeof choice,&n);
    if(f_close(&f.fil)==FR_OK && ok && n==sizeof choice)return true;
    kfile_unlink(hint_path);
    return false;
}
static bool consume_choice(){
    BootChoice choice={};
    if(read_record(hint_path,choice)!=1 || choice.magic!=0x31485544)return false;
    kfile_unlink(hint_path);
    if(choice.sequence!=users.sequence)return false;
    selected=0;
    for(unsigned i=0;i<users.count;i++)if(accounts.id[i]==choice.id)selected=i;
    return true;
}
static bool restart_pending,signout_pending;
static unsigned destination;
static uint64_t confirm_after;
static const char *power(bool restart,bool signout=false,unsigned index=4){
    if(text_editor_unsaved())return "Save or close notes first";
    if(file_explorer_dialog_active())return "Close the file dialog first";
    if(!native_usb || !smp_power_supported(restart))return "Power action unavailable";
    if(terminal_flush_session_history())return "Terminal history not saved";
    kwindow_flush_bounds();
    terminal_flush_log();
    if(signout && !save_choice(index))return "Could not save sign-in choice";
    bool failed=disk_power_flush()!=0;
    if(!failed)smp_power_request(restart);
    if(signout){kfile_unlink(hint_path);disk_power_flush();}
    return failed?"USB flush failed. Cancelled":"Firmware rejected request";
}
static void review_power(bool restart,bool signout,unsigned index){
    const char *warning=session_work_warning();
    if(!warning && index>=users.count){show(Notice,power(restart,signout));return;}
    destination=index;
    restart_pending=restart;signout_pending=signout;
    confirm_after=dihos_time_monotonic_ms()+500;
    show(Review,warning?warning:"All apps will close");
}
static void review_power(bool restart,bool signout){review_power(restart,signout,4);}

struct PowerItem {int key;const char *text,*shortcut;};
static const PowerItem power_items[]={
    {KEY_L,"Lock desktop","L"},{KEY_M,"Manage profiles","M"},
    {KEY_N,"New profile...","N"},{KEY_S,"Sign out and restart...","S"},
    {KEY_R,"Restart...","R"},{KEY_P,"Shut down...","P"},
    {KEY_U,"Switch user...","U"},{KEY_ESCAPE,"Cancel","Esc"}
};
static constexpr int power_count=sizeof(power_items)/sizeof(*power_items);
static int power_cursor;
static void power_menu(){
    power_cursor=-1;
    show(PowerMenu);
}
static void power_keys(int click){
    bool confirm=screen==PowerConfirm;
    int count=confirm?2:power_count;
    bool tab=kinput_key_pressed(KEY_TAB);
    bool back=kinput_key_pressed(KEY_UP) || (tab && (kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)));
    if(confirm && kinput_key_pressed(KEY_LEFT)){power_menu();return;}
    if(back || tab || kinput_key_pressed(KEY_DOWN)){
        power_cursor=back?(power_cursor<=0?count-1:power_cursor-1):(power_cursor+1)%count;
        dirty=true;
        return;
    }
    bool activate=kinput_key_pressed(KEY_ENTER)||kinput_key_pressed(KEY_KP_ENTER)||kinput_key_pressed(KEY_SPACE);
    if(confirm){
        if(activate && power_cursor==0){show(Drain);return;}
        if((click==KEY_F12 || kinput_key_pressed(KEY_F12) || (activate && power_cursor==1)) &&
           dihos_time_monotonic_ms()>=confirm_after)review_power(restart_pending,signout_pending);
        return;
    }
    for(int i=0;i<power_count;i++){
        int k=power_items[i].key;
        if(click!=k && !kinput_key_pressed(k) && !(activate && power_cursor==i))continue;
        switch(k){
        case KEY_ESCAPE:show(Drain);break;
        case KEY_L:lock();break;
        case KEY_M:manage();break;
        case KEY_N:new_profile();break;
        case KEY_U:switch_user();break;
        default:
            restart_pending=k!=KEY_P;signout_pending=k==KEY_S;
            confirm_after=dihos_time_monotonic_ms()+500;
            power_cursor=0;
            show(PowerConfirm);
            break;
        }
        return;
    }
}

#include "desktop_signin.inc"

static bool valid_name(const char *s,unsigned except){
    if(!length || s[0]==' ' || s[length-1]==' ')return false;
    for(unsigned i=0;i<users.count;++i)
        if(i!=except && DesktopProfiles::same(s,users.names[i]))return false;
    return true;
}
static void save_password(){
    if(strcmp(input,pending)){show(Setup,"Passwords did not match");return;}
    Accounts next=accounts;
    if(target==users.count){
        if(target>=4){show(Notice,"Profile limit reached");return;}
        copy_text(next.list.names[target],17,name);
        next.id[target]=next.next_id++;
        ++next.list.count;
    }
    busy("Saving password...");
    if(!profile_password_make(&next.passwords[target],input,length)){
        show(Notice,"Could not create password");return;
    }
    if(!save_accounts(next)){show(Notice,"Changes not saved");return;}
    attempts[target]={};
    if(lock_after)show(Locked);
    else show(Notice,target==current?"Password saved":"Profile created");
}
static void authenticate(){
    auto &a=attempts[target];
    if(a.retry && dihos_time_monotonic_ms()<a.retry)return;
    busy("Checking password...");
    if(!profile_password_check(&accounts.passwords[target],input,length)){
        a.fail(dihos_time_monotonic_ms());
        show(screen,a.retry?"Wait 15 seconds":"Incorrect password");return;
    }
    a={};
    if(screen==OldPassword)show(Setup);
    else if(screen==AuthorizeRemove)show(ConfirmRemove);
    else{current=target;show(Drain);}
}
static void submit(){
    switch(screen){
    case Review:
        if(dihos_time_monotonic_ms()>=confirm_after)
            show(Notice,power(restart_pending,signout_pending,destination));
        break;
    case Create:
        if(!valid_name(input,4)){show(Create,"Choose a different name");break;}
        copy_text(name,17,input);show(Setup);break;
    case Rename:{
        if(!valid_name(input,current)){show(Rename,"Choose a different name");break;}
        Accounts next=accounts;
        copy_text(next.list.names[current],17,input);
        show(Notice,save_accounts(next)?"Profile renamed":"Name not saved");break;
    }
    case Setup:
        if(length<PROFILE_MIN){show(Setup,"Use at least 12 characters");break;}
        copy_text(pending,sizeof pending,input);show(Repeat);break;
    case Repeat:save_password();break;
    case Locked:case Login:case AuthorizeRemove:case OldPassword:authenticate();break;
    case ConfirmRemove:{
        if(strcmp(input,users.names[target])){show(ConfirmRemove,"Name did not match");break;}
        Accounts next=accounts;
        if(!next.remove(target,current) || !save_accounts(next)){show(Notice,"Profile not removed");break;}
        for(unsigned i=target;i<users.count;++i)attempts[i]=attempts[i+1];
        attempts[users.count]={};
        if(target<current)--current;
        target=current;show(Notice,"Profile removed. Files kept.");break;
    }
    case Notice:show(Drain);break;
    default:break;
    }
}
static void select_user(unsigned index){
    if(index>=users.count)return;
    selected=index;dirty=true;
    if(screen==Choose){
        target=index;
        if(protected_user(index))show(Login);
        else{current=index;show(Drain);}
    }
}
static void keys(int click){
    auto pressed=[&](int k){return click==k || kinput_key_pressed(k);};
    if(screen==Unavailable)return;
    if(screen==PowerMenu && (kinput_key_down(KEY_LGUI)||kinput_key_down(KEY_RGUI)) &&
       kinput_key_pressed(KEY_X)){show(Drain);return;}
    // Desktop shortcuts must neither reach apps nor edit the password field.
    if(kinput_key_down(KEY_LGUI) || kinput_key_down(KEY_RGUI) ||
       kinput_key_down(KEY_LCTRL) || kinput_key_down(KEY_RCTRL) ||
       kinput_key_down(KEY_LALT) || kinput_key_down(KEY_RALT))return;
    if(screen!=Locked && pressed(KEY_ESCAPE)){
        if(booting){selected=target;show(Choose);}
        else show(Drain);
        return;
    }
    if(screen==PowerMenu || screen==PowerConfirm){power_keys(click);return;}
    bool enter=pressed(KEY_ENTER)||kinput_key_pressed(KEY_KP_ENTER);
    if(screen==Choose || screen==Manage || screen==SwitchUser){
        if(kinput_key_pressed(KEY_DOWN) || kinput_key_pressed(KEY_TAB)){
            selected=(selected+1)%users.count;dirty=true;
        }
        if(kinput_key_pressed(KEY_UP)){selected=(selected+users.count-1)%users.count;dirty=true;}
        for(unsigned i=0;i<users.count;++i)if(pressed(KEY_1+i)){select_user(i);return;}
        if(screen==Choose){if(enter)select_user(selected);return;}
        if(selected!=current && (enter || pressed(KEY_U))){review_power(true,true,selected);return;}
        if(screen==SwitchUser)return;
        if(pressed(KEY_N)){new_profile();return;}
        if(selected==current){
            target=current;
            if(pressed(KEY_P))show(protected_user(current)?OldPassword:Setup);
            else if(pressed(KEY_R))show(Rename);
        }else if(selected && pressed(KEY_DELETE)){
            target=selected;
            show(protected_user(target)?AuthorizeRemove:ConfirmRemove);
        }
        return;
    }
    if(enter){submit();return;}
    if(screen==Notice || screen==Review)return;
    if(length && kinput_key_pressed(KEY_BACKSPACE)){input[--length]=0;dirty=true;}
    bool plain=name_field();
    bool shift=kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT);
    for(unsigned k=KEY_A;k<=KEY_KP_DOT;++k)if(kinput_key_pressed(k)){
        char c=kinput_key_ascii(k,shift);
        if(length<(plain?16u:(unsigned)PROFILE_MAX) && (plain?DesktopProfiles::allowed(c):(c>=32 && c<=126))){
            input[length++]=c;dirty=true;status="";
        }
    }
}
static void update(){
    if(wait_release && released())wait_release=false;
    if(screen==Drain){
        if(!wait_release){screen=Off;kgfx_gpu_force_composition_frame();}
        return;
    }
    if(target<users.count && attempts[target].retry && dihos_time_monotonic_ms()>=attempts[target].retry){
        attempts[target].retry=0;status="";dirty=true;
    }
    int click=pointer();
    if(!wait_release)keys(click);
    if(dirty && screen!=Drain)draw();
}
}

extern "C" void desktop_profile_init(const kfont *f,int usb)
{
    using namespace session;
    font=f;native_usb=usb;
    users.count=1;copy_text(users.names[0],17,"Default");
    if(!usb)return;
    bool ok=load_accounts();
    bool choose=ok && consume_choice();
    if(ok && !choose && users.count==1 && !protected_user(0))return;
    booting=true;
    ui_visuals=ui_effects_resolve(ui_effects_default()); // Per-profile appearance loads after sign-in.
    show(!ok?Unavailable:users.count==1 && !choose?Login:Choose);
    while(screen!=Off){
        kinput_poll();
        if(font)update();
    }
    booting=false;
}

extern "C" const char *desktop_profile_path(const char *path){return session::profile_path(path);}
extern "C" int desktop_session_frame(void)
{
    using namespace session;
    if(!font)return 0;
    if(screen==Off){
        if(!(kinput_key_down(KEY_LGUI)||kinput_key_down(KEY_RGUI)))return 0;
        if(kinput_key_pressed(KEY_L))session::lock();
        else return 0;
    }
    if(!gpu_compositor_session_ready() || dihos_shell_mesart_visual_frame_busy())return 1;
    update();
    return 1;
}
