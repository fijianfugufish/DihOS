/* Exercise the station state machine with a mock radio and TLS/RSN engines.
 * test_qwifi_peap.py and the RSN/inner fixtures cover the real cryptography. */
#define _CRT_SECURE_NO_WARNINGS
#include <assert.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>
#include "crypto/kwifi_peap_inner.h"
#include "crypto/kwifi_peap_tls.h"
#include "crypto/kwifi_rsn.h"

#define KWIFI_PEAP_FLAG_START 0x20
#define KWIFI_EAPOL_TYPE_EAP_PACKET 0
#define PCI_KERNEL_WIFI_RX_FROM_BSSID 0x100u
#define KWIFI_EAP_CODE_REQUEST 1
#define KWIFI_EAP_CODE_SUCCESS 3
#define KWIFI_EAP_CODE_FAILURE 4
#define KWIFI_EAP_TYPE_IDENTITY 1
#define KWIFI_EAP_TYPE_PEAP 25
#define KFILE_READ 1
#define KFILE_WRITE 2
#define KFILE_CREATE 4
#define KFILE_TRUNC 8
typedef FILE *KFile;
static struct {
    char ssid[33], username[96], password[128], status[96];
    unsigned requested,enterprise,terminal_failure,connected,control_port_authorized,supplicant_ready,
             eap_identity_sent,eapol_start_attempts;
} g_kwifi_connect;
static const uint8_t ap[6] = {2,0,0,0,0,2}, sta[6] = {2,0,0,0,0,1};
static uint8_t in[200], tx[1514];
static uint32_t in_len, in_kind;
static unsigned started, tx_count, tls_requests, rsn_started, rsn_input, authorized, ip_ready, associated;
static int begin_error;
static uint64_t clock_ms;
static uint64_t dihos_time_monotonic_ms(void) {return clock_ms;}
static int kwifi_str_eq(const char *a,const char *b) {return !strcmp(a,b);}
static void kwifi_set_status(const char *s) {snprintf(g_kwifi_connect.status,sizeof(g_kwifi_connect.status),"%s",s);}
static int kwifi_hex_nibble(char ch,uint8_t *out) {
    static const char digits[] = "0123456789ABCDEF";
    const char *p = strchr(digits,ch);
    if (!p || !ch) return 0;
    *out = (uint8_t)(p-digits);
    return 1;
}
static uint16_t kwifi_read_be16(const uint8_t *p) {return (uint16_t)(p[0]<<8|p[1]);}
static void kwifi_write_be16(uint8_t *p,uint16_t n) {p[0]=(uint8_t)(n>>8);p[1]=(uint8_t)n;}
static int pci_kernel_wifi_get_bssid(uint8_t *p) {memcpy(p,ap,6);return 1;}
static int pci_kernel_wifi_get_local_mac(uint8_t *p) {memcpy(p,sta,6);return 1;}
static int pci_kernel_wifi_set_peer_authorize(unsigned up) {authorized=up;return 1;}
static int pci_kernel_wifi_peer_assoc_done(void) {return associated;}
static int pci_kernel_wifi_tx_l2_frame(const uint8_t *p,uint32_t n) {
    assert(n>=60 && n<=sizeof(tx)); memcpy(tx,p,n);++tx_count;return 1;
}
static int pci_kernel_wifi_rx_frame_pop(uint8_t *p,uint32_t cap,uint32_t *len,uint32_t *kind) {
    if (!in_len) return 0;
    assert(in_len<=cap);memcpy(p,in,in_len);*len=in_len;*kind=in_kind;in_len=0;return 1;
}
static int kwifi_send_eapol_start(void) {++started;++g_kwifi_connect.eapol_start_attempts;return 1;}
static int kfile_open(KFile *f,const char *path,int mode) {
    assert(mode==KFILE_READ && !strncmp(path,"0:/",3));*f=fopen(path+3,"rb");return !*f;
}
static uint64_t kfile_size(KFile *f) {fseek(*f,0,SEEK_END);long len=ftell(*f);rewind(*f);return (uint64_t)len;}
static int kfile_read(KFile *f,uint8_t *p,uint32_t n,uint32_t *got) {*got=(uint32_t)fread(p,1,n,*f);return ferror(*f);}
static void kfile_close(KFile *f) {fclose(*f);}
const uint8_t *kwifi_peap_issuer_hint(size_t *n) {*n=0;return NULL;}
const uint8_t *kwifi_peap_rejected_server(size_t *n) {*n=0;return NULL;}
const char *kwifi_peap_verify_failure(uint32_t *flags) {*flags=0;return NULL;}
static int dihos_time_utc(uint64_t *t) {*t=0;return -1;}
#define kfile_write(f,p,n,got) (-1)
#define kfile_unlink(p) (-1)
int kwifi_peap_tls_begin_pinned(const uint8_t pins[][20],size_t n,const uint8_t *ca,size_t len) {
    assert(n==2 && pins[0][0]==0x4f && pins[0][19]==0xe6 && pins[1][0]==0x50 && pins[1][19]==0x3d);
    assert(!ca && !len);return begin_error;
}
void kwifi_peap_tls_end(void) {}
void kwifi_peap_allow_sha1_leaf(const uint8_t digest[32]) {(void)digest;}
int kwifi_peap_tls_msk(uint8_t out[64]) {memset(out,42,64);return 0;}
int kwifi_peap_tls_request(uint8_t id,const uint8_t *p,size_t n,uint8_t *out,size_t cap,size_t *len,kwifi_peap_inner_fn inner) {
    (void)id;assert(n>=1 && cap>=1);++tls_requests;
    if (!p[0] && n==2) return inner(p+1,1,out,cap,len);
    out[0]=0;*len=1;return 0;
}
int kwifi_inner_request(kwifi_inner_state *s,const char *u,const char *pw,const uint8_t *p,size_t n,
                        uint8_t *out,size_t cap,size_t *len) {
    assert(n==1 && cap>0 && *p==0xa5 && !strcmp(u,"fixture") && !strcmp(pw,"fixture"));
    s->challenged=s->proof_ok=s->result_ok=1;out[0]=0;*len=1;return 0;
}
void kwifi_rsn_end(void) {}
int kwifi_rsn_begin(const uint8_t key[64]) {assert(key[0]==42);++rsn_started;return 1;}
int kwifi_rsn_receive(const uint8_t *p,size_t n) {assert(n==6 && p[1]==3);++rsn_input;return 1;}
int kwifi_rsn_poll(void) {return ip_ready;}
#define terminal_print(s) (void)(s)
#define terminal_print_inline(s) (void)(s)
#define terminal_print_inline_hex64(s) (void)(s)
#define terminal_flush_log() (void)0
#define kwifi_set_eap_phase(n,s) (void)0
#define kwifi_set_peap_phase(n,s) (void)0
#define kwifi_try_assoc_kick() 0
#define kwifi_have_visible_network(ssid) 0
#define pci_kernel_wifi_poll_events(n) (void)(n)
#define pci_kernel_wifi_poll_auth_events() (void)0
#define pci_kernel_wifi_print_rx_progress() (void)0
#include "../kernel/wifi/kwifi_enterprise.inc"

