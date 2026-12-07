/* WCN7850 UMAC REO2SW1. Register offsets and descriptor fields follow
 * ath12k wcn7850_regs, hal_reo_dest_ring and rx_msdu_end_wcn7850. */
#define QWIFI_REO_SW1_ID 1u
#define QWIFI_REO_SW1_SHADOW_TP 0u
#define QWIFI_REO_SW1_ENTRIES 256u
#define QWIFI_REO_SW1_DWORDS 8u
#define QWIFI_REO_SW1_RING_DWORDS (QWIFI_REO_SW1_ENTRIES * QWIFI_REO_SW1_DWORDS)
#define QWIFI_REO_SW1_BASE_LO 0x4E4u
#define QWIFI_REO_SW1_BASE_HI 0x4E8u
#define QWIFI_REO_SW1_RING_ID 0x4ECu
#define QWIFI_REO_SW1_MISC 0x4F4u
#define QWIFI_REO_SW1_HP_ADDR_LO 0x4F8u
#define QWIFI_REO_SW1_HP_ADDR_HI 0x4FCu
#define QWIFI_REO_SW1_PRODUCER_INT 0x508u
#define QWIFI_REO_SW1_MSI_ADDR_HI 0x530u
#define QWIFI_REO_SW1_HP 0x3048u
#define QWIFI_REO_SW1_TP 0x304Cu
#define QWIFI_REO_GEN_ENABLE 0x0000u
#define QWIFI_REO_AGING_LIST_ENABLE (1u << 2)
#define QWIFI_REO_AGING_FLUSH_ENABLE (1u << 3)
#define QWIFI_REO_AGING_THRESHOLD_BE 0xB08u

static uint32_t *g_qwifi_reo_sw1_ring;
static uint32_t g_qwifi_reo_sw1_tail;
static uint32_t g_qwifi_reo_sw1_tail_published;
static uint32_t g_qwifi_reo_sw1_programmed;
static uint32_t g_qwifi_reo_sw1_enabled;
static uint32_t g_qwifi_reo_sw1_partial;
static uint32_t g_qwifi_dp_rx_polling;
static uint32_t g_qwifi_wbm_rx_tail_published;
static struct {
    uint32_t head, recycled, rejected, last_info;
} g_qwifi_wbm_rx;
static struct {
    uint32_t descriptors, cookies, not_done, msdus, eapol_queued, eapol_dropped;
    uint32_t head, refill_tail;
    uint32_t ip_candidate, ip_crypto_drop, ip_handoff;
    uint32_t hw_ipv4, hw_ipv4_udp, ip_queue_drop;
} g_qwifi_reo_counts;
static uint32_t g_qwifi_rx_cookie_epoch[QWIFI_DP_RX_REFILL_ENTRIES];
/* PTK and GTKs have independent CCMP receive packet numbers. Non-QoS data
 * uses priority 0 just like QoS TID 0 (802.11 CCMP nonce priority). */
static uint64_t g_qwifi_rx_pn[5][16];
static uint32_t g_qwifi_rx_next_subframe, g_qwifi_rx_subframe_ppdu;

