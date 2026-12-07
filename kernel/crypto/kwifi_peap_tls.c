#include "net/dihos_tls_build.h"
#include "crypto/kwifi_peap_tls.h"
#include "net/knet_tls.h"
#include "system/dihos_time.h"
#include "system/entropy.h"
#include "kwrappers/string.h"
#include <mbedtls/ssl.h>
#include <mbedtls/sha256.h>
#include <mbedtls/sha1.h>
#include <mbedtls/pem.h>
#include <mbedtls/oid.h>
#include <mbedtls/platform.h>
#include <mbedtls/platform_util.h>
#include <mbedtls/x509_crt.h>
#include <psa/crypto.h>

#define PEAP_LENGTH 0x80u
#define PEAP_MORE 0x40u
#define PEAP_START 0x20u
#define PEAP_VERSION 0x07u
#define PEAP_MAX_FLIGHT 65536u
#define PEAP_FRAGMENT_BYTES 1000u
#define PEAP_INNER_MAX 4096u
#define PEAP_INVALID MBEDTLS_ERR_SSL_BAD_INPUT_DATA

static struct {
    mbedtls_ssl_context ssl;
    mbedtls_ssl_config conf;
    mbedtls_x509_crt ca;
    int live, started, verified;
    uint8_t rx[PEAP_MAX_FLIGHT], tx[PEAP_MAX_FLIGHT];
    size_t rx_len, rx_pos, rx_expected, tx_len, tx_pos;
    uint8_t plain[PEAP_INNER_MAX], inner_reply[PEAP_INNER_MAX];
    uint8_t last_hash[32], last_reply[PEAP_FRAGMENT_BYTES + 5];
    size_t last_reply_len;
    uint8_t last_identifier;
    uint8_t pins[8][20];
    size_t num_pins;
    int found_anchor;
    int allow_sha1_leaf;
    uint8_t sha1_leaf_sha256[32];
} peap;

/* Verification may release its peer chain before the caller sees the error. */
static uint8_t issuer_hint[16384];
static size_t issuer_hint_len;
static uint8_t server_der[16384];
static size_t server_der_len;
static uint32_t verification_flags;

const uint8_t *kwifi_peap_rejected_server(size_t *size)
{
    *size = verification_flags ? server_der_len : 0;
    return *size ? server_der : NULL;
}

const char *kwifi_peap_verify_failure(uint32_t *flags)
{
    uint32_t f = *flags = verification_flags;
    if (!f) return NULL;
    if (f == UINT32_MAX) return "PEAP certificate validation could not finish";
    if (f & MBEDTLS_X509_BADCERT_EXPIRED) return "PEAP certificate expired according to the device UTC clock";
    if (f & MBEDTLS_X509_BADCERT_FUTURE) return "PEAP certificate is not yet valid according to the device UTC clock";
    if (f & MBEDTLS_X509_BADCERT_BAD_MD) return "PEAP certificate uses an unsupported signature hash";
    if (f & (MBEDTLS_X509_BADCERT_BAD_KEY | MBEDTLS_X509_BADCERT_BAD_PK))
        return "PEAP certificate uses an unsupported key size or algorithm";
    if (f & MBEDTLS_X509_BADCERT_EXT_KEY_USAGE) return "PEAP certificate lacks the required server authentication purpose";
    if (f & MBEDTLS_X509_BADCERT_KEY_USAGE) return "PEAP certificate key usage does not permit this TLS exchange";
    if (f & MBEDTLS_X509_BADCERT_NOT_TRUSTED) return "PEAP could not verify a signature path to the configured CA";
    return "PEAP server certificate validation failed (see verification flags)";
}

const uint8_t *kwifi_peap_issuer_hint(size_t *size)
{
    *size = issuer_hint_len;
    return issuer_hint_len ? issuer_hint : NULL;
}

static int random_bytes(void *ctx, unsigned char *out, size_t len)
{
    (void)ctx;
    return dihos_entropy_fill(out, len) == 0 ? 0 : MBEDTLS_ERR_SSL_INTERNAL_ERROR;
}

static int send_bytes(void *ctx, const unsigned char *bytes, size_t len)
{
    (void)ctx;
    if (len > sizeof(peap.tx) - peap.tx_len)
        return MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL;
    memcpy(peap.tx + peap.tx_len, bytes, len);
    peap.tx_len += len;
    return (int)len;
}