static void enqueue(uint8_t code,uint8_t id,uint8_t type,const uint8_t *body,size_t n)
{
    size_t size=code<=2 ? 5+n : 4;
    memset(in,0,sizeof(in));memcpy(in,sta,6);memcpy(in+6,ap,6);
    kwifi_write_be16(in+12,0x888e);in[14]=2;kwifi_write_be16(in+16,(uint16_t)size);
    in[18]=code;in[19]=id;kwifi_write_be16(in+20,(uint16_t)size);
    in[22]=type;if(n)memcpy(in+23,body,n);in_len=(uint32_t)(18+size);in_kind=0x80000002u;
}
static void poll_auth(void) {clock_ms+=50;(void)kwifi_native_service(2,1);}
static void begin(void)
{
    kwifi_native_reset();memset(&g_kwifi_connect,0,sizeof(g_kwifi_connect));
    strcpy(g_kwifi_connect.ssid,"QENET");strcpy(g_kwifi_connect.username,"fixture");strcpy(g_kwifi_connect.password,"fixture");
    associated=g_kwifi_connect.requested=g_kwifi_connect.enterprise=g_kwifi_connect.supplicant_ready=1;
    started=tx_count=tls_requests=rsn_started=rsn_input=authorized=ip_ready=0;in_len=0;begin_error=0;
}
int main(void)
{
    static const uint8_t start[]={0x20}, proof[]={0,0xa5};
    uint8_t pins[8][20];
    uint8_t bad[]="ssid=QENET\nroot_sha1=5096D354649FEE04CFBCFE4A499C679E4C621C3X\n";
    assert(!kwifi_profile_pins(bad,sizeof(bad)-1,"QENET",pins));
    begin();poll_auth();assert(started==1 && !authorized);
    enqueue(1,10,1,NULL,0);in_kind=0x20000002;poll_auth();assert(!tx_count);
    enqueue(1,10,1,NULL,0);in[8]^=32;poll_auth();assert(!tx_count);
    enqueue(1,10,1,NULL,0);in[0]^=32;poll_auth();assert(!tx_count);
    enqueue(1,10,1,NULL,0);in[21]++;poll_auth();assert(!tx_count);
    for(unsigned i=0;i<2;++i){enqueue(1,10,1,NULL,0);poll_auth();}
    assert(tx_count==2 && !memcmp(tx,ap,6) && tx[19]==10 && tx[22]==1 && !memcmp(tx+23,"fixture",7));
    enqueue(1,11,25,start,1);poll_auth();assert(tls_requests==1);
    enqueue(3,11,0,NULL,0);poll_auth();assert(!rsn_started && !authorized);
    enqueue(1,12,25,proof,2);poll_auth();assert(!authorized);
    enqueue(3,11,0,NULL,0);poll_auth();assert(!rsn_started);
    enqueue(3,12,0,NULL,0);poll_auth();assert(rsn_started==1 && !authorized);
    enqueue(3,12,0,NULL,0);poll_auth();assert(rsn_started==1);
    enqueue(1,13,0,NULL,0);in[15]=3;in_len=20;kwifi_write_be16(in+16,2);poll_auth();
    assert(rsn_input==1 && !g_kwifi_connect.connected);
    ip_ready=1;poll_auth();assert(authorized && g_kwifi_connect.connected);
    associated=0;poll_auth();assert(!authorized && !g_kwifi_connect.connected);
    begin();begin_error=KWIFI_PEAP_ERR_ANCHOR_MISSING;enqueue(1,1,25,start,1);poll_auth();
    assert(g_kwifi_connect.terminal_failure && strstr(g_kwifi_connect.status,"enterprise-ca.pem") && !tls_requests);
    begin();strcpy(g_kwifi_connect.ssid,"other");enqueue(1,1,25,start,1);poll_auth();
    assert(g_kwifi_connect.terminal_failure && !tls_requests && !rsn_started);
    /* A wired authenticator behind this AP may have a different source MAC.
     * Accept only with verified RF provenance and address our reply to it. */
    begin();
    uint8_t bridge[6]={2,1,2,3,4,5};
    enqueue(1,10,1,NULL,0);memcpy(in+6,bridge,6);poll_auth();assert(!tx_count);
    enqueue(1,10,1,NULL,0);memcpy(in+6,bridge,6);in_kind|=PCI_KERNEL_WIFI_RX_FROM_BSSID;
    poll_auth();assert(tx_count==1 && !memcmp(tx,bridge,6));
    enqueue(1,11,25,start,1);poll_auth();assert(!tls_requests);
    enqueue(1,11,25,start,1);memcpy(in+6,bridge,6);in_kind|=PCI_KERNEL_WIFI_RX_FROM_BSSID;
    poll_auth();assert(tls_requests==1 && !memcmp(tx,bridge,6));
    native.phase=NATIVE_RSN;
    enqueue(1,12,0,NULL,0);in[15]=3;in_len=20;kwifi_write_be16(in+16,2);
    memcpy(in+6,bridge,6);in_kind|=PCI_KERNEL_WIFI_RX_FROM_BSSID;poll_auth();assert(!rsn_input);
    puts("PASS native enterprise profile, packet origin, retransmits, protected EAP Success, key gate and link loss");
    return 0;
}
