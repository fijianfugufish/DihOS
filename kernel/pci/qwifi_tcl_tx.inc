/* WCN7850 TCL data/HTT control-port transport. The device owns each
 * allocation from the head-pointer write until its WBM release. */
#define QWIFI_TX_MSDU_EXT_BYTES 72u
#define QWIFI_TX_HTT_METADATA_BYTES 32u
#define QWIFI_TX_FW_DESC_BYTES (QWIFI_TX_MSDU_EXT_BYTES + QWIFI_TX_HTT_METADATA_BYTES)
/* ath12k aligns the actual WCN7850 PCIe TX payload to 128 bytes. This
 * padding is outside the HTT metadata and is not part of the TCL length. */
#define QWIFI_TX_MPDU_OFFSET ((QWIFI_TX_FW_DESC_BYTES + 127u) & ~127u)
#define QWIFI_TX_DESC_EXT (1u << 1)
#define QWIFI_TX_TO_FW (1u << 21)
#define QWIFI_TX_HTT_META_VALID (1u << 2)
#define QWIFI_HTT_TX_HOST_DESC_POOL (1u << 31)
#define QWIFI_HTT_TX_ENCRYPT_VALID (1u << 8)
#define QWIFI_HTT_TX_ENCRYPT (1u << 15)
#define QWIFI_TX_COOKIE_MASK 0xFFFFFu
#define QWIFI_TX_ENCRYPT_OPEN 7u
#define QWIFI_TX_BANK_SEALED 2u
enum qwifi_tx_kind { QWIFI_TX_OTHER, QWIFI_TX_CONTROL, QWIFI_TX_AUTHORIZED_DATA };

typedef struct {
    void *page;
    uint32_t cookie;
    enum qwifi_tx_kind kind;
} qwifi_tx_pending;

static qwifi_tx_pending g_qwifi_tx_pending[QWIFI_DP_TCL_DATA_ENTRIES];
static uint32_t g_qwifi_tx_lock;
static uint32_t g_qwifi_tx_published_tail;
static uint16_t g_qwifi_tx_sequence;
static uint32_t g_qwifi_wbm_matched, g_qwifi_wbm_unmatched;
static uint32_t g_qwifi_wbm_last_unmatched_info;
static uint32_t g_qwifi_data_submitted, g_qwifi_data_completed, g_qwifi_data_last_release;
static uint32_t g_qwifi_native_data_submitted;
static uint32_t g_qwifi_host_ccmp_submitted;

