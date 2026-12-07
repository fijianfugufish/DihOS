#pragma once
#include <stddef.h>
#include <stdint.h>

typedef struct {
    uint8_t challenge[16], peer_challenge[16], nt_response[24], challenge_id;
    char server_proof[43];
    uint8_t challenged, proof_ok, result_ok;
} kwifi_inner_state;

/* Caller supplies plaintext only from the verified PEAPv0 TLS session. */
int kwifi_inner_request(kwifi_inner_state *s, const char *user, const char *password,
                        const uint8_t *p, size_t n, uint8_t *out, size_t cap, size_t *written);
