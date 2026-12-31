#pragma once
#include "sacx_theme.h"
#include "sacx_ui_metrics.h"

// Convert byte counts or time remaining into pixels without overflowing
// when a volume reports a 64-bit capacity. Zero total means unavailable.
static inline unsigned sacx_ui_progress_width(uint64_t value,uint64_t total,unsigned width)
{
    if(!total || !width)return 0;
    if(value>=total)return width;
    while(value>UINT64_MAX/width){value>>=1;total=(total>>1)+(total&1);}
    return (unsigned)(value*width/total);
}

// All positions are local to the control. Travel excludes the thumb.
typedef struct sacx_ui_range {
    int low,high,travel;
} sacx_ui_range;

static inline int sacx_ui_range_value(sacx_ui_range r,int x)
{
    if(r.travel<=0 || x<=0 || r.high<=r.low)return r.low;
    if(x>=r.travel)return r.high;
    return (int)(r.low+(((int64_t)r.high-r.low)*x+r.travel/2)/r.travel);
}

static inline int sacx_ui_range_position(sacx_ui_range r,int value)
{
    if(r.travel<=0 || value<=r.low || r.high<=r.low)return 0;
    if(value>=r.high)return r.travel;
    int64_t span=(int64_t)r.high-r.low;
    return (int)((((int64_t)value-r.low)*r.travel+span/2)/span);
}

// Keep the highlighted option separate from the committed selection.
typedef struct sacx_ui_choice {
    unsigned count,cursor;
} sacx_ui_choice;

static inline void sacx_ui_choice_open(sacx_ui_choice *c,unsigned count,unsigned selected)
{
    c->count=count;
    c->cursor=selected<count?selected:0;
}

static inline void sacx_ui_choice_step(sacx_ui_choice *c,int backwards)
{
    if(!c->count)return;
    if(backwards)c->cursor=c->cursor?c->cursor-1:c->count-1;
    else c->cursor=c->cursor+1==c->count?0:c->cursor+1;
}

// Distribute rounding across equal tabs and keep the last edge flush.
static inline int sacx_ui_tab_edge(int width,int gap,unsigned count,unsigned index)
{
    if(!count || width<=0)return 0;
    if(index>=count)return width;
    return (int)(((int64_t)width+gap)*index/count);
}

// Menu type-ahead never activates an item. Repeated initials cycle matches.
typedef struct sacx_ui_menu_search {
    uint32_t stamp;
    unsigned length;
    char prefix[24];
} sacx_ui_menu_search;

static inline char sacx_ui_fold(char c){return c>='A' && c<='Z'?c+32:c;}

static inline int sacx_ui_menu_find(sacx_ui_menu_search *s,const char *const *labels,
                                    unsigned count,int current,char key,uint32_t now)
{
    if(!count || key<33 || key>126)return current;
    key=sacx_ui_fold(key);
    if(now-s->stamp>=800)s->length=0;
    s->stamp=now;
    if(s->length==1 && s->prefix[0]==key)s->length=0;
    if(s->length>=sizeof s->prefix)return current;
    s->prefix[s->length++]=key;
    unsigned start=current>=0 && (unsigned)current<count?(unsigned)current+(s->length==1):0;
    for(unsigned i=0;i<count;i++){
        unsigned at=(start+i)%count;
        const char *p=labels[at];
        if(!p)continue;
        if(p[0]=='*' && p[1]==' ')p+=2;
        unsigned j=0;
        while(j<s->length && sacx_ui_fold(p[j])==s->prefix[j])++j;
        if(j==s->length)return (int)at;
    }
    --s->length;
    return current;
}

// A stable target starts one timer. Changing or leaving it cancels the old one.
typedef struct sacx_ui_hover {
    uint32_t target,since;
} sacx_ui_hover;

static inline int sacx_ui_hover_ready(sacx_ui_hover *h,uint32_t target,uint32_t now,uint32_t delay)
{
    if(target!=h->target){h->target=target;h->since=now;}
    return target && now-h->since>=delay;
}

// Pixel position in 1/256 px. Decay remaining travel with elapsed time.
// A wheel event adds distance, never restarts an animation at a row edge.
typedef struct sacx_ui_pan {
    int64_t position,target;
    uint32_t stamp;
} sacx_ui_pan;

static inline int sacx_ui_pan_scaled(sacx_ui_pan *p,int64_t delta96,int unit,int limit,
                                  uint32_t now,int animate,unsigned percent)
{
    uint32_t elapsed=now-p->stamp;
    p->stamp=now;
    if(!animate || elapsed>400)p->position=p->target;
    if(delta96){
        if((delta96>0 && p->target>p->position)||(delta96<0 && p->target<p->position))
            p->target=p->position;
        // Bound extreme input before scaling fractional trackpad motion.
        if(percent<25)percent=25;
        if(percent>500)percent=500;
        int64_t gain=(int64_t)unit*percent;
        int64_t cap=gain>0 ? (int64_t)limit*9600/gain+1 : 0;
        if(delta96>cap)delta96=cap;
        if(delta96<-cap)delta96=-cap;
        int64_t dest=p->target-delta96*gain*256/9600;
        int64_t end=(int64_t)limit*256;
        p->target=dest<0?0:dest>end?end:dest;
    }
    if(!animate)p->position=p->target;
    else{
        // Approximate exponential damping in short intervals. Cap the
        // first frame after idle so it cannot consume a whole gesture.
        if(delta96 && elapsed>32)elapsed=16;
        if(elapsed>400)elapsed=400;
        while(elapsed && p->position!=p->target){
            unsigned dt=elapsed>8?8:elapsed;
            p->position+=(p->target-p->position)*dt/(58+dt);
            elapsed-=dt;
        }
        int64_t left=p->target-p->position;
        if(left>-128 && left<128)p->position=p->target;
    }
    return (int)((p->position+128)/256);
}

