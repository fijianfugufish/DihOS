#include "net/knet_usb.h"
#include "net/knet_link.h"
#if defined(KNET_NATIVE_WIFI)
#include "wifi/kwifi.h"
#include "net/knet_wifi.h"
#include "pci/pci_kernel_nic_probe.h"
#endif
#include "system/kwork.h"
#include "usb/usbh.h"
#include "terminal/terminal_api.h"
#include "kwrappers/string.h"
#include "system/dihos_time.h"
#include "bearssl.h"
#include "asm/asm.h"
#include "system/entropy.h"
#include "net/tls_verify.h"
#include "net/tcp_receive.h"
#include "net/http_limits.h"
#if defined(DIHOS_TLS_MODERN)
#include "net/knet_tls.h"
#endif
#include "tls_roots.inc"

#define KNET_ETH_TYPE_IPV4 0x0800u
#define KNET_ETH_TYPE_ARP 0x0806u
#define KNET_IP_PROTO_UDP 17u
#define KNET_IP_PROTO_TCP 6u
#define KNET_DHCP_CLIENT_PORT 68u
#define KNET_DHCP_SERVER_PORT 67u
#define KNET_DHCP_MAGIC 0x63825363u
#define KNET_DHCP_XID 0x4449484Fu /* DIHO */

static knet_usb_status g_knet;
static uint32_t g_stream_stopped;
#include "knet_receive.inc"
static knet_stream_sink g_stream_sink;static void *g_stream_context;
void knet_usb_set_stream_sink(knet_stream_sink sink,void *ctx) {g_stream_sink=sink;g_stream_context=ctx;if(sink)g_stream_stopped=0;}
typedef struct knet_dns_cache_entry
{
    char host[128];
    uint32_t ip;
} knet_dns_cache_entry;
static knet_dns_cache_entry g_dns_cache[8];
static uint32_t g_dns_cache_next;
static uint16_t g_dns_id = 0xD105u;
static uint16_t g_dns_port = 49152u;
static uint8_t g_tx[1536];
static uint8_t g_rx[32768];
static uint16_t g_ip_id = 1u;
static uint16_t g_tcp_port = 49152u;
static uint32_t g_tcp_sequence = 0x44494831u;

#if !defined(DIHOS_TLS_MODERN)
static br_ssl_client_context g_tls_client;
static br_x509_minimal_context g_tls_x509;
static dihos_tls_verifier g_tls_verifier;
#endif
static uint32_t g_fetch_tls_verified;
uint32_t knet_usb_tls_verified(void){return __atomic_load_n(&g_fetch_tls_verified,__ATOMIC_ACQUIRE);}
#if !defined(DIHOS_TLS_MODERN)
static uint8_t g_tls_iobuf[BR_SSL_BUFSIZE_BIDI];
static uint8_t g_tls_pending[2048];
#endif
static uint8_t *g_fetch_output;
static uint32_t g_fetch_capacity;
static uint32_t g_fetch_size;
static uint8_t g_fetch_truncated;
static volatile uint32_t *g_fetch_cancelled;
static volatile uint32_t g_fetch_busy;
static uint64_t g_fetch_deadline;
static volatile uint32_t g_worker_quiet;
static char g_fetch_error[128];
static const char *g_fetch_phase="network";
static uint32_t g_fetch_tcp_packets,g_fetch_noncontiguous;
const char *knet_usb_last_fetch_error(void) { return g_fetch_error; }
static void knet_record_error(const char *text)
{
    uint32_t n=0;
    while(text&&text[n]&&n+1u<sizeof(g_fetch_error)){g_fetch_error[n]=text[n];++n;}
    g_fetch_error[n]=0;
}
static void knet_record_tls_error(const char *prefix,uint32_t code)
{
    knet_record_error(prefix);
    uint32_t n=0;while(g_fetch_error[n])++n;
    char digits[10];uint32_t count=0;
    do {digits[count++]=(char)('0'+code%10u);code/=10u;} while(code&&count<sizeof digits);
    while(count&&n+1u<sizeof g_fetch_error)g_fetch_error[n++]=digits[--count];
    g_fetch_error[n]=0;
}
static void knet_error_append(const char *text,uint32_t value)
{
    uint32_t n=0;while(g_fetch_error[n])++n;
    while(*text && n+1u<sizeof(g_fetch_error))g_fetch_error[n++]=*text++;
    char digits[10];uint32_t count=0;
    do{digits[count++]=(char)('0'+value%10u);value/=10u;}while(value && count<sizeof(digits));
    while(count && n+1u<sizeof(g_fetch_error))g_fetch_error[n++]=digits[--count];g_fetch_error[n]=0;
}
static void knet_record_timeout(void)
{
    knet_record_error(g_fetch_phase);
    knet_error_append(" timeout; bytes=",g_fetch_size);
    knet_error_append(" tcp=",g_fetch_tcp_packets);
    knet_error_append(" gaps/dups=",g_fetch_noncontiguous);
#if defined(DIHOS_TLS_MODERN)
    int code=knet_tls_last_error();knet_error_append(" tls=",code<0?(uint32_t)-(int64_t)code:(uint32_t)code);
#else
    knet_error_append(" tls=",br_ssl_engine_last_error(&g_tls_client.eng));
#endif
}

static uint64_t knet_now_ms(void);
static uint32_t g_dhcp_xid = KNET_DHCP_XID;
static uint16_t g_dhcp_discover_secs;
#if defined(KNET_NATIVE_WIFI)
static uint64_t g_wifi_discover_started;
static int g_wifi_discover_unicast;
static uint32_t g_wifi_rejected_hint_epoch;
#endif

static uint32_t dhcp_reply_wait_seconds(uint32_t attempt)
{
#if defined(KNET_NATIVE_WIFI)
    if (knet_link_is_wifi())
        return 2u << (attempt < 2u ? attempt : 2u);
#else
    (void)attempt;
#endif
    return 1u;
}

static uint8_t knet_fetch_cancelled(void)
{
    if (g_fetch_cancelled)
        asm_dma_invalidate_range((const void *)g_fetch_cancelled, sizeof(*g_fetch_cancelled));
    return g_stream_stopped || (g_fetch_cancelled && __atomic_load_n(g_fetch_cancelled, __ATOMIC_ACQUIRE)) ||
           (g_fetch_deadline && knet_now_ms() >= g_fetch_deadline);
}

static void knet_response_emit(const uint8_t *data, uint32_t len)
{
    if (!data || !len)
        return;
    if (g_fetch_output)
    {
        uint32_t room = g_fetch_size < g_fetch_capacity ? g_fetch_capacity - g_fetch_size : 0u;
        uint32_t take = len < room ? len : room;
        if (take) {
            if(g_stream_sink) g_stream_stopped=g_stream_sink(data,take,g_stream_context)!=0;
            else memcpy(g_fetch_output + g_fetch_size, data, take);
        }
        g_fetch_size += take;
        if (take != len)
            g_fetch_truncated = 1u;
        return;
    }
    while (len)
    {
        char chunk[257];
        uint32_t take = len > 256u ? 256u : len;
        memcpy(chunk, data, take);
        chunk[take] = 0;
        terminal_print_inline(chunk);
        data += take;
        len -= take;
    }
}

static uint8_t knet_log_enabled(void)
{
    return __atomic_load_n(&g_worker_quiet, __ATOMIC_ACQUIRE) == 0u;
}
static void knet_log_print(const char *text) { if (knet_log_enabled()) terminal_print(text); }
static void knet_log_inline(const char *text) { if (knet_log_enabled()) terminal_print_inline(text); }
static void knet_log_success(const char *text) { if (knet_log_enabled()) terminal_success(text); }
static void knet_log_warn(const char *text) { if (knet_log_enabled()) terminal_warn(text); }
static void knet_log_error(const char *text) { knet_record_error(text);if (knet_log_enabled()) terminal_error(text); }
static void knet_log_hex32(uint32_t value) { if (knet_log_enabled()) terminal_print_inline_hex32(value); }
static void knet_log_flush(void) { if (knet_log_enabled()) terminal_flush_log(); }

#define terminal_print knet_log_print
#define terminal_print_inline knet_log_inline
#define terminal_success knet_log_success
#define terminal_warn knet_log_warn
#define terminal_error knet_log_error
#define terminal_print_inline_hex32 knet_log_hex32
#define terminal_flush_log knet_log_flush

static uint64_t knet_now_ms(void)
{
#if defined(DIHOS_ARCH_AARCH64)
    uint64_t counter;
    uint64_t frequency;
    __asm__ volatile("mrs %0, cntvct_el0" : "=r"(counter));
    __asm__ volatile("mrs %0, cntfrq_el0" : "=r"(frequency));
    if (frequency)
        return (counter / frequency) * 1000u +
               ((counter % frequency) * 1000u) / frequency;
#endif
    return (dihos_time_ticks() * 1000u) / DIHOS_TIME_TICKS_PER_SECOND;
}

#if defined(KNET_NATIVE_WIFI)
/* Synchronous TCP owns the network loop. Reap WMI completions (and return
 * HTC credits) while waiting for packets and between outgoing segments. */
static void knet_tcp_service_wifi(void)
{
    static uint64_t next_poll;
    if (!knet_link_is_wifi()) return;
    uint64_t now = knet_now_ms();
    if (now < next_poll) return;
    next_poll = now + 20u;
    kwifi_poll_native_auth();
}
#else
#define knet_tcp_service_wifi() ((void)0)
#endif

static void knet_copy(char *dst, uint32_t cap, const char *src)
{
    uint32_t i = 0u;
    if (!dst || !cap)
        return;
    if (!src)
        src = "";
    while (src[i] && i + 1u < cap)
    {
        dst[i] = src[i];
        ++i;
    }
    dst[i] = 0;
}

static int knet_starts_with(const char *text, const char *prefix)
{
    if (!text || !prefix)
        return 0;
    while (*prefix)
    {
        if (*text++ != *prefix++)
            return 0;
    }
    return 1;
}

static int knet_text_equal(const char *a, const char *b)
{
    if (!a || !b)
        return 0;
    while (*a && *a == *b)
    {
        ++a;
        ++b;
    }
    return *a == 0 && *b == 0;
}

static void put_be16(uint8_t *p, uint16_t v)
{
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)v;
}

static void put_be32(uint8_t *p, uint32_t v)
{
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)(v >> 16);
    p[2] = (uint8_t)(v >> 8);
    p[3] = (uint8_t)v;
}

