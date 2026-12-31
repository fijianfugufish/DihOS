// Run the exclusive screen input loop without touching firmware or a real drive.
#include <stdint.h>
#include "kernel/apps/desktop_session.h"
#include "kwrappers/kinput.h"
extern "C" {
#include "kwrappers/string.h"
}
static unsigned key,gui,ready,phase,shown,restored,request,flush_error,unsaved;
static uint64_t now;
struct kfont {int h;};
struct kmouse_state {int x,y,buttons;};
static kmouse_state mouse;
static void kmouse_get_state(kmouse_state *out){*out=mouse;}
struct KFile {int fil;};
enum {KFILE_READ,KFILE_WRITE,KFILE_CREATE,KFILE_TRUNC,FR_OK=0,KTEXT_ALIGN_LEFT,white,FR_NO_FILE};
static struct {int width,height;} fb={1920,1080};
static auto kgfx_info(){return &fb;}
struct sacx_theme {unsigned background,surface,border,text,muted,field_focus,accent,danger;};
static struct Effects {int window_radius,control_radius,shadow;} ui_visuals;
static Effects ui_effects_default(){return {10,5,10};}
static Effects ui_effects_resolve(Effects e){return {0,0,e.shadow};}
static void ui_theme_get(int,sacx_theme *t){*t={};}
static int ui_rgb(unsigned v){return v;}
static int kwindow_ui_scale_i32(int n){return n;}
static unsigned kwindow_ui_text_scale(unsigned n){return n;}
static int ktext_line_height(const kfont *f,unsigned,int){return f->h;}
static void kgfx_session_rect(int,int,unsigned,unsigned,int,int,unsigned,unsigned,unsigned){}
static unsigned cursors,controls;
enum {KMOUSE_CURSOR_ARROW};
static void kmouse_set_cursor(int){}
static void kmouse_commit_cursor(){}
static int kmouse_cursor_object(){return 42;}
static void kgfx_session_cursor(int id){if(id==42)++cursors;}
static void kbutton_session_draw(int,int,unsigned,unsigned,int,int,int){++controls;}
static unsigned ktext_measure_line_px(const kfont *,const char*,unsigned,int){return 0;}
static void kgfx_session_clear(int){phase=1;}
static void ktext_draw_str_align(const kfont*,int,int,const char*,int,int,int,int,int,int){}
static void kgfx_present_backbuffer_cpu(){phase=phase==1?2:0;}
static void gpu_compositor_show_session(){if(phase==2 && ready)++shown;phase=0;}
static bool gpu_compositor_session_ready(){return ready;}
static int dihos_shell_mesart_visual_frame_busy(){return 0;}
static void kgfx_gpu_force_composition_frame(){++restored;}
static uint64_t dihos_time_monotonic_ms(){return now;}
static int text_editor_unsaved(){return unsaved;}
static int file_explorer_dialog_active(){return 0;}
static int smp_power_supported(bool){return 1;}
static void smp_power_request(bool){++request;}
static void kwindow_flush_bounds(){}
static void terminal_flush_log(){}
extern "C" int disk_power_flush(){return flush_error;}
static int history_error;
static const char *work;
static int terminal_flush_session_history(){return history_error;}
static const char *session_work_warning(){return work;}
static Accounts records[4];
static bool exists[4],fail_commit;
static unsigned slot(const char *s){return !strcmp(s,"0:/OS/System/next-user.cfg")?3:strchr(s,'x')?1:strchr(s,'v')?2:0;}
static int kfile_last_result(){return FR_NO_FILE;}
static int kfile_unlink(const char *s){exists[slot(s)]=false;return 0;}
static int kfile_rename(const char *a,const char *b){
    if(!exists[slot(a)] || (fail_commit && slot(a)==1))return -1;
    records[slot(b)]=records[slot(a)];exists[slot(b)]=true;return kfile_unlink(a);
}
static int kfile_open(KFile *f,const char *s,int flags){
    f->fil=slot(s);return exists[f->fil] || flags!=KFILE_READ?0:-1;
}
static int kfile_read(KFile *f,void *p,unsigned n,unsigned *got){memcpy(p,&records[f->fil],n);*got=n;return 0;}
static int kfile_write(KFile *f,void *p,unsigned n,unsigned *got){memcpy(&records[f->fil],p,n);*got=n;exists[f->fil]=true;return 0;}
static int kfile_storage_writable(){return 1;}
static int kfile_size(KFile *f){return f->fil==3?12:sizeof(Accounts);}
static void append_decimal(char *s,unsigned,uint32_t *p,uint64_t n){s[(*p)++]='0'+n;}
// The input fixture simulates the verifier. The library is checked separately.
extern "C" int profile_password_make(profile_password *p,const char *s,unsigned n){
    p->rounds=PROFILE_ROUNDS;p->digest[0]=s[0];return n>=12;
}
extern "C" int profile_password_check(const profile_password *p,const char *s,unsigned n){
    return n==12 && s[0]==p->digest[0];
}
static void kfile_close(KFile*){}
static int f_close(int*){return 0;}
static void copy_text(char *d,unsigned n,const char *s){while(--n && *s)*d++=*s++;*d=0;}
extern "C" void kinput_poll(){}
extern "C" int kinput_key_pressed(uint8_t k){return k==key;}
extern "C" int kinput_key_down(uint8_t k){return k==key || (gui && k==KEY_LGUI);}
extern "C" char kinput_key_ascii(uint8_t k,uint8_t){
    if(k>=KEY_1 && k<=KEY_9)return '1'+k-KEY_1;
    return k>=KEY_A && k<=KEY_Z?'a'+k-KEY_A:0;
}
extern "C" uint8_t kinput_mouse_buttons(){return 0;}
extern "C" void *memset(void *p,int c,size_t n){for(size_t i=0;i<n;++i)((unsigned char*)p)[i]=c;return p;}
extern "C" void *memcpy(void *p,const void *s,size_t n){for(size_t i=0;i<n;++i)((char*)p)[i]=((char*)s)[i];return p;}
extern "C" int strcmp(const char *a,const char *b){while(*a && *a==*b){++a;++b;}return *a-*b;}
extern "C" int strncmp(const char *a,const char *b,size_t n){while(n && *a && *a==*b){++a;++b;--n;}return n?*a-*b:0;}
extern "C" size_t strlen(const char *a){size_t n=0;while(a[n])++n;return n;}
extern "C" char *strchr(const char *s,int c){while(*s && *s!=c)++s;return *s?(char *)s:nullptr;}
static void session_power_icon(unsigned,int,int,int){}
#include "kernel/apps/desktop_session.inc"
static int frame(unsigned k){key=k;return desktop_session_frame();}
static bool click(int code){
    for(unsigned i=0;i<session::hit_count;++i){
        auto r=session::hits[i];
        if(r.key!=code)continue;
        mouse={r.x+2,r.y+2,1};frame(0);mouse.buttons=0;frame(0);frame(0);return true;
    }
    return false;
}
static void password(int first){
    frame(first);
    for(int i=1;i<12;++i)frame(KEY_1+i%6);
    frame(KEY_ENTER);frame(0);
}
extern "C" int desktop_test_entry(){
    kfont font={16};desktop_profile_init(&font,1);
    gui=1;
    if(frame(KEY_X) || shown)return 1; // desktop owns Win+X
    if(!frame(KEY_L) || shown)return 2;
    ready=1;gui=0;
    if(!frame(0) || shown!=1 || session::screen!=session::Setup)return 3;
    if(cursors!=1 || controls!=2)return 25;
    for(int pass=0;pass<2;++pass){
        for(int i=0;i<12;++i)frame(KEY_1+i%6);
        frame(KEY_ENTER);frame(0);
    }
    if(session::screen!=session::Locked || !frame(KEY_ESCAPE) || session::screen!=session::Locked)return 4;
    gui=1;
    if(!frame(KEY_V) || !frame(KEY_TAB) || !frame(KEY_PRINTSCREEN) ||
       session::screen!=session::Locked || session::length || restored)return 37;
    gui=0;frame(0);
    frame(KEY_2);frame(KEY_ENTER);frame(0);
    if(session::screen!=session::Locked)return 9;
    for(int i=0;i<12;++i)frame(KEY_1+i%6);
    frame(KEY_ENTER);frame(0);
    if(frame(0) || restored!=1)return 5;
    session::new_profile();frame(0);frame(KEY_ESCAPE);frame(0);
    if(frame(0) || restored!=2)return 6;
    unsaved=1;session::power(true);
    unsaved=0;flush_error=1;session::power(false);
    if(request)return 7;
    flush_error=0;session::power(true);
    if(request!=1 || !exists[0] || !records[0].valid())return 8;
    Accounts next=session::accounts;next.list.names[0][0]='A';
    fail_commit=true;
    if(session::save_accounts(next) || !exists[0] || !session::load_accounts() ||
       session::users.names[0][0]!='D' || !session::protected_user(0))return 10;
    fail_commit=false;
    session::manage();frame(0);
    if(!click(KEY_P) || session::screen!=session::OldPassword)return 12;
    password(KEY_2);if(session::screen!=session::OldPassword)return 13;
    password(KEY_1);password(KEY_3);password(KEY_3);
    if(session::screen!=session::Notice || session::accounts.passwords[0].digest[0]!='3')return 14;
    frame(KEY_ENTER);frame(0);
    session::manage();frame(0);
    if(!click(KEY_N) || session::screen!=session::Create)return 15;
    frame(KEY_2);frame(KEY_ENTER);frame(0);password(KEY_4);password(KEY_4);
    if(session::users.count!=2 || session::accounts.id[1]!=4 || !session::load_accounts())return 16;
    frame(0);frame(0);
    session::switch_user();frame(0);
    if(!click(KEY_U) || session::screen!=session::Review)return 28;
    frame(KEY_ENTER);frame(0);
    if(request!=1 || exists[3])return 29;
    frame(KEY_ESCAPE);frame(0);frame(0);
    if(session::current || session::screen!=session::Off)return 30;
    session::switch_user();frame(0);frame(KEY_ENTER);frame(0);
    now+=501;
    frame(KEY_ENTER);frame(0);
    if(request!=2 || exists[3] || session::current)return 31; // firmware returned
    frame(KEY_ENTER);frame(0);frame(0);
    if(!session::save_choice(1) || !session::consume_choice() || session::selected!=1 ||
       session::current || session::consume_choice())return 32;
    if(!session::save_choice(1))return 38;
    ++session::users.sequence;
    if(session::consume_choice() || exists[3])return 39;
    --session::users.sequence;
    session::current=1;
    if(strcmp(desktop_profile_path("0:/Documents/Terminal/history.0"),"0:/Documents/Terminal/p4-history.0") ||
       strcmp(desktop_profile_path("0:/OS/System/desktop.cfg"),"0:/OS/System/p4-desktop.cfg"))return 33;
    session::current=0;
    if(strcmp(desktop_profile_path("0:/Documents/Terminal/history.0"),"0:/Documents/Terminal/history.0"))return 34;
    history_error=1;session::power(true,true);history_error=0;
    if(request!=2 || exists[3])return 35;
    work="Running app";session::review_power(true,true);frame(0);
    if(session::screen!=session::Review || request!=2)return 36;
    frame(KEY_ESCAPE);frame(0);frame(0);work=nullptr;
    session::manage();frame(0);
    if(!click(KEY_2) || !click(KEY_DELETE) || session::screen!=session::AuthorizeRemove)return 17;
    password(KEY_3);if(session::screen!=session::AuthorizeRemove)return 18;
    password(KEY_4);if(session::screen!=session::ConfirmRemove)return 19;
    frame(KEY_1);frame(KEY_ENTER);frame(0);if(session::users.count!=2)return 20;
    frame(KEY_2);frame(KEY_ENTER);frame(0);
    if(session::users.count!=1 || session::accounts.next_id!=5 || !session::load_accounts())return 21;
    cursors=controls=0;
    session::booting=true;session::selected=0;session::show(session::Choose);frame(0);
    if(cursors || controls!=1)return 26;
    frame(KEY_ENTER);frame(0);if(session::screen!=session::Login)return 22;
    password(KEY_1);if(session::screen!=session::Login)return 23;
    password(KEY_3);if(session::screen!=session::Off)return 24;
    if(cursors)return 27;
    session::booting=false;
    unsigned before=shown,prior=restored,requests=request;
    session::power_menu();frame(0);
    if(shown!=before+1 || session::hit_count!=8 || session::top<=0)return 51;
    frame(KEY_ESCAPE);frame(0);
    if(session::screen!=session::Off || restored!=prior+1)return 52;
    session::power_menu();frame(0);frame(KEY_R);frame(0);
    if(session::screen!=session::PowerConfirm || !session::restart_pending)return 53;
    frame(KEY_F12);if(request!=requests || session::screen!=session::PowerConfirm)return 54;
    frame(KEY_LEFT);frame(0);if(session::screen!=session::PowerMenu)return 55;
    if(!click(KEY_P) || session::screen!=session::PowerConfirm || session::restart_pending)return 56;
    now+=600;frame(KEY_ENTER);frame(0);
    if(session::screen!=session::Off || request!=requests)return 57;
    session::power_menu();frame(0);frame(KEY_UP);frame(KEY_ENTER);frame(0);
    if(session::screen!=session::Off)return 58;
    session::power_menu();frame(0);gui=1;frame(KEY_X);gui=0;frame(0);
    if(session::screen!=session::Off)return 59;
    records[0].checksum^=1;if(session::load_accounts())return 11;
    return 0;
}