static uint32_t qwifi_dp_reap_wbm_tx(uint64_t bar)
{
    qwifi_dp_srng *ring = &g_qwifi_dp_tx_comp_ring;
    uint32_t *head_ptr;
    uint32_t head, released = 0u;
    if (!bar || !g_qwifi_dp_tx_comp_ready || !g_qwifi_dp_rdp || !ring->ring)
        return 0u;
    head_ptr = &g_qwifi_dp_rdp[QWIFI_HAL_SRNG_RING_ID_WBM2SW0_RELEASE];
    asm_dma_invalidate_range(head_ptr, sizeof(*head_ptr));
    head = *head_ptr;
    qwifi_dma_read_barrier();
    const uint32_t ring_size = ring->entries * ring->entry_dwords;
    if (!ring_size || head >= ring_size || head % ring->entry_dwords)
        return 0u;
    while (ring->hp_dwords != head) {
        uint32_t *entry = (uint32_t *)ring->ring + ring->hp_dwords;
        asm_dma_invalidate_range(entry, ring->entry_dwords * 4u);
        uint32_t info = entry[2], source = info & 7u, status = (info >> 13) & 15u;
        uint32_t cookie = entry[1] >> 12;
        qwifi_tx_pending *pending = &g_qwifi_tx_pending[cookie % QWIFI_DP_TCL_DATA_ENTRIES];
        /* With HW cookie conversion disabled, words 0/1 are the original
         * address/cookie. Firmware status 5 (MEC) is a notification. */
        if (!(info & (1u << 30)) && (source == 0u || (source == 3u && status <= 6u && status != 5u)) &&
            pending->page && pending->cookie == cookie &&
            ((((uint64_t)(entry[1] & 0xffu)) << 32) | entry[0]) == pmem_virt_to_phys(pending->page)) {
            if (pending->kind == QWIFI_TX_AUTHORIZED_DATA) {
                ++g_qwifi_data_completed;
                g_qwifi_data_last_release = info;
            } else if (pending->kind == QWIFI_TX_CONTROL) {
                terminal_print_inline("[K:QWIFI] EAPOL WBM completion source=");
                terminal_print_inline_hex64(source);
                terminal_print_inline(" status=");
                terminal_print_inline_hex64(status);
                terminal_print_inline("\n");
            }
            pmem_free_pages(pending->page, 1u);
            pending->page = 0;
            ++g_qwifi_wbm_matched;
            ++released;
        } else {
            ++g_qwifi_wbm_unmatched;
            g_qwifi_wbm_last_unmatched_info = info;
        }
        ring->hp_dwords = (ring->hp_dwords + ring->entry_dwords) % ring_size;
    }
    if (g_qwifi_tx_published_tail != ring->hp_dwords &&
        !qwifi_ce_shadow_write(bar, QWIFI_WBM2SW0_RELEASE_SHADOW_TP_IDX, ring->hp_dwords))
        g_qwifi_tx_published_tail = ring->hp_dwords;
    return released;
}

/* The producer/consumer DMA cursors are in dwords. Sample on Start only,
 * with the TX lock held, so idle polls and PEAP fragments do not flood USB. */
static void qwifi_dp_log_start_tx(void)
{
    uint32_t *tcl_tail = &g_qwifi_dp_rdp[QWIFI_HAL_SRNG_RING_ID_SW2TCL1];
    uint32_t *wbm_head = &g_qwifi_dp_rdp[QWIFI_HAL_SRNG_RING_ID_WBM2SW0_RELEASE];
    asm_dma_invalidate_range(tcl_tail, sizeof(*tcl_tail));
    asm_dma_invalidate_range(wbm_head, sizeof(*wbm_head));
    qwifi_dma_read_barrier();
    uint32_t tail = *tcl_tail, head = *wbm_head;
    terminal_print_inline("[K:QWIFI] EAPOL-Start TX tcl_host_head=");
    terminal_print_inline_hex64(g_qwifi_dp_tcl_data_ring.hp_dwords);
    terminal_print_inline(" tcl_device_tail=");
    terminal_print_inline_hex64(tail);
    terminal_print_inline(" wbm_device_head=");
    terminal_print_inline_hex64(head);
    terminal_print_inline(" wbm_host_tail=");
    terminal_print_inline_hex64(g_qwifi_tx_published_tail);
    terminal_print_inline(" wbm_matched=");
    terminal_print_inline_hex64(g_qwifi_wbm_matched);
    terminal_print_inline(" wbm_unmatched=");
    terminal_print_inline_hex64(g_qwifi_wbm_unmatched);
    terminal_print_inline("\n");
}

static void qwifi_dp_set_tx_fragment(uint8_t *page, uint64_t pa, uint32_t air_len,
                                     uint32_t encap, uint32_t raw_cipher)
{
    uint64_t air_pa = pa + QWIFI_TX_MPDU_OFFSET;
    qwifi_write_le32(page + 24u, (uint32_t)air_pa);
    qwifi_write_le32(page + 28u, (uint32_t)(air_pa >> 32) | (1u << 8) |
                     (encap << 9) | (raw_cipher << 11) | (air_len << 16));
}

/* For regular data TCL consumes the fragment descriptor itself. Only the
 * firmware EAPOL path takes the trailing HTT metadata. */
