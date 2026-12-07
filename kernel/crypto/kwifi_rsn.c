#if defined(DIHOS_TLS_MODERN)
#include "net/dihos_tls_build.h"
#endif
#include "crypto/kwifi_rsn.h"
#include "crypto/kwifi_crypto.h"
#include "pci/pci_kernel_nic_probe.h"
#include "system/entropy.h"
#include <mbedtls/ccm.h>
#include <mbedtls/nist_kw.h>
#include <mbedtls/platform_util.h>
#include <string.h>

enum rsn_phase { OFF, WAIT_M1, WAIT_M3, INSTALL_PTK, WAIT_PTK, INSTALL_GTK, WAIT_GTK, KEYED, FAILED };
static struct {
    enum rsn_phase phase;
    uint8_t pmk[32], ptk[48], anonce[32], snonce[32];
    uint8_t candidate[48], candidate_nonce[32], m1_counter[8], m1_pending;
    uint8_t ap[6], sta[6], gtk[16], gtk_index, gtk_known[4], installed_gtk[4][16];
    uint8_t recv_counter[8], group_request[17], group_ack_pending, last_pair;
    uint64_t gtk_rsc;
    mbedtls_ccm_context data_ccm;
    uint8_t data_ccm_ready;
} rsn;

enum { KEY_PAIR = 0x08, KEY_INSTALL = 0x40, KEY_ACK = 0x80, KEY_MIC = 0x100,
       KEY_SECURE = 0x200, KEY_ENCRYPTED = 0x1000, KEY_FIXED = 99 };

/* Matches the RSNE advertised by the native STA association request. */
static const uint8_t station_rsn[] = {
    48,20,1,0,0,15,172,4,1,0,0,15,172,4,1,0,0,15,172,1,0,0
};

