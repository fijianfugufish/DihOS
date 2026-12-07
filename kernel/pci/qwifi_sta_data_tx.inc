/* After a missed offer, submit a station-sealed data MPDU on the current vdev.
 * The caller holds the TX lock and checked the peer, source and installed key. */
#define QWIFI_STA_DATA_SLOTS 8u
/* This firmware drops upper descriptor bits in completions. Control sends
 * use 1..31. Reserve a disjoint range of small, exactly echoed IDs for data. */
#define QWIFI_STA_DATA_FIRST_ID 32u
#define QWIFI_STA_DATA_LAST_ID 63u
#define QWIFI_STA_DATA_PREFIX 64u
#define QWIFI_STA_DATA_OFFSET 128u

static struct {
    uint8_t *page;
    uint32_t token, epoch;
} g_qwifi_sta_data[QWIFI_STA_DATA_SLOTS];
static uint32_t g_qwifi_sta_next_id = QWIFI_STA_DATA_FIRST_ID;
static uint32_t g_qwifi_sta_discard_epoch;
static uint32_t g_qwifi_sta_submitted, g_qwifi_sta_acked, g_qwifi_sta_failed;
static uint32_t g_qwifi_sta_last_status, g_qwifi_sta_unavailable;

static uint32_t qwifi_sta_next_data_id(uint32_t id)
{
    return id == QWIFI_STA_DATA_LAST_ID ? QWIFI_STA_DATA_FIRST_ID : id + 1u;
}

static uint32_t qwifi_next_mgmt_id(uint32_t previous)
{
    return previous >= QWIFI_STA_DATA_FIRST_ID - 1u ? 1u : previous + 1u;
}

