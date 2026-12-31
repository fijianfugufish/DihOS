#include "system/kclipboard.h"

#ifndef KCLIPBOARD_CAP
#define KCLIPBOARD_CAP 16384u
#endif

#define HISTORY_SIZE 12u
static char entries[HISTORY_SIZE][KCLIPBOARD_CAP];
static uint32_t sizes[HISTORY_SIZE],count,revision;
static uint8_t order[HISTORY_SIZE];
uint32_t kclipboard_count(void){return count;}
uint32_t kclipboard_revision(void){return revision;}
const char *kclipboard_entry(uint32_t i){return i<count?entries[order[i]]:0;}
static void wipe(uint32_t slot){
    volatile char *p=entries[slot];
    for(uint32_t i=0;i<sizes[slot];++i)p[i]=0;
    sizes[slot]=0;
}
void kclipboard_clear(void){
    for(uint32_t i=0;i<count;++i)wipe(order[i]);
    count=0;++revision;
}
void kclipboard_remove(uint32_t i){
    if(i>=count)return;
    wipe(order[i]);
    for(;i+1<count;++i)order[i]=order[i+1];
    --count;++revision;
}
int kclipboard_choose(uint32_t i){
    if(i>=count)return 0;
    uint8_t slot=order[i];
    for(;i;--i)order[i]=order[i-1];
    order[0]=slot;++revision;
    return 1;
}

uint32_t kclipboard_set_text(const char *text, uint32_t len)
{
    uint32_t copy_len = 0u;

    if (!text || !len)
    {
        kclipboard_clear();
        return 0u;
    }

    copy_len = len;
    if (copy_len >= KCLIPBOARD_CAP)
        copy_len = KCLIPBOARD_CAP - 1u;

    for(uint32_t i=0;i<count;++i){
        if(sizes[order[i]]!=copy_len)continue;
        uint32_t j=0;
        while(j<copy_len && entries[order[i]][j]==text[j])++j;
        if(j==copy_len){kclipboard_choose(i);return copy_len;}
    }
    if(count==HISTORY_SIZE)kclipboard_remove(count-1);
    unsigned slot=0;
    while(slot<HISTORY_SIZE && sizes[slot])++slot;
    if(slot==HISTORY_SIZE)return 0;
    for(uint32_t i=0;i<copy_len;++i)entries[slot][i]=text[i];
    entries[slot][copy_len]=0;sizes[slot]=copy_len;
    order[count++]=(uint8_t)slot;
    kclipboard_choose(count-1);
    return copy_len;
}

uint32_t kclipboard_copy_text(char *out, uint32_t cap)
{
    uint32_t copy_len = 0u;

    if (!out || cap == 0u)
        return 0u;

    copy_len = kclipboard_length();
    if (copy_len >= cap)
        copy_len = cap - 1u;

    for (uint32_t i = 0u; i < copy_len; ++i)
        out[i] = entries[order[0]][i];
    out[copy_len] = 0;
    return copy_len;
}

uint32_t kclipboard_length(void)
{
    return count?sizes[order[0]]:0;
}