static int receive_bytes(void *ctx, unsigned char *bytes, size_t len)
{
    (void)ctx;
    size_t pending = peap.rx_len - peap.rx_pos;
    if (!pending)
        return MBEDTLS_ERR_SSL_WANT_READ;
    if (len > pending)
        len = pending;
    memcpy(bytes, peap.rx + peap.rx_pos, len);
    peap.rx_pos += len;
    return (int)len;
}

void kwifi_peap_tls_end(void)
{
    if (peap.live) {
        mbedtls_ssl_free(&peap.ssl);
        mbedtls_ssl_config_free(&peap.conf);
        mbedtls_x509_crt_free(&peap.ca);
    }
    mbedtls_platform_zeroize(&peap, sizeof(peap));
}

static int matches_pin(const uint8_t *der, size_t size)
{
    uint8_t thumbprint[20];
    if (mbedtls_sha1(der, size, thumbprint)) return 0;
    for (size_t i = 0; i < peap.num_pins; ++i)
        if (!memcmp(peap.pins[i], thumbprint, sizeof(thumbprint))) return 1;
    return 0;
}

static int is_ca(const mbedtls_x509_crt *cert)
{
    return mbedtls_x509_crt_get_ca_istrue(cert) &&
           !mbedtls_x509_crt_check_key_usage(cert, MBEDTLS_X509_KU_KEY_CERT_SIGN);
}

void kwifi_peap_allow_sha1_leaf(const uint8_t sha256[32])
{
    if (peap.live && peap.num_pins && !peap.started) {
        memcpy(peap.sha1_leaf_sha256, sha256, 32);
        peap.allow_sha1_leaf = 1;
    }
}

static int verify_eap_server(void *ctx, mbedtls_x509_crt *cert, int depth, uint32_t *flags)
{
    (void)ctx;
    if (depth != 0) return 0;
    if (peap.allow_sha1_leaf && (*flags & MBEDTLS_X509_BADCERT_BAD_MD) &&
        cert->MBEDTLS_PRIVATE(sig_md) == MBEDTLS_MD_SHA1) {
        uint8_t digest[32];
        if (!mbedtls_sha256(cert->raw.p, cert->raw.len, digest, 0) &&
            !memcmp(digest, peap.sha1_leaf_sha256, sizeof(digest)))
            *flags &= ~MBEDTLS_X509_BADCERT_BAD_MD;
    }
    if (cert->raw.p && cert->raw.len <= sizeof(server_der)) {
        memcpy(server_der,cert->raw.p,cert->raw.len);
        server_der_len = cert->raw.len;
    }
    /* Windows PEAP requires an explicit id-kp-serverAuth on the leaf. */
    for (const mbedtls_x509_sequence *eku = &cert->ext_key_usage; eku; eku = eku->next)
        if (eku->buf.len == MBEDTLS_OID_SIZE(MBEDTLS_OID_SERVER_AUTH) &&
            !memcmp(eku->buf.p, MBEDTLS_OID_SERVER_AUTH, eku->buf.len))
            return 0;
    *flags |= MBEDTLS_X509_BADCERT_EXT_KEY_USAGE;
    return 0;
}

/* The verifier takes ownership of the returned certificates. It still builds
 * and validates the entire path, including signatures, dates and constraints. */
static int pinned_ca_candidates(void *ctx, const mbedtls_x509_crt *child,
                                mbedtls_x509_crt **candidates)
{
    (void)ctx;
    *candidates = NULL;
    if (!issuer_hint_len) {
        const mbedtls_x509_crt *last = child;
        while (last->next && last->next->raw.p) last = last->next;
        if (last->raw.p && last->raw.len <= sizeof(issuer_hint)) {
            memcpy(issuer_hint,last->raw.p,last->raw.len);
            issuer_hint_len = last->raw.len;
        }
    }
    for (unsigned source = 0; source < 2; ++source) {
        const mbedtls_x509_crt *cert = source ? child->next : &peap.ca;
        for (; cert && cert->raw.p; cert = cert->next) {
            if (!is_ca(cert) || !matches_pin(cert->raw.p, cert->raw.len)) continue;
            if (!*candidates) {
                *candidates = mbedtls_calloc(1, sizeof(**candidates));
                if (!*candidates) return MBEDTLS_ERR_X509_ALLOC_FAILED;
                mbedtls_x509_crt_init(*candidates);
            }
            int rc = mbedtls_x509_crt_parse_der(*candidates, cert->raw.p, cert->raw.len);
            if (rc) return rc;
            peap.found_anchor = 1;
        }
    }
    return 0;
}