static inline int sacx_ui_pan_precise(sacx_ui_pan *p,int64_t delta96,int unit,int limit,
                                  uint32_t now,int animate)
{
    return sacx_ui_pan_scaled(p,delta96,unit,limit,now,animate,100);
}

static inline int sacx_ui_pan_step(sacx_ui_pan *p,int delta,int unit,int limit,
                                  uint32_t now,int animate)
{
    return sacx_ui_pan_precise(p,(int64_t)delta*96,unit,limit,now,animate);
}

// Pace bursts of wheel input in whole rows. The first detent responds
// immediately. Reversing cancels the old direction, preserving exact travel.
typedef struct sacx_ui_wheel {
    uint32_t stamp,first;
    int pending;
    uint8_t active;
} sacx_ui_wheel;

static inline int sacx_ui_wheel_step(sacx_ui_wheel *s,int delta,uint32_t now,
                                     unsigned first,unsigned limit,int animate)
{
    if(!animate || !limit){s->active=0;s->pending=0;return delta;}
    if(s->first!=first || (delta && s->pending && (delta<0)!=(s->pending<0))){
        s->active=0;s->pending=0;
    }
    int64_t want=(int64_t)first-s->pending-delta;
    if(want<0)want=0;
    if(want>limit)want=limit;
    int64_t distance=(int64_t)first-want;
    s->pending=distance>2147483647?2147483647:distance< -2147483647?-2147483647:(int)distance;
    uint32_t elapsed=now-s->stamp;
    if(!s->pending){if(elapsed>=32)s->active=0;return 0;}
    if(s->active && elapsed<32)return 0;
    int step=s->pending;
    if(!s->active || elapsed<96){
        int speed=(step>4 || step< -4)?2:1;
        step=step<0?-speed:speed;
    }
    s->stamp=now;s->active=1;s->pending-=step;s->first=first-step;
    return step;
}

// Linear sRGB, 0..65535. Keep freestanding apps independent of libm.
static inline uint32_t sacx_ui_luminance(uint32_t rgb)
{
    static const uint16_t linear[256]={
        0,20,40,60,80,99,119,139,159,179,199,219,241,264,288,313,
        340,367,396,427,458,491,526,562,599,637,677,718,761,805,851,898,
        947,997,1048,1101,1156,1212,1270,1330,1391,1453,1517,1583,1651,1720,1790,1863,
        1937,2013,2090,2170,2250,2333,2418,2504,2592,2681,2773,2866,2961,3058,3157,3258,
        3360,3464,3570,3678,3788,3900,4014,4129,4247,4366,4488,4611,4736,4864,4993,5124,
        5257,5392,5530,5669,5810,5953,6099,6246,6395,6547,6700,6856,7014,7174,7335,7500,
        7666,7834,8004,8177,8352,8528,8708,8889,9072,9258,9445,9635,9828,10022,10219,10417,
        10619,10822,11028,11235,11446,11658,11873,12090,12309,12530,12754,12980,13209,13440,13673,13909,
        14146,14387,14629,14874,15122,15371,15623,15878,16135,16394,16656,16920,17187,17456,17727,18001,
        18277,18556,18837,19121,19407,19696,19987,20281,20577,20876,21177,21481,21787,22096,22407,22721,
        23038,23357,23678,24002,24329,24658,24990,25325,25662,26001,26344,26688,27036,27386,27739,28094,
        28452,28813,29176,29542,29911,30282,30656,31033,31412,31794,32179,32567,32957,33350,33745,34143,
        34544,34948,35355,35764,36176,36591,37008,37429,37852,38278,38706,39138,39572,40009,40449,40891,
        41337,41785,42236,42690,43147,43606,44069,44534,45002,45473,45947,46423,46903,47385,47871,48359,
        48850,49344,49841,50341,50844,51349,51858,52369,52884,53401,53921,54445,54971,55500,56032,56567,
        57105,57646,58190,58737,59287,59840,60396,60955,61517,62082,62650,63221,63795,64372,64952,65535,
    };
    return (2126u*linear[(rgb>>16)&255]+7152u*linear[(rgb>>8)&255]+
            722u*linear[rgb&255]+5000u)/10000u;
}

// Keep the requested label at 4.5:1 or better, otherwise use whichever
// endpoint has greater contrast. Pass the final opaque background.
static inline uint32_t sacx_ui_ink(uint32_t background,uint32_t preferred)
{
    uint32_t bg=sacx_ui_luminance(background)+3277;
    uint32_t fg=sacx_ui_luminance(preferred)+3277;
    if(2*bg>=9*fg || 2*fg>=9*bg)return preferred;
    return bg>=15017u ? 0u : 0xffffffu;
}

static inline uint32_t sacx_ui_button_fill(const sacx_theme *t,int enabled,
    int selected,int hovered,int pressed,int dismiss)
{
    if(!enabled)return t->disabled;
    if(!hovered)return selected?t->selected:t->button;
    return dismiss?t->danger:pressed?t->pressed:t->hover;
}