static int qwifi_sta_data_send(uint64_t bar, const uint8_t *frame, uint32_t len)
{
    uint8_t cmd[4u + 36u + 4u + QWIFI_STA_DATA_PREFIX + 12u] = {0};
    uint32_t epoch = g_qwifi_data_epoch;
    int pdev = qwifi_wmi_cmd_uses_scan_endpoint(QWIFI_WMI_MGMT_TX_SEND_CMDID);
    uint32_t eid = pdev ? g_qwifi_htc_wmi_scan_eid : g_qwifi_htc_wmi_control_eid;
    uint32_t *credits = pdev ? &g_qwifi_htc_wmi_scan_tx_credits :
                               &g_qwifi_htc_wmi_control_tx_credits;
    uint32_t token = g_qwifi_sta_next_id;
    uint32_t tries;
    if (__atomic_load_n(&g_qwifi_sta_discard_epoch, __ATOMIC_ACQUIRE) == epoch)
        return 0;
    for (tries = 0u; tries < QWIFI_STA_DATA_SLOTS; ++tries) {
        if (!__atomic_load_n(&g_qwifi_sta_data[token % QWIFI_STA_DATA_SLOTS].token, __ATOMIC_ACQUIRE))
            break;
        token = qwifi_sta_next_data_id(token);
    }
    if (!eid || !g_qwifi_htc_wmi_control_connected || tries == QWIFI_STA_DATA_SLOTS ||
        *credits < qwifi_htc_wmi_credit_cost(sizeof(cmd))) {
        ++g_qwifi_sta_unavailable;
        return 0;
    }
    /* The same page holds the HTC command and its referenced MPDU. Keep both
     * intact until firmware echoes this submission's unique descriptor ID. */
    uint32_t slot = token % QWIFI_STA_DATA_SLOTS;
    if (!g_qwifi_sta_data[slot].page)
        g_qwifi_sta_data[slot].page = qwifi_alloc_zero_lowdma(4096u);
    uint8_t *page = g_qwifi_sta_data[slot].page;
    if (!page)
        return 0;
    uint8_t *mpdu = page + QWIFI_STA_DATA_OFFSET;
    uint32_t air_len = kwifi_seal_station_data(mpdu, 4096u - QWIFI_STA_DATA_OFFSET,
                                               g_qwifi_connect_bssid, frame, len);
    if (!air_len)
        return 0;
    uint64_t pa = pmem_virt_to_phys(page) + QWIFI_STA_DATA_OFFSET;
    uint32_t prefix = air_len < QWIFI_STA_DATA_PREFIX ? air_len : QWIFI_STA_DATA_PREFIX;
    uint32_t aligned = (prefix + 3u) & ~3u;
    uint8_t *body = cmd + 4u;
    qwifi_write_le32(cmd, QWIFI_WMI_MGMT_TX_SEND_CMDID);
    qwifi_write_le32(body, qwifi_wmi_tlv_cmd_hdr(QWIFI_WMI_TAG_MGMT_TX_SEND_CMD, 36u));
    /* vdev 0, chanfreq 0: transmit on the associated channel without ROC. */
    qwifi_write_le32(body + 8u, token);
    qwifi_write_le32(body + 16u, (uint32_t)pa);
    qwifi_write_le32(body + 20u, (uint32_t)(pa >> 32));
    qwifi_write_le32(body + 24u, air_len);
    qwifi_write_le32(body + 28u, prefix);
    qwifi_write_le32(body + 32u, 1u);
    qwifi_write_le32(body + 36u, qwifi_wmi_tlv_hdr(QWIFI_WMI_TLV_TAG_ARRAY_BYTE, aligned));
    qwifi_copy_to_buf(body + 40u, mpdu, prefix);
    uint8_t *params = body + 40u + aligned;
    qwifi_write_le32(params, qwifi_wmi_tlv_cmd_hdr(QWIFI_WMI_TAG_TX_SEND_PARAMS, 12u));
    /* The firmware reports dBm for this vdev and accepts half-dBm here. */
    uint32_t power = g_qwifi_wmi_vdev_start_max_tx_power_valid ?
                     g_qwifi_wmi_vdev_start_max_tx_power * 2u : 0u;
    qwifi_write_le32(params + 4u, (4u << 28) | power);
    qwifi_write_le32(params + 8u, 1u << 20); /* data frame */
    uint32_t cmd_len = 56u + aligned;
    asm_dma_clean_range(mpdu, air_len);
    g_qwifi_sta_data[slot].epoch = epoch;
    __atomic_store_n(&g_qwifi_sta_data[slot].token, token, __ATOMIC_RELEASE);
    if (!qwifi_ce_send_frame_buffered(bar, QWIFI_CE_WMI_CONTROL_TX, eid, cmd, cmd_len,
                                      1, 0, page, QWIFI_STA_DATA_OFFSET)) {
        __atomic_store_n(&g_qwifi_sta_data[slot].token, 0u, __ATOMIC_RELEASE);
        ++g_qwifi_sta_unavailable;
        return 0;
    }
    qwifi_htc_wmi_credit_tx_done(credits, eid, cmd_len, 0);
    g_qwifi_sta_next_id = qwifi_sta_next_data_id(token);
    ++g_qwifi_sta_submitted;
    return 1;
}

static int qwifi_sta_data_complete(const uint8_t *tlv, uint32_t len)
{
    if (len < 16u)
        return 0;
    uint32_t hdr = qwifi_read_le32(tlv);
    uint32_t bytes = hdr & 0xffffu;
    uint32_t token = qwifi_read_le32(tlv + 4u);
    if ((hdr >> 16) != QWIFI_WMI_TAG_MGMT_TX_COMPL_EVENT ||
        bytes < 12u || bytes > len - 4u || (bytes & 3u) ||
        token < QWIFI_STA_DATA_FIRST_ID || token > QWIFI_STA_DATA_LAST_ID)
        return 0;
    uint32_t slot = token & (QWIFI_STA_DATA_SLOTS - 1u);
    /* A duplicate must never release a page that has already been reused. */
    if (!__atomic_compare_exchange_n(&g_qwifi_sta_data[slot].token, &token, UINT32_MAX,
                                     0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return 1;
    uint32_t status = qwifi_read_le32(tlv + 8u);
    if (!status)
        ++g_qwifi_sta_acked;
    else {
        ++g_qwifi_sta_failed;
        if ((status == 1u || status == 2u) && g_qwifi_sta_data[slot].epoch == g_qwifi_data_epoch)
            __atomic_store_n(&g_qwifi_sta_discard_epoch, g_qwifi_sta_data[slot].epoch, __ATOMIC_RELEASE);
    }
    g_qwifi_sta_last_status = status;
    __atomic_store_n(&g_qwifi_sta_data[slot].token, 0u, __ATOMIC_RELEASE);
    return 1;
}