/* Only pinned certificates become resident trust anchors. The public bundle
 * may be much larger than the school's list of one or two roots. */
static int load_pinned_anchors(const uint8_t *ca, size_t size)
{
    if (size && ca[0] == 0x30u)
        return matches_pin(ca, size) ? mbedtls_x509_crt_parse_der(&peap.ca, ca, size) : 0;
    if (!size || ca[size-1] != 0) return MBEDTLS_ERR_X509_INVALID_FORMAT;
    while (size > 1u) {
        mbedtls_pem_context pem;
        size_t used = 0, der_len = 0;
        mbedtls_pem_init(&pem);
        int rc = mbedtls_pem_read_buffer(&pem, "-----BEGIN CERTIFICATE-----",
                                         "-----END CERTIFICATE-----", ca, NULL, 0, &used);
        if (!rc) {
            const uint8_t *der = mbedtls_pem_get_buffer(&pem, &der_len);
            if (matches_pin(der, der_len))
                rc = mbedtls_x509_crt_parse_der(&peap.ca, der, der_len);
        }
        mbedtls_pem_free(&pem);
        if (rc == MBEDTLS_ERR_PEM_NO_HEADER_FOOTER_PRESENT) break;
        if (rc) return rc;
        if (!used || used >= size) return MBEDTLS_ERR_X509_INVALID_FORMAT;
        ca += used;
        size -= used;
    }
    return 0;
}