void pci_kernel_wifi_print_rx_progress(void)
{
    /* Fetch the refill tail even when REO has delivered nothing yet. */
    if (g_qwifi_dp_rxdma_ready) {
        uint32_t *tp = &g_qwifi_dp_rdp[g_qwifi_dp_rx_refill_ring.ring_id];
        asm_dma_invalidate_range(tp, sizeof(*tp));
        qwifi_dma_read_barrier();
        g_qwifi_reo_counts.refill_tail = *tp;
    }
    terminal_print_inline("[K:QWIFI] REO RX head/tail/refill_tp=");
    terminal_print_inline_hex64(g_qwifi_reo_counts.head);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_sw1_tail);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.refill_tail);
    terminal_print_inline(" desc/cookie/not_done/msdu=");
    terminal_print_inline_hex64(g_qwifi_reo_counts.descriptors);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.cookies);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.not_done);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.msdus);
    terminal_print_inline(" eapol_queued/dropped=");
    terminal_print_inline_hex64(g_qwifi_reo_counts.eapol_queued);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.eapol_dropped);
    terminal_print_inline("\n");
    if (g_qwifi_dp_rx_release_ready) {
        terminal_print_inline("[K:QWIFI] WBM RX release head/tail/recycled/rejected/last_info=");
        terminal_print_inline_hex64(g_qwifi_wbm_rx.head);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_rx_tail_published);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_rx.recycled);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_rx.rejected);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_rx.last_info);
        terminal_print_inline("\n");
    }
    terminal_print_inline("[K:QWIFI] WiFi data TX submitted/completed/last_release=");
    terminal_print_inline_hex64(g_qwifi_data_submitted);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_data_completed);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_data_last_release);
    terminal_print_inline(" fw_encrypt_data=");
    terminal_print_inline_hex64(g_qwifi_native_data_submitted);
    terminal_print_inline(" direct_ccmp_data=");
    terminal_print_inline_hex64(g_qwifi_host_ccmp_submitted);
    terminal_print_inline(" WMI on-channel data submitted/acked/failed/last/unavailable=");
    terminal_print_inline_hex64(g_qwifi_sta_submitted);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_sta_acked);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_sta_failed);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_sta_last_status);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_sta_unavailable);
    if (g_qwifi_data_submitted && g_qwifi_dp_rdp && g_qwifi_dp_tx_comp_ready) {
        uint32_t *tail = &g_qwifi_dp_rdp[QWIFI_HAL_SRNG_RING_ID_SW2TCL1];
        uint32_t *head = &g_qwifi_dp_rdp[QWIFI_HAL_SRNG_RING_ID_WBM2SW0_RELEASE];
        asm_dma_invalidate_range(tail, sizeof(*tail));
        asm_dma_invalidate_range(head, sizeof(*head));
        qwifi_dma_read_barrier();
        terminal_print_inline(" TCL host/device=");
        terminal_print_inline_hex64(g_qwifi_dp_tcl_data_ring.hp_dwords);
        terminal_print_inline("/"); terminal_print_inline_hex64(*tail);
        terminal_print_inline(" WBM device/host/unmatched/last_info=");
        terminal_print_inline_hex64(*head);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_tx_published_tail);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_unmatched);
        terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_wbm_last_unmatched_info);
    }
    terminal_print_inline(" RX IPv4+ARP candidates/crypto_drop/handoff=");
    terminal_print_inline_hex64(g_qwifi_reo_counts.ip_candidate);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.ip_crypto_drop);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.ip_handoff);
    terminal_print_inline(" HW IPv4/IPv4-UDP/host_queue_drop=");
    terminal_print_inline_hex64(g_qwifi_reo_counts.hw_ipv4);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.hw_ipv4_udp);
    terminal_print_inline("/"); terminal_print_inline_hex64(g_qwifi_reo_counts.ip_queue_drop);
    terminal_print_inline("\n");
    if (g_qwifi_data_submitted && !g_qwifi_data_completed && g_qwifi_dp_tx_comp_ready)
        qwifi_log_wbm_registers();
#if QWIFI_WCN7850_DELAY_STA_START
    qwifi_request_peer_stats(g_qwifi_ipcr_bar0_base);
#endif
}

static void qwifi_rx_keys_reset(void)
{
    g_qwifi_rx_key_mask = 0u;
    g_qwifi_rx_next_subframe = 0u;
}

static void qwifi_rx_key_confirmed(uint32_t idx, uint32_t flags, uint64_t rsc)
{
    uint32_t slot = flags == QWIFI_WMI_KEY_PAIRWISE ? 0u : idx + 1u;
    if (slot >= 5u) return;
    for (unsigned tid = 0; tid < 16; ++tid) g_qwifi_rx_pn[slot][tid] = rsc;
    g_qwifi_rx_key_mask |= 1u << slot;
    g_qwifi_rx_next_subframe = 0u;
}

