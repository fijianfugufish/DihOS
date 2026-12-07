#pragma once
#include <stdint.h>
#include <stddef.h>

typedef int (*kwifi_peap_inner_fn)(const uint8_t *request, size_t request_len,
                                   uint8_t *reply, size_t capacity, size_t *reply_len);

/* The server name is the configured RADIUS identity. A supplied CA replaces
 * the public roots for this connection. PEM input includes its final NUL. */
int kwifi_peap_tls_begin(const char *server_name, const uint8_t *ca, size_t ca_len);
/* PEAP deployments can instead restrict server identity to named CA thumbprints.
 * These are SHA-1 over the exact DER certificate, as in Windows PEAP profiles. */
#define KWIFI_PEAP_ERR_ANCHOR_MISSING (-200000)
#define KWIFI_PEAP_ERR_CLOCK          (-200001)
int kwifi_peap_tls_begin_pinned(const uint8_t pins[][20], size_t count,
                                const uint8_t *ca, size_t ca_len);
/* Optional exception for the exact leaf in the current pinned session. */
void kwifi_peap_allow_sha1_leaf(const uint8_t sha256[32]);
/* method and reply start with the PEAP flags octet, after the outer EAP type. */
int kwifi_peap_tls_request(uint8_t identifier, const uint8_t *method, size_t method_len,
                           uint8_t *reply, size_t capacity, size_t *reply_len,
                           kwifi_peap_inner_fn inner);
/* Use only after successful inner authentication and outer EAP Success. */
int kwifi_peap_tls_msk(uint8_t out[64]);
void kwifi_peap_tls_end(void);
/* Public DER for offline issuer discovery. Never used as a trust anchor. */
const uint8_t *kwifi_peap_issuer_hint(size_t *size);
/* Available after a certificate rejection, until the next TLS session. */
const uint8_t *kwifi_peap_rejected_server(size_t *size);
const char *kwifi_peap_verify_failure(uint32_t *flags);