static int begin(const char *server_name, const uint8_t pins[][20], size_t pin_count,
                 const uint8_t *ca, size_t ca_len)
{
    uint64_t utc;
    issuer_hint_len = 0;
    server_der_len = 0;
    verification_flags = 0;
    kwifi_peap_tls_end();
    if ((!pin_count && (!server_name || !*server_name)) || pin_count > 8 ||
        (!!pins != !!pin_count) || (!!ca != !!ca_len))
        return PEAP_INVALID;
    if (dihos_time_utc(&utc) || !utc) return KWIFI_PEAP_ERR_CLOCK;
    if (pin_count) memcpy(peap.pins, pins, pin_count * 20u);
    peap.num_pins = pin_count;
    int rc = (int)psa_crypto_init();
    if (rc)
        return rc;
    mbedtls_ssl_init(&peap.ssl);
    mbedtls_ssl_config_init(&peap.conf);
    mbedtls_x509_crt_init(&peap.ca);
    peap.live = 1;
    int custom_ca = ca != NULL;
    if (!ca)
        ca = knet_tls_builtin_ca_pem(&ca_len);
    rc = pin_count ? load_pinned_anchors(ca, ca_len) : mbedtls_x509_crt_parse(&peap.ca, ca, ca_len);
    if (rc) {
        if (rc > 0) rc = MBEDTLS_ERR_X509_INVALID_FORMAT;
        goto failed;
    }
    if (custom_ca && pin_count && !peap.ca.raw.p) {
        rc = KWIFI_PEAP_ERR_ANCHOR_MISSING;
        goto failed;
    }
    if (custom_ca) {
        for (const mbedtls_x509_crt *cert = &peap.ca; cert; cert = cert->next) {
            if (!is_ca(cert)) {
                rc = MBEDTLS_ERR_X509_INVALID_FORMAT;
                goto failed;
            }
        }
    }
    rc = mbedtls_ssl_config_defaults(&peap.conf, MBEDTLS_SSL_IS_CLIENT,
                                     MBEDTLS_SSL_TRANSPORT_STREAM, MBEDTLS_SSL_PRESET_DEFAULT);
    if (rc) goto failed;
    mbedtls_ssl_conf_authmode(&peap.conf, MBEDTLS_SSL_VERIFY_REQUIRED);
    mbedtls_ssl_conf_verify(&peap.conf, verify_eap_server, NULL);
    if (pin_count)
        mbedtls_ssl_conf_ca_cb(&peap.conf, pinned_ca_candidates, NULL);
    else
        mbedtls_ssl_conf_ca_chain(&peap.conf, &peap.ca, NULL);
    mbedtls_ssl_conf_rng(&peap.conf, random_bytes, NULL);
    /* PEAPv0 with legacy MSK derivation uses the TLS 1.2 exchange. */
    mbedtls_ssl_conf_min_tls_version(&peap.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_max_tls_version(&peap.conf, MBEDTLS_SSL_VERSION_TLS1_2);
    mbedtls_ssl_conf_session_tickets(&peap.conf, MBEDTLS_SSL_SESSION_TICKETS_DISABLED);
    mbedtls_ssl_conf_renegotiation(&peap.conf, MBEDTLS_SSL_RENEGOTIATION_DISABLED);
    rc = mbedtls_ssl_setup(&peap.ssl, &peap.conf);
    if (rc) goto failed;
    rc = mbedtls_ssl_set_hostname(&peap.ssl, server_name);
    if (rc) goto failed;
    mbedtls_ssl_set_bio(&peap.ssl, NULL, send_bytes, receive_bytes, NULL);
    return 0;
failed:
    kwifi_peap_tls_end();
    return rc;
}

int kwifi_peap_tls_begin(const char *server_name, const uint8_t *ca, size_t ca_len)
{
    return begin(server_name, NULL, 0, ca, ca_len);
}

int kwifi_peap_tls_begin_pinned(const uint8_t pins[][20], size_t count,
                                const uint8_t *ca, size_t ca_len)
{
    return begin(NULL, pins, count, ca, ca_len);
}

static int process_flight(kwifi_peap_inner_fn inner)
{
    int rc;
    if (!peap.verified) {
        rc = mbedtls_ssl_handshake(&peap.ssl);
        if (rc == MBEDTLS_ERR_SSL_WANT_READ) return 0;
        if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED || rc == MBEDTLS_ERR_SSL_BAD_CERTIFICATE)
            verification_flags = mbedtls_ssl_get_verify_result(&peap.ssl);
        if (rc == MBEDTLS_ERR_X509_CERT_VERIFY_FAILED && peap.num_pins && !peap.found_anchor)
            return KWIFI_PEAP_ERR_ANCHOR_MISSING;
        if (rc) return rc;
        if (!mbedtls_ssl_get_peer_cert(&peap.ssl) || mbedtls_ssl_get_verify_result(&peap.ssl))
            return MBEDTLS_ERR_X509_CERT_VERIFY_FAILED;
        peap.verified = 1;
    }
    size_t plain_len = 0, response_len = 0;
    while (peap.rx_pos < peap.rx_len || mbedtls_ssl_check_pending(&peap.ssl)) {
        if (plain_len == sizeof(peap.plain)) return MBEDTLS_ERR_SSL_BUFFER_TOO_SMALL;
        rc = mbedtls_ssl_read(&peap.ssl, peap.plain + plain_len, sizeof(peap.plain) - plain_len);
        if (rc == MBEDTLS_ERR_SSL_WANT_READ) break;
        if (rc <= 0) return rc ? rc : MBEDTLS_ERR_SSL_CONN_EOF;
        plain_len += (size_t)rc;
    }
    if (!plain_len) return 0;
    if (!inner) return PEAP_INVALID;
    rc = inner(peap.plain, plain_len, peap.inner_reply, sizeof(peap.inner_reply), &response_len);
    mbedtls_platform_zeroize(peap.plain, plain_len);
    if (rc || response_len > sizeof(peap.inner_reply)) return PEAP_INVALID;
    if (!response_len) return 0;
    rc = mbedtls_ssl_write(&peap.ssl, peap.inner_reply, response_len);
    mbedtls_platform_zeroize(peap.inner_reply, response_len);
    return rc == (int)response_len ? 0 : (rc < 0 ? rc : MBEDTLS_ERR_SSL_INTERNAL_ERROR);
}

