/* Host regression test for the native WCN7850 receive ring. */
#include <stdint.h>
#include <string.h>

#define QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG 0xA38000u
#define QWIFI_CE_MISC_SRNG_ENABLE 64u
#define QWIFI_HAL_RX_BUF_RBM_SW1_BM 6u
#define QWIFI_HAL_RX_BUF_RBM_SW3_BM 8u
#define QWIFI_WBM_RX_RELEASE_INDEX 3u
#define QWIFI_WBM2SW0_RELEASE_SHADOW_TP_IDX 21u
#define QWIFI_DP_RX_REFILL_ENTRIES 8192u
#define TEST_REFILL_DWORDS (2u * QWIFI_DP_RX_REFILL_ENTRIES)
#define QWIFI_DP_RX_BUF_BYTES 2048u
#ifndef QWIFI_DP_WCN7850_RX_DESC_SZ
#define QWIFI_DP_WCN7850_RX_DESC_SZ 400u
#define QWIFI_DP_WCN7850_MSDU_END_OFFSET 8u
#define QWIFI_DP_WCN7850_MPDU_START_OFFSET 152u
#endif
#define QWIFI_WMI_KEY_PAIRWISE 0u
#define PCI_KERNEL_WIFI_AUTH_OPEN 1u
#define PCI_KERNEL_WIFI_RX_FROM_BSSID 0x100u
static uint32_t g_qwifi_connect_auth_type = PCI_KERNEL_WIFI_AUTH_OPEN, frame_kind;
static uint32_t g_qwifi_connect_bssid_valid = 1;
static const uint8_t g_qwifi_connect_bssid[6] = {2,3,4,5,6,7};
#define qwifi_mac_eq6(a,b) (memcmp(a,b,6)==0)
#define QWIFI_HW_TXRX_ETHERNET 2u
static unsigned net_polls, net_length;
static int knet_wifi_ingress(const uint8_t *p, uint32_t n)
{
    ++net_polls;
    if (n < 14 || p[12] != 8 || p[13] != 0)
        return 0;
    net_length = n;
    return 1;
}

typedef struct { uint32_t entries, entry_dwords, hp_dwords, ring_id, mac_id; void *ring; } qwifi_dp_srng;
static qwifi_dp_srng g_qwifi_dp_rx_refill_ring = {QWIFI_DP_RX_REFILL_ENTRIES, 2, TEST_REFILL_DWORDS - 2u, 160, 0, 0};
static uint32_t releases[8 * 8], release_tail, g_qwifi_dp_rx_release_ready;
static qwifi_dp_srng g_qwifi_dp_rx_release_ring = {8, 8, 0, 131, 0, releases};
static uint32_t device_ring_pointers[256];
static uint32_t *g_qwifi_dp_rdp = device_ring_pointers;
static uint32_t g_qwifi_dp_rxdma_ready, g_qwifi_dp_rx_buf_count;
static const uint64_t g_qwifi_dp_rdp_phys = 0x12340000, g_qwifi_ipcr_bar0_base = 1;
static void *g_qwifi_dp_rx_bufs[QWIFI_DP_RX_REFILL_ENTRIES];
static uint64_t g_qwifi_dp_rx_buf_phys[QWIFI_DP_RX_REFILL_ENTRIES];
static uint32_t regs[0x3100 / 4], ring[256 * 8], writes, tail, posted, frame_length;
static const uint8_t *frame_bytes;
static uint8_t packet[2048];
static int tail_fails;
static uint32_t read_fail_offset = UINT32_MAX, write_fail_offset = UINT32_MAX;

