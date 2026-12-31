#pragma once
#include <stdint.h>
#include "system/profile_password.h"

struct DesktopProfiles {
    uint32_t sequence,count;
    char names[4][17];
    uint32_t checksum;
    uint32_t sum() const {
        uint32_t h=2166136261u;
        const auto *p=(const uint8_t *)this;
        for(unsigned i=0;i<sizeof(*this)-4;++i)h=(h^p[i])*16777619u;
        return h;
    }
    static bool allowed(char c){
        return (c>='a' && c<='z') || (c>='A' && c<='Z') || (c>='0' && c<='9') || c==' ';
    }
    static bool same(const char *a,const char *b){
        auto fold=[](char c){return c>='A' && c<='Z'?c+32:int(c);};
        while(*a && fold(*a)==fold(*b)){++a;++b;}
        return !*a && !*b;
    }
    bool valid(unsigned slot) const {
        if(!sequence || (sequence&1)!=slot || !count || count>4 || checksum!=sum())return false;
        for(unsigned i=0;i<count;++i){
            auto s=names[i];
            if(!s[0] || s[0]==' ' || s[16])return false;
            for(int k=0;s[k];++k)if(!allowed(s[k]) || (s[k]==' ' && !s[k+1]))return false;
            for(unsigned j=0;j<i;++j)if(same(names[j],s))return false;
        }
        return true;
    }
};

struct Accounts {
    DesktopProfiles list;
    uint32_t magic,next_id,id[4];
    profile_password passwords[4];
    uint32_t checksum;
    uint32_t sum() const {
        const auto *p=(const uint8_t *)this;
        uint32_t h=2166136261u;
        for(unsigned i=0;i<sizeof(*this)-4;++i)h=(h^p[i])*16777619u;
        return h;
    }
    void seal(){
        magic=0x32434341;
        ++list.sequence;
        list.checksum=list.sum();
        checksum=sum();
    }
    bool valid() const {
        if(magic!=0x32434341 || !list.valid(list.sequence&1) || checksum!=sum() ||
           id[0] || next_id<4 || next_id>1000000)return false;
        for(unsigned i=0;i<list.count;++i){
            if(id[i]>=next_id || (passwords[i].rounds && passwords[i].rounds!=PROFILE_ROUNDS))return false;
            for(unsigned j=0;j<i;++j)if(id[i]==id[j])return false;
        }
        return true;
    }
    void migrate(const DesktopProfiles &old){
        list=old;next_id=4;
        for(unsigned i=0;i<list.count;++i)id[i]=i;
    }
    bool remove(unsigned at,unsigned active){
        if(!at || at==active || at>=list.count)return false;
        for(unsigned i=at+1;i<list.count;++i){
            id[i-1]=id[i];passwords[i-1]=passwords[i];
            for(unsigned j=0;j<17;++j)list.names[i-1][j]=list.names[i][j];
        }
        unsigned last=--list.count;
        id[last]=0;passwords[last]={};
        for(char &c:list.names[last])c=0;
        return true;
    }
};

struct LoginAttempts {
    unsigned failures;
    uint64_t retry;
    void fail(uint64_t now){
        if(++failures>=3){retry=now+15000;failures=0;}
    }
};