static int qwifi_rx_ccmp_ok(const uint8_t *buf, uint32_t first_last, uint32_t number)
{
    const uint8_t *mpdu = buf + QWIFI_DP_WCN7850_MPDU_START_OFFSET;
    const uint8_t *msdu = buf + QWIFI_DP_WCN7850_MSDU_END_OFFSET;
    uint32_t ppdu = qwifi_read_le16(msdu + 2u);
    if (qwifi_read_le32(msdu + 124u) & (7u << 10)) return 0;
    if (first_last & 1u) {
        uint32_t info2 = qwifi_read_le32(mpdu + 28u);
        uint32_t info4 = qwifi_read_le32(mpdu + 44u);
        uint32_t info6 = qwifi_read_le32(mpdu + 52u);
        uint32_t valid = (1u << 18) | (1u << 16) | (1u << 9) | (1u << 3) | 1u;
        uint32_t key_id = qwifi_read_le32(mpdu + 48u) & 3u;
        uint32_t slot = (info6 & (1u << 15)) ? key_id + 1u : 0u;
        uint32_t tid = (info4 & (1u << 7)) ? (info2 >> 15) & 15u : 0u;
        uint64_t pn = qwifi_read_le32(mpdu + 12u) | ((uint64_t)qwifi_read_le16(mpdu + 16u) << 32);
        g_qwifi_rx_next_subframe = 0u;
        if (number || (info4 & (valid | (1u << 17))) != valid || ((info2 >> 2) & 15u) != 6u ||
            !qwifi_mac_eq6(mpdu + 66u,g_qwifi_connect_bssid) ||
            !(g_qwifi_rx_key_mask & (1u << slot)) || (!slot && key_id) || pn <= g_qwifi_rx_pn[slot][tid])
            return 0;
        g_qwifi_rx_pn[slot][tid] = pn;
        g_qwifi_rx_subframe_ppdu = ppdu;
    } else if (!number || number != g_qwifi_rx_next_subframe || ppdu != g_qwifi_rx_subframe_ppdu)
        return 0;
    g_qwifi_rx_next_subframe = first_last & 2u ? 0u : number + 1u;
    return 1;
}

static int qwifi_dp_reo_sw1_ready(void)
{
    return g_qwifi_reo_sw1_enabled != 0u;
}

static int qwifi_dp_reo_sw1_write(uint64_t bar, uint32_t reg, uint32_t value)
{
    return qwifi_ath12k_write32_quiet(bar, QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG + reg, value);
}

/* A QoS frame may arrive after a sequence gap. Give REO a deadline
 * to release the buffered frame even if the missing frame never arrives. */
static int qwifi_dp_reo_enable_aging(uint64_t bar)
{
    static const uint32_t timeout_us[] = {100000u, 100000u, 100000u, 40000u};
    uint32_t enable;
    if (qwifi_ath12k_read32_quiet(bar, QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG + QWIFI_REO_GEN_ENABLE,
                                  &enable) || enable == UINT32_MAX)
        return 0;
    for (unsigned ac = 0; ac < sizeof(timeout_us) / sizeof(timeout_us[0]); ++ac) {
        if (qwifi_dp_reo_sw1_write(bar, QWIFI_REO_AGING_THRESHOLD_BE + 4u * ac, timeout_us[ac]))
            return 0;
    }
    return qwifi_dp_reo_sw1_write(bar, QWIFI_REO_GEN_ENABLE,
                                  enable | QWIFI_REO_AGING_LIST_ENABLE | QWIFI_REO_AGING_FLUSH_ENABLE) == 0;
}

