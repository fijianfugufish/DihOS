#pragma once
#include <stdint.h>

// Match installed catalog entries only. Never launch a path from this file.
struct StartupList {
    enum { Limit=6 };
    struct Entry {
        char id[256];
        bool matches(const char *s) const {
            for(unsigned i=0;i<sizeof id;++i){
                if(id[i]!=s[i])return false;
                if(!id[i])return true;
            }
            return false;
        }
    };
    uint32_t version,sequence,count;
    Entry entries[Limit];
    uint32_t checksum;
    uint32_t sum() const {
        const auto *bytes=(const uint8_t *)this;
        uint32_t h=2166136261u;
        for(unsigned i=0;i<sizeof(*this)-4;++i)h=(h^bytes[i])*16777619u;
        return h;
    }
    int find(const char *s) const {
        for(unsigned i=0;i<count;++i)if(entries[i].matches(s))return i;
        return -1;
    }
    bool valid(unsigned slot) const {
        if(version!=1 || !sequence || (sequence&1)!=slot || count>Limit || checksum!=sum())return false;
        for(unsigned i=0;i<count;++i){
            auto id=entries[i].id;
            if(!id[0] || id[255] || find(id)!=(int)i)return false;
        }
        return true;
    }
    bool toggle(const char *id){
        int at=find(id);
        if(at>=0){
            for(unsigned i=at+1;i<count;++i)entries[i-1]=entries[i];
            entries[--count]={};
        }else{
            if(count>=Limit || !id[0])return false;
            unsigned n=0;
            while(n<256 && id[n])++n;
            if(n==256)return false;
            for(unsigned i=0;i<=n;++i)entries[count].id[i]=id[i];
            ++count;
        }
        return true;
    }
};
