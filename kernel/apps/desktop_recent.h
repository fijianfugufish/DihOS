#pragma once
struct RecentItem {
    char path[256];
    bool folder,note;
    const char *name() const {
        const char *leaf=path;
        for(auto p=path;*p;++p)if(*p=='/')leaf=p+1;
        return leaf;
    }
};
struct RecentItems {
    RecentItem entries[12];
    unsigned count;
    void add(const char *path,bool folder,bool note){
        if(!path || path[0]!='0' || path[1]!=':' || path[2]!='/' || !path[3])return;
        unsigned n=0;
        while(path[n])if(++n>=256)return;
        if(path[n-1]=='/')return;
        unsigned at=0;
        for(;at<count;++at){
            unsigned i=0;
            while(i<n && settings_fold(entries[at].path[i])==settings_fold(path[i]))++i;
            if(i==n && !entries[at].path[n])break;
        }
        RecentItem next={};
        for(unsigned i=0;i<n;++i)next.path[i]=path[i];
        next.folder=folder;next.note=note;
        if(at==count && count<12)++count;
        if(at==12)--at;
        while(at){entries[at]=entries[at-1];--at;}
        entries[0]=next;
    }
};