static unsigned be16(const uint8_t *p) { return (unsigned)p[0] << 8 | p[1]; }
static void put16(uint8_t *p, unsigned v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static int equal_secret(const uint8_t *a, const uint8_t *b, size_t n)
{
    unsigned diff = 0;
    for (size_t i = 0; i < n; ++i) diff |= a[i] ^ b[i];
    return diff == 0;
}

static void forget_data_cipher(void)
{
    if (rsn.data_ccm_ready) {
        mbedtls_ccm_free(&rsn.data_ccm);
        rsn.data_ccm_ready = 0;
    }
}

void kwifi_rsn_end(void)
{
    forget_data_cipher();
    mbedtls_platform_zeroize(&rsn, sizeof(rsn));
}

/* Serialized with handshake processing. Keep the packet number across
 * retries, key installs and reconnects, including failed DMA submissions. */
static uint64_t station_tx_pn;

uint32_t kwifi_rsn_seal_data(uint8_t *out, uint32_t cap, const uint8_t ap[6],
                             const uint8_t *eth, uint32_t len)
{
    enum { QOS_HEADER = 26, CCMP_HEADER = 8, TAG = 8 };
    static const uint8_t snap[] = {0xaa, 0xaa, 3, 0, 0, 0};
    if (!out || !eth || !ap || len < 14 || len > 1536 || cap < len + 36 ||
        rsn.phase != KEYED || memcmp(ap, rsn.ap, 6) || memcmp(eth + 6, rsn.sta, 6) ||
        eth[12] != 8 || (eth[13] != 0 && eth[13] != 6) ||
        station_tx_pn == UINT64_C(0xffffffffffff))
        return 0;

    if (!rsn.data_ccm_ready) {
        mbedtls_ccm_init(&rsn.data_ccm);
        if (mbedtls_ccm_setkey(&rsn.data_ccm, MBEDTLS_CIPHER_ID_AES, rsn.ptk + 32, 128)) {
            mbedtls_ccm_free(&rsn.data_ccm);
            return 0;
        }
        rsn.data_ccm_ready = 1;
    }
    uint64_t pn = ++station_tx_pn;
    uint8_t nonce[13] = {KWIFI_RSN_DATA_TID}, aad[24] = {0x88, 0x41};
    memset(out, 0, QOS_HEADER + CCMP_HEADER);
    out[0] = 0x88; /* QoS data, ToDS and Protected */
    out[1] = 0x41;
    memcpy(out + 4, rsn.ap, 6);
    memcpy(out + 10, rsn.sta, 6);
    memcpy(out + 16, eth, 6);
    out[22] = (uint8_t)(pn << 4);
    out[23] = (uint8_t)(pn >> 4);
    out[24] = KWIFI_RSN_DATA_TID;
    memcpy(aad + 2, out + 4, 18);
    aad[22] = KWIFI_RSN_DATA_TID; /* Sequence number is masked in AAD. */
    memcpy(nonce + 1, rsn.sta, 6);
    for (unsigned i = 0; i < 6; ++i)
        nonce[12 - i] = (uint8_t)(pn >> (8 * i));
    uint8_t *ccmp = out + QOS_HEADER;
    ccmp[0] = nonce[12];
    ccmp[1] = nonce[11];
    ccmp[3] = 0x20; /* ExtIV, pairwise key index 0 */
    for (unsigned i = 2; i < 6; ++i)
        ccmp[2 + i] = nonce[12 - i];

    uint8_t *body = ccmp + CCMP_HEADER;
    uint32_t body_len = sizeof(snap) + len - 12;
    memcpy(body, snap, sizeof(snap));
    memcpy(body + sizeof(snap), eth + 12, len - 12);
    int rc = mbedtls_ccm_encrypt_and_tag(&rsn.data_ccm, body_len, nonce, sizeof(nonce),
                                         aad, sizeof(aad), body, body, body + body_len, TAG);
    uint32_t air_len = QOS_HEADER + CCMP_HEADER + body_len + TAG;
    if (rc) {
        forget_data_cipher();
        mbedtls_platform_zeroize(out, air_len);
        return 0;
    }
    return air_len;
}

int kwifi_rsn_begin(const uint8_t msk[64])
{
    kwifi_rsn_end();
    if (!msk || !pci_kernel_wifi_get_bssid(rsn.ap) ||
        !pci_kernel_wifi_get_local_mac(rsn.sta) || !pci_kernel_wifi_ap_rsn())
        return 0;
    memcpy(rsn.pmk, msk, sizeof(rsn.pmk));
    rsn.phase = WAIT_M1;
    return 1;
}

static void ordered_pair(uint8_t *out, const uint8_t *a, const uint8_t *b, size_t size)
{
    int swap = memcmp(a,b,size) > 0;
    memcpy(out, swap ? b : a, size);
    memcpy(out + size, swap ? a : b, size);
}

static int send_key(const uint8_t *request, unsigned flags, int m2, const uint8_t *kck)
{
    uint8_t eth[14 + KEY_FIXED + sizeof(station_rsn)] = {0};
    uint8_t hash[20], *key = eth + 14;
    size_t len = KEY_FIXED + (m2 ? sizeof(station_rsn) : 0);
    memcpy(eth, rsn.ap, 6);
    memcpy(eth + 6, rsn.sta, 6);
    put16(eth + 12, 0x888e);
    key[0] = request[0];
    key[1] = 3;
    put16(key + 2, (unsigned)len - 4);
    key[4] = 2;
    put16(key + 5, flags | KEY_MIC | 2u);
    memcpy(key + 9, request + 9, 8);
    if (m2) {
        memcpy(key + 17, rsn.snonce, 32);
        put16(key + 97, sizeof(station_rsn));
        memcpy(key + KEY_FIXED, station_rsn, sizeof(station_rsn));
    }
    kwifi_hmac_sha1(kck, 16, key, (uint32_t)len, hash);
    memcpy(key + 81, hash, 16);
    mbedtls_platform_zeroize(hash,sizeof(hash));
    return pci_kernel_wifi_tx_l2_frame(eth, (uint32_t)(14 + len));
}

static int message_one(const uint8_t *key)
{
    static const uint8_t zeros[32] = {0};
    if (rsn.phase != WAIT_M1 && rsn.phase != WAIT_M3 && rsn.phase != KEYED) return 0;
    if (be16(key + 7) != 16 || !memcmp(key + 17, zeros, 32)) return 0;
    if (rsn.phase == KEYED && memcmp(key + 9, rsn.recv_counter, 8) <= 0) return 0;
    int same_nonce = rsn.m1_pending && !memcmp(key + 17, rsn.candidate_nonce, 32);
    if (rsn.m1_pending && (same_nonce || rsn.phase == WAIT_M3)) {
        int cmp = memcmp(key + 9, rsn.m1_counter, 8);
        if (cmp < 0 || (!cmp && !same_nonce)) return 0;
    }
    if (!same_nonce) {
        uint8_t context[76];
        if (dihos_entropy_fill(rsn.snonce,32) != 0) return 0;
        memcpy(rsn.candidate_nonce,key + 17,32);
        ordered_pair(context,rsn.ap,rsn.sta,6);
        ordered_pair(context + 12,rsn.candidate_nonce,rsn.snonce,32);
        kwifi_wpa_prf_sha1(rsn.pmk,32,"Pairwise key expansion",context,sizeof(context),rsn.candidate,sizeof(rsn.candidate));
    }
    memcpy(rsn.m1_counter,key + 9,8);
    rsn.m1_pending = 1;
    if (rsn.phase == WAIT_M1) rsn.phase = WAIT_M3;
    return send_key(key,KEY_PAIR,1,rsn.candidate);
}

static int parse_key_data(const uint8_t *data, size_t len, int pair, uint8_t gtk[16], uint8_t *index)
{
    const uint8_t *advertised = pci_kernel_wifi_ap_rsn();
    int seen_rsn = 0, seen_gtk = 0;
    while (len) {
        if (data[0] == 221 && (len == 1 || !data[1])) {
            for (size_t i = 1; i < len; ++i) if (data[i]) return 0;
            break;
        }
        if (len < 2 || data[1] > len - 2) return 0;
        size_t n = 2u + data[1];
        if (data[0] == 48) {
            if (seen_rsn || !advertised || advertised[1] != data[1] ||
                memcmp(data,advertised,n)) return 0;
            seen_rsn = 1;
        } else if (data[0] == 221 && n >= 6 && !memcmp(data + 2,"\x00\x0f\xac\x01",4)) {
            if (seen_gtk || n != 24) return 0;
            *index = data[6] & 3u;
            memcpy(gtk,data + 8,16);
            seen_gtk = 1;
        }
        data += n;
        len -= n;
    }
    return seen_gtk && (!pair || seen_rsn);
}

int kwifi_rsn_receive(const uint8_t *key, size_t len)
{
    uint8_t micbuf[1024], digest[20], gtk[16] = {0}, index = 0;
    size_t plain_len = 0;
    if (!key || rsn.phase == OFF || rsn.phase == FAILED || len < KEY_FIXED || len > sizeof(micbuf) ||
        key[0] < 1 || key[0] > 3 || key[1] != 3 || key[4] != 2 ||
        be16(key + 2) != len - 4 || be16(key + 97) != len - KEY_FIXED) return 0;
    unsigned info = be16(key + 5);
    if (info == (2u | KEY_PAIR | KEY_ACK)) return message_one(key);
    int pair = (info & KEY_PAIR) != 0;
    unsigned required = 2u | KEY_ACK | KEY_MIC | KEY_SECURE | KEY_ENCRYPTED;
    if (pair) required |= KEY_PAIR | KEY_INSTALL;
    if (info != required || rsn.phase < WAIT_M3 ||
        (!pair && rsn.phase != KEYED && !rsn.group_ack_pending) ||
        (pair && be16(key + 7) != 16)) return 0;
    int candidate = pair && rsn.m1_pending && !memcmp(key + 17,rsn.candidate_nonce,32);
    if (candidate && rsn.phase != KEYED && rsn.phase != WAIT_M3) return 0;
    if (candidate && memcmp(key + 9,rsn.m1_counter,8) <= 0) return 0;
    if (!candidate && (rsn.phase == WAIT_M3 || (pair && memcmp(key + 17,rsn.anonce,32)))) return 0;
    int cmp = memcmp(key + 9,rsn.recv_counter,8);
    if (cmp < 0 || (!cmp && (candidate || pair != rsn.last_pair))) return 0;
    const uint8_t *ptk = candidate ? rsn.candidate : rsn.ptk;
    memcpy(micbuf,key,len);
    memset(micbuf + 81,0,16);
    kwifi_hmac_sha1(ptk,16,micbuf,(uint32_t)len,digest);
    int mic_ok = equal_secret(digest,key + 81,16);
    mbedtls_platform_zeroize(digest,sizeof(digest));
    if (!mic_ok) return 0;
    mbedtls_nist_kw_context ctx;
    mbedtls_nist_kw_init(&ctx);
    int rc = mbedtls_nist_kw_setkey(&ctx,MBEDTLS_CIPHER_ID_AES,ptk + 16,128,0);
    if (!rc) rc = mbedtls_nist_kw_unwrap(&ctx,MBEDTLS_KW_MODE_KW,key + KEY_FIXED,
                                           len - KEY_FIXED,micbuf,&plain_len,sizeof(micbuf));
    mbedtls_nist_kw_free(&ctx);
    int valid = !rc && parse_key_data(micbuf,plain_len,pair,gtk,&index);
    mbedtls_platform_zeroize(micbuf,sizeof(micbuf));
    int same = index == rsn.gtk_index && equal_secret(gtk,rsn.gtk,16);
    if (!valid || (!candidate && !same && (pair || !cmp || rsn.phase != KEYED)))
        goto out;
    /* Reject a request to reuse one GTK in two hardware slots with distinct
     * replay counters. Rekeys normally use fresh material and rotate slots. */
    for (unsigned i = 0; i < 4; ++i)
        if (i != index && rsn.gtk_known[i] && equal_secret(rsn.installed_gtk[i],gtk,16))
            goto out;
    if (pair && !send_key(key,KEY_SECURE | KEY_PAIR,0,ptk)) goto out;
    if (!pair) {
        memcpy(rsn.group_request,key,sizeof(rsn.group_request));
        rsn.group_ack_pending = 1;
    }
    memcpy(rsn.recv_counter,key + 9,8);
    rsn.last_pair = pair;
    if (candidate || !same) {
        rsn.gtk_index = index;
        memcpy(rsn.gtk,gtk,16);
        rsn.gtk_rsc = 0;
        for (unsigned i = 0; i < 6; ++i) rsn.gtk_rsc |= (uint64_t)key[65+i] << (8*i);
        if (candidate) {
            forget_data_cipher();
            memcpy(rsn.ptk,ptk,sizeof(rsn.ptk));
            memcpy(rsn.anonce,rsn.candidate_nonce,sizeof(rsn.anonce));
            mbedtls_platform_zeroize(rsn.candidate,sizeof(rsn.candidate));
            rsn.m1_pending = 0;
            rsn.phase = INSTALL_PTK;
        } else if (!rsn.gtk_known[index] || !equal_secret(gtk,rsn.installed_gtk[index],16))
            rsn.phase = INSTALL_GTK;
    }
    mbedtls_platform_zeroize(gtk,sizeof(gtk));
    return 1;
out:
    mbedtls_platform_zeroize(gtk,sizeof(gtk));
    return 0;
}

int kwifi_rsn_poll(void)
{
    if (rsn.phase == INSTALL_PTK &&
        pci_kernel_wifi_install_key(0,PCI_KERNEL_WIFI_KEY_PAIRWISE,PCI_KERNEL_WIFI_CIPHER_CCMP,rsn.ptk+32,16,0))
        rsn.phase = WAIT_PTK;
    if (rsn.phase == WAIT_PTK || rsn.phase == WAIT_GTK) {
        int result = pci_kernel_wifi_key_result();
        if (result < 0) rsn.phase = FAILED;
        else if (result && rsn.phase == WAIT_PTK) {
            unsigned index = rsn.gtk_index;
            rsn.phase = rsn.gtk_known[index] && equal_secret(rsn.gtk,rsn.installed_gtk[index],16)
                        ? KEYED : INSTALL_GTK;
        }
        else if (result) {
            rsn.gtk_known[rsn.gtk_index] = 1;
            memcpy(rsn.installed_gtk[rsn.gtk_index],rsn.gtk,16);
            rsn.phase = KEYED;
        }
    }
    if (rsn.phase == INSTALL_GTK &&
        pci_kernel_wifi_install_key(rsn.gtk_index,PCI_KERNEL_WIFI_KEY_GROUP,PCI_KERNEL_WIFI_CIPHER_CCMP,
                                    rsn.gtk,16,rsn.gtk_rsc))
        rsn.phase = WAIT_GTK;
    if (rsn.phase == KEYED && rsn.group_ack_pending &&
        send_key(rsn.group_request,KEY_SECURE,0,rsn.ptk))
        rsn.group_ack_pending = 0;
    return rsn.phase == FAILED ? -1 : rsn.phase == KEYED;
}
