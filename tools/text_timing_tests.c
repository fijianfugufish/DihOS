#include <assert.h>
#include <stdio.h>
#include "kwrappers/ktext_timing.h"

static void poll_rate(unsigned step)
{
    uint8_t active=0; uint64_t next=0, last=0; unsigned repeats=0;
    assert(ktext_repeat_trigger(4,1,1,0,&active,&next));
    for (uint64_t now=step;now<=1500;now+=step) {
        /* Other usages are polled too, as in both production editors. */
        assert(!ktext_repeat_trigger(5,0,1,now,&active,&next));
        if (ktext_repeat_trigger(4,0,1,now,&active,&next)) {
            assert(now>=500);
            if(repeats)assert(now-last>=40 && now-last<40+step);
            else assert(now<500+step);
            last=now; ++repeats;
            assert(!ktext_repeat_trigger(4,0,1,now,&active,&next));
        }
        assert(ktext_caret_phase(now,0)==(now/500)%2);
    }
    assert(repeats>0);
    assert(!ktext_repeat_trigger(4,0,0,1501,&active,&next));
    assert(!active && !next);
}
int main(void)
{
    poll_rate(1);poll_rate(4);poll_rate(8);poll_rate(16);poll_rate(33);poll_rate(100);
    uint8_t active=0;uint64_t next=0;
    assert(ktext_repeat_trigger(4,1,1,123,&active,&next));
    assert(!ktext_repeat_trigger(4,0,1,622,&active,&next));
    assert(ktext_repeat_trigger(4,0,1,623,&active,&next));
    assert(ktext_repeat_trigger(4,0,1,5000,&active,&next));
    for(unsigned i=0;i<10000;++i)assert(!ktext_repeat_trigger(4,0,1,5000,&active,&next));
    assert(ktext_repeat_trigger(5,1,1,5001,&active,&next));
    assert(!ktext_repeat_trigger(5,0,1,5500,&active,&next));
    assert(ktext_repeat_trigger(5,0,1,5501,&active,&next));
    assert(ktext_caret_phase(999999,999999)==0);
    assert(ktext_caret_phase(1000498,999999)==0);
    assert(ktext_caret_phase(1000499,999999)==1);
    assert(ktext_caret_phase(1000999,999999)==0);
    puts("PASS: text timing at 10-1000 polls/s, exact delay, repeat cadence, release, key changes, stall recovery and caret reset");
}
