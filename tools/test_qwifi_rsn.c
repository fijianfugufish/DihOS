/* Deterministic WPA2 Enterprise authenticator fixture. PTKs and response MICs
 * were computed with Python hmac, and RFC 3394 ciphertexts with .NET AES. */
#include "crypto/kwifi_rsn.h"
#include "crypto/kwifi_crypto.h"
#include "pci/pci_kernel_nic_probe.h"
#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static const uint8_t ap[6]={2,0,0,0,0,1}, sta[6]={2,0,0,0,0,2};
static const uint8_t rsne[]={48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,1,0,0};
static const char *kck[]={"38fa3e06c7e6a367919d98d7e6c94cf1","59646b54c3731c28fd46c26fa331d753"};
static const char *tk[]={"56645e52af5aa1a997ecb9b308a31a71","475cdd1796fd76a5b512e4254884f04c"};
static const char *m3_data[]={
    "0903FF097A246F405FE755DF4985B9179C55BE7B8732C69D46653D96E6AC0579BEA456996F3114E8FABE72F8B27400A5C01AFC504D5C904F",
    "1B209863897DCC5C5478BE2A482EF8E2112732AA02CF27D1A3CF92E87579B928ACB9BDCF3A67A15FDFAEA358FCC98E94F3440F7D8578D43F"};
static const char *group_data="94E73A46AD86D143E08002E2E24D4A69775C7E43D9CBF56A8B55FCADB6BE2540";
static uint8_t req[256], sent[256];
static unsigned version, length, txs, installs, nonce_calls, sent_len;
static int hw_result, fail_tx;

