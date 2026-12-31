#pragma once
#include "apps/sacx_api.h"

// UI thread only. Copy paths at release, never call app code during input.
struct SacxDrops {
    struct Entry {char raw[SACX_DROP_PATH_CAP];unsigned kind;};
    Entry entries[4];
    char extensions[96];
    unsigned flags,head,count;
    static char lower(char c){return c>='A' && c<='Z'?c+32:c;}
    int configure(unsigned mask,const char *list){
        if(mask & ~(SACX_DROP_FILE|SACX_DROP_FOLDER))return -1;
        unsigned n=0;
        if(!mask || !list)list="";
        while(list[n]){
            char c=lower(list[n]);
            if(n+1>=sizeof extensions)return -1;
            if(c==','){
                if(!n || list[n-1]==',')return -1;
            }else if(!(c>='a' && c<='z') && !(c>='0' && c<='9'))return -1;
            ++n;
        }
        if(n && list[n-1]==',')return -1;
        for(unsigned i=0;i<=n;i++)extensions[i]=lower(list[i]);
        flags=mask;head=count=0;
        return 0;
    }
    bool matches(const char *ext)const{
        if(!extensions[0])return true;
        if(!ext || !*ext)return false;
        for(const char *p=extensions;*p;){
            const char *s=ext;
            while(*p && *p!=',' && *p==lower(*s)){++p;++s;}
            if(!*s && (!*p || *p==','))return true;
            while(*p && *p!=',')++p;
            if(*p)++p;
        }
        return false;
    }
    int offer(const char *raw,bool directory,bool release){
        unsigned kind=directory?SACX_DROP_FOLDER:SACX_DROP_FILE;
        if(!flags)return 0;
        if(!(flags&kind) || count>=4 || !raw || raw[0]!='0' || raw[1]!=':' || raw[2]!='/')return -1;
        const char *ext=nullptr;
        unsigned n=3;
        for(;n<SACX_DROP_PATH_CAP && raw[n];++n){
            if(raw[n]=='/')ext=nullptr;
            else if(raw[n]=='.')ext=raw+n+1;
        }
        if(n>=SACX_DROP_PATH_CAP || raw[n-1]=='/' || (!directory && !matches(ext)))return -1;
        if(release){
            Entry &e=entries[(head+count)%4];
            for(unsigned i=0;i<=n;i++)e.raw[i]=raw[i];
            e.kind=kind;++count;
        }
        return 1;
    }
    int poll(char *out,unsigned capacity){
        if(!flags || !out)return -1;
        if(!count)return 0;
        const Entry &e=entries[head];
        unsigned n=0;
        while(e.raw[n])++n;
        if(n>=capacity)return -2;
        for(unsigned i=0;i<=n;++i)out[i]=e.raw[i];
        head=(head+1)%4;--count;
        return e.kind;
    }
};
