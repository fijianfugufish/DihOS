/* Run the production link selector, Wi-Fi receive FIFO and DHCP state machine
 * against the same DHCP peer used by the Hyper-V regression. */
#define QWIFI_LINK_TEST
#define KERNEL_ARCH_AA64 1
#include "hyperv_dhcp_tests.c"
#include "../kernel/net/knet_link.c"
#include "../kernel/net/knet_wifi.c"

static uint32_t wifi_epoch = 1u;
static int wired;
static uint32_t auth_polls;
void kwifi_poll_native_auth(void) { ++auth_polls; }
void usbh_background_network_set(uint32_t busy) { (void)busy; }
uint32_t kwifi_current_connected(void) { return online; }
uint32_t pci_kernel_wifi_data_epoch(void) { return wifi_epoch; }
static unsigned data_retries;
static uint8_t previous_record[64]={'D','H','4',1,2,1,2,3,4,5,10,0,0,2,'t','e','s','t'};
static uint32_t previous_size, confirm_count, confirm_response=5;
static const char *test_ssid="test";
const char *kwifi_current_ssid(void) { return test_ssid; }
int kfile_open(KFile *f,const char *path,uint32_t flags) {
    (void)f; assert(!strcmp(path,"0:/OS/System/WiFi/dhcp-previous.bin") && flags==KFILE_READ);
    return previous_size ? 0 : -1;
}
uint64_t kfile_size(KFile *f) { (void)f; return previous_size; }
int kfile_read(KFile *f,void *out,uint32_t n,uint32_t *got) {
    (void)f; assert(n==previous_size); memcpy(out,previous_record,n); *got=n; return 0;
}
void kfile_close(KFile *f) { (void)f; }
void pci_kernel_wifi_retry_data_tx(uint32_t epoch) { assert(epoch && epoch == wifi_epoch); ++data_retries; }
void pci_kernel_wifi_print_rx_progress(void) {}
int pci_kernel_wifi_get_local_mac(uint8_t mac[6]) { memcpy(mac,fixture_mac,6); return 1; }
static int broadcast_only;
static unsigned unicast_requests, broadcast_requests;
int pci_kernel_wifi_data_send(const void *data, uint32_t len)
{
    const uint8_t *frame=data;
    if (len>=14 && get_be16(frame+12)==0x0806) return 0;
    assert(len>=54 && get_be16(frame+36)==67);
    if (get_be16(frame+52)==0) {
        ++unicast_requests;
        if (broadcast_only) return 0;
    } else {
        assert(get_be16(frame+52)==0x8000);
        ++broadcast_requests;
    }
    unsigned type=0,has_server=0,requested=0;
    for (uint32_t i=282;i<len;) {
        uint8_t opt=frame[i++];
        if (opt==255) break;
        if (!opt) continue;
        assert(i<len);
        uint8_t n=frame[i++]; assert(n<=len-i);
        if (opt==53 && n==1) type=frame[i];
        if (opt==54) has_server=1;
        if (opt==50 && n==4) requested=get_be32(frame+i);
        i+=n;
    }
    if (type!=3 || has_server) return fixture_dhcp_send(data,len);
    ++confirm_count;
    assert(requested==0x0a000002 && get_be32(frame+26)==0 && get_be32(frame+54)==0 &&
           get_be16(frame+52)==0x8000 && get_be16(frame+50)==0);
    if (!confirm_response) return 0;
    uint32_t slot=(reply_head+reply_count)%4;
    int rc=fixture_dhcp_send(data,len);
    if (confirm_response==6) {
        reply_frames[slot][284]=6;
        put_be32(reply_frames[slot]+58,0);
    }
    if (confirm_response==7) put_be32(reply_frames[slot]+58,0x0a000003);
    if (confirm_response==8) reply_frames[slot][70]^=2;
    return rc;
}
void pci_kernel_wifi_data_poll(void)
{
    uint8_t frame[1536];
    uint32_t n;
    if (fixture_dhcp_receive(frame,sizeof(frame),&n)==0) assert(knet_wifi_ingress(frame,n));
}
uint32_t usb_ethernet_online(void) { return wired; }
void usb_ethernet_get_status(usb_ethernet_status *s) { memset(s,0,sizeof(*s));s->online=wired; }
int usb_ethernet_get_mac(uint8_t mac[6]) { memset(mac,3,6);return wired ? 0 : -1; }
int usb_ethernet_send_frame(const void *p,uint32_t n) { (void)p;(void)n; assert(0);return -1; }
int usb_ethernet_recv_frame(void *p,uint32_t c,uint32_t *n) { (void)p;(void)c;*n=0;return -1; }
int usb_ethernet_prepare_receive(void) { return 0; }
uint32_t usb_ethernet_pending_frames(void) { return 0; }
void usb_ethernet_discard_pending_frames(void) {}
int hyperv_net_init(void) { return 0; }
int hyperv_net_online(void) { return 0; }
void hyperv_net_poll(void) {}
int hyperv_net_mac(uint8_t *p) { (void)p;return -1; }
int hyperv_net_send(const void *p,uint32_t n) { (void)p;(void)n;return -1; }
int hyperv_net_receive(void *p,uint32_t c,uint32_t *n) { (void)p;(void)c;*n=0;return -1; }
uint32_t hyperv_net_pending(void) { return 0; }
void hyperv_net_discard(void) {}
const char *hyperv_net_detail(void) { return ""; }
void hyperv_net_diag_print(void) {}