static int qwifi_dp_reo_sw1_setup(uint64_t bar)
{
    uint32_t misc;
    uint64_t base_pa, hp_pa;
    if (qwifi_dp_reo_sw1_ready())
        return 1;
    if (!g_qwifi_reo_sw1_ring) {
        g_qwifi_reo_sw1_ring = (uint32_t *)qwifi_alloc_zero_lowdma(QWIFI_REO_SW1_RING_DWORDS * 4u);
        if (!g_qwifi_reo_sw1_ring)
            return 0;
        asm_dma_clean_range(g_qwifi_reo_sw1_ring, QWIFI_REO_SW1_RING_DWORDS * 4u);
    }
    base_pa = pmem_virt_to_phys(g_qwifi_reo_sw1_ring);
    hp_pa = g_qwifi_dp_rdp_phys + QWIFI_REO_SW1_ID * 4u;
    if (!g_qwifi_reo_sw1_programmed) {
        if (!qwifi_dp_reo_enable_aging(bar) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_BASE_LO, (uint32_t)base_pa) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_BASE_HI, qwifi_ce_ring_base_msb(base_pa, QWIFI_REO_SW1_RING_DWORDS)) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_RING_ID, qwifi_hal_srng_ring_id_word(QWIFI_REO_SW1_ID, QWIFI_REO_SW1_DWORDS)) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_HP_ADDR_LO, (uint32_t)hp_pa) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_HP_ADDR_HI, (uint32_t)(hp_pa >> 32)) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_MSI_ADDR_HI, 0u) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_PRODUCER_INT, 0u) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_HP, 0u) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_TP, 0u) ||
            qwifi_dp_reo_sw1_write(bar, QWIFI_REO_SW1_MISC, QWIFI_CE_MISC_SRNG_ENABLE))
            return 0;
        g_qwifi_reo_sw1_programmed = 1u;
    }
    if (qwifi_ath12k_read32_quiet(bar, QWIFI_HAL_SEQ_WCSS_UMAC_REO_REG + QWIFI_REO_SW1_MISC, &misc) ||
        misc == 0xFFFFFFFFu || !(misc & QWIFI_CE_MISC_SRNG_ENABLE))
        return 0;
    g_qwifi_reo_sw1_enabled = 1u;
    terminal_print("[K:QWIFI] REO2SW1 receive ring enabled");
    terminal_flush_log();
    return 1;
}

/* Buffer addresses and software cookies remain in the first two words with
 * hardware cookie conversion disabled. Only the common refill pool feeds REO. */
static int qwifi_dp_rx_buffer(const uint32_t *desc, uint32_t expected_rbm, uint32_t *buf_id)
{
    uint32_t cookie = desc[1] >> 12;
    uint32_t id = cookie % QWIFI_DP_RX_REFILL_ENTRIES;
    uint64_t phys = ((uint64_t)(desc[1] & 0xFFu) << 32) | desc[0];
    if (id >= QWIFI_DP_RX_REFILL_ENTRIES - 1u || id >= g_qwifi_dp_rx_buf_count ||
        ((desc[1] >> 8) & 0xFu) != expected_rbm ||
        !g_qwifi_dp_rx_bufs[id] || g_qwifi_dp_rx_buf_phys[id] != phys ||
        cookie != id + g_qwifi_rx_cookie_epoch[id])
        return 0;
    *buf_id = id;
    return 1;
}

static int qwifi_dp_reo_refill_has_space(void)
{
    qwifi_dp_srng *refill = &g_qwifi_dp_rx_refill_ring;
    uint32_t ring_dwords = refill->entries * refill->entry_dwords;
    uint32_t next_hp = refill->hp_dwords + refill->entry_dwords;
    uint32_t *tp_ptr = &g_qwifi_dp_rdp[refill->ring_id];
    uint32_t tp;
    asm_dma_invalidate_range(tp_ptr, sizeof(*tp_ptr));
    tp = *tp_ptr;
    g_qwifi_reo_counts.refill_tail = tp;
    if (next_hp == ring_dwords)
        next_hp = 0u;
    return tp < ring_dwords && tp % refill->entry_dwords == 0u && next_hp != tp;
}