static uint16_t get_be16(const uint8_t *p)
{
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static uint32_t get_be32(const uint8_t *p)
{
    return ((uint32_t)p[0] << 24) |
           ((uint32_t)p[1] << 16) |
           ((uint32_t)p[2] << 8) |
           (uint32_t)p[3];
}

static uint16_t ip_checksum(const uint8_t *data, uint32_t len)
{
    uint32_t sum = 0u;
    while (len > 1u)
    {
        sum += get_be16(data);
        data += 2u;
        len -= 2u;
    }
    if (len)
        sum += ((uint16_t)data[0] << 8);
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

static uint16_t udp_ipv4_checksum(uint32_t src_ip,
                                  uint32_t dst_ip,
                                  const uint8_t *udp,
                                  uint16_t udp_len)
{
    uint32_t sum = 0u;
    uint32_t len = udp_len;

    sum += (src_ip >> 16) & 0xFFFFu;
    sum += src_ip & 0xFFFFu;
    sum += (dst_ip >> 16) & 0xFFFFu;
    sum += dst_ip & 0xFFFFu;
    sum += KNET_IP_PROTO_UDP;
    sum += udp_len;

    while (len > 1u)
    {
        sum += get_be16(udp);
        udp += 2u;
        len -= 2u;
    }
    if (len)
        sum += ((uint16_t)udp[0] << 8);
    while (sum >> 16)
        sum = (sum & 0xFFFFu) + (sum >> 16);
    return (uint16_t)~sum;
}

static void print_dec_inline(uint32_t value)
{
    char tmp[10];
    char buf[11];
    uint32_t len = 0u;
    uint32_t out = 0u;

    if (value == 0u)
    {
        terminal_print_inline("0");
        return;
    }

    while (value && len < sizeof(tmp))
    {
        tmp[len++] = (char)('0' + (value % 10u));
        value /= 10u;
    }
    while (len && out + 1u < sizeof(buf))
        buf[out++] = tmp[--len];
    buf[out] = 0;
    terminal_print_inline(buf);
}

static void print_ip_inline(uint32_t ip)
{
    print_dec_inline((ip >> 24) & 0xFFu);
    terminal_print_inline(".");
    print_dec_inline((ip >> 16) & 0xFFu);
    terminal_print_inline(".");
    print_dec_inline((ip >> 8) & 0xFFu);
    terminal_print_inline(".");
    print_dec_inline(ip & 0xFFu);
}

static uint32_t g_auto_phase, g_auto_attempts;
enum { DHCP_IDLE, DHCP_DISCOVER, DHCP_SELECT, DHCP_CONFIRM_PREVIOUS };
static uint32_t g_auto_tx_ok, g_auto_rx_frames;
static uint64_t g_auto_deadline, g_auto_renew, g_auto_dispatch;

static int knet_refresh_link(void)
{
    uint8_t online = knet_link_online() ? 1u : 0u;
#if defined(KNET_NATIVE_WIFI)
    static uint32_t generation;
    if (generation != knet_link_generation()) {
        generation = knet_link_generation();
        memset(&g_knet, 0, sizeof(g_knet));
        memset(g_dns_cache, 0, sizeof(g_dns_cache));
        g_dns_cache_next = 0u;
        g_auto_phase = 0u;
        g_auto_renew = 0u;
        g_auto_deadline = 0u;
    }
#endif
    g_knet.link_online = online;
    if (!g_knet.link_online)
    {
        knet_copy(g_knet.detail, sizeof(g_knet.detail), "Ethernet offline");
        return -1;
    }
    if (knet_link_get_mac(g_knet.mac) != 0)
    {
        knet_copy(g_knet.detail, sizeof(g_knet.detail), "Ethernet MAC unavailable");
        return -1;
    }
    return 0;
}

static uint32_t build_udp_ipv4(uint8_t *out,
                               const uint8_t dst_mac[6],
                               uint32_t src_ip,
                               uint32_t dst_ip,
                               uint16_t src_port,
                               uint16_t dst_port,
                               const uint8_t *payload,
                               uint16_t payload_len)
{
    uint16_t ip_len = (uint16_t)(20u + 8u + payload_len);
    uint16_t frame_len = (uint16_t)(14u + ip_len);
    for (uint32_t i = 0u; i < 6u; ++i)
        out[i] = dst_mac[i];
    for (uint32_t i = 0u; i < 6u; ++i)
        out[6u + i] = g_knet.mac[i];
    put_be16(out + 12u, KNET_ETH_TYPE_IPV4);

    out[14u] = 0x45u;
    out[15u] = 0u;
    put_be16(out + 16u, ip_len);
    put_be16(out + 18u, 0u);
    put_be16(out + 20u, 0u);
    out[22u] = 64u;
    out[23u] = KNET_IP_PROTO_UDP;
    put_be16(out + 24u, 0u);
    put_be32(out + 26u, src_ip);
    put_be32(out + 30u, dst_ip);
    put_be16(out + 24u, ip_checksum(out + 14u, 20u));

    put_be16(out + 34u, src_port);
    put_be16(out + 36u, dst_port);
    put_be16(out + 38u, (uint16_t)(8u + payload_len));
    put_be16(out + 40u, 0u);
    memcpy(out + 42u, payload, payload_len);
    {
        uint16_t udp_sum = udp_ipv4_checksum(src_ip, dst_ip, out + 34u, (uint16_t)(8u + payload_len));
        put_be16(out + 40u, udp_sum ? udp_sum : 0xFFFFu);
    }

    if (frame_len < 60u)
    {
        for (uint32_t i = frame_len; i < 60u; ++i)
            out[i] = 0u;
        frame_len = 60u;
    }
    return frame_len;
}

static uint32_t build_dhcp(uint8_t *out, uint8_t msg_type, uint32_t requested_ip, uint32_t server_id,
                           int unicast_reply)
{
    uint32_t p = 0u;
    for (uint32_t i = 0u; i < 548u; ++i)
        out[i] = 0u;

    out[0] = 1u; /* BOOTREQUEST */
    out[1] = 1u; /* Ethernet */
    out[2] = 6u;
    out[3] = 0u;
    put_be32(out + 4u, g_dhcp_xid);
    put_be16(out + 8u, g_dhcp_discover_secs);
    put_be16(out + 10u, unicast_reply ? 0u : 0x8000u);
    for (uint32_t i = 0u; i < 6u; ++i)
        out[28u + i] = g_knet.mac[i];
    put_be32(out + 236u, KNET_DHCP_MAGIC);

    p = 240u;
    out[p++] = 53u;
    out[p++] = 1u;
    out[p++] = msg_type;
    out[p++] = 61u;
    out[p++] = 7u;
    out[p++] = 1u; /* Ethernet client identifier. */
    for (uint32_t i = 0u; i < 6u; ++i)
        out[p++] = g_knet.mac[i];
    out[p++] = 12u;
    out[p++] = 5u;
    out[p++] = 'd';
    out[p++] = 'i';
    out[p++] = 'h';
    out[p++] = 'o';
    out[p++] = 's';
    out[p++] = 55u;
    out[p++] = 4u;
    out[p++] = 1u;  /* subnet */
    out[p++] = 3u;  /* router */
    out[p++] = 6u;  /* dns */
    out[p++] = 15u; /* domain */
    if (requested_ip)
    {
        out[p++] = 50u;
        out[p++] = 4u;
        put_be32(out + p, requested_ip);
        p += 4u;
    }
    if (server_id)
    {
        out[p++] = 54u;
        out[p++] = 4u;
        put_be32(out + p, server_id);
        p += 4u;
    }
    out[p++] = 57u;
    out[p++] = 2u;
    put_be16(out + p, 1500u);
    p += 2u;
    out[p++] = 255u;
    if (p < 300u)
        p = 300u;
    return p;
}

typedef struct dhcp_parse_result
{
    uint8_t msg_type;
    uint32_t yiaddr;
    uint32_t server_id;
    uint32_t mask;
    uint32_t router;
    uint32_t dns;
    uint32_t lease_seconds;
} dhcp_parse_result;

static dhcp_parse_result g_auto_offer;

#if defined(KNET_NATIVE_WIFI)
static uint32_t dhcp_wifi_previous(uint32_t epoch)
{
    if (!epoch || epoch == g_wifi_rejected_hint_epoch || !knet_link_is_wifi()) return 0u;
    uint32_t previous = knet_wifi_previous_ipv4(g_knet.mac);
    if (previous) {
        pci_kernel_wifi_retry_data_tx(epoch);
        terminal_print_inline("net: DHCP confirming previous address ");
        print_ip_inline(previous);
        terminal_print("");
    }
    return previous;
}
#endif


static int parse_dhcp_packet(const uint8_t *frame, uint32_t len, dhcp_parse_result *out)
{
    uint32_t ip_off = 14u;
    uint32_t udp_off;
    uint32_t dhcp_off;
    uint32_t opts;
    uint32_t end;

    if (!frame || !out || len < 14u + 20u + 8u + 240u)
        return -1;
    if (get_be16(frame + 12u) != KNET_ETH_TYPE_IPV4)
        return -1;
    if ((frame[ip_off] >> 4) != 4u || (frame[ip_off] & 15u) < 5u ||
        frame[ip_off + 9u] != KNET_IP_PROTO_UDP || (get_be16(frame + ip_off + 6u) & 0x3fffu))
        return -1;
    udp_off = ip_off + ((uint32_t)(frame[ip_off] & 0x0Fu) * 4u);
    uint32_t ip_end = ip_off + get_be16(frame + ip_off + 2u);
    if (ip_end > len || udp_off + 8u + 240u > ip_end)
        return -1;
    end = udp_off + get_be16(frame + udp_off + 4u);
    if (end > ip_end || end < udp_off + 8u + 240u ||
        get_be16(frame + udp_off) != KNET_DHCP_SERVER_PORT ||
        get_be16(frame + udp_off + 2u) != KNET_DHCP_CLIENT_PORT)
        return -1;
    dhcp_off = udp_off + 8u;
    if (frame[dhcp_off] != 2u || frame[dhcp_off + 1u] != 1u || frame[dhcp_off + 2u] != 6u ||
        get_be32(frame + dhcp_off + 4u) != g_dhcp_xid || memcmp(frame + dhcp_off + 28u, g_knet.mac, 6))
        return -1;
    if (get_be32(frame + dhcp_off + 236u) != KNET_DHCP_MAGIC)
        return -1;

    memset(out, 0, sizeof(*out));
    out->yiaddr = get_be32(frame + dhcp_off + 16u);
    opts = dhcp_off + 240u;
    while (opts + 1u < end)
    {
        uint8_t opt = frame[opts++];
        uint8_t opt_len;
        if (opt == 0u)
            continue;
        if (opt == 255u)
            break;
        if (opts >= end)
            break;
        opt_len = frame[opts++];
        if (opts + opt_len > end)
            return -1;
        if (opt == 53u && opt_len >= 1u)
            out->msg_type = frame[opts];
        else if (opt == 54u && opt_len >= 4u)
            out->server_id = get_be32(frame + opts);
        else if (opt == 1u && opt_len >= 4u)
            out->mask = get_be32(frame + opts);
        else if (opt == 3u && opt_len >= 4u)
            out->router = get_be32(frame + opts);
        else if (opt == 6u && opt_len >= 4u)
            out->dns = get_be32(frame + opts);
        if (opt == 51u && opt_len == 4u) out->lease_seconds = get_be32(frame + opts);
        opts += opt_len;
    }
    return out->msg_type ? 0 : -1;
}

static int dhcp_send(uint8_t msg_type, uint32_t requested_ip, uint32_t server_id, uint32_t attempt)
{
    static const uint8_t bcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    uint8_t dhcp[548];
    int unicast_reply = 0;
    if (msg_type == 1u)
        g_dhcp_discover_secs = 0u;
#if defined(KNET_NATIVE_WIFI)
    unicast_reply = knet_link_is_wifi() && attempt < 2u;
    if (knet_link_is_wifi() && msg_type == 1u) {
        uint64_t now = knet_now_ms();
        g_wifi_discover_unicast = unicast_reply;
        if (attempt == 0u)
            g_wifi_discover_started = now;
        if (attempt == 1u)
            pci_kernel_wifi_retry_data_tx(knet_wifi_epoch());
        uint64_t elapsed = (now - g_wifi_discover_started) / 1000u;
        /* A selecting REQUEST repeats the secs field of its DISCOVER. */
        g_dhcp_discover_secs = (uint16_t)(elapsed > 65535u ? 65535u : elapsed);
    }
    if (msg_type == 3u && !server_id) {
        g_dhcp_discover_secs = 0;
        unicast_reply = 0;
    } else if (msg_type == 3u && !g_wifi_discover_unicast)
        unicast_reply = 0;
#else
    (void)attempt;
#endif
    uint32_t dhcp_len = build_dhcp(dhcp, msg_type, requested_ip, server_id, unicast_reply);
    uint32_t frame_len = build_udp_ipv4(g_tx, bcast, 0u, 0xFFFFFFFFu,
                                        KNET_DHCP_CLIENT_PORT, KNET_DHCP_SERVER_PORT,
                                        dhcp, (uint16_t)dhcp_len);
    return knet_link_send_frame(g_tx, frame_len);
}

#if defined(KNET_NATIVE_WIFI)
static int dhcp_wifi_link_changed(uint32_t epoch)
{
    if (knet_link_online() && knet_link_is_wifi() && knet_wifi_epoch() == epoch)
        return 0;
    (void)knet_refresh_link();
    knet_copy(g_knet.detail, sizeof(g_knet.detail), "Wi-Fi link changed during DHCP");
    terminal_warn(g_knet.detail);
    return 1;
}
#endif

enum { DHCP_WAIT_LINK_CHANGED = -2, DHCP_WAIT_NAK = -3 };

static int dhcp_wait(uint8_t want_type, dhcp_parse_result *out, uint32_t rounds, uint32_t wifi_epoch,
                     uint32_t expected_ip, uint32_t expected_server)
{
    uint32_t frames = 0u;
    uint32_t ipv4 = 0u;
    uint32_t udp = 0u;
    uint32_t udp68 = 0u;
    uint32_t bootp = 0u;
    uint32_t xid_bad = 0u;
    uint32_t magic_bad = 0u;
    uint32_t type_seen = 0u;
    uint32_t last_len = 0u;
    uint16_t last_eth = 0u;
    uint16_t last_udp_src = 0u;
    uint16_t last_udp_dst = 0u;
    uint32_t last_src_ip = 0u;
    uint32_t usb_polls = 0u;
    uint32_t scanned = 0u;
    uint64_t wait_started = knet_now_ms();
    uint64_t deadline = wait_started + (uint64_t)(rounds ? rounds : 1u) * 1000u;
#if defined(KNET_NATIVE_WIFI)
    uint64_t next_auth_poll = wait_started;
#else
    (void)wifi_epoch;
#endif

    /* Synthetic receive is nonblocking: empty polls must not consume the USB
     * poll budget before a response has had time to arrive. The wall-clock
     * deadline and cancellation still bound every wait. */
    while (!knet_fetch_cancelled() && (knet_link_is_polled() || scanned < 256u))
    {
        uint64_t now = knet_now_ms();
        if (now >= deadline) break;
#if defined(KNET_NATIVE_WIFI)
        /* A synchronous DHCP command can own the UI core for several seconds.
         * Service firmware control events and EAPOL rekeys as well as data RX. */
        if (wifi_epoch && now >= next_auth_poll) {
            next_auth_poll = now + 20u;
            kwifi_poll_native_auth();
            if (dhcp_wifi_link_changed(wifi_epoch)) return DHCP_WAIT_LINK_CHANGED;
        }
#endif
        uint32_t got = 0u;
        uint8_t from_pending = knet_link_pending_frames() ? 1u : 0u;
        ++scanned;
        if (knet_receive_frame(g_rx, sizeof(g_rx), &got) == 0)
        {
            dhcp_parse_result r;
            frames++;
            last_len = got;
            if (got >= 14u)
                last_eth = get_be16(g_rx + 12u);
            if (got >= 14u + 20u && last_eth == KNET_ETH_TYPE_IPV4 && (g_rx[14u] >> 4) == 4u)
                ++ipv4;
            if (got >= 14u + 20u + 8u && last_eth == KNET_ETH_TYPE_IPV4 &&
                (g_rx[14u] >> 4) == 4u && g_rx[23u] == KNET_IP_PROTO_UDP)
            {
                uint32_t udp_off = 14u + ((uint32_t)(g_rx[14u] & 0x0Fu) * 4u);
                udp++;
                last_src_ip = get_be32(g_rx + 26u);
                if (udp_off + 8u <= got)
                {
                    uint32_t dhcp_off = udp_off + 8u;
                    last_udp_src = get_be16(g_rx + udp_off);
                    last_udp_dst = get_be16(g_rx + udp_off + 2u);
                    if (last_udp_dst == KNET_DHCP_CLIENT_PORT)
                        udp68++;
                    if (last_udp_src == KNET_DHCP_SERVER_PORT && last_udp_dst == KNET_DHCP_CLIENT_PORT &&
                        dhcp_off + 240u <= got && g_rx[dhcp_off] == 2u)
                    {
                        bootp++;
                        if (get_be32(g_rx + dhcp_off + 4u) != g_dhcp_xid)
                            xid_bad++;
                        else if (get_be32(g_rx + dhcp_off + 236u) != KNET_DHCP_MAGIC)
                            magic_bad++;
                    }
                }
            }
            if (parse_dhcp_packet(g_rx, got, &r) == 0) {
                type_seen = r.msg_type;
                int server_ok = r.server_id && (!expected_server || r.server_id == expected_server);
                if (r.msg_type == 6u && want_type == 5u && server_ok) return DHCP_WAIT_NAK;
                if (r.msg_type == want_type && server_ok && r.yiaddr &&
                    (!expected_ip || r.yiaddr == expected_ip)) {
#if defined(KNET_NATIVE_WIFI)
                    if (wifi_epoch && dhcp_wifi_link_changed(wifi_epoch)) return DHCP_WAIT_LINK_CHANGED;
#endif
                    *out = r;
                    return 0;
                }
            }
        }
        if (!from_pending)
            ++usb_polls;
    }
    terminal_print_inline("net: DHCP wait saw frames=");
    print_dec_inline(frames);
    terminal_print_inline(" ipv4=");
    print_dec_inline(ipv4);
    terminal_print_inline(" udp=");
    print_dec_inline(udp);
    terminal_print_inline(" udp68=");
    print_dec_inline(udp68);
    terminal_print_inline(" bootp=");
    print_dec_inline(bootp);
    terminal_print_inline(" xid_bad=");
    print_dec_inline(xid_bad);
    terminal_print_inline(" magic_bad=");
    print_dec_inline(magic_bad);
    terminal_print_inline(" type=");
    print_dec_inline(type_seen);
    terminal_print_inline(" last_len=");
    print_dec_inline(last_len);
    terminal_print_inline(" last_src=");
    print_ip_inline(last_src_ip);
    terminal_print_inline(" last_eth=");
    terminal_print_inline_hex32(last_eth);
    terminal_print_inline(" last_udp_src=");
    terminal_print_inline_hex32(last_udp_src);
    terminal_print_inline(" last_udp_dst=");
    terminal_print_inline_hex32(last_udp_dst);
    terminal_print_inline(" usb_polls=");
    print_dec_inline(usb_polls);
    terminal_print_inline(" scanned=");
    print_dec_inline(scanned);
    terminal_print_inline(" wait_ms=");
    print_dec_inline((uint32_t)(knet_now_ms() - wait_started));
    terminal_print("");
    return -1;
}

static int arp_send_request(uint32_t target_ip)
{
    static const uint8_t bcast[6] = {0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu, 0xFFu};
    for (uint32_t i = 0u; i < 6u; ++i)
        g_tx[i] = bcast[i];
    for (uint32_t i = 0u; i < 6u; ++i)
        g_tx[6u + i] = g_knet.mac[i];
    put_be16(g_tx + 12u, KNET_ETH_TYPE_ARP);
    put_be16(g_tx + 14u, 1u); /* Ethernet */
    put_be16(g_tx + 16u, KNET_ETH_TYPE_IPV4);
    g_tx[18u] = 6u;
    g_tx[19u] = 4u;
    put_be16(g_tx + 20u, 1u); /* request */
    for (uint32_t i = 0u; i < 6u; ++i)
        g_tx[22u + i] = g_knet.mac[i];
    put_be32(g_tx + 28u, g_knet.ip);
    for (uint32_t i = 0u; i < 6u; ++i)
        g_tx[32u + i] = 0u;
    put_be32(g_tx + 38u, target_ip);
    for (uint32_t i = 42u; i < 60u; ++i)
        g_tx[i] = 0u;
    return knet_link_send_frame(g_tx, 60u);
}

static int parse_arp_reply(const uint8_t *frame, uint32_t len, uint32_t target_ip, uint8_t out_mac[6])
{
    if (!frame || !out_mac || len < 42u)
        return -1;
    if (get_be16(frame + 12u) != KNET_ETH_TYPE_ARP)
        return -1;
    if (get_be16(frame + 14u) != 1u || get_be16(frame + 16u) != KNET_ETH_TYPE_IPV4)
        return -1;
    if (frame[18u] != 6u || frame[19u] != 4u || get_be16(frame + 20u) != 2u)
        return -1;
    if (get_be32(frame + 28u) != target_ip)
        return -1;
    if (get_be32(frame + 38u) != g_knet.ip)
        return -1;
    for (uint32_t i = 0u; i < 6u; ++i)
        out_mac[i] = frame[22u + i];
    return 0;
}

static int arp_resolve(uint32_t target_ip, uint8_t out_mac[6], uint32_t rounds)
{
    uint32_t usb_polls = 0u;
    uint32_t scanned = 0u;
    uint32_t retries = 0u;
    uint64_t deadline = knet_now_ms() + (uint64_t)(rounds ? rounds : 1u) * 1000u;
    uint64_t retry_at;
    if (!target_ip || !out_mac)
        return -1;
    terminal_print_inline("net: ARP request ");
    print_ip_inline(target_ip);
    terminal_print("");
    if (arp_send_request(target_ip) != 0)
        return -1;
    retry_at = knet_now_ms() + 500u;
    while (!knet_fetch_cancelled() && knet_now_ms() < deadline && (knet_link_is_polled() || scanned < 256u))
    {
        uint32_t got = 0u;
        uint8_t from_pending = knet_link_pending_frames() ? 1u : 0u;
        if (!from_pending && retries < 3u && knet_now_ms() >= retry_at)
        {
            (void)arp_send_request(target_ip);
            ++retries;
            retry_at = knet_now_ms() + 500u;
        }
        ++scanned;
        if (knet_receive_frame(g_rx, sizeof(g_rx), &got) == 0 &&
            parse_arp_reply(g_rx, got, target_ip, out_mac) == 0)
            return 0;
        if (!from_pending)
            ++usb_polls;
    }
    return -1;
}

static int knet_dhcp_locked(uint32_t rounds)
{
    dhcp_parse_result offer = {0};
    dhcp_parse_result ack;
    uint8_t offer_received = 0u;
    uint8_t ack_received = 0u;
    uint32_t wifi_epoch = 0u;

    if (rounds == 0u)
        rounds = 4u;
    if (rounds > 64u)
        rounds = 64u;

    g_auto_phase = 0;
    g_auto_renew = 0;
    memset(&g_knet, 0, sizeof(g_knet));
    memset(g_dns_cache, 0, sizeof(g_dns_cache));
    g_dns_cache_next = 0u;
    if (knet_refresh_link() != 0)
    {
        terminal_warn("net: Ethernet link not ready");
        return -1;
    }

#if defined(KNET_NATIVE_WIFI)
    if (knet_link_is_wifi()) wifi_epoch = knet_wifi_epoch();
#endif
    g_dhcp_xid = KNET_DHCP_XID ^ (uint32_t)knet_now_ms();
    if (knet_link_prepare_receive() != 0)
    {
        knet_copy(g_knet.detail, sizeof(g_knet.detail), "Ethernet receive preparation failed");
        terminal_warn(g_knet.detail);
        return -1;
    }
    terminal_success("net: link receive path ready");

#if defined(KNET_NATIVE_WIFI)
    uint32_t previous = dhcp_wifi_previous(wifi_epoch);
    if (previous) {
        /* The previous address is a hint. All configuration comes from the
         * server's fresh acknowledgment, including the address itself. */
        if (dhcp_send(3u, previous, 0u, 0u) == 0) {
            int result = dhcp_wait(5u, &ack, dhcp_reply_wait_seconds(0), wifi_epoch, previous, 0u);
            if (result == DHCP_WAIT_LINK_CHANGED) return -1;
            if (result == DHCP_WAIT_NAK) g_wifi_rejected_hint_epoch = wifi_epoch;
            if (!result) goto lease_confirmed;
        }
        ++g_dhcp_xid;
    }
#endif
    for (uint32_t attempt = 0u; attempt < rounds && !knet_fetch_cancelled(); ++attempt)
    {
        terminal_print("net: DHCP discover");
        if (dhcp_send(1u, 0u, 0u, attempt) != 0)
        {
            knet_copy(g_knet.detail, sizeof(g_knet.detail), "DHCP discover transmit failed");
            terminal_warn(g_knet.detail);
            return -1;
        }
        int result = dhcp_wait(2u, &offer, dhcp_reply_wait_seconds(attempt), wifi_epoch, 0u, 0u);
        if (result == DHCP_WAIT_LINK_CHANGED) return -1;
        if (result == 0)
        {
            offer_received = 1u;
            break;
        }
    }
    if (!offer_received)
    {
        knet_copy(g_knet.detail, sizeof(g_knet.detail), "DHCP offer timeout");
        terminal_warn(g_knet.detail);
        knet_link_diag_print();
        return -1;
    }

    terminal_print_inline("net: DHCP offer ");
    print_ip_inline(offer.yiaddr);
    terminal_print("");

    for (uint32_t attempt = 0u; attempt < rounds && !knet_fetch_cancelled(); ++attempt)
    {
        if (dhcp_send(3u, offer.yiaddr, offer.server_id, attempt) != 0)
        {
            knet_copy(g_knet.detail, sizeof(g_knet.detail), "DHCP request transmit failed");
            terminal_warn(g_knet.detail);
            return -1;
        }
        int result = dhcp_wait(5u, &ack, dhcp_reply_wait_seconds(attempt), wifi_epoch,
                               offer.yiaddr, offer.server_id);
        if (result == DHCP_WAIT_LINK_CHANGED) return -1;
        if (result == DHCP_WAIT_NAK) break;
        if (result == 0)
        {
            ack_received = 1u;
            break;
        }
    }
    if (!ack_received)
    {
        knet_copy(g_knet.detail, sizeof(g_knet.detail), "DHCP ack timeout");
        terminal_warn(g_knet.detail);
        knet_link_diag_print();
        return -1;
    }

#if defined(KNET_NATIVE_WIFI)
lease_confirmed:
#endif
    g_knet.ip = ack.yiaddr ? ack.yiaddr : offer.yiaddr;
    g_knet.mask = ack.mask ? ack.mask : offer.mask;
    g_knet.router = ack.router ? ack.router : offer.router;
    g_knet.dns = ack.dns ? ack.dns : offer.dns;
    g_knet.configured = 1u;
    knet_copy(g_knet.detail, sizeof(g_knet.detail), "DHCP configured");

    terminal_print_inline("net: DHCP ACK ip=");
    print_ip_inline(g_knet.ip);
    terminal_print_inline(" router=");
    print_ip_inline(g_knet.router);
    terminal_print_inline(" dns=");
    print_ip_inline(g_knet.dns);
    terminal_print("");
    if (g_knet.router && arp_resolve(g_knet.router, g_knet.router_mac, rounds) == 0)
    {
        g_knet.router_mac_valid = 1u;
        terminal_success("net: router ARP resolved");
    }
    else if (g_knet.router)
    {
        terminal_warn("net: router ARP timeout");
    }
    g_auto_renew = dihos_time_monotonic_ms() + (uint64_t)(ack.lease_seconds ? ack.lease_seconds : 3600)*500;
    terminal_success("net: Ethernet IPv4 configured");
    return 0;
}

void knet_usb_get_status(knet_usb_status *out_status)
{
    /* Called by the UI core only. Keep its last coherent snapshot while a
     * worker owns the mutable protocol state. Never poll a NIC from here. */
    static knet_usb_status last;
    uint32_t expected=0;
    if (!out_status) return;
    if (__atomic_compare_exchange_n(&g_fetch_busy,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) {
        last=g_knet;
        __atomic_store_n(&g_fetch_busy,0,__ATOMIC_RELEASE);
    }
    *out_status=last;
}

#include "net/http_request_headers.h"
static int knet_usb_request_url(const char *url, uint32_t max_bytes,
                                const char *method, const uint8_t *request_body,
                                uint32_t request_body_size, const char *content_type,
                                const char *request_headers,uint32_t request_header_bytes)
{
    typedef struct tcp_packet
    {
        uint32_t seq;
        uint32_t ack;
        const uint8_t *payload;
        uint16_t payload_len;
        uint8_t flags;
    } tcp_packet;

    static const uint8_t tcp_syn = 0x02u;
    static const uint8_t tcp_rst = 0x04u;
    static const uint8_t tcp_psh = 0x08u;
    static const uint8_t tcp_ack = 0x10u;
    static const uint8_t tcp_fin = 0x01u;
    char host[128];
    char path[SACX_HTTP_URL_MAX+1];
    uint8_t request[SACX_HTTP_URL_MAX+SACX_HTTP_REQUEST_HEADERS_MAX+SACX_HTTP_REQUEST_BODY_MAX+1024];
    uint8_t next_mac[6];
    uint32_t server_ip = 0u;
    uint16_t server_port = 80u;
    uint16_t local_port;
    uint8_t use_tls = 0u;
    uint32_t tx_seq;
    uint32_t rx_seq = 0u;
    uint32_t request_len = 0u;
    uint32_t printed = 0u;
    uint8_t reused_configuration;
    uint32_t i;
    const char *p;

    ++g_tcp_port;
    if (g_tcp_port < 49152u || g_tcp_port == 0xFFFFu)
        g_tcp_port = 49153u;
    local_port = g_tcp_port;
    g_tcp_sequence += 0x00010001u + (uint32_t)(knet_now_ms() & 0xFFFFu);
    tx_seq = g_tcp_sequence;

    /* Local helpers are expressed as macros here to keep this freestanding C11 unit self-contained. */
#define KNET_TCP_SUM_ADD(sum_, value_) ((sum_) += (uint32_t)(value_))

    if (!url || !url[0])
    {
        terminal_error("net:get needs a URL");
        return -1;
    }
    uint32_t url_bytes=0;while(url_bytes<=SACX_HTTP_URL_MAX && url[url_bytes])++url_bytes;
    if(url_bytes>SACX_HTTP_URL_MAX){knet_record_error("URL exceeds native request limit");return -1;}
    if (knet_starts_with(url, "https://"))
    {
        use_tls = 1u;
        server_port = 443u;
        p = url + 8u;
    }
    else if (knet_starts_with(url, "http://"))
    {
        p = url + 7u;
    }
    else
    {
        terminal_error("net:get supports http:// or https:// URLs");
        return -1;
    }
    i = 0u;
    while (*p && *p != '/' && *p != ':' && i + 1u < sizeof(host))
        host[i++] = *p++;
    host[i] = 0;
    if (!host[0])
    {
        terminal_error("net:get URL is missing a host");
        return -1;
    }
    if (*p == ':')
    {
        uint16_t wanted_port = use_tls ? 443u : 80u;
        ++p;
        if (wanted_port == 80u && knet_starts_with(p, "80") && (p[2] == '/' || p[2] == 0))
            p += 2u;
        else if (wanted_port == 443u && knet_starts_with(p, "443") &&
                 (p[3] == '/' || p[3] == 0))
            p += 3u;
        else
        {
            terminal_error("net:get supports default HTTP/HTTPS ports only");
            return -1;
        }
    }
    i = 0u;
    if (!*p)
        path[i++] = '/';
    else
        while (*p && i + 1u < sizeof(path))
            path[i++] = *p++;
    path[i] = 0;
    if(*p){knet_record_error("URL exceeds native request limit");return -1;}

    if (max_bytes < 128u)
        max_bytes = 128u;
    if (max_bytes > (g_fetch_output ? g_fetch_capacity : 65536u))
        max_bytes = g_fetch_output ? g_fetch_capacity : 65536u;
    g_fetch_phase="DHCP/link";g_fetch_tcp_packets=g_fetch_noncontiguous=0;
#if defined(KNET_NATIVE_WIFI)
    if (knet_refresh_link() != 0) return -1;
#endif
    reused_configuration = g_knet.configured;
    if (!g_knet.configured && knet_dhcp_locked(4u) != 0)
        return -1;

    /* A completed TLS connection can leave late ACK/FIN traffic queued in the
       adapter. Before reusing the lease, drain through a real L2 round trip and
       refresh the router MAC so the next DNS/TCP exchange starts cleanly. */
    if (reused_configuration && g_knet.router)
    {
        g_fetch_phase="router ARP";
        terminal_print("net: validating router path");
        terminal_flush_log();
        if (arp_resolve(g_knet.router, next_mac, 2u) != 0)
        {
            g_knet.router_mac_valid = 0u;
            terminal_error("net:get router path validation failed");
            return -1;
        }
        memcpy(g_knet.router_mac, next_mac, 6u);
        g_knet.router_mac_valid = 1u;
        terminal_success("net: router path ready");
    }

    g_fetch_phase="DNS/route";
    /* Parse a dotted IPv4 host, otherwise perform a minimal DNS A query. */
    {
        uint32_t part = 0u;
        uint32_t parts = 0u;
        uint32_t parsed = 0u;
        uint8_t valid = 1u;
        for (i = 0u;; ++i)
        {
            char c = host[i];
            if (c >= '0' && c <= '9')
            {
                part = part * 10u + (uint32_t)(c - '0');
                if (part > 255u)
                    valid = 0u;
            }
            else if (c == '.' || c == 0)
            {
                parsed = (parsed << 8) | part;
                ++parts;
                part = 0u;
                if (!c)
                    break;
            }
            else
            {
                valid = 0u;
                break;
            }
        }
        if (valid && parts == 4u)
            server_ip = parsed;
    }

    if (!server_ip)
        for (uint32_t cache_i = 0u; cache_i < sizeof(g_dns_cache) / sizeof(g_dns_cache[0]); ++cache_i)
            if (g_dns_cache[cache_i].ip && knet_text_equal(host, g_dns_cache[cache_i].host))
            {
                server_ip = g_dns_cache[cache_i].ip;
                terminal_print_inline("net: DNS cache hit ");
                terminal_print(host);
                break;
            }

    if (!server_ip)
    {
        uint8_t dns[512];
        uint32_t d = 12u;
        uint32_t label = 0u;
        uint16_t dns_port = ++g_dns_port;
        uint32_t dns_id = ++g_dns_id;
        uint32_t next_hop = ((g_knet.ip & g_knet.mask) == (g_knet.dns & g_knet.mask)) ? g_knet.dns : g_knet.router;

        if (!g_knet.dns || !next_hop)
        {
            terminal_error("net:get has no DNS server or route");
            return -1;
        }
        if (next_hop == g_knet.router && g_knet.router_mac_valid)
            memcpy(next_mac, g_knet.router_mac, 6u);
        else if (arp_resolve(next_hop, next_mac, 4u) != 0)
        {
            terminal_error("net:get could not resolve DNS next-hop MAC");
            return -1;
        }
        if (next_hop == g_knet.router)
        {
            memcpy(g_knet.router_mac, next_mac, 6u);
            g_knet.router_mac_valid = 1u;
        }

        memset(dns, 0, sizeof(dns));
        put_be16(dns, (uint16_t)dns_id);
        put_be16(dns + 2u, 0x0100u);
        put_be16(dns + 4u, 1u);
        while (host[label])
        {
            uint32_t start = label;
            uint32_t length;
            while (host[label] && host[label] != '.')
                ++label;
            length = label - start;
            if (!length || length > 63u || d + length + 6u >= sizeof(dns))
            {
                terminal_error("net:get invalid DNS hostname");
                return -1;
            }
            dns[d++] = (uint8_t)length;
            while (start < label)
                dns[d++] = (uint8_t)host[start++];
            if (host[label] == '.')
                ++label;
        }
        dns[d++] = 0u;
        put_be16(dns + d, 1u);
        put_be16(dns + d + 2u, 1u);
        d += 4u;

        terminal_print_inline("net: DNS lookup ");
        terminal_print(host);
        terminal_flush_log();
        uint32_t dns_frame_len = build_udp_ipv4(g_tx, next_mac, g_knet.ip, g_knet.dns,
                                                dns_port, 53u, dns, (uint16_t)d);
        if (knet_link_send_frame(g_tx, dns_frame_len) != 0)
        {
            terminal_error("net:get DNS transmit failed");
            return -1;
        }
        {
        uint32_t dns_polls = 0u;
        uint32_t dns_scanned = 0u;
        uint64_t dns_deadline = knet_now_ms() + 8000u;
        uint64_t dns_retry_at = knet_now_ms() + 1000u;
        uint32_t dns_retries = 0u;
        while (!knet_fetch_cancelled() && knet_now_ms() < dns_deadline && !server_ip && (knet_link_is_polled() || dns_scanned < 1024u))
        {
            uint32_t got = 0u;
            uint32_t ip_off = 14u;
            uint32_t udp_off;
            uint32_t dns_off;
            uint32_t dns_len;
            uint32_t off;
            uint16_t qd;
            uint16_t an;
            uint8_t from_pending = knet_link_pending_frames() ? 1u : 0u;
            if (!from_pending && dns_retries < 4u && knet_now_ms() >= dns_retry_at)
            {
                (void)knet_link_send_frame(g_tx, dns_frame_len);
                ++dns_retries;
                dns_retry_at = knet_now_ms() + 1000u;
            }
            ++dns_scanned;
            if (!from_pending)
                ++dns_polls;
            if (knet_receive_frame(g_rx, sizeof(g_rx), &got) != 0 || got < 54u)
                continue;
            if (get_be16(g_rx + 12u) != KNET_ETH_TYPE_IPV4 || g_rx[23u] != KNET_IP_PROTO_UDP)
                continue;
            udp_off = ip_off + ((uint32_t)(g_rx[ip_off] & 0x0Fu) * 4u);
            if (udp_off + 8u > got || get_be16(g_rx + udp_off) != 53u ||
                get_be16(g_rx + udp_off + 2u) != dns_port)
                continue;
            dns_off = udp_off + 8u;
            dns_len = get_be16(g_rx + udp_off + 4u) - 8u;
            if (dns_off + dns_len > got || dns_len < 12u || get_be16(g_rx + dns_off) != dns_id)
                continue;
            if ((get_be16(g_rx + dns_off + 2u) & 0x800Fu) != 0x8000u)
                continue;
            qd = get_be16(g_rx + dns_off + 4u);
            an = get_be16(g_rx + dns_off + 6u);
            off = 12u;
            while (qd-- && off < dns_len)
            {
                while (off < dns_len && g_rx[dns_off + off])
                {
                    uint8_t n = g_rx[dns_off + off];
                    if ((n & 0xC0u) == 0xC0u) { off += 2u; break; }
                    off += 1u + n;
                }
                if (off < dns_len && g_rx[dns_off + off] == 0u)
                    ++off;
                off += 4u;
            }
            while (an-- && off + 10u <= dns_len)
            {
                uint16_t type;
                uint16_t klass;
                uint16_t rdlen;
                if ((g_rx[dns_off + off] & 0xC0u) == 0xC0u)
                    off += 2u;
                else
                {
                    while (off < dns_len && g_rx[dns_off + off])
                        off += 1u + g_rx[dns_off + off];
                    ++off;
                }
                if (off + 10u > dns_len)
                    break;
                type = get_be16(g_rx + dns_off + off);
                klass = get_be16(g_rx + dns_off + off + 2u);
                rdlen = get_be16(g_rx + dns_off + off + 8u);
                off += 10u;
                if (off + rdlen > dns_len)
                    break;
                if (type == 1u && klass == 1u && rdlen == 4u)
                {
                    server_ip = get_be32(g_rx + dns_off + off);
                    break;
                }
                off += rdlen;
            }
        }
        }
        if (!server_ip)
        {
            terminal_error("net:get DNS A-record timeout");
            return -1;
        }
        terminal_print_inline("net: DNS answer ");
        print_ip_inline(server_ip);
        terminal_print("");
        knet_copy(g_dns_cache[g_dns_cache_next].host, sizeof(g_dns_cache[g_dns_cache_next].host), host);
        g_dns_cache[g_dns_cache_next].ip = server_ip;
        g_dns_cache_next = (g_dns_cache_next + 1u) % (sizeof(g_dns_cache) / sizeof(g_dns_cache[0]));
    }

    {
        uint32_t next_hop = ((g_knet.ip & g_knet.mask) == (server_ip & g_knet.mask)) ? server_ip : g_knet.router;
        if (!next_hop)
        {
            terminal_error("net:get has no route to HTTP server");
            return -1;
        }
        if (next_hop == g_knet.router && g_knet.router_mac_valid)
            memcpy(next_mac, g_knet.router_mac, 6u);
        else if (arp_resolve(next_hop, next_mac, 4u) != 0)
        {
            terminal_error("net:get next-hop ARP timeout");
            return -1;
        }
        if (next_hop == g_knet.router)
        {
            memcpy(g_knet.router_mac, next_mac, 6u);
            g_knet.router_mac_valid = 1u;
        }
    }

    /* Build and send TCP packets inline; all fields are host-order until encoded. */
#define KNET_SEND_TCP(seq_, ack_, flags_, payload_, payload_len_, syn_opts_) do { \
        knet_tcp_service_wifi(); \
        uint32_t tcp_hlen_ = (syn_opts_) ? 24u : 20u; \
        uint32_t tcp_len_ = tcp_hlen_ + (uint32_t)(payload_len_); \
        uint32_t frame_len_ = 14u + 20u + tcp_len_; \
        if (frame_len_ > sizeof(g_tx) || tcp_len_ + 20u > 1500u) return -1; \
        uint32_t sum_ = 0u; \
        uint32_t ci_; \
        memcpy(g_tx, next_mac, 6u); memcpy(g_tx + 6u, g_knet.mac, 6u); \
        put_be16(g_tx + 12u, KNET_ETH_TYPE_IPV4); \
        g_tx[14u] = 0x45u; g_tx[15u] = 0u; put_be16(g_tx + 16u, (uint16_t)(20u + tcp_len_)); \
        put_be16(g_tx + 18u, g_ip_id++); put_be16(g_tx + 20u, 0x4000u); \
        g_tx[22u] = 64u; g_tx[23u] = KNET_IP_PROTO_TCP; put_be16(g_tx + 24u, 0u); \
        put_be32(g_tx + 26u, g_knet.ip); put_be32(g_tx + 30u, server_ip); \
        put_be16(g_tx + 24u, ip_checksum(g_tx + 14u, 20u)); \
        put_be16(g_tx + 34u, local_port); put_be16(g_tx + 36u, server_port); \
        put_be32(g_tx + 38u, (seq_)); put_be32(g_tx + 42u, (ack_)); \
        g_tx[46u] = (uint8_t)((tcp_hlen_ / 4u) << 4); g_tx[47u] = (uint8_t)(flags_); \
        put_be16(g_tx + 48u, DIHOS_TCP_RECEIVE_WINDOW); put_be16(g_tx + 50u, 0u); put_be16(g_tx + 52u, 0u); \
        if (syn_opts_) { g_tx[54u] = 2u; g_tx[55u] = 4u; put_be16(g_tx + 56u, 1460u); } \
        if ((payload_len_)) memcpy(g_tx + 14u + 20u + tcp_hlen_, (payload_), (payload_len_)); \
        KNET_TCP_SUM_ADD(sum_, (g_knet.ip >> 16) & 0xFFFFu); KNET_TCP_SUM_ADD(sum_, g_knet.ip & 0xFFFFu); \
        KNET_TCP_SUM_ADD(sum_, (server_ip >> 16) & 0xFFFFu); KNET_TCP_SUM_ADD(sum_, server_ip & 0xFFFFu); \
        KNET_TCP_SUM_ADD(sum_, KNET_IP_PROTO_TCP); KNET_TCP_SUM_ADD(sum_, tcp_len_); \
        for (ci_ = 0u; ci_ + 1u < tcp_len_; ci_ += 2u) KNET_TCP_SUM_ADD(sum_, get_be16(g_tx + 34u + ci_)); \
        if (tcp_len_ & 1u) KNET_TCP_SUM_ADD(sum_, (uint16_t)g_tx[34u + tcp_len_ - 1u] << 8); \
        while (sum_ >> 16) sum_ = (sum_ & 0xFFFFu) + (sum_ >> 16); \
        put_be16(g_tx + 50u, (uint16_t)~sum_); \
        if (frame_len_ < 60u) { memset(g_tx + frame_len_, 0, 60u - frame_len_); frame_len_ = 60u; } \
        if (knet_link_send_frame(g_tx, frame_len_) != 0) { terminal_error("net:get TCP transmit failed"); return -1; } \
    } while (0)

#define KNET_PARSE_TCP(packet_, ok_) do { \
        knet_tcp_service_wifi(); \
        uint32_t got_ = 0u; uint32_t ihl_; uint32_t to_; uint32_t thl_; uint32_t total_; \
        (ok_) = 0u; \
        if (knet_receive_frame(g_rx, sizeof(g_rx), &got_) == 0 && got_ >= 54u && \
            get_be16(g_rx + 12u) == KNET_ETH_TYPE_IPV4 && g_rx[23u] == KNET_IP_PROTO_TCP && \
            get_be32(g_rx + 26u) == server_ip && get_be32(g_rx + 30u) == g_knet.ip) { \
            ihl_ = (uint32_t)(g_rx[14u] & 0x0Fu) * 4u; to_ = 14u + ihl_; total_ = get_be16(g_rx + 16u); \
            if (to_ + 20u <= got_ && get_be16(g_rx + to_) == server_port && get_be16(g_rx + to_ + 2u) == local_port) { \
                thl_ = (uint32_t)(g_rx[to_ + 12u] >> 4) * 4u; \
                if (thl_ >= 20u && ihl_ + thl_ <= total_ && 14u + total_ <= got_) { \
                    (packet_).seq = get_be32(g_rx + to_ + 4u); (packet_).ack = get_be32(g_rx + to_ + 8u); \
                    (packet_).flags = g_rx[to_ + 13u]; (packet_).payload = g_rx + to_ + thl_; \
                    (packet_).payload_len = (uint16_t)(total_ - ihl_ - thl_); (ok_) = 1u; ++g_fetch_tcp_packets; \
                } \
            } \
        } \
    } while (0)

    g_fetch_phase="TCP connect";
    terminal_print_inline("net: TCP connect ");
    print_ip_inline(server_ip);
    terminal_print_inline(":");
    print_dec_inline(server_port);
    terminal_print("");
    terminal_flush_log();
    KNET_SEND_TCP(tx_seq, 0u, tcp_syn, 0, 0u, 1u);
    {
    uint8_t established = 0u;
    uint32_t matched = 0u;
    uint32_t tcp_polls = 0u;
    uint32_t tcp_scanned = 0u;
    uint64_t tcp_deadline = knet_now_ms() + 8000u;
    uint64_t tcp_retry_at = knet_now_ms() + 1000u;
    uint32_t tcp_retries = 0u;
    while (!knet_fetch_cancelled() && knet_now_ms() < tcp_deadline && (knet_link_is_polled() || tcp_scanned < 1024u))
    {
        tcp_packet packet;
        uint8_t ok;
        uint8_t from_pending = knet_link_pending_frames() ? 1u : 0u;
        if (!from_pending && tcp_retries < 4u && knet_now_ms() >= tcp_retry_at)
        {
            KNET_SEND_TCP(tx_seq, 0u, tcp_syn, 0, 0u, 1u);
            ++tcp_retries;
            tcp_retry_at = knet_now_ms() + 1000u;
        }
        ++tcp_scanned;
        if (!from_pending)
            ++tcp_polls;
        KNET_PARSE_TCP(packet, ok);
        if (!ok)
            continue;
        ++matched;
        if (packet.flags & tcp_rst)
        {
            terminal_error("net:get TCP connection reset during handshake");
            return -1;
        }
        if ((packet.flags & (tcp_syn | tcp_ack)) == (tcp_syn | tcp_ack) && packet.ack == tx_seq + 1u)
        {
            ++tx_seq;
            rx_seq = packet.seq + 1u;
            established = 1u;
            break;
        }
    }
    if (!established)
    {
        terminal_print_inline("net: TCP SYN sends=");
        print_dec_inline(tcp_retries + 1u);
        terminal_print_inline(" received matching TCP packets=");
        print_dec_inline(matched);
        terminal_print("");
        if (knet_link_is_polled()) knet_link_diag_print();
        terminal_error("net:get TCP SYN timeout");
        return -1;
    }
    }
    KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
    terminal_success("net: TCP connected");

#define KNET_REQ_TEXT(text_) do { \
        const char *s_ = (text_); while (*s_ && request_len < sizeof(request)) request[request_len++] = (uint8_t)*s_++; \
    } while (0)
    if (!method || !method[0])
        method = "GET";
    if (strcmp(method, "GET") != 0 && strcmp(method, "POST") != 0)
    {
        terminal_error("net:get unsupported HTTP method");
        return -1;
    }
    if (request_body_size > SACX_HTTP_REQUEST_BODY_MAX || (request_body_size && !request_body))
    {
        terminal_error("net:get HTTP request body is too large");
        return -1;
    }
    KNET_REQ_TEXT(method);
    KNET_REQ_TEXT(" ");
    KNET_REQ_TEXT(path);
    KNET_REQ_TEXT(" HTTP/1.1\r\nHost: ");
    KNET_REQ_TEXT(host);
    KNET_REQ_TEXT("\r\n");
    if(dihos_http_validate_request_headers(request_headers,request_header_bytes))return -1;
    if(!dihos_http_request_has_header(request_headers,request_header_bytes,"user-agent"))
        KNET_REQ_TEXT("User-Agent: Mozilla/5.0 (DIHOS; Dihscover/0.2) AppleWebKit/537.36 Safari/537.36\r\n");
    if(!dihos_http_request_has_header(request_headers,request_header_bytes,"accept"))KNET_REQ_TEXT("Accept: */*\r\n");
    KNET_REQ_TEXT("Accept-Encoding: identity\r\n");
    if(request_header_bytes>sizeof(request)-request_len)return -1;
    if(request_header_bytes){memcpy(request+request_len,request_headers,request_header_bytes);request_len+=request_header_bytes;}
    if (request_body_size || strcmp(method,"POST")==0)
    {
        char decimal[16];
        uint32_t value = request_body_size, digits = 0u;
        do { decimal[digits++] = (char)('0' + value % 10u); value /= 10u; } while (value && digits < sizeof(decimal));
        if(!dihos_http_request_has_header(request_headers,request_header_bytes,"content-type")){
            KNET_REQ_TEXT("Content-Type: ");
            KNET_REQ_TEXT(content_type && content_type[0] ? content_type : "application/x-www-form-urlencoded");
            KNET_REQ_TEXT("\r\n");
        }
        KNET_REQ_TEXT("Content-Length: ");
        while (digits && request_len < sizeof(request)) request[request_len++] = (uint8_t)decimal[--digits];
        KNET_REQ_TEXT("\r\n");
    }
    KNET_REQ_TEXT("Connection: close\r\n\r\n");
    if (request_body_size)
    {
        if (request_body_size > sizeof(request) - request_len)
        {
            terminal_error("net:get HTTP request is too long");
            return -1;
        }
        memcpy(request + request_len, request_body, request_body_size);
        request_len += request_body_size;
    }
    if (request_len >= sizeof(request))
    {
        terminal_error("net:get HTTP request is too long");
        return -1;
    }

    if (use_tls)
    {
#if defined(DIHOS_TLS_MODERN)
#include "knet_modern_https.inc"
#else
        g_fetch_phase="TLS handshake";
        uint8_t entropy[48];
        uint32_t request_off = 0u;
        uint32_t pending_len = 0u;
        uint32_t pending_off = 0u;
        uint64_t tls_deadline = knet_now_ms() + 30000u;
        uint8_t request_flushed = 0u;
        uint8_t tcp_fin_seen = 0u;

        __atomic_store_n(&g_fetch_tls_verified,0,__ATOMIC_RELEASE);
        terminal_print("net: TLS certificate verification with Mozilla roots " DIHOS_TLS_ROOTS_DATE);
        uint64_t utc_seconds;
        if (dihos_time_utc(&utc_seconds)) {
            terminal_error("net:get TLS clock unavailable; update stage2 and check VM firmware time");
            KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
            return -1;
        }
        terminal_print_inline("net: TLS UTC Unix seconds ");
        terminal_print_inline_hex32((uint32_t)(utc_seconds>>32));
        terminal_print_inline_hex32((uint32_t)utc_seconds);terminal_print("");
        if(dihos_entropy_fill(entropy,sizeof(entropy))){
            memset(entropy,0,sizeof(entropy));
            terminal_error("net:get TLS random service unavailable");
            KNET_SEND_TCP(tx_seq,rx_seq,tcp_rst|tcp_ack,0,0u,0u);return -1;
        }

        br_ssl_client_init_full(&g_tls_client, &g_tls_x509, DIHOS_TLS_ROOTS, DIHOS_TLS_ROOTS_COUNT);
        br_x509_minimal_set_time(&g_tls_x509, 719528u+(uint32_t)(utc_seconds/86400),
                                 (uint32_t)(utc_seconds%86400));
        dihos_tls_verifier_init(&g_tls_verifier,&g_tls_x509.vtable);
        br_ssl_engine_set_x509(&g_tls_client.eng, &g_tls_verifier.vtable);
        br_ssl_engine_add_flags(&g_tls_client.eng,BR_OPT_NO_RENEGOTIATION);
        br_ssl_engine_set_versions(&g_tls_client.eng, BR_TLS12, BR_TLS12);
        br_ssl_engine_set_buffer(&g_tls_client.eng, g_tls_iobuf, sizeof(g_tls_iobuf), 1);
        br_ssl_engine_inject_entropy(&g_tls_client.eng, entropy, sizeof(entropy));
        memset(entropy, 0, sizeof(entropy));
        if (!br_ssl_client_reset(&g_tls_client, host, 0))
        {
            terminal_error("net:get TLS client reset failed");
            KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
            return -1;
        }

        terminal_print_inline("net: TLS 1.2 handshake ");
        terminal_print(host);
        terminal_flush_log();
        /* Synthetic receive can return thousands of empty polls within one
         * network round trip. Bound TLS by time, not polling speed. */
        for (uint32_t guard = 0u; !knet_fetch_cancelled() &&
             knet_now_ms() < tls_deadline && (knet_link_is_polled() || guard < 8192u); ++guard)
        {
            unsigned state = br_ssl_engine_current_state(&g_tls_client.eng);
            size_t tls_len = 0u;
            unsigned char *tls_buf;

            if (state == BR_SSL_CLOSED)
            {
                int err = br_ssl_engine_last_error(&g_tls_client.eng);
                if (err != 0)
                {
                    knet_record_tls_error("TLS handshake failed, engine error ",(uint32_t)err);
                    terminal_print_inline("net:get TLS error ");
                    print_dec_inline((uint32_t)err);
                    terminal_print("");
                    if (err==BR_ERR_X509_EXPIRED) terminal_error("net:get certificate expired or not yet valid; compare TLS UTC time with host");
                    KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
                    return -1;
                }
                terminal_print("");
                terminal_success("net:get HTTPS response complete");
                KNET_SEND_TCP(tx_seq, rx_seq, tcp_fin | tcp_ack, 0, 0u, 0u);
                return 0;
            }

            if (state & BR_SSL_SENDREC)
            {
                uint32_t take;
                tls_buf = br_ssl_engine_sendrec_buf(&g_tls_client.eng, &tls_len);
                take = (uint32_t)tls_len;
                if (take > 1300u)
                    take = 1300u;
                if (tls_buf && take)
                {
                    KNET_SEND_TCP(tx_seq, rx_seq, tcp_psh | tcp_ack, tls_buf, take, 0u);
                    tx_seq += take;
                    br_ssl_engine_sendrec_ack(&g_tls_client.eng, take);
                    tls_deadline = knet_now_ms() + 30000u;
                    continue;
                }
            }

            if ((state & BR_SSL_SENDAPP) && request_off < request_len)
            {
                if(!g_tls_verifier.checked || !g_tls_verifier.verified){
                    terminal_error("net:get TLS peer authentication did not complete");return -1;
                }
                __atomic_store_n(&g_fetch_tls_verified,1,__ATOMIC_RELEASE);
                g_fetch_phase="HTTPS response";
                uint32_t take;
                tls_buf = br_ssl_engine_sendapp_buf(&g_tls_client.eng, &tls_len);
                take = request_len - request_off;
                if (take > tls_len)
                    take = (uint32_t)tls_len;
                if (tls_buf && take)
                {
                    memcpy(tls_buf, request + request_off, take);
                    request_off += take;
                    br_ssl_engine_sendapp_ack(&g_tls_client.eng, take);
                    if (request_off == request_len && !request_flushed)
                    {
                        br_ssl_engine_flush(&g_tls_client.eng, 0);
                        request_flushed = 1u;
                        terminal_success("net: TLS connected");
                        terminal_print_inline("net: HTTPS ");
                        terminal_print_inline(method);
                        terminal_print_inline(" ");
                        terminal_print(path);
                    }
                    continue;
                }
            }

            if (state & BR_SSL_RECVAPP)
            {
                if(!knet_usb_tls_verified() || !g_tls_verifier.verified){terminal_error("net:get unauthenticated TLS application data rejected");return -1;}
                uint32_t take;
                tls_buf = br_ssl_engine_recvapp_buf(&g_tls_client.eng, &tls_len);
                take = (uint32_t)tls_len;
                if (take > max_bytes - printed)
                    take = max_bytes - printed;
                knet_response_emit(tls_buf, take);
                if (tls_len)
                    br_ssl_engine_recvapp_ack(&g_tls_client.eng, tls_len);
                printed += take;
                tls_deadline = knet_now_ms() + 30000u;
                if (printed >= max_bytes)
                {
                    if (g_fetch_output)
                        g_fetch_truncated = 1u;
                    terminal_warn("net:get output truncated by max= limit");
                    KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
                    return 0;
                }
                continue;
            }

            if (state & BR_SSL_RECVREC)
            {
                if (pending_off < pending_len)
                {
                    uint32_t take = pending_len - pending_off;
                    tls_buf = br_ssl_engine_recvrec_buf(&g_tls_client.eng, &tls_len);
                    if (take > tls_len)
                        take = (uint32_t)tls_len;
                    if (tls_buf && take)
                    {
                        memcpy(tls_buf, g_tls_pending + pending_off, take);
                        pending_off += take;
                        br_ssl_engine_recvrec_ack(&g_tls_client.eng, take);
                        tls_deadline = knet_now_ms() + 30000u;
                        if (pending_off == pending_len)
                            pending_off = pending_len = 0u;
                        continue;
                    }
                }
                else if (tcp_fin_seen)
                {
                    if (printed)
                    {
                        terminal_print("");
                        terminal_success("net:get HTTPS response complete (peer closed TCP)");
                        KNET_SEND_TCP(tx_seq, rx_seq, tcp_fin | tcp_ack, 0, 0u, 0u);
                        return 0;
                    }
                    terminal_error("net:get TLS peer closed before an HTTPS response");
                    KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
                    return -1;
                }
                else
                {
                    tcp_packet packet;
                    uint8_t ok;
                    KNET_PARSE_TCP(packet, ok);
                    if (!ok)
                    {
                        if (knet_now_ms() >= tls_deadline)
                            break;
                        continue;
                    }
                    if (packet.flags & tcp_rst)
                    {
                        terminal_error("net:get TLS TCP connection reset");
                        return -1;
                    }
                    uint32_t skip=dihos_tcp_receive_skip(rx_seq,packet.seq,packet.payload_len);
                    if(packet.payload_len && packet.seq!=rx_seq)++g_fetch_noncontiguous;
                    if (packet.payload_len && skip < packet.payload_len)
                    {
                        uint32_t accepted=packet.payload_len-skip;
                        if (accepted > sizeof(g_tls_pending))
                        {
                            terminal_error("net:get TLS TCP segment too large");
                            KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
                            return -1;
                        }
                        memcpy(g_tls_pending, packet.payload+skip, accepted);
                        pending_len = accepted;
                        pending_off = 0u;
                        rx_seq += accepted;
                        tls_deadline = knet_now_ms() + 30000u;
                        KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
                    }
                    else if (packet.payload_len)
                    {
                        KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
                    }
                    if ((packet.flags & tcp_fin) && dihos_tcp_receive_fin(rx_seq,packet.seq,packet.payload_len))
                    {
                        ++rx_seq;
                        tcp_fin_seen = 1u;
                        KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
                    }
                    continue;
                }
            }
        }

        knet_record_tls_error("TLS/HTTPS timeout, engine error ",(uint32_t)br_ssl_engine_last_error(&g_tls_client.eng));
        terminal_print_inline("net:get TLS/HTTPS timeout, engine error ");
        print_dec_inline((uint32_t)br_ssl_engine_last_error(&g_tls_client.eng));
        terminal_print("");
        KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
        return -1;
#endif
    }

    g_fetch_phase="HTTP response";
    terminal_print_inline("net: HTTP ");
    terminal_print_inline(method);
    terminal_print_inline(" ");
    terminal_print(path);
    for(uint32_t offset=0;offset<request_len;){
        if(knet_fetch_cancelled())return -3;
        uint32_t take=request_len-offset;if(take>1300u)take=1300u;
        KNET_SEND_TCP(tx_seq, rx_seq, tcp_psh | tcp_ack, request+offset, take, 0u);
        tx_seq+=take;offset+=take;
    }

    {
    uint32_t http_polls = 0u;
    uint32_t http_scanned = 0u;
    uint64_t http_deadline = knet_now_ms() + 30000u;
    while (!knet_fetch_cancelled() && knet_now_ms() < http_deadline && (knet_link_is_polled() || http_scanned < 4096u))
    {
        tcp_packet packet;
        uint8_t ok;
        uint8_t from_pending = knet_link_pending_frames() ? 1u : 0u;
        ++http_scanned;
        if (!from_pending)
            ++http_polls;
        KNET_PARSE_TCP(packet, ok);
        if (!ok)
            continue;
        if (packet.flags & tcp_rst)
        {
            terminal_error("net:get TCP connection reset");
            return -1;
        }
        uint32_t skip=dihos_tcp_receive_skip(rx_seq,packet.seq,packet.payload_len);
        if(packet.payload_len && packet.seq!=rx_seq)++g_fetch_noncontiguous;
        if (packet.payload_len && skip < packet.payload_len)
        {
            uint32_t take = packet.payload_len-skip;
            rx_seq += take;
            if (take > max_bytes - printed)
                take = max_bytes - printed;
            knet_response_emit(packet.payload+skip, take);
            printed += take;
            KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
            if (printed >= max_bytes)
            {
                if (g_fetch_output)
                    g_fetch_truncated = 1u;
                terminal_warn("net:get output truncated by max= limit");
                KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
                return 0;
            }
        }
        else if (packet.payload_len)
        {
            KNET_SEND_TCP(tx_seq, rx_seq, tcp_ack, 0, 0u, 0u);
        }
        if ((packet.flags & tcp_fin) && dihos_tcp_receive_fin(rx_seq,packet.seq,packet.payload_len))
        {
            ++rx_seq;
            KNET_SEND_TCP(tx_seq, rx_seq, tcp_fin | tcp_ack, 0, 0u, 0u);
            terminal_print("");
            terminal_success("net:get HTTP response complete");
            return 0;
        }
    }
    }

    terminal_error("net:get HTTP response timeout");
    KNET_SEND_TCP(tx_seq, rx_seq, tcp_rst | tcp_ack, 0, 0u, 0u);
    return -1;

#undef KNET_REQ_TEXT
#undef KNET_PARSE_TCP
#undef KNET_SEND_TCP
#undef KNET_TCP_SUM_ADD
}