int main(void)
{
    uint8_t frame[64]={0}, out[64];
    uint32_t n=0;
    frame[12]=0x88; frame[13]=0x8e;
    assert(!knet_wifi_ingress(frame,sizeof(frame)));
    online=0;
    frame[12]=8; frame[13]=6;
    assert(knet_wifi_ingress(frame,sizeof(frame))==-1 && !knet_wifi_pending());
    knet_usb_background_poll();
    assert(auth_polls==1 && !sent && !g_knet.configured);
    online=1;
    knet_usb_background_poll();
    assert(sent==2 && g_knet.configured && knet_link_is_wifi());
    assert(g_knet.ip==0x0a000002 && g_knet.dns==0x0a000001 && g_knet.router==0x0a000001);
    frame[63]=23;
    assert(knet_wifi_ingress(frame,sizeof(frame))==1 && knet_link_pending_frames()==1);
    assert(!knet_link_recv_frame(out,sizeof(out),&n) && n==sizeof(frame) && out[63]==23);
    assert(knet_wifi_ingress(frame,sizeof(frame)));
    ++wifi_epoch;
    assert(knet_link_send_frame(frame,sizeof(frame))<0 && knet_link_recv_frame(out,sizeof(out),&n)<0);
    assert(!knet_refresh_link() && !g_knet.configured && !g_knet.ip && !knet_link_pending_frames());
    now=500;
    knet_usb_background_poll();
    assert(sent==4 && g_knet.configured);
    wired=1;
    now=750;
    knet_usb_background_poll();
    assert(!knet_link_is_wifi() && !g_knet.configured && !g_knet.dns && !g_knet.ip);
    assert(g_knet.mac[0]==3 && sent==4);
    assert(unicast_requests==4 && !broadcast_requests && !data_retries);
    wired=0; broadcast_only=1;
    for (unsigned step=0;step<10 && !g_knet.configured;++step) {
        now+=1200;
        knet_usb_background_poll();
    }
    assert(g_knet.configured && broadcast_requests==2 && data_retries==1);
    unicast_requests=broadcast_requests=0;
    assert(knet_dhcp_locked(4)==0 && g_knet.configured);
    assert(unicast_requests==2 && broadcast_requests==2 && data_retries==2);
    previous_size=18;
    test_ssid="Test"; assert(!knet_wifi_previous_ipv4(fixture_mac)); test_ssid="test";
    previous_record[4]^=1; assert(!knet_wifi_previous_ipv4(fixture_mac)); previous_record[4]^=1;
    previous_record[10]=224; assert(!knet_wifi_previous_ipv4(fixture_mac)); previous_record[10]=10;
    previous_size=17; assert(!knet_wifi_previous_ipv4(fixture_mac)); previous_size=18;
    assert(knet_wifi_previous_ipv4(fixture_mac)==0x0a000002);
    broadcast_only=0;
    unsigned before=sent;
    assert(!knet_dhcp_locked(1) && g_knet.configured && sent==before+1 && confirm_count==1);
    ++wifi_epoch; now+=3000;
    knet_usb_background_poll();
    assert(g_knet.configured && confirm_count==2 && sent==before+2);
    ++wifi_epoch; now+=3000; confirm_response=0;
    knet_usb_background_poll();
    assert(!g_knet.configured && g_auto_phase==DHCP_CONFIRM_PREVIOUS && confirm_count==3);
    now+=3000; knet_usb_background_poll(); now+=100; knet_usb_background_poll();
    assert(g_knet.configured && g_knet.ip==0x0a000002);
    ++wifi_epoch; now+=3000; confirm_response=6;
    knet_usb_background_poll(); now+=100; knet_usb_background_poll();
    assert(g_knet.configured && confirm_count==4 && g_wifi_rejected_hint_epoch==wifi_epoch);
    assert(!knet_dhcp_locked(1) && confirm_count==4);
    for (confirm_response=7;confirm_response<=8;++confirm_response) {
        ++wifi_epoch;
        before=sent;
        assert(!knet_dhcp_locked(1) && g_knet.ip==0x0a000002 && sent==before+3);
    }
    puts("PASS: authorized native Wi-Fi DHCP, ARP/IP queue, EAPOL separation, stale session rejection and wired coexistence");
}
