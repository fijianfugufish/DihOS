#pragma once
#include <stdint.h>

struct DeskIconSize {unsigned w,h;};
static inline DeskIconSize desk_icon_size(unsigned w,unsigned h,unsigned side){
    if(!w || !h || !side)return {1,1};
    unsigned longest=w>h?w:h;
    unsigned x=((uint64_t)w*side+longest/2)/longest,y=((uint64_t)h*side+longest/2)/longest;
    return {x?x:1,y?y:1};
}

// Assign cells without changing the item indices used by selection and drag.
template<class Item>
static void desk_sort(const Item *items,int *cells,int count,bool by_type){
    auto fold=[](unsigned char c){return c>='A' && c<='Z'?c+32:int(c);};
    auto before=[&](int a,int b){
        if(!a || !b)return a<b; // Recycle Bin first
        if(by_type && items[a].kind!=items[b].kind)return items[a].kind<items[b].kind;
        const char *x=items[a].name,*y=items[b].name;
        while(*x && fold(*x)==fold(*y)){++x;++y;}
        return fold(*x)==fold(*y)?a<b:fold(*x)<fold(*y);
    };
    for(int i=0;i<count;++i){
        int rank=0;
        for(int j=0;j<count;++j)if(before(j,i))++rank;
        cells[i]=rank;
    }
}

// Column and row coordinates survive dock movement and resolution changes.
struct DeskGrid {
    int left,top,width,height,cols,rows;
    bool across;
    int index(int col,int row) const {
        if(col<0 || row<0 || col>=cols || row>=rows)return -1;
        return across?row*cols+col:col*rows+row;
    }
    int col(int cell) const {return across?cell%cols:cell/rows;}
    int row(int cell) const {return across?cell/cols:cell%rows;}
    int x(int cell) const {return left+col(cell)*width;}
    int y(int cell) const {return top+row(cell)*height;}
    int navigate(const int *cells,int count,int current,int dx,int dy) const {
        int best=-1,dist=0,offset=0;
        for(int i=0;i<count;++i){
            if(current<0 || current>=count || (!dx && !dy)){
                if(best<0 || cells[i]<cells[best])best=i;
                continue;
            }
            int x=col(cells[i])-col(cells[current]),y=row(cells[i])-row(cells[current]);
            int forward=x*dx+y*dy,side=x*dy-y*dx;
            if(forward<=0)continue;
            if(side<0)side=-side;
            if(best<0 || side<offset || (side==offset && forward<dist)){
                best=i;dist=forward;offset=side;
            }
        }
        return best<0?current:best;
    }
    int at(int x,int y) const {
        if(x<left || y<top)return -1;
        return index((x-left)/width,(y-top)/height);
    }
    bool intersects(int cell,int x0,int y0,int x1,int y1) const {
        if(x0>x1){int a=x0;x0=x1;x1=a;}
        if(y0>y1){int a=y0;y0=y1;y1=a;}
        return x(cell)<x1 && x(cell)+width>x0 && y(cell)<y1 && y(cell)+height>y0;
    }
    // Reject the entire drop if any selected icon would overlap or clip.
    bool move(int *cells,int count,uint64_t selection,int start,int end) const {
        if(start<0 || end<0 || end>=cols*rows || count>64)return false;
        int dx=col(end)-col(start),dy=row(end)-row(start),next[64];
        for(int i=0;i<count;++i){
            next[i]=cells[i];
            if(selection&(1ull<<i)){
                next[i]=index(col(cells[i])+dx,row(cells[i])+dy);
                if(next[i]<0)return false;
            }
            for(int j=0;j<i;++j)if(next[i]==next[j])return false;
        }
        for(int i=0;i<count;++i)cells[i]=next[i];
        return true;
    }
};

struct DeskLayout {
    struct Place {uint32_t id;uint16_t col,row;};
    uint32_t version,sequence,spacing,across,apps[24];
    Place places[48];
    uint32_t checksum;
    uint32_t sum() const {
        uint32_t h=2166136261u;
        auto bytes=(const uint8_t *)this;
        for(unsigned i=0;i<sizeof(*this)-4;++i)h=(h^bytes[i])*16777619u;
        return h;
    }
    enum { Rows=1, HideIcons=2, HideLabels=4 };
    bool hidden() const {return across&HideIcons;}
    bool labels() const {return !(across&HideLabels);}
    bool valid() const {return ((version==1 && across<=1) || (version==2 && across<=7)) &&
                               spacing<=2 && checksum==sum();}
    int shortcut(uint32_t id) const {
        for(int i=0;i<24;++i)if(apps[i]==id)return i;
        return -1;
    }
    bool toggle(uint32_t id){
        if(!id)return false;
        int at=shortcut(id);
        if(at>=0)apps[at]=0;
        else if((at=shortcut(0))>=0)apps[at]=id;
        else return false;
        return true;
    }
    void arrange(const DeskGrid &g,const uint32_t *ids,int *cells,int count) const {
        for(int i=0;i<count;++i){
            cells[i]=-1;
            for(auto &p:places)if(p.id && p.id==ids[i]){
                int wanted=g.index(p.col,p.row);
                for(int j=0;j<i;++j)if(cells[j]==wanted)wanted=-1;
                cells[i]=wanted;
                break;
            }
        }
        int free=0;
        for(int i=0;i<count;++i)if(cells[i]<0){
            for(;;++free){
                int j=0;
                while(j<count && cells[j]!=free)++j;
                if(j==count)break;
            }
            cells[i]=free++;
        }
    }
};

static inline bool desk_reorder(uint32_t *pins,uint32_t from,uint32_t to)
{
    if(!from || !to || from==to)return false;
    int a=-1,b=-1;
    for(int i=0;i<16;++i){
        if(pins[i]==from)a=i;
        if(pins[i]==to)b=i;
    }
    if(a<0 || b<0)return false;
    int step=b>a?1:-1;
    for(int i=a;i!=b;i+=step)pins[i]=pins[i+step];
    pins[b]=from;
    return true;
}
