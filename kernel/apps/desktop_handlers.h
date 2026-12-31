#pragma once
#include <stdint.h>

namespace handlers {
inline char fold(char c){return c>='A' && c<='Z'?c+'a'-'A':c;}
inline bool same(const char *a,const char *b){
    while(*a && fold(*a)==fold(*b)){++a;++b;}
    return !*a && !*b;
}
inline bool token(char c){
    c=fold(c);
    return (c>='a' && c<='z') || (c>='0' && c<='9') || c=='+' || c=='-' || c=='_';
}
inline const char *extension(const char *path){
    const char *ext="",*leaf=path;
    for(auto p=path;*p;++p){
        if(*p=='/'){leaf=p+1;ext="";}
        else if(*p=='.' && p!=leaf)ext=p+1;
    }
    return ext;
}
inline bool allowed(const char *ext){
    if(!*ext || same(ext,"sac") || same(ext,"sacx"))return false;
    for(unsigned i=0;ext[i];++i)if(i>=15 || !token(ext[i]))return false;
    return true;
}
inline bool executable(const char *path){
    const char *leaf=path;
    for(auto p=path;*p;++p)if(*p=='/')leaf=p+1;
    if(same(leaf,".sac") || same(leaf,".sacx"))return true;
    const char *ext=extension(path);
    return same(ext,"sac") || same(ext,"sacx");
}
template<unsigned N> bool put(char (&out)[N],const char *s){
    unsigned i=0;
    while(s[i]){
        if(i+1>=N || (unsigned char)s[i]<32)return false;
        out[i]=s[i];++i;
    }
    out[i]=0;
    return true;
}

struct Metadata {
    char name[64],icon[64],types[128];
    bool parse(char *text){
        while(*text){
            char *line=text;
            while(*text && *text!='\n' && *text!='\r')++text;
            if(*text)*text++=0;
            if(!*line || *line=='#')continue;
            char *value=line;
            while(*value && *value!='=')++value;
            if(!*value)return false;
            *value++=0;
            if(same(line,"name")){
                if(!put(name,value) || !*name)return false;
            }else if(same(line,"icon")){
                if(!put(icon,value) || !same(extension(icon),"bmp"))return false;
                for(auto c=icon;*c;++c)if(*c=='/' || *c=='\\' || *c==':')return false;
            }else if(same(line,"types")){
                if(!put(types,value))return false;
                for(auto c=types;*c;++c)if(!token(*c) && *c!=',')return false;
            }
        }
        return true;
    }
    bool supports(const char *ext) const {
        if(!allowed(ext))return false;
        for(auto p=types;*p;){
            unsigned i=0;
            while(ext[i] && fold(ext[i])==fold(p[i]))++i;
            if(!ext[i] && (!p[i] || p[i]==','))return true;
            while(*p && *p!=',')++p;
            if(*p)++p;
        }
        return false;
    }
};

struct Table {
    struct Rule {char ext[16],app[256];};
    uint32_t version,sequence;
    Rule rules[24];
    uint32_t checksum;
    uint32_t digest() const {
        auto bytes=(const unsigned char*)this;
        uint32_t h=2166136261u;
        for(unsigned i=0;i<sizeof(*this)-4;++i)h=(h^bytes[i])*16777619u;
        return h;
    }
    bool valid(unsigned slot) const {
        if(version!=1 || !sequence || (sequence&1)!=slot || checksum!=digest())return false;
        for(auto &r:rules){
            if(r.ext[15] || r.app[255])return false;
            if(*r.ext && (!allowed(r.ext) || !*r.app))return false;
        }
        return true;
    }
    const char *get(const char *ext) const {
        if(allowed(ext))for(auto &r:rules)if(same(r.ext,ext))return r.app;
        return "";
    }
    bool set(const char *ext,const char *app){
        if(!allowed(ext) || sequence==0xffffffffu)return false;
        Rule *slot=nullptr;
        for(auto &r:rules){
            if(same(r.ext,ext)){slot=&r;break;}
            if(!*r.ext && !slot)slot=&r;
        }
        Rule next={};
        if(!slot || (*app && (!put(next.ext,ext) || !put(next.app,app))))return false;
        *slot=next;version=1;++sequence;checksum=digest();
        return true;
    }
};
}
