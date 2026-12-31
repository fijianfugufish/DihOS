#pragma once
#include "kwrappers/kinput.h"
#include "kwrappers/kbutton.h"

// A dialog can have an edit field, a primary and alternate action, and Cancel.
// The owner retains all widgets and handles the chosen action.
struct KuiDialog {
    enum Choice { None, Field, Primary, Alternate, Cancel };
    Choice focus;
    bool field,primary,alternate;

    void begin(bool input,bool confirm,bool extra,bool safeDefault){
        field=input;primary=confirm;alternate=extra;
        focus=input?Field:(safeDefault || !confirm)?Cancel:Primary;
    }
    void move(bool back){
        do{
            focus=(Choice)(1+((int)focus+(back?2:0))%4);
        }while((focus==Field && !field) || (focus==Primary && !primary) ||
               (focus==Alternate && !alternate));
    }
    Choice poll(){
        if(kinput_key_pressed(KEY_ESCAPE)){kinput_consume_key(KEY_ESCAPE);return Cancel;}
        bool tab=kinput_key_pressed(KEY_TAB);
        bool left=focus!=Field && kinput_key_pressed(KEY_LEFT);
        bool right=focus!=Field && kinput_key_pressed(KEY_RIGHT);
        if(tab || left || right){
            kinput_consume_key(tab?KEY_TAB:left?KEY_LEFT:KEY_RIGHT);
            move(tab?(kinput_key_down(KEY_LSHIFT)||kinput_key_down(KEY_RSHIFT)):left);
            return None;
        }
        if(kinput_key_pressed(KEY_ENTER) || kinput_key_pressed(KEY_KP_ENTER)){
            kinput_consume_key(KEY_ENTER);kinput_consume_key(KEY_KP_ENTER);
            return focus==Field?Primary:focus;
        }
        return None;
    }
    void style(Choice id,kbutton_handle button,kbutton_style base) const {
        if(focus==id){
            base.theme_role=KBUTTON_CUSTOM;
            base.outline=kcolor{111,201,255};
            base.outline_width=3;
            base.outline_alpha=255;
        }
        kbutton_set_style(button,&base);
    }
};

// A destructive action applies only to the data shown when it was requested.
// Always consume the prompt, including stale and cancelled decisions.
struct KuiConfirmation {
    KuiDialog dialog;
    unsigned revision;
    bool active;
    void begin(unsigned value){
        revision=value;active=true;
        dialog.begin(false,true,false,true);
    }
    void refresh(unsigned current){
        if(revision!=current)active=false;
    }
    bool finish(unsigned current,bool accept){
        bool commit=active && accept && current==revision;
        active=false;
        return commit;
    }
};