static uint32_t qwifi_dp_finish_raw_tx(uint8_t *page, uint64_t pa, uint32_t air_len,
                                       int to_firmware)
{
    if (!air_len || air_len > 4096u - QWIFI_TX_MPDU_OFFSET)
        return 0u;
    qwifi_dp_set_tx_fragment(page, pa, air_len, QWIFI_HW_TXRX_RAW, QWIFI_TX_ENCRYPT_OPEN);
    if (to_firmware)
        qwifi_write_le32(page + QWIFI_TX_MSDU_EXT_BYTES,
                         QWIFI_HTT_TX_HOST_DESC_POOL | QWIFI_HTT_TX_ENCRYPT_VALID);
    asm_dma_clean_range(page, QWIFI_TX_MPDU_OFFSET + air_len);
    return to_firmware ? QWIFI_TX_FW_DESC_BYTES : QWIFI_TX_MSDU_EXT_BYTES;
}

static uint32_t qwifi_dp_prepare_control_tx(uint8_t *page, uint64_t pa,
                                             const uint8_t *eth, uint32_t len)
{
    uint16_t declared;
    uint32_t air_len;
    uint8_t *air = page + QWIFI_TX_MPDU_OFFSET;
    if (!g_qwifi_connect_bssid_valid || len < 18u)
        return 0u;
    declared = ((uint16_t)eth[16] << 8) | eth[17];
    if (declared > len - 18u)
        return 0u;
    air_len = qwifi_wmi_build_80211_eapol_frame(air, 4096u - QWIFI_TX_MPDU_OFFSET, eth, len);
    if (!air_len)
        return 0u;
    qwifi_write_le16(air + 22u, (uint16_t)(++g_qwifi_tx_sequence << 4));
    return qwifi_dp_finish_raw_tx(page, pa, air_len, 1);
}

static uint32_t qwifi_dp_prepare_native_data_tx(uint8_t *page, uint64_t pa,
                                                const uint8_t *eth, uint32_t len)
{
    static const uint8_t snap[6] = {0xAAu, 0xAAu, 0x03u, 0u, 0u, 0u};
    uint8_t *air = page + QWIFI_TX_MPDU_OFFSET;
    /* Addr1 is the AP even when Addr3 is broadcast. Submit the Native Wi-Fi
     * frame with an explicit HTT encryption request. The device owns the
     * CCMP packet number, header and MIC for the installed pairwise key. */
    uint32_t header_len = g_qwifi_assoc_peer.qos ? 26u : 24u;
    uint32_t air_len = header_len + sizeof(snap) + len - 12u;
    qwifi_write_le16(air, g_qwifi_assoc_peer.qos ? 0x4188u : 0x4108u);
    qwifi_copy_to_buf(air + 4u, g_qwifi_connect_bssid, 6u);
    qwifi_copy_to_buf(air + 10u, eth + 6u, 6u);
    qwifi_copy_to_buf(air + 16u, eth, 6u);
    qwifi_write_le16(air + 22u, (uint16_t)(++g_qwifi_tx_sequence << 4));
    /* The zeroed QoS control selects best effort (TID 0), matching TCL. */
    qwifi_copy_to_buf(air + header_len, snap, sizeof(snap));
    qwifi_copy_to_buf(air + header_len + sizeof(snap), eth + 12u, len - 12u);
    qwifi_dp_set_tx_fragment(page, pa, air_len, QWIFI_HW_TXRX_NATIVE_WIFI, 0u);
    qwifi_write_le32(page + QWIFI_TX_MSDU_EXT_BYTES,
                     QWIFI_HTT_TX_HOST_DESC_POOL | QWIFI_HTT_TX_ENCRYPT_VALID | QWIFI_HTT_TX_ENCRYPT);
    asm_dma_clean_range(page, QWIFI_TX_MPDU_OFFSET + air_len);
    return QWIFI_TX_FW_DESC_BYTES;
}
