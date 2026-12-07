param([string]$Clang = 'C:\Program Files\LLVM\bin\clang.exe')
$ErrorActionPreference = 'Stop'
$root = Split-Path -Parent $PSScriptRoot
$source = Get-Content -Raw (Join-Path $root 'kernel/pci/pci_kernel_nic_probe.c')
$function = [regex]::Match($source, '(?s)static int qwifi_wmi_send_vdev_up\([^;]+?\n\{.*?\n\}').Value
if (!$function) { throw 'Cannot locate VDEV_UP implementation' }
foreach ($name in @('qwifi_forget_host_keys','qwifi_mark_assoc_lost','qwifi_observe_link_mgmt','qwifi_wait_assoc_event')) {
    $code = [regex]::Match($source, "(?s)static (?:void|int) ${name}\([^;]+?\n\{.*?\n\}").Value
    if (!$code) { throw "Cannot locate $name" }
    $function += "`n" + $code
}
if ($source -notmatch '#define QWIFI_PREAUTH_VDEV_UP 0u') { throw 'Pre-auth VDEV_UP is enabled' }
$prefix = @'
#include <stdint.h>
#include <string.h>
#include <assert.h>
#include <stdio.h>
#define QWIFI_WCN7850_DELAY_STA_START 1
#define QWIFI_WMI_VDEV_UP_CMD_BYTES 36u
#define QWIFI_WMI_TAG_VDEV_UP_CMD 92u
#define QWIFI_WMI_VDEV_UP_CMDID 0x5005u
#define terminal_print(...) ((void)0)
#define terminal_print_inline(...) ((void)0)
#define terminal_print_inline_hex64(...) ((void)0)
#define terminal_flush_log(...) ((void)0)
static uint32_t g_qwifi_wmi_vdev_created = 1, g_qwifi_wmi_vdev_started = 1;
static uint32_t g_qwifi_wmi_vdev_up, g_qwifi_wmi_vdev_up_aid;
static uint32_t g_qwifi_assoc_resp_seen, g_qwifi_assoc_resp_status, g_qwifi_assoc_resp_aid;
static uint32_t g_qwifi_connect_bssid_valid = 1;
static uint8_t g_qwifi_connect_bssid[6] = {2,3,4,5,6,7}, g_qwifi_vdev_mac[6];
static int sends, send_ok = 1;
static uint32_t wire_aid;
static uint32_t g_qwifi_assoc_lost, g_qwifi_wmi_peer_authorized, g_qwifi_wmi_peer_assoc_done;
static uint32_t g_qwifi_wmi_peer_assoc_sent, g_qwifi_auth_resp_seen, g_qwifi_wmi_key_pending;
static uint32_t g_qwifi_wmi_install_key_done, g_qwifi_wmi_pairwise_key_sent;
static int g_qwifi_wmi_key_result, resets;
static uint64_t g_qwifi_beacon_loss_deadline_us;
static uint32_t g_qwifi_connect_chan_mhz = 5180;
static uint32_t auth_polls, delays, response_at;
static void short_delay(void) { ++delays; }
static void pci_kernel_wifi_poll_auth_events(void) {
    ++auth_polls;
    g_qwifi_auth_resp_seen = 1;
    if (response_at && auth_polls == response_at) g_qwifi_assoc_resp_seen = 1;
}
static void qwifi_rx_keys_reset(void) { ++resets; }
static uint16_t qwifi_read_le16(const uint8_t *frame) { return frame[0] | frame[1] << 8; }
static int qwifi_mac_eq6(const uint8_t *a, const uint8_t *b) { return !memcmp(a,b,6); }
static uint32_t qwifi_air_assoc_done(void) { return g_qwifi_assoc_resp_seen && !g_qwifi_assoc_resp_status; }
static void qwifi_zero(void *p, uint32_t n) { memset(p,0,n); }
static void qwifi_write_le32(void *p, uint32_t v) { memcpy(p,&v,4); }
static uint32_t qwifi_wmi_tlv_cmd_hdr(uint32_t tag, uint32_t n) { return (tag<<16)|(n-4); }
static int qwifi_wmi_send_cmd(uint64_t bar, uint32_t id, const uint8_t *p, uint32_t n, const char *label) {
    (void)bar; (void)label;
    assert(id == QWIFI_WMI_VDEV_UP_CMDID && n == 36);
    memcpy(&wire_aid,p+8,4);
    assert(memcmp(p+12,g_qwifi_connect_bssid,6)==0);
    const uint8_t no_mbssid_profile[16] = {0};
    assert(memcmp(p+20,no_mbssid_profile,sizeof(no_mbssid_profile))==0);
    ++sends; return send_ok;
}
'@
$main = @'
int main(void) {
    /* Unrelated auth responses cannot advance a pending association. */
    qwifi_wait_assoc_event(&g_qwifi_assoc_resp_seen, 4);
    assert(auth_polls == 4 && delays == 4 && !g_qwifi_assoc_resp_seen);
    assert(!qwifi_wmi_send_vdev_up(1));
    response_at = 6;
    qwifi_wait_assoc_event(&g_qwifi_assoc_resp_seen, 8);
    assert(auth_polls == 6 && delays == 5 && g_qwifi_assoc_resp_seen);
    qwifi_wait_assoc_event(&g_qwifi_assoc_resp_seen, 8);
    assert(auth_polls == 6 && delays == 5);
    qwifi_wait_assoc_event(&g_qwifi_wmi_peer_assoc_done, 3);
    assert(auth_polls == 9 && !g_qwifi_wmi_peer_assoc_done);
    g_qwifi_auth_resp_seen = g_qwifi_assoc_resp_seen = 0;
    assert(!qwifi_wmi_send_vdev_up(1));
    g_qwifi_assoc_resp_seen = 1;
    assert(!qwifi_wmi_send_vdev_up(1));
    g_qwifi_assoc_resp_aid = 2008;
    assert(!qwifi_wmi_send_vdev_up(1));
    g_qwifi_assoc_resp_aid = 42;
    g_qwifi_assoc_resp_status = 1;
    assert(!qwifi_wmi_send_vdev_up(1));
    g_qwifi_assoc_resp_status = 0;
    g_qwifi_connect_bssid_valid = 0;
    assert(!qwifi_wmi_send_vdev_up(1));
    assert(sends == 0);
    g_qwifi_connect_bssid_valid = 1;
    send_ok = 0;
    assert(!qwifi_wmi_send_vdev_up(1) && !g_qwifi_wmi_vdev_up);
    send_ok = 1;
    assert(qwifi_wmi_send_vdev_up(1) && g_qwifi_wmi_vdev_up && wire_aid == 42);
    assert(qwifi_wmi_send_vdev_up(1) && sends == 2);
    uint8_t frame[36] = {0xc0,0};
    memcpy(frame+4,g_qwifi_vdev_mac,6);
    memcpy(frame+10,g_qwifi_connect_bssid,6);
    memcpy(frame+16,g_qwifi_connect_bssid,6);
    g_qwifi_wmi_key_pending = g_qwifi_wmi_peer_authorized = g_qwifi_wmi_peer_assoc_done = 1;
    assert(!qwifi_observe_link_mgmt(frame,25,0,5180));
    assert(!qwifi_observe_link_mgmt(frame,26,1,5180));
    assert(!qwifi_observe_link_mgmt(frame,26,0,2412));
    frame[4] ^= 1;
    assert(!qwifi_observe_link_mgmt(frame,26,0,5180));
    frame[4] ^= 1; frame[10] ^= 1;
    assert(!qwifi_observe_link_mgmt(frame,26,0,5180));
    frame[10] ^= 1; frame[0] = 0x80; g_qwifi_beacon_loss_deadline_us = 42;
    assert(!qwifi_observe_link_mgmt(frame,sizeof(frame),0,5180) && !g_qwifi_beacon_loss_deadline_us);
    assert(g_qwifi_wmi_peer_authorized && !g_qwifi_assoc_lost && !resets);
    frame[0] = 0xc0;
    assert(qwifi_observe_link_mgmt(frame,26,0,5180) && g_qwifi_assoc_lost && resets == 1);
    assert(!g_qwifi_wmi_peer_authorized && !g_qwifi_wmi_peer_assoc_done && !g_qwifi_assoc_resp_seen);
    assert(g_qwifi_wmi_key_pending == 2 && !qwifi_observe_link_mgmt(frame,26,0,5180));
    frame[0] = 0xa0; g_qwifi_assoc_lost = 0; g_qwifi_assoc_resp_seen = 1;
    assert(qwifi_observe_link_mgmt(frame,26,0,5180) && resets == 2);
    puts("PASS: directed AP link loss, beacon recovery, immediate port and key invalidation");
    puts("PASS: VDEV_UP requires successful association, valid AID/BSSID; failed send stays down");
    return 0;
}
'@
$out = Join-Path $root 'build/qwifi_vdev_up_test.c'
$exe = Join-Path $root 'build/qwifi_vdev_up_test.exe'
Set-Content -LiteralPath $out -Value ($prefix + "`n" + $function + "`n" + $main) -Encoding ASCII
& $Clang $out -o $exe
if ($LASTEXITCODE -ne 0) { throw 'VDEV_UP test compilation failed' }
& $exe
if ($LASTEXITCODE -ne 0) { throw 'VDEV_UP regression failed' }
