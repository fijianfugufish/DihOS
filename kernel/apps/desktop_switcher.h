#pragma once
#include "kwrappers/kwindow.h"

// Keep the focus order fixed until Alt is released. A quick series of
// separate Alt+Tab taps continues the same traversal while focus agrees.
typedef struct desktop_switcher {
    kwindow_handle items[64];
    unsigned count, selected;
    uint64_t resume_until;
    int active;
} desktop_switcher;

static inline int switch_same(kwindow_handle a,kwindow_handle b)
{
    return a.idx==b.idx && a.generation==b.generation;
}

static inline kwindow_handle switch_dialog(kwindow_handle h)
{
    for(unsigned i=0;i<64 && kwindow_has_active_modal(h);++i)
        h=kwindow_modal_child(h);
    return h;
}

static inline int switch_valid(kwindow_handle h)
{
    return (kwindow_visible(h) || kwindow_minimized(h)) && kwindow_modal_parent(h).idx<0;
}

static inline void switch_prune(desktop_switcher *s)
{
    unsigned kept=0,pos=s->selected;
    for(unsigned i=0;i<s->count;++i){
        if(switch_valid(s->items[i]))s->items[kept++]=s->items[i];
        else if(i<s->selected)--pos;
    }
    s->count=kept;
    s->selected=pos<kept?pos:0;
}

static inline void switch_step(desktop_switcher *s,int reverse,uint64_t now)
{
    switch_prune(s);
    if(!s->active){
        kwindow_handle list[64];
        unsigned n=kwindow_list_open(list,64,1),count=0;
        for(unsigned i=0;i<n;++i){
            kwindow_handle owner=list[i];
            for(unsigned d=0;d<64;++d){
                kwindow_handle parent=kwindow_modal_parent(owner);
                if(parent.idx<0)break;
                owner=parent;
            }
            unsigned j=0;
            while(j<count && !switch_same(list[j],owner))++j;
            if(j==count && switch_valid(owner))list[count++]=owner;
        }
        kwindow_handle front=kwindow_front_window();
        if(!count){s->count=0;return;}
        if(!s->resume_until || now>s->resume_until || s->count!=count ||
           !switch_same(switch_dialog(s->items[s->selected]),front)){
            s->count=count;
            s->selected=reverse?0:count-1;
            for(unsigned i=0;i<count;++i){
                s->items[i]=list[i];
                if(switch_same(switch_dialog(list[i]),front))s->selected=i;
            }
        }
        s->active=1;
    }
    if(s->count)s->selected=(s->selected+(reverse?s->count-1:1))%s->count;
}

static inline void switch_finish(desktop_switcher *s,int commit,uint64_t now)
{
    s->active=0;
    s->resume_until=0;
    if(!commit || !s->count || !switch_valid(s->items[s->selected]))return;
    kwindow_handle owner=s->items[s->selected],target=switch_dialog(owner);
    if(!switch_same(owner,target))kwindow_raise(owner);
    if(kwindow_raise(target))s->resume_until=now+800;
}
