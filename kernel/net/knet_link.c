#include "net/knet_link.h"
#include "usb/usb_ethernet.h"
#include "hyperv/hyperv_net.h"
#if defined(KNET_NATIVE_WIFI)
#include "net/knet_wifi.h"
#include "pci/pci_kernel_nic_probe.h"
static uint32_t selected_wifi_epoch, generation;
static uint8_t selected_online;
#endif
static int use_hyperv;
static void (*checkpoint_fn)(void);
void knet_link_set_checkpoint(void (*checkpoint)(void)) { checkpoint_fn=checkpoint; }
void knet_link_checkpoint(void) { if (checkpoint_fn) checkpoint_fn(); }
static void text_copy(char *dst, uint32_t cap, const char *src)
{ uint32_t i=0; for (; i+1<cap && src[i]; ++i) dst[i]=src[i]; dst[i]=0; }
void knet_link_init(int hyperv) { use_hyperv=hyperv; if (hyperv) (void)hyperv_net_init(); }
int knet_link_is_hyperv(void) { return use_hyperv; }
#if defined(KNET_NATIVE_WIFI)
int knet_link_is_wifi(void) { return selected_wifi_epoch != 0u; }
uint32_t knet_link_generation(void) { return generation; }
int knet_link_background_enabled(void)
{
    return use_hyperv || selected_wifi_epoch || (knet_wifi_epoch() && !usb_ethernet_online());
}
#endif

uint32_t knet_link_online(void)
{
    if (use_hyperv) {
        hyperv_net_poll();
        return (uint32_t)hyperv_net_online();
    }
    uint32_t online = usb_ethernet_online();
#if defined(KNET_NATIVE_WIFI)
    uint32_t wifi_epoch = online ? 0u : knet_wifi_epoch();
    online = online || wifi_epoch;
    if (selected_wifi_epoch != wifi_epoch || selected_online != online) {
        selected_wifi_epoch = wifi_epoch;
        selected_online = (uint8_t)online;
        ++generation;
        knet_wifi_discard();
    }
#endif
    return online;
}
int knet_link_get_mac(uint8_t mac[6])
{
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch)
        return selected_wifi_epoch == knet_wifi_epoch() && pci_kernel_wifi_get_local_mac(mac) ? 0 : -1;
#endif
    return use_hyperv ? hyperv_net_mac(mac) : usb_ethernet_get_mac(mac);
}
int knet_link_prepare_receive(void)
{
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) return selected_wifi_epoch == knet_wifi_epoch() ? 0 : -1;
#endif
    return use_hyperv ? (hyperv_net_online() ? 0 : -1) : usb_ethernet_prepare_receive();
}
int knet_link_send_frame(const void *p, uint32_t n)
{
    knet_link_checkpoint();
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) return selected_wifi_epoch == knet_wifi_epoch() ? pci_kernel_wifi_data_send(p,n) : -1;
#endif
    return use_hyperv ? hyperv_net_send(p,n) : usb_ethernet_send_frame(p,n);
}
int knet_link_recv_frame(void *p, uint32_t cap, uint32_t *n)
{
    knet_link_checkpoint();
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) {
        if (n) *n = 0u;
        if (selected_wifi_epoch != knet_wifi_epoch()) return -1;
        if (!knet_wifi_pending()) pci_kernel_wifi_data_poll();
        return knet_wifi_dequeue(p,cap,n,selected_wifi_epoch);
    }
#endif
    return use_hyperv ? hyperv_net_receive(p,cap,n) : usb_ethernet_recv_frame(p,cap,n);
}
uint32_t knet_link_pending_frames(void)
{
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) return knet_wifi_pending();
#endif
    return use_hyperv ? hyperv_net_pending() : usb_ethernet_pending_frames();
}
void knet_link_discard_pending_frames(void)
{
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) { knet_wifi_discard(); return; }
#endif
    if (use_hyperv) hyperv_net_discard(); else usb_ethernet_discard_pending_frames();
}
void knet_link_get_status(knet_link_status *s)
{
    if (!s) return;
    *s=(knet_link_status){0};
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) {
        s->online = selected_wifi_epoch == knet_wifi_epoch();
        s->mtu = 1500u;
        (void)pci_kernel_wifi_get_local_mac(s->mac);
        text_copy(s->driver, sizeof(s->driver), "wcn7850");
        text_copy(s->detail, sizeof(s->detail), s->online ? "Native Wi-Fi authorized" : "Wi-Fi link down");
        return;
    }
#endif
    if (use_hyperv) {
        s->online=(uint8_t)hyperv_net_online(); s->mtu=1500; (void)hyperv_net_mac(s->mac);
        text_copy(s->driver,sizeof(s->driver),"netvsc");
        text_copy(s->detail,sizeof(s->detail),hyperv_net_detail());
    } else {
        usb_ethernet_status usb; usb_ethernet_get_status(&usb);
        s->online=usb.online; s->mtu=usb.mtu;
        for (uint32_t i=0;i<6;++i) s->mac[i]=usb.mac[i];
        text_copy(s->driver,sizeof(s->driver),usb.driver);
        text_copy(s->detail,sizeof(s->detail),usb.detail);
    }
}

void knet_link_diag_print(void)
{
#if defined(KNET_NATIVE_WIFI)
    if (selected_wifi_epoch) {
        pci_kernel_wifi_print_rx_progress();
        return;
    }
#endif
    if (use_hyperv) hyperv_net_diag_print();
}
