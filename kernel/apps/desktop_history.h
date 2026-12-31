#pragma once

// One Settings session. Each visit keeps its own search and list position.
struct SettingsVisit {
    unsigned page,app,pick,first,cursor;
    bool scoped;
    char query[48];
    int offset;
};

struct SettingsHistory {
    SettingsVisit visits[24];
    unsigned index,count;
    bool can_move(bool forward)const{return forward?index+1<count:index>0;}
    SettingsVisit *current(){return count?&visits[index]:nullptr;}
    SettingsVisit *move(bool forward){
        if(!can_move(forward))return nullptr;
        if(forward)++index;else --index;
        return current();
    }
    void push(unsigned page,unsigned app,unsigned pick,bool scoped){
        auto previous=current();
        if(previous && previous->page==page && previous->pick==pick &&
           previous->scoped==scoped && previous->app==app)return;
        if(count && index==23){
            for(unsigned i=1;i<24;i++)visits[i-1]=visits[i];
        }else if(count)++index;
        count=index+1;
        visits[index]={page,app,pick,0,0,scoped,{},0};
    }
};
