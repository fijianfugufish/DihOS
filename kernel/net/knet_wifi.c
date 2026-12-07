#include "net/knet_link.h"
#if defined(KNET_NATIVE_WIFI)
#include "net/knet_wifi.h"
#include "wifi/kwifi.h"
#include "pci/pci_kernel_nic_probe.h"
#include "kwrappers/string.h"
#include "kwrappers/kfile.h"

#define WIFI_IP_SLOTS 32u
#define WIFI_IP_FRAME_MAX 1514u
static struct {
    uint32_t epoch;
    uint32_t length;
    uint8_t data[WIFI_IP_FRAME_MAX];
} wifi_frames[WIFI_IP_SLOTS];
static uint32_t wifi_read, wifi_write;

uint32_t knet_wifi_epoch(void)
{
    return kwifi_current_connected() ? pci_kernel_wifi_data_epoch() : 0u;
}

/* Optional previous DHCP address, used only as an INIT-REBOOT request.
 * DH4/version, six station octets, four IPv4 octets, exact SSID bytes. */
uint32_t knet_wifi_previous_ipv4(const uint8_t mac[6])
{
    uint8_t record[14u + 32u];
    uint32_t got = 0u;
    const char *ssid = kwifi_current_ssid();
    if (!ssid || !mac || !knet_wifi_epoch()) return 0u;
    size_t ssid_len = strlen(ssid);
    if (!ssid_len || ssid_len > 32u) return 0u;
    KFile file;
    if (kfile_open(&file, "0:/OS/System/WiFi/dhcp-previous.bin", KFILE_READ)) return 0u;
    uint32_t size = 14u + (uint32_t)ssid_len;
    int ok = kfile_size(&file) == size && !kfile_read(&file, record, size, &got) && got == size;
    kfile_close(&file);
    if (!ok || memcmp(record, "DH4\1", 4) || memcmp(record + 4, mac, 6) ||
        memcmp(record + 14, ssid, ssid_len) || !record[10] || record[10] == 127 || record[10] >= 224)
        return 0u;
    return ((uint32_t)record[10] << 24) | ((uint32_t)record[11] << 16) |
           ((uint32_t)record[12] << 8) | record[13];
}

int knet_wifi_ingress(const uint8_t *frame, uint32_t length)
{
    if (length < 14u || frame[12] != 0x08u || (frame[13] != 0x00u && frame[13] != 0x06u))
        return 0;
    uint32_t epoch = knet_wifi_epoch();
    uint32_t write = __atomic_load_n(&wifi_write, __ATOMIC_RELAXED);
    uint32_t read = __atomic_load_n(&wifi_read, __ATOMIC_ACQUIRE);
    if (epoch && length <= WIFI_IP_FRAME_MAX && write - read < WIFI_IP_SLOTS) {
        uint32_t slot = write % WIFI_IP_SLOTS;
        memcpy(wifi_frames[slot].data, frame, length);
        wifi_frames[slot].epoch = epoch;
        wifi_frames[slot].length = length;
        __atomic_store_n(&wifi_write, write + 1u, __ATOMIC_RELEASE);
        return 1;
    }
    return -1;
}

int knet_wifi_dequeue(void *out, uint32_t capacity, uint32_t *bytes, uint32_t epoch)
{
    if (!out || !bytes) return -1;
    *bytes = 0u;
    uint32_t read = __atomic_load_n(&wifi_read, __ATOMIC_RELAXED);
    uint32_t write = __atomic_load_n(&wifi_write, __ATOMIC_ACQUIRE);
    while (read != write) {
        uint32_t slot = read % WIFI_IP_SLOTS;
        uint32_t length = wifi_frames[slot].length;
        if (epoch && wifi_frames[slot].epoch == epoch && length <= capacity) {
            memcpy(out, wifi_frames[slot].data, length);
            *bytes = length;
        }
        __atomic_store_n(&wifi_read, ++read, __ATOMIC_RELEASE);
        if (*bytes) return 0;
    }
    return -1;
}

uint32_t knet_wifi_pending(void)
{
    return __atomic_load_n(&wifi_write, __ATOMIC_ACQUIRE) - __atomic_load_n(&wifi_read, __ATOMIC_RELAXED);
}

uint32_t knet_wifi_received_count(void)
{
    return __atomic_load_n(&wifi_write, __ATOMIC_ACQUIRE);
}

void knet_wifi_discard(void)
{
    uint32_t write = __atomic_load_n(&wifi_write, __ATOMIC_ACQUIRE);
    __atomic_store_n(&wifi_read, write, __ATOMIC_RELEASE);
}
#endif