int knet_usb_get_url(const char *url, uint32_t max_bytes)
{
    uint32_t expected=0;
    if (!__atomic_compare_exchange_n(&g_fetch_busy,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return -2;
    g_fetch_error[0]=0;
    __atomic_store_n(&g_fetch_tls_verified,0,__ATOMIC_RELEASE);
    int rc=knet_usb_request_url(url, max_bytes, "GET", 0, 0u, 0,0,0);
    if(rc && g_fetch_error[0])terminal_error(g_fetch_error);
#if defined(DIHOS_TLS_MODERN)
    knet_tls_end();
#endif
    __atomic_store_n(&g_fetch_busy,0,__ATOMIC_RELEASE);
    return rc;
}

void knet_usb_set_worker_quiet(uint32_t quiet)
{
    __atomic_store_n(&g_worker_quiet, quiet ? 1u : 0u, __ATOMIC_RELEASE);
}

int knet_usb_fetch_request_headers(const char *url, const char *method,
                           const uint8_t *body, uint32_t body_size,
                           const char *content_type,const char *headers,uint32_t header_bytes,
                           uint8_t *response, uint32_t capacity,
                           uint32_t *out_size, uint8_t *out_truncated,
                           volatile uint32_t *cancelled, uint32_t timeout_ms)
{
    int rc;
    uint8_t was_cancelled;
    uint8_t timed_out;
    uint32_t expected = 0u;
    if (out_size)
        *out_size = 0u;
    if (out_truncated)
        *out_truncated = 0u;
    if (!url || !response || capacity < 128u || !out_size || dihos_http_validate_request_headers(headers,header_bytes))
        return -1;
    if (!__atomic_compare_exchange_n(&g_fetch_busy, &expected, 1u, 0,
                                     __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE))
        return -2;

    g_fetch_error[0]=0;
    __atomic_store_n(&g_fetch_tls_verified,0,__ATOMIC_RELEASE);
    g_stream_stopped=0;
    g_fetch_output = response;
    g_fetch_capacity = capacity;
    g_fetch_size = 0u;
    g_fetch_truncated = 0u;
    g_fetch_cancelled = cancelled;
    g_fetch_deadline = knet_now_ms() + (uint64_t)(timeout_ms ? timeout_ms : 45000u);
#if defined(KNET_NATIVE_WIFI)
    (void)knet_refresh_link();
#endif
    int use_usb_background = !knet_link_is_polled();
    if (use_usb_background) usbh_background_network_set(1u);
    terminal_print("net: request begin");
    terminal_flush_log();
    rc = knet_usb_request_url(url, capacity, method, body, body_size, content_type,headers,header_bytes);
    was_cancelled = cancelled && __atomic_load_n(cancelled, __ATOMIC_ACQUIRE);
    timed_out = !was_cancelled && g_fetch_deadline && knet_now_ms() >= g_fetch_deadline;
    if(timed_out)knet_record_timeout();
#if defined(DIHOS_TLS_MODERN)
    knet_tls_end();
#endif
    if (rc != 0 || was_cancelled || timed_out)
    {
        knet_link_status eth_status;
        knet_link_get_status(&eth_status);
        terminal_print_inline("net: Ethernet failure diagnostics: ");
        terminal_print(eth_status.detail);
        memset(g_dns_cache, 0, sizeof(g_dns_cache));
        g_dns_cache_next = 0u;
        knet_link_discard_pending_frames();
    }
    *out_size = g_fetch_size;
    if (out_truncated)
        *out_truncated = g_fetch_truncated;
    g_fetch_output = 0;
    g_fetch_capacity = 0u;
    g_fetch_size = 0u;
    g_fetch_cancelled = 0;
    g_stream_stopped=0;
    g_fetch_deadline = 0u;
    if (use_usb_background) usbh_background_network_set(0u);
    __atomic_store_n(&g_fetch_busy, 0u, __ATOMIC_RELEASE);
    terminal_flush_log();
    return was_cancelled ? -3 : (timed_out ? -4 : rc);
}

int knet_usb_fetch_request(const char *url,const char *method,
                           const uint8_t *body,uint32_t body_size,const char *content_type,
                           uint8_t *response,uint32_t capacity,uint32_t *out_size,uint8_t *out_truncated,
                           volatile uint32_t *cancelled,uint32_t timeout_ms)
{
    return knet_usb_fetch_request_headers(url,method,body,body_size,content_type,0,0,response,capacity,
        out_size,out_truncated,cancelled,timeout_ms);
}
int knet_usb_fetch_url(const char *url, uint8_t *response, uint32_t capacity,
                       uint32_t *out_size, uint8_t *out_truncated,
                       volatile uint32_t *cancelled, uint32_t timeout_ms)
{
    return knet_usb_fetch_request(url, "GET", 0, 0u, 0, response, capacity,
                                  out_size, out_truncated, cancelled, timeout_ms);
}

int knet_usb_dhcp(uint32_t rounds)
{
    uint32_t expected=0;
    if (!__atomic_compare_exchange_n(&g_fetch_busy,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return -2;
#if defined(KNET_NATIVE_WIFI)
    if (!knet_link_online() && kwifi_native_auth_pending()) {
        terminal_print("net: waiting for Wi-Fi authorization before DHCP");
        /* The supplicant enforces its own inactivity timeout. Bound this
         * manual command as well if the exchange keeps making slow progress. */
        uint64_t deadline = knet_now_ms() + 180000u;
        while (kwifi_native_auth_pending() && knet_now_ms() < deadline) {
            knet_link_checkpoint();
            kwifi_poll_native_auth();
            if (knet_link_online()) break;
        }
        if (!knet_link_online()) {
            terminal_warn(kwifi_current_status());
            __atomic_store_n(&g_fetch_busy,0,__ATOMIC_RELEASE);
            return -1;
        }
    }
#endif
    int rc=knet_dhcp_locked(rounds);
    __atomic_store_n(&g_fetch_busy,0,__ATOMIC_RELEASE);
    return rc;
}


static void knet_idle_arp(void)
{
    uint32_t got=0;
    for (uint32_t i=0;i<8;++i)
        if (knet_receive_frame(g_rx,sizeof(g_rx),&got)) break;
}

static void knet_auto_dhcp_send(void)
{
    int rc = g_auto_phase == DHCP_DISCOVER ? dhcp_send(1,0,0,g_auto_attempts) :
                                 dhcp_send(3,g_auto_offer.yiaddr,g_auto_offer.server_id,g_auto_attempts);
    if (!rc) ++g_auto_tx_ok;
}

/* One resumable state-machine step. The ordinary fetch lock also protects the
 * NIC rings and shared DHCP/DNS/TCP buffers against app/terminal requests. */
static void knet_auto_step(void *ctx)
{
    (void)ctx;
    uint32_t expected=0, got=0;
    uint64_t now=dihos_time_monotonic_ms();
    if (!__atomic_compare_exchange_n(&g_fetch_busy,&expected,1,0,__ATOMIC_ACQ_REL,__ATOMIC_ACQUIRE)) return;
    if (knet_refresh_link() != 0) {
        g_knet.link_online=g_knet.configured=g_knet.router_mac_valid=0;
        g_auto_phase=0; g_auto_deadline=now+1000;
        knet_copy(g_knet.detail,sizeof(g_knet.detail),"Ethernet disconnected; waiting for link");
        goto done;
    }
#if defined(KNET_NATIVE_WIFI)
    if (!knet_link_is_polled()) goto done;
#endif
    if (g_knet.configured && !g_auto_phase && (!g_auto_renew || now < g_auto_renew)) { knet_idle_arp(); goto done; }
    if (!g_auto_phase && now >= g_auto_deadline) {
        g_dhcp_xid=KNET_DHCP_XID^(uint32_t)now;
        g_auto_phase=DHCP_DISCOVER; g_auto_attempts=0;
        g_auto_tx_ok=0; g_auto_rx_frames=0;
        knet_copy(g_knet.detail,sizeof(g_knet.detail),"DHCP discovering");
#if defined(KNET_NATIVE_WIFI)
        if (!g_knet.configured && knet_link_is_wifi()) {
            uint32_t previous = dhcp_wifi_previous(knet_wifi_epoch());
            if (previous) {
                memset(&g_auto_offer, 0, sizeof(g_auto_offer));
                g_auto_offer.yiaddr = previous;
                g_auto_phase = DHCP_CONFIRM_PREVIOUS;
                knet_copy(g_knet.detail,sizeof(g_knet.detail),"DHCP confirming previous address");
            }
        }
#endif
        knet_auto_dhcp_send(); g_auto_deadline=now+1000u*dhcp_reply_wait_seconds(g_auto_attempts);
    }
    for (uint32_t i=0;i<32 && g_auto_phase;++i) {
        dhcp_parse_result reply;
        if (knet_receive_frame(g_rx,sizeof(g_rx),&got)) break;
        ++g_auto_rx_frames;
        if (parse_dhcp_packet(g_rx,got,&reply)) continue;
        if (reply.msg_type == 6 && reply.server_id) {
#if defined(KNET_NATIVE_WIFI)
            if (g_auto_phase == DHCP_CONFIRM_PREVIOUS) {
                g_wifi_rejected_hint_epoch = knet_wifi_epoch();
                g_auto_deadline = now;
                break;
            }
#endif
            g_knet.configured=0; g_auto_phase=DHCP_IDLE; g_auto_deadline=now+1000; break;
        }
        if (g_auto_phase == DHCP_DISCOVER && reply.msg_type == 2 && reply.server_id && reply.yiaddr) {
            g_auto_offer=reply; g_auto_phase=DHCP_SELECT; g_auto_attempts=0;
            knet_auto_dhcp_send(); g_auto_deadline=now+1000u*dhcp_reply_wait_seconds(g_auto_attempts);
        } else if ((g_auto_phase == DHCP_SELECT || g_auto_phase == DHCP_CONFIRM_PREVIOUS) && reply.msg_type == 5) {
            if (!reply.server_id || reply.yiaddr != g_auto_offer.yiaddr ||
                (g_auto_offer.server_id && reply.server_id != g_auto_offer.server_id)) continue;
            g_knet.ip=reply.yiaddr;
            g_knet.mask=reply.mask ? reply.mask : g_auto_offer.mask;
            g_knet.router=reply.router ? reply.router : g_auto_offer.router;
            g_knet.dns=reply.dns ? reply.dns : g_auto_offer.dns;
            g_knet.configured=1; g_knet.router_mac_valid=0;
            memset(g_dns_cache,0,sizeof(g_dns_cache));
            uint32_t lease=reply.lease_seconds ? reply.lease_seconds : 3600;
            g_auto_renew=now+(uint64_t)lease*500; /* reacquire at T1, outside active requests */
            g_auto_phase=0;
            knet_copy(g_knet.detail,sizeof(g_knet.detail),knet_link_is_hyperv() ? "DHCP configured (Hyper-V)" : "DHCP configured (Wi-Fi)");
        }
    }
    if (g_auto_phase == DHCP_CONFIRM_PREVIOUS && now >= g_auto_deadline) {
        ++g_dhcp_xid;
        g_auto_phase = DHCP_DISCOVER;
        g_auto_attempts = 0;
        knet_copy(g_knet.detail,sizeof(g_knet.detail),"DHCP discovering");
        knet_auto_dhcp_send();
        g_auto_deadline = now + 1000u * dhcp_reply_wait_seconds(0);
    } else if (g_auto_phase && now >= g_auto_deadline) {
        if (++g_auto_attempts >= 4) {
#if defined(KNET_NATIVE_WIFI)
            if (knet_link_is_wifi()) {
                terminal_print_inline(g_auto_phase == 1 ? "[K:WIFI] DHCP waiting for OFFER" :
                                                          "[K:WIFI] DHCP waiting for ACK");
                terminal_print_inline(" driver accepted sends=");
                terminal_print_inline_hex32(g_auto_tx_ok);
                terminal_print_inline(" received ARP/IPv4 frames=");
                terminal_print_inline_hex32(g_auto_rx_frames);
                terminal_print("");
                knet_link_diag_print();
            }
#endif
            g_auto_phase=0; g_knet.configured=0; g_auto_deadline=now+30000;
            knet_copy(g_knet.detail,sizeof(g_knet.detail),"DHCP timed out; retrying in 30 seconds");
        } else {
            knet_auto_dhcp_send();
            g_auto_deadline=now+1000u*dhcp_reply_wait_seconds(g_auto_attempts);
        }
    }
done:
    __atomic_store_n(&g_fetch_busy,0,__ATOMIC_RELEASE);
}

void knet_usb_background_poll(void)
{
#if defined(KNET_NATIVE_WIFI)
    /* The UI's core-0 network continuation owns this poll. Authentication
     * can progress before the controlled port becomes available to DHCP. */
    if (!knet_link_is_hyperv())
        kwifi_poll_native_auth();
    if (!knet_link_background_enabled()) return;
#else
    if (!knet_link_is_hyperv()) return;
#endif
    uint64_t now=dihos_time_monotonic_ms();
    if (now < g_auto_dispatch) return;
    g_auto_dispatch=now+50;
    /* Called only by the core-0 network continuation, with the same polling
     * checkpoints as fetches. DHCP must not depend on a remote worker. */
    knet_auto_step(0);
}
