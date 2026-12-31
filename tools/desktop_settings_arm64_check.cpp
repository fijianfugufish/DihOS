#include "system/ui_theme.h"
#include "kernel/apps/desktop_settings_values.h"
#include "kernel/apps/desktop_accent.h"
extern "C" void *memset(void *p,int c,unsigned long long n){volatile char *q=(volatile char*)p;while(n--)*q++=c;return p;}
#define CHECK(x) if(!(x))return __LINE__
static ui_personalisation c;
static ui_theme_rule rules[UI_THEME_RULES];
static AccentPad pad;
extern "C" int desktop_test_entry(){
    uint32_t v=0;
    CHECK(parse_setting("#A2bcD9",true,0,v) && v==0xa2bcd9);
    CHECK(parse_setting("000000",true,1,v) && !v);
    CHECK(!parse_setting("#012",true,2,v) && !parse_setting("#ZZ5500",true,3,v));
    CHECK(!parse_setting("097",false,0,v) && !parse_setting("-2",false,1,v));
    CHECK(parse_setting("",false,2,v) && !v);
    for(unsigned i=0;i<6;++i){
        *setting_metric(c,i)=setting_max[i]+1;
        CHECK(!valid_personalisation(c));
        *setting_metric(c,i)=setting_min[i];
        CHECK(valid_personalisation(c));
    }
    c.colors[0].mask=1u<<18;
    CHECK(!valid_personalisation(c));
    c.colors[0].mask=(1u<<18)-1;
    for(unsigned i=0;i<18;++i)c.colors[0].rgb[i]=0xabcdef-i;
    c.colors[1].mask=1u<<7;
    c.colors[1].rgb[7]=0;
    rules[0].app=11;rules[0].enforce=1;
    rules[1].app=12;rules[1].accent=2;
    ui_theme_publish_custom(0,0,rules,&c);
    sacx_theme a,b,g;
    ui_theme_get(11,&a);ui_theme_get(12,&b);ui_theme_get(0,&g);
    CHECK(a.button==0 && a.flags==1 && b.button==g.button && b.accent!=g.accent);
    CHECK(a.scrollbar_width==3 && a.tooltip_delay_ms==100 && a.border_width==1);
    for(unsigned i=0;i<18;++i){
        CHECK(*ui_theme_color(&g,i)==0xabcdef-i);
        char hex[8];setting_hex(hex,*ui_theme_color(&g,i));
        CHECK(parse_setting(hex,true,0,v) && v==0xabcdef-i);
    }
    ui_theme_publish(0,0,rules);ui_theme_get(11,&b);
    CHECK(b.revision!=a.revision && b.button!=0 && b.tooltip_delay_ms==550);
    CHECK(b.accent==0x74aff9);
    ui_theme_publish(UI_DEFAULT_ACCENT,0,rules);
    ui_theme_get(0,&g);
    CHECK(g.accent==0x6878f5 && g.hover!=g.pressed && g.selected!=g.hover);
    CHECK(ui_mix(g.title,g.accent,15)!=g.title);
    ui_theme_get(12,&a);
    CHECK(a.accent==0x74d6ad);
    c.colors[0].mask=1u<<6;
    c.colors[0].rgb[6]=0xabcdef;
    ui_theme_publish_custom(UI_DEFAULT_ACCENT,0,rules,&c);
    ui_theme_get(0,&a);
    CHECK(a.accent==0xabcdef && a.hover!=g.hover && a.pressed!=g.pressed && a.selected!=g.selected);
    CHECK(a.background==g.background && a.text==g.text && a.button==g.button);
    ui_theme_get(12,&b);
    CHECK(b.accent==0x74d6ad);
    for(unsigned i=0;i<8;i++){
        pad.drag=3;pad.pick(32*i+8,185);
        CHECK(pad.colour.rgb==accent_samples[i]);
        pad.paint();
        CHECK(pad.pixels[185][32*i+8]==(accent_samples[i]|0xff000000));
        CHECK(!pad.pixels[150][5] && !pad.pixels[185][31]);
    }
    CHECK(AccentPad::region(-1,0)==0 && AccentPad::region(256,0)==0);
    CHECK(AccentPad::region(1,155)==2 && AccentPad::region(1,177)==3);
    pad.drag=2;pad.pick(0,160);
    pad.drag=1;pad.pick(255,0);
    CHECK(pad.colour.rgb==0xff0000);
    pad.pick(0,0);CHECK(pad.colour.rgb==0xffffff);
    pad.pick(255,143);CHECK(!pad.colour.rgb);
    CHECK(AccentColour::convert(512,255,255)==0x00ff00);
    CHECK(AccentColour::convert(1024,255,255)==0x0000ff);
    CHECK(AccentColour::channel("255",v) && v==255 && AccentColour::channel("0",v) && !v);
    CHECK(!AccentColour::channel("256",v) && !AccentColour::channel("-1",v) && !AccentColour::channel("",v));
    return 0;
}
