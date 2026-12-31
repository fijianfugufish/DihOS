#pragma once
#include <stdint.h>

struct AlertLog {
    enum Action { FocusTask, Retry, OpenFolder, OpenCapture };
    struct Item {
        uint32_t key,task;
        Action action;
        bool unread;
        char source[32],message[80],path[256];
    };
    Item items[20];
    unsigned count,revision;
    unsigned unread(uint32_t key=0) const {
        unsigned n=0;
        for(unsigned i=0;i<count;++i)
            if(items[i].unread && (!key || items[i].key==key))++n;
        return n;
    }
    void remove(unsigned i){
        if(i>=count)return;
        for(;i+1<count;++i)items[i]=items[i+1];
        items[--count]={};
        ++revision;
    }
    void readAll(){
        for(unsigned i=0;i<count;++i)items[i].unread=false;
        ++revision;
    }
    void toggle(unsigned index){
        if(index<count){items[index].unread=!items[index].unread;++revision;}
    }
    void clear(){
        while(count)items[--count]={};
        ++revision;
    }
    template<unsigned N>
    static void label(char (&dst)[N],const char *src){
        unsigned i=0;
        for(;i+1<N && src[i];++i)dst[i]=(unsigned char)src[i]<32?' ':src[i];
        dst[i]=0;
    }
    int post(uint32_t key,const char *source,const char *message,Action action,
             uint32_t task=0,const char *path=""){
        if(!key || !message || !*message || !source || !*source)return -1;
        Item next={key,task,action,true,{},{},{}};
        label(next.source,source);
        label(next.message,message);
        unsigned len=0;
        while(path[len]){
            if(len+1>=sizeof next.path)return -1;
            next.path[len]=path[len];++len;
        }
        // Keep a single package from evicting the entire centre.
        unsigned own=0;
        for(unsigned i=0;i<count;++i)
            if(items[i].key==key && ++own==5){remove(i);break;}
        if(count==20)remove(19);
        for(unsigned i=count;i;--i)items[i]=items[i-1];
        items[0]=next;++count;++revision;
        return 0;
    }
};

// Keep the filtered position separate from the underlying action index.
struct AlertView {
    unsigned rows[20],count;
    void rebuild(const AlertLog &log,unsigned tab){
        count=0;
        for(unsigned i=0;i<log.count;i++)
            if(!tab || (tab==1)==log.items[i].unread)rows[count++]=i;
    }
};
