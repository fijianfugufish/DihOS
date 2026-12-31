#pragma once
#include "apps/file_picker.h"

static inline bool picker_suffix(const char *name,const char *suffix)
{
    const char *ext=nullptr;
    for(const char *p=name;*p;++p){
        if(*p=='/' || *p=='\\')ext=nullptr;
        if(*p=='.')ext=p+1;
    }
    if(!ext)return false;
    while(*ext && *suffix){
        char c=*ext++;
        if(c>='A' && c<='Z')c+='a'-'A';
        if(c!=*suffix++)return false;
    }
    return !*ext && !*suffix;
}

static inline bool picker_accepts(picker_filter filter,const char *name,bool directory=false)
{
    if(!name || !*name)return false;
    if(directory || filter==PICK_ANY)return true;
    if(filter==PICK_PACKAGE)return picker_suffix(name,"sacx");
    if(filter==PICK_THEME)return picker_suffix(name,"dihostheme");
    return filter==PICK_WALLPAPER && (picker_suffix(name,"bmp") || picker_suffix(name,"png") ||
        picker_suffix(name,"jpg") || picker_suffix(name,"jpeg"));
}

// Split a desktop or Files drag into a friendly directory and a basename.
// A drop never submits the dialog or writes to the destination.
static inline const char *picker_split(const char *raw,char *folder,unsigned capacity)
{
    if(!raw || raw[0]!='0' || raw[1]!=':' || raw[2]!='/' || capacity<2)return nullptr;
    const char *start=raw+2,*name=start+1;
    for(const char *p=name;;++p){
        if(*p==':' || *p=='\\')return nullptr;
        if(!*p || *p=='/'){
            if(p==name || (name[0]=='.' && (p-name==1 || (p-name==2 && name[1]=='.'))))return nullptr;
            if(!*p)break;
            name=p+1;
        }
    }
    unsigned n=name==start+1?1:(unsigned)(name-start-1);
    if(n>=capacity)return nullptr;
    for(unsigned i=0;i<n;++i)folder[i]=start[i];
    folder[n]=0;
    return name;
}