static int qwifi_ath12k_write32_quiet(uint64_t bar, uint32_t reg, uint32_t value)
{
    (void)bar;
    if (reg - QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG == write_fail_offset)
        return 1;
    regs[(reg - QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG) / 4u] = value;
    ++writes;
    return 0;
}
static int qwifi_ath12k_read32_quiet(uint64_t bar, uint32_t reg, uint32_t *value)
{
    (void)bar;
    if (reg - QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG == read_fail_offset)
        return 1;
    *value = regs[(reg - QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG) / 4u];
    return 0;
}
static int qwifi_ce_shadow_write(uint64_t bar, uint32_t index, uint32_t value)
{
    (void)bar;
    if (tail_fails)
        return -1;
    if (index == 24) {
        release_tail = value;
        return 0;
    }
    if (index)
        return -1;
    tail = value;
    return 0;
}
static void *qwifi_alloc_zero_lowdma(uint32_t bytes) { return bytes == sizeof(ring) ? ring : 0; }
static uint64_t pmem_virt_to_phys(void *p) { (void)p; return 0x12342000u; }
static uint32_t qwifi_ce_ring_base_msb(uint64_t p, uint32_t size) { return (uint32_t)(p >> 32) | size << 8; }
static uint32_t qwifi_hal_srng_ring_id_word(uint32_t id, uint32_t size) { return id << 8 | size; }
#define asm_dma_clean_range(p,n) ((void)0)
#define asm_dma_invalidate_range(p,n) ((void)0)
#define qwifi_dma_read_barrier() ((void)0)
#define terminal_print(s) ((void)0)
#define terminal_print_inline(s) ((void)0)
#define terminal_print_inline_hex64(n) ((void)(n))
#define terminal_flush_log() ((void)0)
static unsigned qwifi_read_le16(const uint8_t *p) { return p[0] | (uint32_t)p[1] << 8; }
static unsigned qwifi_read_le32(const uint8_t *p) { return qwifi_read_le16(p) | qwifi_read_le16(p + 2) << 16; }
static void qwifi_write_le32(uint8_t *p, uint32_t v)
{
    for (unsigned i = 0; i < 4; ++i)
        p[i] = (uint8_t)(v >> (8 * i));
}
static void qwifi_wifi_rxq_push(const uint8_t *p, uint32_t n, uint32_t kind)
{
    frame_kind = kind;
    frame_bytes = p;
    frame_length = n;
}
static void qwifi_dp_repost_rx_buffer(uint32_t id, uint64_t pa, uint32_t cookie)
{
    if (id == 3 && pa == 0xFEED000u)
        posted = cookie;
    g_qwifi_dp_rx_refill_ring.hp_dwords = (g_qwifi_dp_rx_refill_ring.hp_dwords + 2u) % TEST_REFILL_DWORDS;
}
static uint32_t g_qwifi_data_submitted, g_qwifi_data_completed, g_qwifi_data_last_release;
static uint32_t g_qwifi_rx_key_mask, g_qwifi_native_data_submitted, g_qwifi_host_ccmp_submitted;
static uint32_t g_qwifi_sta_submitted, g_qwifi_sta_acked, g_qwifi_sta_failed, g_qwifi_sta_last_status, g_qwifi_sta_unavailable;
static uint32_t g_qwifi_dp_tx_comp_ready, g_qwifi_tx_published_tail, g_qwifi_wbm_unmatched;
static uint32_t g_qwifi_wbm_last_unmatched_info;
static qwifi_dp_srng g_qwifi_dp_tcl_data_ring;
#define QWIFI_HAL_SRNG_RING_ID_SW2TCL1 24u
#define QWIFI_HAL_SRNG_RING_ID_WBM2SW0_RELEASE 128u
static void qwifi_log_wbm_registers(void) {}
#if QWIFI_WCN7850_DELAY_STA_START
static void qwifi_request_peer_stats(uint64_t bar) { (void)bar; }
#endif
#include "../kernel/pci/qwifi_reo_rx.inc"

