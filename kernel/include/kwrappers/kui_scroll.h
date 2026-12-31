#pragma once
#include <stdint.h>

/* Fixed-row viewport. The owner supplies local pointer coordinates, renders
 * only the visible rows and retains this state between updates. */
typedef struct kui_scroll {
    uint32_t first, count, capacity;
    int32_t grab;
    uint8_t dragging, down;
    int32_t start_y;
    uint32_t start_first;
} kui_scroll;

static inline uint32_t kui_scroll_limit(const kui_scroll *s)
{
    return s->count > s->capacity ? s->count-s->capacity : 0;
}

static inline void kui_scroll_set(kui_scroll *s, int64_t first)
{
    uint32_t limit=kui_scroll_limit(s);
    s->first=first<0 ? 0 : first>limit ? limit : (uint32_t)first;
}

static inline void kui_scroll_configure(kui_scroll *s,uint32_t count,uint32_t capacity)
{
    s->count=count;
    s->capacity=capacity ? capacity : 1;
    kui_scroll_set(s,s->first);
    if (!kui_scroll_limit(s)) s->dragging=0;
}

static inline void kui_scroll_reveal(kui_scroll *s,uint32_t row)
{
    if (row<s->first) kui_scroll_set(s,row);
    else if (row-s->first>=s->capacity) kui_scroll_set(s,(int64_t)row-s->capacity+1);
}

static inline int32_t kui_scroll_thumb(const kui_scroll *s,int32_t height,int32_t *top)
{
    *top=0;
    if (height<=0) return 0;
    uint32_t max=kui_scroll_limit(s);
    if (!max) return height;
    int32_t size=(int32_t)((int64_t)height*s->capacity/s->count);
    if (size<16) size=height<16 ? height : 16;
    *top=(int32_t)((int64_t)(height-size)*s->first/max);
    return size;
}

static inline int kui_scroll_pointer(kui_scroll *s,int32_t height,int32_t y,
                                     int inside,int on_track,int down,int32_t wheel)
{
    uint32_t old=s->first;
    int32_t top, size=kui_scroll_thumb(s,height,&top);
    if (inside && wheel && !s->dragging) kui_scroll_set(s,(int64_t)s->first-wheel);
    if (inside && on_track && down && !s->down && height>size) {
        if (y>=top && y<top+size) {
            s->grab=y-top;s->dragging=1;s->start_y=y;s->start_first=s->first;
        }
        else kui_scroll_set(s,(int64_t)s->first+(y<top ? -(int64_t)s->capacity : s->capacity));
    }
    if (!down) s->dragging=0;
    if (s->dragging && height>size) {
        // Many rows may share one pixel. A stationary grab must not change rows.
        int64_t travel=height-size,dy=(int64_t)y-s->start_y;
        if (!dy) kui_scroll_set(s,s->start_first);
        else if (y<=s->grab) kui_scroll_set(s,0);
        else if (y>=travel+s->grab) kui_scroll_set(s,kui_scroll_limit(s));
        else kui_scroll_set(s,(int64_t)s->start_first+
            (dy*kui_scroll_limit(s)+(dy<0?-travel:travel)/2)/travel);
    }
    s->down=!!down;
    return old!=s->first;
}
