#include "kernel/system/kclipboard.c"

static char large[17000];
int desktop_test_entry(void){
    char out[3];
    if(kclipboard_count() || kclipboard_choose(0))return 1;
    for(char c='a';c<='m';++c)kclipboard_set_text(&c,1);
    if(kclipboard_count()!=12 || *kclipboard_entry(11)!='b' || kclipboard_entry(12))return 2;
    kclipboard_set_text("c",1);
    if(kclipboard_count()!=12 || *kclipboard_entry(0)!='c' || *kclipboard_entry(1)!='m')return 3;
    const char *deleted=kclipboard_entry(1);
    unsigned rev=kclipboard_revision();
    kclipboard_remove(1);
    if(*deleted || rev==kclipboard_revision() || *kclipboard_entry(1)!='l')return 4;
    if(!kclipboard_choose(10) || *kclipboard_entry(0)!='b')return 5;
    for(unsigned i=0;i<sizeof large;++i)large[i]='x';
    if(kclipboard_set_text(large,sizeof large)!=16383 || kclipboard_entry(0)[16383])return 6;
    if(kclipboard_copy_text(out,sizeof out)!=2 || out[1]!='x' || out[2])return 7;
    deleted=kclipboard_entry(0);
    kclipboard_clear();
    if(*deleted || kclipboard_length() || kclipboard_count() || kclipboard_copy_text(out,3) || *out)return 8;
    return 0;
}
