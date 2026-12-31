#pragma once
struct DesktopPreferences
{
    uint16_t speed; // zero uses the system default
    int16_t offset;
    uint8_t reverse, twelve;
    // Version 14 reuses the zero-filled reserved word.
    uint16_t scroll;
    static constexpr uint16_t instant=0x8000;
    unsigned percent(unsigned field) const {
        unsigned v=field ? scroll & ~instant : speed;
        return v ? v : 100;
    }
    bool smooth() const {return !(scroll & instant);}
    void reset_mouse(){speed=scroll=reverse=0;}
};
static_assert(sizeof(DesktopPreferences)==8,"Keep the on-disk preferences layout stable");

static bool parse_speed(const char *s,uint16_t &out)
{
    unsigned v=0;
    for(const char *p=s;*p;++p){
        if(*p<'0'||*p>'9')return false;
        v=v*10+(*p-'0');
        if(v>500)return false;
    }
    if(*s && v<25)return false;
    out=(uint16_t)v;
    return true;
}

static bool valid_preferences(const DesktopPreferences &p)
{
    return (!p.speed || (p.speed>=25 && p.speed<=500)) &&
        p.offset>=-720 && p.offset<=840 && p.reverse<2 && p.twelve<2 &&
        p.percent(1)>=25 && p.percent(1)<=500;
}

static bool parse_offset(const char *s,int16_t &out)
{
    if (!s || !*s) { out=0; return true; }
    bool negative=*s=='-';
    if (*s=='+' || negative) ++s;
    int value=0;
    for (int i=0;i<5;++i) {
        if (i==2) { if (s[i]!=':') return false; continue; }
        if (s[i]<'0'||s[i]>'9') return false;
        value=value*10+s[i]-'0';
    }
    if (s[5] || value%100>=60) return false;
    value=(value/100*60+value%100)*(negative ? -1 : 1);
    if (value < -720 || value>840) return false;
    out=(int16_t)value;
    return true;
}

static void format_hm(char *out,unsigned hours,unsigned minutes)
{
    out[0]='0'+hours/10; out[1]='0'+hours%10; out[2]=':';
    out[3]='0'+minutes/10; out[4]='0'+minutes%10; out[5]=0;
}

static void local_clock(char *out,uint64_t seconds,const DesktopPreferences &p)
{
    unsigned minutes=(int((seconds/60)%1440)+1440+p.offset)%1440;
    unsigned hour=minutes/60;
    format_hm(out,p.twelve ? (hour+11)%12+1 : hour,minutes%60);
    if (p.twelve) { out[5]=' '; out[6]=hour>=12?'P':'A'; out[7]='M'; out[8]=0; }
}
