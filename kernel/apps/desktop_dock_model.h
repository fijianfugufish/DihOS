#pragma once
// Clamp to the same work area for the launcher, status and power panels.
struct PanelArea {
    int x0,y0,x1,y1;
    int x(int desired)const{return desired<x0?x0:desired>x1?x1:desired;}
    int y(int desired)const{return desired<y0?y0:desired>y1?y1:desired;}
};
static inline PanelArea panel_area(unsigned edge,int bar,int pad,int sw,int sh,int w,int h)
{
    int left=pad+(edge==2?bar:0),top=pad+(edge==1?bar:0);
    int right=sw-w-pad-(edge==3?bar:0),bottom=sh-h-pad-(edge==0?bar:0);
    return {left,top,right<left?left:right,bottom<top?top:bottom};
}
// Inputs are in stable window-slot order. Focus changes must never reorder the dock.
struct DockGroup
{
    uint32_t key, count;
    int first, target;
    bool focused, visible;
};

struct DockModel
{
    DockGroup items[80]; // 64 window slots and up to 16 idle pins
    uint32_t count;

    void pin(uint32_t key)
    {
        if (!key || count >= 16) return;
        for (uint32_t i = 0; i < count; ++i)
            if (items[i].key == key) return;
        items[count++] = {key, 0, -1, -1, false, false};
    }

    void add(uint32_t key, int index, bool focused, bool visible, bool separate)
    {
        uint32_t i = 0;
        while (i < count && (!key || items[i].key != key || (separate && items[i].count)))
            ++i;
        if (i == count)
        {
            if (count >= 80) return;
            items[count++] = {key, 0, -1, -1, false, false};
        }
        DockGroup &g = items[i];
        if (!g.count) g.first = g.target = index;
        if (g.focused && g.target == g.first) g.target = index;
        if (focused) { g.focused = true; g.target = g.first; }
        g.visible |= visible;
        ++g.count;
    }
};

struct DockGeometry
{
    uint32_t visible, width, start;
};

static DockGeometry dock_geometry(uint32_t space, uint32_t gap, uint32_t preferred,
                                  uint32_t minimum, uint32_t count, uint32_t alignment)
{
    if (!count || !minimum || space < minimum) return {};
    uint32_t fit = (space + gap) / (minimum + gap);
    if (count > fit) count = fit;
    uint32_t width = (space - gap * (count - 1)) / count;
    if (width > preferred) width = preferred;
    uint32_t spare = space - width * count - gap * (count - 1);
    return {count, width, alignment == 2 ? spare : alignment == 1 ? spare / 2 : 0};
}