static unsigned unhex(uint8_t *out,const char *hex)
{
    unsigned n=0;
    while (*hex) {
        char pair[3]={hex[0],hex[1],0}, *end;
        unsigned long v=strtoul(pair,&end,16);
        assert(end==pair+2);
        out[n++]=(uint8_t)v;
        hex+=2;
    }
    return n;
}
static void bytes_match(const uint8_t *data,const char *hex)
{
    uint8_t expected[64]; unsigned n=unhex(expected,hex);
    assert(!memcmp(data,expected,n));
}
int pci_kernel_wifi_get_bssid(uint8_t out[6]) { memcpy(out,ap,6);return 1; }
int pci_kernel_wifi_get_local_mac(uint8_t out[6]) { memcpy(out,sta,6);return 1; }
const uint8_t *pci_kernel_wifi_ap_rsn(void) { return rsne; }
int dihos_entropy_fill(void *out,size_t n)
{
    assert(n==32 && nonce_calls<2);
    for(unsigned i=0;i<n;++i) ((uint8_t *)out)[i]=(uint8_t)(0x60+0x10*nonce_calls+i);
    ++nonce_calls;return 0;
}
int pci_kernel_wifi_tx_l2_frame(const uint8_t *frame,uint32_t n)
{
    if (fail_tx) return 0;
    assert(n<=sizeof(sent));memcpy(sent,frame,n);sent_len=n;++txs;return 1;
}
int pci_kernel_wifi_install_key(uint32_t idx,uint32_t flags,uint32_t cipher,
                                const uint8_t *key,uint32_t n,uint64_t rsc)
{
    assert(n==16 && cipher==4 && installs<4);
    if (flags==PCI_KERNEL_WIFI_KEY_PAIRWISE) { assert(!idx && !rsc);bytes_match(key,tk[version]); }
    else {
        assert(idx==installs && rsc==0x60504030201ULL && flags==PCI_KERNEL_WIFI_KEY_GROUP);
        for(unsigned i=0;i<n;++i) assert(key[i]==idx*16+i);
    }
    ++installs;hw_result=0;return 1;
}
int pci_kernel_wifi_key_result(void) { return hw_result; }
static void sign_frame(void)
{
    uint8_t key[16],mic[20];unhex(key,kck[version]);memset(req+81,0,16);
    kwifi_hmac_sha1(key,16,req,length,mic);memcpy(req+81,mic,16);
}
static void frame(unsigned info,unsigned counter,const char *blob)
{
    memset(req,0,sizeof(req));req[0]=2;req[1]=3;req[4]=2;
    req[5]=info>>8;req[6]=(uint8_t)info;req[16]=(uint8_t)counter;
    if (info & 8u) {
        req[8]=16;
        for(unsigned i=0;i<32;++i) req[17+i]=(uint8_t)(0x20+16*version+i);
    }
    if(blob) { for(unsigned i=0;i<6;++i) req[65+i]=(uint8_t)(i+1);req[98]=(uint8_t)unhex(req+99,blob); }
    length=99+req[98];req[3]=(uint8_t)(length-4);
    if (blob) sign_frame();
}
static void ack(unsigned info,unsigned counter,const char *mic)
{
    assert(!memcmp(sent,ap,6) && !memcmp(sent+6,sta,6) && sent[12]==0x88 && sent[13]==0x8e);
    assert(sent[19]==(info>>8) && sent[20]==(info&255) && sent[30]==counter);
    assert(sent_len==(info==0x10a?135:113));
    if (info==0x10a) assert(!memcmp(sent+113,rsne,sizeof(rsne)));
    if (mic) bytes_match(sent+95,mic);
}
int main(void)
{
    uint8_t eth[18]={255,255,255,255,255,255, 2,0,0,0,0,2, 8,0, 0x45,0,0,0x14};
    uint8_t air[54];
    uint8_t msk[64];for(unsigned i=0;i<sizeof(msk);++i) msk[i]=(uint8_t)i;
    assert(kwifi_rsn_begin(msk));
    assert(!kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth)));
    frame(0x8a,1,NULL);assert(kwifi_rsn_receive(req,length));
    ack(0x10a,1,"de429c9044972296ccd1c3f3392e9d27");
    assert(kwifi_rsn_receive(req,length) && nonce_calls==1);
    frame(0x13ca,1,m3_data[0]);assert(!kwifi_rsn_receive(req,length));
    frame(0x13ca,2,m3_data[0]);req[81]^=1;assert(!kwifi_rsn_receive(req,length));
    req[81]^=1;req[99]^=1;sign_frame();assert(!kwifi_rsn_receive(req,length));
    assert(!kwifi_rsn_poll() && !installs && txs==2);
    frame(0x13ca,2,m3_data[0]);assert(kwifi_rsn_receive(req,length));
    ack(0x30a,2,"fdb55001351a2d3e3aafde1ec641dcaf");
    assert(!kwifi_rsn_poll() && installs==1);
    assert(kwifi_rsn_receive(req,length) && !kwifi_rsn_poll() && installs==1);
    hw_result=1;assert(!kwifi_rsn_poll() && installs==2);
    assert(!kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth)));
    hw_result=1;assert(kwifi_rsn_poll()==1);
    assert(!kwifi_rsn_seal_data(air,sizeof(air)-1,ap,eth,sizeof(eth)));
    assert(!kwifi_rsn_seal_data(air,sizeof(air),sta,eth,sizeof(eth)));
    eth[6]^=1;assert(!kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth)));eth[6]^=1;
    eth[12]=0x88;assert(!kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth)));eth[12]=8;
    assert(kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth))==sizeof(air));
    /* Independent .NET AesCcm vectors include LLC, encrypted payload and tag. */
    bytes_match(air,"88410000020000000001020000000002ffffffffffff10000300"
                    "010000200000000010de0f1bd4319fdae5259681e023c4c9a559142e");
    assert(kwifi_rsn_receive(req,length) && kwifi_rsn_poll()==1 && installs==2);
    assert(kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth))==sizeof(air) && air[26]==2);
    frame(0x1382,5,group_data);unsigned before=txs;
    assert(kwifi_rsn_receive(req,length) && txs==before);
    assert(!kwifi_rsn_poll() && installs==3);
    assert(kwifi_rsn_receive(req,length) && txs==before);
    fail_tx=1;hw_result=1;assert(kwifi_rsn_poll()==1 && txs==before);
    fail_tx=0;assert(kwifi_rsn_poll()==1 && txs==before+1);ack(0x302,5,NULL);
    assert(kwifi_rsn_receive(req,length) && kwifi_rsn_poll()==1 && installs==3);
    assert(kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth))==sizeof(air) && air[26]==3);
    frame(0x13ca,3,m3_data[0]);assert(!kwifi_rsn_receive(req,length));
    version=1;frame(0x8a,7,NULL);assert(kwifi_rsn_receive(req,length) && kwifi_rsn_poll()==1);
    ack(0x10a,7,"da480d14597e4b5dd2a03e05d97b4bbf");
    frame(0x13ca,8,m3_data[1]);assert(kwifi_rsn_receive(req,length));
    ack(0x30a,8,"bfa0bc41a9b8b4d1a8b398dcfb567623");
    assert(!kwifi_rsn_poll() && installs==4);hw_result=1;
    assert(kwifi_rsn_poll()==1 && installs==4); /* same GTK keeps its PN */
    memcpy(eth,ap,6);eth[13]=6;
    assert(kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth))==sizeof(air));
    bytes_match(air,"8841000002000000000102000000000202000000000140000300"
                    "0400002000000000647f08718dc952b7f0890ecdcd525658f22d29c9");
    for (unsigned pn=5;pn<=256;++pn) {
        assert(kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth))==sizeof(air));
        assert(air[26]==(uint8_t)pn && air[27]==pn/256 && air[22]==(uint8_t)(pn<<4));
    }
    uint8_t full_eth[1514]={0}, full_air[1550];
    memcpy(full_eth,eth,sizeof(eth));
    assert(kwifi_rsn_seal_data(full_air,sizeof(full_air),ap,full_eth,sizeof(full_eth))==sizeof(full_air));
    kwifi_rsn_end();assert(!kwifi_rsn_receive(req,length));
    assert(!kwifi_rsn_seal_data(air,sizeof(air),ap,eth,sizeof(eth)));
    puts("PASS: WPA2 handshake, rekey, replay checks and station CCMP frame vectors");
}