#define CHECK(c) do { if (!(c)) return __LINE__; } while (0)
int main(void)
{
    uint8_t native[36] = {8,2};
    const uint8_t llc[] = {0xaa,0xaa,3,0,0,0,8,0,0x45};
    memcpy(native+10,g_qwifi_connect_bssid,6);
    memcpy(native+24,llc,sizeof(llc));
    native[4]=12; native[16]=14;
    uint32_t size=sizeof(native);
    uint8_t *eth=qwifi_rx_snap_ip(native,&size,1);
    CHECK(eth==native+18 && size==18 && eth[0]==12 && eth[6]==14 && eth[12]==8 && eth[14]==0x45);
    uint8_t lan[60]={0};
    memcpy(lan+14,llc,sizeof(llc));
    lan[13]=48; size=sizeof(lan);
    CHECK(!qwifi_rx_snap_ip(lan,&size,3));
    lan[13]=9;
    CHECK(qwifi_rx_snap_ip(lan,&size,3)==lan+8 && size==15 && lan[22]==0x45);
    uint32_t before_retry, id;
    g_qwifi_dp_rx_buf_count = QWIFI_DP_RX_REFILL_ENTRIES - 1u;
    g_qwifi_dp_rx_bufs[3] = packet;
    g_qwifi_dp_rx_buf_phys[3] = 0xFEED000;
    read_fail_offset = 0;
    CHECK(!qwifi_dp_reo_sw1_setup(1) && !qwifi_dp_reo_sw1_ready() && !writes);
    read_fail_offset = UINT32_MAX;
    regs[0] = UINT32_MAX;
    CHECK(!qwifi_dp_reo_sw1_setup(1) && !qwifi_dp_reo_sw1_ready() && !writes);
    regs[0] = 0xa1;
    write_fail_offset = 0xb0c;
    CHECK(!qwifi_dp_reo_sw1_setup(1) && !qwifi_dp_reo_sw1_ready());
    CHECK(regs[0] == 0xa1 && !regs[0x4e4/4]);
    write_fail_offset = 0;
    CHECK(!qwifi_dp_reo_sw1_setup(1) && !qwifi_dp_reo_sw1_ready());
    CHECK(regs[0] == 0xa1 && !regs[0x4e4/4]);
    write_fail_offset = UINT32_MAX;
    read_fail_offset = QWIFI_REO_SW1_MISC;
    CHECK(!qwifi_dp_reo_sw1_setup(1) && !qwifi_dp_reo_sw1_ready());
    CHECK(regs[0] == 0xad);
    CHECK(regs[0xb08/4] == 100000 && regs[0xb0c/4] == 100000);
    CHECK(regs[0xb10/4] == 100000 && regs[0xb14/4] == 40000);
    before_retry = writes;
    read_fail_offset = UINT32_MAX;
    CHECK(qwifi_dp_reo_sw1_setup(1) && qwifi_dp_reo_sw1_ready() && writes == before_retry);
    CHECK(regs[0x4e4/4] == 0x12342000 && regs[0x4e8/4] == 2048u << 8);
    CHECK(regs[0x4ec/4] == 0x108 && regs[0x4f8/4] == 0x12340004);

    ring[0] = 0xFEED000;
    ring[1] = (3u << 12) | 0x600;
    ring[4] = 3u;
    ring[7] = 2u;
    CHECK(qwifi_dp_rx_buffer(ring, QWIFI_HAL_RX_BUF_RBM_SW1_BM, &id) && id == 3);
    ++ring[0];
    CHECK(!qwifi_dp_rx_buffer(ring, QWIFI_HAL_RX_BUF_RBM_SW1_BM, &id));
    --ring[0];
    g_qwifi_dp_rxdma_ready = 1;
    g_qwifi_dp_rdp[1] = 8;
    qwifi_write_le32(packet + 8 + 124, 1u << 31);
    qwifi_write_le32(packet + 8 + 72, 28);
    packet[8 + 42 + 1] = 8; /* 2 bytes of L3 padding */
    qwifi_dp_reo_sw1_poll();
    CHECK(!posted && !tail && !frame_length); /* refill tail still appears full */
    g_qwifi_dp_rdp[160] = 2;
    tail_fails = 1;
    qwifi_dp_reo_sw1_poll();
    CHECK(posted == QWIFI_DP_RX_REFILL_ENTRIES + 3 && !tail && frame_length == 28 && frame_bytes == packet + 402);
    CHECK(!qwifi_dp_rx_buffer(ring, QWIFI_HAL_RX_BUF_RBM_SW1_BM, &id)); /* stale completion */
    CHECK(!qwifi_read_le32(packet + 8 + 124));
    tail_fails = 0;
    qwifi_dp_reo_sw1_poll();
    CHECK(tail == 8 && posted == QWIFI_DP_RX_REFILL_ENTRIES + 3);

    ring[8] = 0xFEED000;
    ring[9] = (posted << 12) | 0x600;
    ring[15] = 2;
    g_qwifi_dp_rdp[1] = 16;
    g_qwifi_dp_rdp[160] = 4;
    qwifi_write_le32(packet + 8 + 124, 1u << 31);
    qwifi_write_le32(packet + 8 + 72, 2048); /* exceeds space after RX TLVs */
    frame_length = 0;
    qwifi_dp_reo_sw1_poll();
    CHECK(tail == 16 && posted == 2 * QWIFI_DP_RX_REFILL_ENTRIES + 3 && !frame_length);
    CHECK(g_qwifi_reo_counts.head == 16 && g_qwifi_reo_counts.cookies == 2 &&
          g_qwifi_reo_counts.descriptors == 2 && g_qwifi_reo_counts.msdus == 1);
    qwifi_dp_reo_sw1_deliver(ring, 3);
    CHECK(g_qwifi_reo_counts.not_done == 1);
    g_qwifi_dp_rdp[160] = 8;
    pci_kernel_wifi_print_rx_progress();
    CHECK(g_qwifi_reo_counts.refill_tail == 8);

    qwifi_write_le32(packet + 8 + 124, 1u << 31);
    qwifi_write_le32(packet + 8 + 72, 40);
    packet[402 + 12] = 8;
    qwifi_dp_reo_sw1_deliver(ring, 3);
    CHECK(!net_polls && frame_length == 40 && frame_kind == 0x80000000u);
    qwifi_write_le32(packet + 8 + 76, QWIFI_HW_TXRX_ETHERNET << 8);
    frame_length = 0;
    qwifi_dp_reo_sw1_deliver(ring, 3);
    CHECK(net_polls == 1 && net_length == 40 && !frame_length);
    packet[402 + 12] = 0x88;
    packet[402 + 13] = 0x8e;
    qwifi_dp_reo_sw1_deliver(ring, 3);
    CHECK(net_polls == 2 && frame_length == 40 && frame_kind == 0x80000002u);
    CHECK(g_qwifi_reo_counts.eapol_queued == 1);
    g_qwifi_connect_auth_type = 3;
    packet[402+12] = 8; packet[402+13] = 0;
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 2); /* plaintext IP on protected network */
    uint8_t *mpdu = packet + QWIFI_DP_WCN7850_MPDU_START_OFFSET;
    memcpy(mpdu + 66,g_qwifi_connect_bssid,6);
    qwifi_write_le32(mpdu + 28u,6u << 2);
    qwifi_write_le32(mpdu + 44u,1u | 8u | (1u << 9) | (1u << 16) | (1u << 18));
    qwifi_write_le32(mpdu + 12u,1u);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 2); /* key unconfirmed */
    qwifi_rx_key_confirmed(0,0,0);
    qwifi_dp_reo_sw1_deliver(ring,3);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 3); /* second packet used the same PN */
    qwifi_write_le32(mpdu + 52u,1u << 15);
    qwifi_write_le32(mpdu + 48u,2u);
    qwifi_rx_key_confirmed(2,1,100);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 3);
    qwifi_write_le32(mpdu + 12u,101);
    qwifi_write_le32(packet + 8u + 124u,(1u << 31) | (2u << 10));
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 3);
    qwifi_write_le32(packet + 8u + 124u,1u << 31);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 4);
    qwifi_rx_keys_reset();
    qwifi_write_le32(mpdu + 12u,102);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(net_polls == 4);
    /* An Ethernet source can differ from the radio transmitter. Stamp
     * provenance only on a validated FromDS MSDU from this BSSID. */
    packet[402 + 12] = 0x88; packet[402 + 13] = 0x8e;
    qwifi_write_le32(mpdu + 44u,0x10009u);
    qwifi_write_le32(mpdu + 56u,0x0208u);
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(frame_kind == (0x80000002u | PCI_KERNEL_WIFI_RX_FROM_BSSID));
    mpdu[66] ^= 1;
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(frame_kind == 0x80000002u);
    mpdu[66] ^= 1;
    qwifi_write_le32(mpdu + 56u,0x0308u); /* WDS */
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(frame_kind == 0x80000002u);
    qwifi_write_le32(mpdu + 56u,0x0208u);
    qwifi_write_le32(mpdu + 44u,0x10001u); /* transmitter invalid */
    qwifi_dp_reo_sw1_deliver(ring,3);
    CHECK(frame_kind == 0x80000002u);

    g_qwifi_dp_rx_release_ready = 1;
    for (uint32_t i = 0; i < 8; ++i) {
        releases[i*8] = 0xFEED000;
        releases[i*8+1] = (posted << 12) | 0x800;
        releases[i*8+2] = 1u; /* Direct RXDMA MSDU */
    }
    g_qwifi_dp_rdp[131] = 8;
    g_qwifi_dp_rdp[160] = (g_qwifi_dp_rx_refill_ring.hp_dwords + 2u) % TEST_REFILL_DWORDS;
    qwifi_dp_wbm_rx_release_poll(); /* no refill slot */
    CHECK(!release_tail && !g_qwifi_wbm_rx.recycled);
    g_qwifi_dp_rdp[160] = 10;
    tail_fails = 1;
    qwifi_dp_wbm_rx_release_poll();
    CHECK(!release_tail && g_qwifi_wbm_rx.recycled == 1 && posted == 3 * QWIFI_DP_RX_REFILL_ENTRIES + 3);
    tail_fails = 0;
    qwifi_dp_wbm_rx_release_poll(); /* retry only the shadow write */
    CHECK(release_tail == 8 && g_qwifi_wbm_rx.recycled == 1);
    /* One stale cookie, one link descriptor, wrong RBM, converted return,
     * unrelated DMA address, and finally a valid REO return. */
    for (uint32_t i = 2; i < 7; ++i) releases[i*8+1] = (posted << 12) | 0x800;
    releases[2*8+2] |= 1u << 6;
    releases[3*8+1] = (posted << 12) | 0x600;
    releases[4*8+2] |= 1u << 16;
    ++releases[5*8];
    releases[6*8+2] = 2u;
    g_qwifi_dp_rdp[131] = 56;
    qwifi_dp_wbm_rx_release_poll();
    CHECK(release_tail == 56 && g_qwifi_wbm_rx.rejected == 5);
    CHECK(g_qwifi_wbm_rx.recycled == 2 && posted == 4 * QWIFI_DP_RX_REFILL_ENTRIES + 3);
    releases[7*8+1] = (posted << 12) | 0x800;
    releases[7*8+2] |= 1u << 31;
    g_qwifi_dp_rdp[131] = 0;
    qwifi_dp_wbm_rx_release_poll();
    CHECK(release_tail == 0 && g_qwifi_wbm_rx.rejected == 6 && posted == 4 * QWIFI_DP_RX_REFILL_ENTRIES + 3);
    return 0;
}
