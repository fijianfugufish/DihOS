#include "apps/sacx_resources.hpp"
static uint8_t package[]={
#embed "../build/sacx/resource_demo.sacx"
};
static sacx_resources::Index index;
static uint32_t pixels[256];
static bool load(){
    return index.load(sizeof package,[](unsigned pos,void *out,unsigned n){
        if(pos>sizeof package || n>sizeof package-pos)return false;
        for(unsigned i=0;i<n;++i)((uint8_t*)out)[i]=package[pos+i];
        return true;
    });
}
#define CHECK(x) if(!(x))return __LINE__
extern "C" int desktop_test_entry(){
    using namespace sacx_resources;
    CHECK(load() && index.head.count==3);
    auto data=package+index.start;
    for(unsigned i=0;i<index.head.count;++i){
        const Entry &e=index.entries[i];
        CHECK(checksum(data+e.offset,e.length)==e.crc);
    }
    char text[64]={};
    CHECK(index.read(data,"DEFAULTS.ini",8,text,6)==6 && equal(text,"Loaded"));
    CHECK(index.read(data,"defaults.ini",1000,text,6)==-1);
    CHECK(!index.find("absent") && index.find("app.ini"));
    auto icon=index.find("icon.bmp");
    auto allocate=[](unsigned w,unsigned h){return w==16 && h==16?pixels:nullptr;};
    CHECK(icon && decode_icon(data+icon->offset,icon->length,allocate));
    CHECK(!(pixels[0]>>24) && pixels[4]==0xff182740 && pixels[8*16+7]==0xfff5fffc);
    CHECK(!decode_icon(data+icon->offset,icon->length-1,allocate));
    CHECK(!valid_name("../notes") && !valid_name("text//a") && valid_name("text/a.ini"));
    package[index.start-1]^=1;
    CHECK(!load() && !index.find("app.ini"));
    package[24]=0;package[25]=0;package[26]=0;package[27]=0;
    CHECK(!load());
    return 0;
}