static void qwifi_dp_reo_recycle(uint32_t id)
{
    uint8_t *buf = (uint8_t *)g_qwifi_dp_rx_bufs[id];
    /* Clear MSDU_DONE before transferring the buffer to the device again. */
    qwifi_write_le32(buf + QWIFI_DP_WCN7850_MSDU_END_OFFSET + 124u, 0u);
    asm_dma_clean_range(buf + QWIFI_DP_WCN7850_MSDU_END_OFFSET + 124u, 4u);
    g_qwifi_rx_cookie_epoch[id] = (g_qwifi_rx_cookie_epoch[id] + QWIFI_DP_RX_REFILL_ENTRIES) & 0xFFFFFu;
    qwifi_dp_repost_rx_buffer(id, g_qwifi_dp_rx_buf_phys[id], g_qwifi_rx_cookie_epoch[id] + id);
}

/* With WBM cookie conversion disabled, RXDMA and REO return an individual
 * MSDU buffer to WBM2SW3 with its original DMA address and software cookie. */
static void qwifi_dp_wbm_rx_release_poll(void)
{
    qwifi_dp_srng *ring = &g_qwifi_dp_rx_release_ring;
    if (!g_qwifi_dp_rxdma_ready || !g_qwifi_dp_rx_release_ready) return;
    uint32_t *hp = &g_qwifi_dp_rdp[ring->ring_id];
    asm_dma_invalidate_range(hp, sizeof(*hp));
    uint32_t head = *hp;
    qwifi_dma_read_barrier();
    uint32_t size = ring->entries * ring->entry_dwords;
    g_qwifi_wbm_rx.head = head;
    if (head >= size || head % ring->entry_dwords) return;

    for (unsigned i = 0; i < 32u && ring->hp_dwords != head; ++i) {
        const uint32_t *entry = (const uint32_t *)ring->ring + ring->hp_dwords;
        asm_dma_invalidate_range(entry, ring->entry_dwords * 4u);
        uint32_t info = entry[2], source = info & 7u, id;
        /* Reject internal errors (31), converted cookies (16) and
         * non-MSDU descriptor types (8:6) before resolving the address. */
        if ((source == 1u || source == 2u) &&
            !(info & ((1u << 31) | (1u << 16) | (7u << 6))) &&
            qwifi_dp_rx_buffer(entry, QWIFI_HAL_RX_BUF_RBM_SW3_BM, &id)) {
            if (!qwifi_dp_reo_refill_has_space()) break;
            qwifi_dp_reo_recycle(id);
            ++g_qwifi_wbm_rx.recycled;
        } else {
            ++g_qwifi_wbm_rx.rejected;
        }
        g_qwifi_wbm_rx.last_info = info;
        ring->hp_dwords = (ring->hp_dwords + ring->entry_dwords) % size;
    }
    if (g_qwifi_wbm_rx_tail_published != ring->hp_dwords &&
        !qwifi_ce_shadow_write(g_qwifi_ipcr_bar0_base,
                               QWIFI_WBM2SW0_RELEASE_SHADOW_TP_IDX + QWIFI_WBM_RX_RELEASE_INDEX,
                               ring->hp_dwords))
        g_qwifi_wbm_rx_tail_published = ring->hp_dwords;
}

/* Normalize IPv4/ARP delivered with an LLC/SNAP header. Advance into the
 * receive buffer so the payload stays in place. */