static int accept_fragment(const uint8_t *method, size_t n, kwifi_peap_inner_fn inner)
{
    unsigned flags = *method++;
    --n;
    if (flags & 0x18u) return PEAP_INVALID;
    if (flags & PEAP_START) {
        if (peap.started || (flags & (PEAP_MORE | PEAP_LENGTH)) || n) return PEAP_INVALID;
        peap.started = 1;
        return process_flight(inner);
    }
    if (!peap.started || (flags & PEAP_VERSION)) return PEAP_INVALID;
    if (peap.tx_pos < peap.tx_len)
        return flags == 0 && n == 0 ? 0 : PEAP_INVALID;
    if (flags & PEAP_LENGTH) {
        if (peap.rx_expected || n < 4u) return PEAP_INVALID;
        uint32_t total = ((uint32_t)method[0] << 24) | ((uint32_t)method[1] << 16) |
                         ((uint32_t)method[2] << 8) | method[3];
        if (!total || total > sizeof(peap.rx)) return PEAP_INVALID;
        peap.rx_expected = total;
        method += 4;
        n -= 4;
    }
    if (!n || n > sizeof(peap.rx) - peap.rx_len) return PEAP_INVALID;
    memcpy(peap.rx + peap.rx_len, method, n);
    peap.rx_len += n;
    if (flags & PEAP_MORE)
        return peap.rx_len < peap.rx_expected ? 0 : PEAP_INVALID;
    if (peap.rx_expected && peap.rx_len != peap.rx_expected) return PEAP_INVALID;
    int rc = process_flight(inner);
    if (peap.rx_pos != peap.rx_len && !rc) rc = PEAP_INVALID;
    peap.rx_pos = peap.rx_len = peap.rx_expected = 0;
    return rc;
}

static size_t make_fragment(uint8_t *out, size_t cap)
{
    size_t pending = peap.tx_len - peap.tx_pos, off = 1;
    size_t take = pending;
    out[0] = 0;
    if (take > PEAP_FRAGMENT_BYTES || take > cap - 1u) {
        out[0] = PEAP_MORE;
        if (!peap.tx_pos) {
            out[0] |= PEAP_LENGTH;
            out[1] = (uint8_t)(pending >> 24);
            out[2] = (uint8_t)(pending >> 16);
            out[3] = (uint8_t)(pending >> 8);
            out[4] = (uint8_t)pending;
            off = 5;
        }
        take = cap - off;
        if (take > PEAP_FRAGMENT_BYTES) take = PEAP_FRAGMENT_BYTES;
    }
    memcpy(out + off, peap.tx + peap.tx_pos, take);
    peap.tx_pos += take;
    if (peap.tx_pos == peap.tx_len)
        peap.tx_pos = peap.tx_len = 0;
    return off + take;
}

int kwifi_peap_tls_request(uint8_t identifier, const uint8_t *method, size_t method_len,
                           uint8_t *reply, size_t cap, size_t *reply_len,
                           kwifi_peap_inner_fn inner)
{
    uint8_t digest[32];
    if (!reply_len) return PEAP_INVALID;
    *reply_len = 0;
    if (!peap.live || !method || !method_len || method_len > PEAP_MAX_FLIGHT + 5u ||
        !reply || cap < 6u)
        return PEAP_INVALID;
    int rc = mbedtls_sha256(method, method_len, digest, 0);
    if (rc) goto failed;
    if (peap.last_reply_len && identifier == peap.last_identifier) {
        if (memcmp(digest, peap.last_hash, sizeof(digest)) || cap < peap.last_reply_len) {
            rc = PEAP_INVALID;
            goto failed;
        }
    } else {
        rc = accept_fragment(method, method_len, inner);
        if (rc) goto failed;
        if (cap > sizeof(peap.last_reply)) cap = sizeof(peap.last_reply);
        peap.last_reply_len = make_fragment(peap.last_reply, cap);
        peap.last_identifier = identifier;
        memcpy(peap.last_hash, digest, sizeof(digest));
    }
    memcpy(reply, peap.last_reply, peap.last_reply_len);
    *reply_len = peap.last_reply_len;
    return 0;
failed:
    kwifi_peap_tls_end();
    return rc;
}

int kwifi_peap_tls_msk(uint8_t out[64])
{
    static const char label[] = "client EAP encryption";
    if (!out || !peap.verified) return PEAP_INVALID;
    return mbedtls_ssl_export_keying_material(&peap.ssl, out, 64, label, sizeof(label)-1,
                                              NULL, 0, 0);
}
