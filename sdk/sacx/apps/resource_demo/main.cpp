#include "sacx_api.h"

extern "C" int sacx_main(const sacx_api *api)
{
    if(!SACX_API_HAS(api,resource_size) || !SACX_API_HAS(api,resource_read) ||
       !SACX_API_HAS(api,notify))return api->app_exit(-1,"Resource API unavailable");
    char text[80];
    unsigned n=api->resource_size("defaults.ini");
    if(n<=8 || n>=sizeof text || api->resource_read("defaults.ini",0,text,n)!=(int)n)
        return api->app_exit(-1,"Missing defaults.ini");
    text[n]=0;
    while(n && (text[n-1]=='\n' || text[n-1]=='\r'))text[--n]=0;
    const char key[]="message=";
    for(unsigned i=0;i<8;++i)if(text[i]!=key[i])return api->app_exit(-1,"Invalid defaults.ini");
    api->notify(text+8);
    return api->app_exit(0,"");
}
