#include <stdint.h>
#include <string.h>

#define QWIFI_WCN7850_DELAY_STA_START 1
#define CHECK(v) do { if (!(v)) return __LINE__; } while (0)
#define terminal_print(s) ((void)(s))
#define terminal_print_inline(s) ((void)(s))
#define terminal_flush_log() ((void)0)
#define asm_relax() ((void)0)
#define qwifi_copy_to_buf(dst,src,size) memcpy(dst,src,size)
#define qwifi_mac_eq6(a,b) (memcmp(a,b,6u) == 0)

static uint32_t g_qwifi_peer_stats_supported, g_qwifi_peer_stats_enabled, g_qwifi_peer_stats_pending_epoch;
static uint32_t g_qwifi_data_epoch = 2u, g_qwifi_wmi_peer_authorized, g_qwifi_connect_bssid_valid = 1u;
static uint32_t g_qwifi_wmi_num_rf_chains, g_qwifi_wmi_num_mem_reqs;
static uint32_t g_qwifi_wmi_max_scan_channels, g_qwifi_wmi_target_num_msdu_desc;
static uint32_t g_qwifi_wmi_service_mgmt_tx_htt, g_qwifi_wmi_service_mgmt_tx_wmi;
static const uint8_t g_qwifi_connect_bssid[6] = {2,3,4,5,6,7};
static uint8_t command[24], reply[76];
static uint32_t command_id, command_bytes, sends, polls, simulated_reply, timer_running, numbers;
static uint64_t reported[4];
static void terminal_print_inline_hex64(uint64_t value) { reported[numbers++ % 4u] = value; }
static uint32_t qwifi_air_assoc_done(void) { return 1u; }
static uint64_t qwifi_time_us(void) { return timer_running ? 1u + 1000u * polls : 0u; }
static void qwifi_read_peer_stats(const uint8_t *p, uint32_t bytes);
static void qwifi_ce_poll_rx_pipe(uint64_t bar, uint32_t ce) {
    (void)bar; ++polls;
    if (simulated_reply && ce == 2u) qwifi_read_peer_stats(reply, sizeof(reply));
}
static int qwifi_wmi_send_cmd(uint64_t bar, uint32_t id, const uint8_t *body, uint32_t bytes, const char *label) {
    (void)label;
    if (!bar || bytes > sizeof(command)) return 0;
    ++sends; command_id = id; command_bytes = bytes;
    memcpy(command, body, bytes);
    return 1;
}
#include "qwifi_peer_stats_test.inc"

int main(void)
{
    uint8_t ready[268] = {0};
    qwifi_write_le32(ready + 4, (32u << 16) | 128u);
    qwifi_write_le32(ready + 136, (16u << 16) | 128u);
    ready[140 + 29 * 4] = 2u;
    qwifi_wmi_parse_service_ready(ready, sizeof(ready));
    CHECK(!g_qwifi_peer_stats_supported);
    qwifi_enable_peer_stats(1u);
    CHECK(!sends);
    ready[140 + 29 * 4] = 1u;
    qwifi_wmi_parse_service_ready(ready, sizeof(ready));
    CHECK(g_qwifi_peer_stats_supported);
    qwifi_request_peer_stats(1u);
    CHECK(!sends && !polls);
    qwifi_enable_peer_stats(1u);
    const uint8_t enable[16] = {12,0,82,0, 0,0,0,0, 139,0,0,0, 1,0,0,0};
    CHECK(sends == 1u && command_id == 0x4003u && command_bytes == sizeof(enable));
    CHECK(memcmp(command, enable, sizeof(enable)) == 0);
    qwifi_enable_peer_stats(1u);
    CHECK(sends == 1u);
    g_qwifi_wmi_peer_authorized = 1u;
    const uint8_t request[24] = {20,0,0x5a,2, 1,0,0,0, 0,0,0,0, 2,3,4,5,6,7,0,0, 0,0,0,0};
    timer_running = 1;
    qwifi_request_peer_stats(1u);
    CHECK(command_id == 0x1600cu && command_bytes == sizeof(request) && !memcmp(command, request, sizeof(request)));
    CHECK(sends == 2u && polls == 100u && !g_qwifi_peer_stats_pending_epoch);
    polls = timer_running = 0;
    qwifi_request_peer_stats(1u);
    CHECK(polls == 4096u && !g_qwifi_peer_stats_pending_epoch);
    qwifi_write_le32(reply, (604u << 16) | 12u);
    qwifi_write_le32(reply + 8, 1u);
    qwifi_write_le32(reply + 16, (18u << 16) | 56u);
    qwifi_write_le32(reply + 20, (603u << 16) | 52u);
    uint8_t *peer = reply + 24;
    memcpy(peer, g_qwifi_connect_bssid, 6u);
    qwifi_write_le32(peer + 16, 5); qwifi_write_le32(peer + 20, 1);
    qwifi_write_le32(peer + 32, 9); qwifi_write_le32(peer + 36, 2);
    qwifi_write_le32(peer + 40, 15); qwifi_write_le32(peer + 44, 21);
    numbers = 0;
    qwifi_read_peer_stats(reply, sizeof(reply));
    CHECK(numbers == 0u);
    g_qwifi_peer_stats_pending_epoch = 1;
    qwifi_read_peer_stats(reply, sizeof(reply));
    CHECK(numbers == 0u);
    g_qwifi_peer_stats_pending_epoch = 2;
    for (uint32_t n = 0u; n < sizeof(reply); ++n) qwifi_read_peer_stats(reply, n);
    CHECK(numbers == 0u);
    const uint8_t offsets[] = {2,4,8,16,18,20,22,24};
    for (unsigned i = 0; i < sizeof(offsets); ++i) {
        reply[offsets[i]] ^= 1;
        qwifi_read_peer_stats(reply, sizeof(reply));
        reply[offsets[i]] ^= 1;
        CHECK(numbers == 0u && g_qwifi_peer_stats_pending_epoch);
    }
    simulated_reply = 1;
    polls = 0;
    qwifi_request_peer_stats(1u);
    CHECK(polls == 1u && !g_qwifi_peer_stats_pending_epoch && numbers == 4u);
    CHECK(reported[0] == 0x100000005ull && reported[1] == 0x200000009ull);
    CHECK(reported[2] == 15u && reported[3] == 21u);
    return 0;
}
