#pragma once

// Only accept explicit text formats. Dropping a script is an edit operation.
static inline bool notes_drop_path(const char *path){
    if(!path || path[0]!='0' || path[1]!=':' || path[2]!='/')return false;
    const char *ext=nullptr;
    for(auto p=path;*p;++p){
        if(*p=='/')ext=nullptr;
        if(*p=='.')ext=p+1;
    }
    if(!ext)return false;
    const char *formats[]={"txt","md","log","csv","tsv","json","ini","cfg","xml","html","css",
        "c","cpp","h","hpp","s","py","js","sac"};
    for(auto fmt:formats){
        auto p=ext;
        while(*p && *fmt){
            char c=*p++;
            if(c>='A' && c<='Z')c+='a'-'A';
            if(c!=*fmt)break;
            ++fmt;
        }
        if(!*fmt && !*p)return true;
    }
    return false;
}

static inline bool notes_drop_inside(int x,int y,int left,int top,int w,int h){
    return x>=left && y>=top && x-left<w && y-top<h;
}
