#include "kernel/apps/sacx_drop.hpp"

static SacxDrops drops;
#define CHECK(x) do { if (!(x)) return __LINE__; } while (0)
extern "C" int desktop_test_entry()
{
    char out[SACX_DROP_PATH_CAP], path[]="0:/a.BmP";
    CHECK(!drops.offer(path,false,true));
    CHECK(!drops.configure(SACX_DROP_FILE,"BMP,jpg,dihc"));
    CHECK(drops.offer(path,false,false)==1 && !drops.poll(out,sizeof out));
    CHECK(drops.offer("0:/a.bmp.exe",false,true)<0);
    CHECK(drops.offer("0:/dir.jpg/file",false,true)<0);
    CHECK(drops.offer(path,true,true)<0);
    for(char c='a';c<='d';++c){
        path[3]=c;
        CHECK(drops.offer(path,false,true)==1);
    }
    CHECK(drops.configure(8,nullptr)<0);
    CHECK(drops.configure(1,"png,,jpg")<0);
    CHECK(drops.offer(path,false,true)<0);
    CHECK(drops.poll(out,sizeof path-1)==-2);
    CHECK(drops.poll(out,sizeof path)==SACX_DROP_FILE && out[3]=='a');
    CHECK(drops.offer("0:/e.DIHC",false,true)==1);
    for(char c='b';c<='e';++c)
        CHECK(drops.poll(out,sizeof out)==SACX_DROP_FILE && out[3]==c);
    CHECK(!drops.poll(out,sizeof out));
    CHECK(!drops.configure(SACX_DROP_FOLDER,"png"));
    CHECK(drops.offer("0:/folder",true,true)==1);
    CHECK(drops.poll(out,sizeof out)==SACX_DROP_FOLDER);
    CHECK(drops.offer("0:/folder",true,true)==1);
    CHECK(!drops.configure(SACX_DROP_FILE,nullptr) && !drops.poll(out,sizeof out));
    char big[SACX_DROP_PATH_CAP+1];
    big[0]='0';big[1]=':';big[2]='/';
    for(unsigned i=3;i<SACX_DROP_PATH_CAP;i++)big[i]='x';
    big[SACX_DROP_PATH_CAP]=0;
    CHECK(drops.offer(big,false,true)<0);
    big[SACX_DROP_PATH_CAP-1]=0;
    CHECK(drops.offer(big,false,true)==1);
    CHECK(!drops.configure(0,nullptr) && !drops.offer(path,false,true));
    CHECK(!drops.configure(SACX_DROP_FILE,nullptr) && !drops.poll(out,sizeof out));
    return 0;
}
