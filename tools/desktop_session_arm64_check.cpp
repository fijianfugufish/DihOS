#include "kernel/apps/desktop_session.h"
extern "C" int desktop_test_entry(){
    DesktopProfiles p={1,2,{"Default","Second"},0};
    p.checksum=p.sum();
    if(!p.valid(1) || p.valid(0))return 1;
    p.names[1][0]='A';if(p.valid(1))return 2;
    if(!DesktopProfiles::same("Default","DEFAULT") || DesktopProfiles::same("a","ab"))return 3;
    p.names[1][1]='/';p.checksum=p.sum();if(p.valid(1))return 4;
    p.count=5;p.checksum=p.sum();if(p.valid(1))return 5;
    LoginAttempts attempts={};
    for(int i=0;i<3;++i)attempts.fail(1000);
    if(attempts.retry!=16000)return 6;
    DesktopProfiles old={3,3,{"Default","A","B"},0};
    Accounts a={};a.migrate(old);a.passwords[2].rounds=PROFILE_ROUNDS;
    a.seal();
    if(!a.valid() || a.remove(0,1) || a.remove(2,2) || a.remove(3,0))return 7;
    if(!a.remove(1,0) || a.id[1]!=2 || a.passwords[1].rounds!=PROFILE_ROUNDS ||
       a.list.names[1][0]!='B' || a.next_id!=4 || a.valid())return 8;
    a.seal();if(!a.valid())return 9;
    a.id[1]=0;a.seal();if(a.valid())return 10;
    return 0;
}
