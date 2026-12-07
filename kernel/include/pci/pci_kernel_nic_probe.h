#pragma once
#include <stdint.h>
#include "bootinfo.h"

void pci_kernel_set_net_hints(uint32_t hints);
void pci_kernel_probe_nics_from_mcfg(const boot_info *bi);
uint32_t pci_kernel_wifi_network_count(void);
const char *pci_kernel_wifi_network_name(uint32_t index);
uint32_t pci_kernel_wifi_network_hidden(uint32_t index);
uint32_t pci_kernel_wifi_network_auth_type(uint32_t index);
const char *pci_kernel_wifi_network_auth_mode(uint32_t index);
int pci_kernel_wifi_trigger_scan(void);
int pci_kernel_wifi_poll_events(uint32_t rounds);
void pci_kernel_wifi_poll_auth_events(void);
void pci_kernel_wifi_print_rx_progress(void);
#define PCI_KERNEL_WIFI_RX_FROM_BSSID 0x100u
uint32_t pci_kernel_wifi_scan_running(void);
int pci_kernel_wifi_connect_ssid(const char *ssid);
int pci_kernel_wifi_set_connect_override(const uint8_t *bssid, uint32_t bssid_valid, uint32_t chan_mhz);
int pci_kernel_wifi_set_connect_auth_preference(uint32_t auth_type);
uint32_t pci_kernel_wifi_connect_auth_type(void);
const char *pci_kernel_wifi_connect_auth_mode(void);
uint32_t pci_kernel_wifi_wmi_control_credits(void);
int pci_kernel_wifi_set_peer_authorize(uint32_t authorize);
int pci_kernel_wifi_tx_l2_frame(const uint8_t *frame, uint32_t len);
int pci_kernel_wifi_tx_l2_frame_mode(const uint8_t *frame, uint32_t len, uint32_t mode);

#define PCI_KERNEL_WIFI_AUTH_AUTO 0u
#define PCI_KERNEL_WIFI_AUTH_OPEN 1u
#define PCI_KERNEL_WIFI_AUTH_WPA2_PERSONAL 2u
#define PCI_KERNEL_WIFI_AUTH_WPA2_ENTERPRISE 3u
#define PCI_KERNEL_WIFI_AUTH_WPA3_PERSONAL 4u
#define PCI_KERNEL_WIFI_AUTH_PROTECTED_UNKNOWN 5u

#define PCI_KERNEL_WIFI_TX_MODE_MGMT 0u
#define PCI_KERNEL_WIFI_TX_MODE_OFFCHAN 1u
#define PCI_KERNEL_WIFI_TX_MODE_MGMT_ONLY 2u

int pci_kernel_wifi_install_key(uint32_t key_idx,
                                uint32_t key_flags,
                                uint32_t cipher,
                                const uint8_t *key,
                                uint32_t key_len,
                                uint64_t key_rsc_counter);
int pci_kernel_wifi_get_local_mac(uint8_t out[6]);
uint32_t pci_kernel_wifi_data_epoch(void);
void pci_kernel_wifi_retry_data_tx(uint32_t epoch);
int pci_kernel_wifi_data_send(const void *frame, uint32_t len);
void pci_kernel_wifi_data_poll(void);
int pci_kernel_wifi_get_bssid(uint8_t out[6]);
int pci_kernel_wifi_mgmt_tx_status(uint32_t *count, uint32_t *last_desc, uint32_t *last_status);
uint32_t pci_kernel_wifi_peer_assoc_done(void);
uint32_t pci_kernel_wifi_install_key_done(void);
int pci_kernel_wifi_key_result(void);
const uint8_t *pci_kernel_wifi_ap_rsn(void);
uint32_t pci_kernel_wifi_roam_reason(void);
int32_t pci_kernel_wifi_roam_rssi(void);
uint32_t pci_kernel_wifi_rx_queue_count(void);
uint32_t pci_kernel_wifi_rx_queue_dropped(void);
int pci_kernel_wifi_rx_frame_pop(uint8_t *out_frame, uint32_t out_cap, uint32_t *out_len, uint32_t *out_kind);

#define PCI_KERNEL_WIFI_KEY_PAIRWISE 0u
#define PCI_KERNEL_WIFI_KEY_GROUP 1u
#define PCI_KERNEL_WIFI_CIPHER_CCMP 4u