static uint8_t *qwifi_rx_snap_ip(uint8_t *frame, uint32_t *length, uint32_t decap)
{
    uint32_t header;
    uint32_t size = *length;
    uint8_t addresses[12];
    if (decap == 3u) {
        if (size < 22u) return 0;
        uint32_t body = ((uint32_t)frame[12] << 8) | frame[13];
        if (body < 8u || body > 1500u || body > size - 14u) return 0;
        size = 14u + body;
        header = 14u;
        for (unsigned i = 0; i < 12; ++i) addresses[i] = frame[i];
    } else if (decap == 1u) {
        if (size < 32u || (frame[0] != 0x08 && frame[0] != 0x88) ||
            (frame[1] & 7u) != 2u || (frame[22] & 15u) ||
            !g_qwifi_connect_bssid_valid || !qwifi_mac_eq6(frame+10,g_qwifi_connect_bssid)) return 0;
        header = 24u;
        if (frame[0] == 0x88) {
            if (frame[24] & 0x80u) return 0;
            header += (frame[1] & 0x80u) ? 6u : 2u;
        }
        for (unsigned i = 0; i < 6; ++i) {
            addresses[i] = frame[4+i];
            addresses[6+i] = frame[16+i];
        }
    } else return 0;
    if (size < header + 8u) return 0;
    uint8_t *snap = frame + header;
    if (snap[0] != 0xaa || snap[1] != 0xaa || snap[2] != 3 ||
        snap[3] || snap[4] || snap[5] || snap[6] != 8 || (snap[7] != 0 && snap[7] != 6)) return 0;
    uint8_t *ethernet = snap - 6;
    for (unsigned i = 0; i < 12; ++i) ethernet[i] = addresses[i];
    *length = size - header + 6u;
    return ethernet;
}

static void qwifi_dp_reo_sw1_deliver(const uint32_t *desc, uint32_t id)
{
    uint8_t *buf = (uint8_t *)g_qwifi_dp_rx_bufs[id];
    const uint8_t *msdu = buf + QWIFI_DP_WCN7850_MSDU_END_OFFSET;
    uint32_t continuation = desc[4] & (1u << 2);
    uint32_t partial = g_qwifi_reo_sw1_partial;
    uint32_t offset, len;
    g_qwifi_reo_sw1_partial = continuation;
    asm_dma_invalidate_range(buf, QWIFI_DP_RX_BUF_BYTES);
    if (!(qwifi_read_le32(msdu + 124u) & (1u << 31))) {
        ++g_qwifi_reo_counts.not_done;
        g_qwifi_rx_next_subframe = 0u;
        return;
    }
    uint32_t info11 = qwifi_read_le32(msdu + 76u);
    if (!partial && !continuation && (info11 & (1u << 10))) {
        ++g_qwifi_reo_counts.hw_ipv4;
        if (info11 & (1u << 13)) ++g_qwifi_reo_counts.hw_ipv4_udp;
    }
    if (partial || continuation || (desc[4] & (1u << 17)) ||
        ((desc[7] >> 1) & 3u) != 1u ||
        (qwifi_read_le32(msdu + 120u) & 0xFCC31000u)) {
        g_qwifi_rx_next_subframe = 0u;
        return;
    }
    len = qwifi_read_le32(msdu + 72u) & 0x3FFFu;
    offset = QWIFI_DP_WCN7850_RX_DESC_SZ + ((qwifi_read_le16(msdu + 42u) >> 10) & 3u);
    if (len && len <= QWIFI_DP_RX_BUF_BYTES - offset) {
        /* MSDU_END.info11 identifies the actual format of this frame. */
        uint32_t decap = (info11 >> 8) & 3u;
        uint32_t kind = 0x80000000u | decap;
        const uint8_t *mpdu = buf + QWIFI_DP_WCN7850_MPDU_START_OFFSET;
        uint32_t info4 = qwifi_read_le32(mpdu + 44u);
        uint32_t protected = info4 & (1u << 18);
        uint32_t eapol = decap == QWIFI_HW_TXRX_ETHERNET && len >= 14u &&
                         buf[offset+12] == 0x88 && buf[offset+13] == 0x8e;
        uint32_t ip = decap == QWIFI_HW_TXRX_ETHERNET && len >= 14u &&
                      buf[offset+12] == 0x08 && (buf[offset+13] == 0 || buf[offset+13] == 6);
        g_qwifi_reo_counts.ip_candidate += ip;
        ++g_qwifi_reo_counts.msdus;
        if ((decap & 2u) && (desc[4] & 1u) && !(info11 & 255u) &&
            (info4 & 0x30009u) == 0x10009u &&
            (qwifi_read_le16(mpdu + 56u) & 0x030fu) == 0x0208u &&
            g_qwifi_connect_bssid_valid && qwifi_mac_eq6(mpdu + 66u,g_qwifi_connect_bssid))
            kind |= PCI_KERNEL_WIFI_RX_FROM_BSSID;
        if (!(desc[4] & 1u) && g_qwifi_rx_next_subframe) protected = 1u;
        if (protected) {
            if (!qwifi_rx_ccmp_ok(buf,desc[4] & 3u,info11 & 255u)) {
                g_qwifi_reo_counts.eapol_dropped += eapol;
                g_qwifi_reo_counts.ip_crypto_drop += ip;
                g_qwifi_rx_next_subframe = 0u;
                return;
            }
        } else {
            g_qwifi_rx_next_subframe = 0u;
            if (g_qwifi_connect_auth_type != PCI_KERNEL_WIFI_AUTH_OPEN && decap == QWIFI_HW_TXRX_ETHERNET &&
                (len < 14u || buf[offset+12] != 0x88u || buf[offset+13] != 0x8eu)) return;
        }
        uint8_t *ethernet = decap == QWIFI_HW_TXRX_ETHERNET ? buf + offset : 0;
        if (!ethernet && (protected || g_qwifi_connect_auth_type == PCI_KERNEL_WIFI_AUTH_OPEN)) {
            ethernet = qwifi_rx_snap_ip(buf + offset, &len, decap);
            if (ethernet) ++g_qwifi_reo_counts.ip_candidate;
        }
        if (ethernet) {
            int queued = knet_wifi_ingress(ethernet, len);
            if (queued > 0) ++g_qwifi_reo_counts.ip_handoff;
            if (queued < 0) ++g_qwifi_reo_counts.ip_queue_drop;
            if (queued) return;
        }
        qwifi_wifi_rxq_push(buf + offset, len, kind);
        g_qwifi_reo_counts.eapol_queued += eapol;
    }
}

static void qwifi_dp_reo_sw1_poll(void)
{
    uint32_t *hp_ptr;
    uint32_t head;
    if (!g_qwifi_dp_rxdma_ready || !qwifi_dp_reo_sw1_ready())
        return;
    hp_ptr = &g_qwifi_dp_rdp[QWIFI_REO_SW1_ID];
    asm_dma_invalidate_range(hp_ptr, sizeof(*hp_ptr));
    head = *hp_ptr;
    g_qwifi_reo_counts.head = head;
    qwifi_dma_read_barrier();
    if (head < QWIFI_REO_SW1_RING_DWORDS && head % QWIFI_REO_SW1_DWORDS == 0u) {
        for (uint32_t i = 0u; i < 32u && g_qwifi_reo_sw1_tail != head; ++i) {
            uint32_t *desc = g_qwifi_reo_sw1_ring + g_qwifi_reo_sw1_tail;
            uint32_t id;
            asm_dma_invalidate_range(desc, QWIFI_REO_SW1_DWORDS * 4u);
            if (!(desc[7] & 1u) && qwifi_dp_rx_buffer(desc, QWIFI_HAL_RX_BUF_RBM_SW1_BM, &id)) {
                /* Leave a completed buffer on REO if the refill tail writeback
                 * lags. A later poll can deliver and recycle it exactly once. */
                if (!qwifi_dp_reo_refill_has_space())
                    break;
                ++g_qwifi_reo_counts.cookies;
                qwifi_dp_reo_sw1_deliver(desc, id);
                qwifi_dp_reo_recycle(id);
            }
            ++g_qwifi_reo_counts.descriptors;
            g_qwifi_reo_sw1_tail = (g_qwifi_reo_sw1_tail + QWIFI_REO_SW1_DWORDS) % QWIFI_REO_SW1_RING_DWORDS;
        }
    }
    if (g_qwifi_reo_sw1_tail_published != g_qwifi_reo_sw1_tail &&
        !qwifi_ce_shadow_write(g_qwifi_ipcr_bar0_base, QWIFI_REO_SW1_SHADOW_TP, g_qwifi_reo_sw1_tail))
        g_qwifi_reo_sw1_tail_published = g_qwifi_reo_sw1_tail;
}
