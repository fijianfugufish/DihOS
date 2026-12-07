#include "crypto/kwifi_peap_inner.h"
#include "crypto/kwifi_crypto.h"
#include "system/entropy.h"
#include <string.h>

static uint16_t read16(const uint8_t *p) { return (uint16_t)((p[0] << 8) | p[1]); }
static void write16(uint8_t *p, size_t v) { p[0] = (uint8_t)(v >> 8); p[1] = (uint8_t)v; }

static int result_extensions(kwifi_inner_state *s, const uint8_t *p, size_t n,
                             uint8_t *out, size_t cap, size_t *written)
{
    int success = 0;
    for (size_t off = 5; off < n;) {
        if (n-off < 4) return -1;
        unsigned type = read16(p+off), len = read16(p+off+2);
        off += 4;
        if (len > n-off) return -1;
        if ((type & 0x3fff) == 3) {
            if (success || len != 2 || read16(p+off) != 1) return -1;
            success = 1;
        } else if (type & 0x8000) {
            return -1; /* do not acknowledge an unimplemented mandatory TLV */
        }
        off += len;
    }
    if (!success || !s->proof_ok || cap < 11) return -1;
    uint8_t reply[] = {2,p[1],0,11,33,0x80,3,0,2,0,1};
    memcpy(out,reply,sizeof(reply));
    *written = sizeof(reply);
    s->result_ok = 1;
    return 0;
}

int kwifi_inner_request(kwifi_inner_state *s, const char *user, const char *password,
                        const uint8_t *p, size_t n, uint8_t *out, size_t cap, size_t *written)
{
    if (!s || !p || !n || !out || !written || !user || !password) return -1;
    *written = 0;
    /* PEAPv0 keeps the full EAP header for Extensions. Some servers also
     * send a full Identity request. Ordinary method replies are compressed. */
    if (n >= 5 && p[0] <= 4 && p[4] == 33 && (p[2] == 0 || read16(p+2) == n)) {
        if (p[0] != 1 || read16(p+2) != n) return -1;
        return result_extensions(s,p,n,out,cap,written);
    }
    if (n >= 4 && p[0] <= 4 && read16(p+2) == n &&
        !(n == 5 && p[0] == 1 && p[4] == 1))
        return -1;
    size_t user_len = strlen(user);
    if (!user_len || user_len > 256) return -1;
    if (p[0] == 1) {
        if (s->challenged || cap < 1 + user_len) return -1;
        out[0] = 1;
        memcpy(out+1,user,user_len);
        *written = user_len+1;
        return 0;
    }
    if (p[0] == 2) { /* Notification carries an empty response. */
        if (!cap) return -1;
        out[0] = 2;
        *written = 1;
        return 0;
    }
    if (p[0] != 26) {
        if (p[0] < 4 || s->challenged || cap < 2) return -1;
        out[0] = 3; out[1] = 26; /* EAP-Nak requesting MSCHAPv2 */
        *written = 2;
        return 0;
    }
    if (n < 5 || read16(p+3) != n-1) return -1;
    if (p[1] == 1) {
        size_t len = 55 + user_len;
        if (n < 22 || p[5] != 16 || cap < len || s->proof_ok) return -1;
        if (s->challenged && s->challenge_id == p[2] && memcmp(s->challenge,p+6,16))
            return -1; /* retransmissions with the same ID retain their challenge */
        if (!s->challenged || s->challenge_id != p[2]) {
            if (dihos_entropy_fill(s->peer_challenge,16) != 0) return -1;
            memcpy(s->challenge,p+6,16);
            s->challenge_id = p[2];
            if (kwifi_mschapv2_generate_nt_response(s->challenge,s->peer_challenge,user,password,
                                                    s->nt_response))
                return -1;
            kwifi_mschapv2_generate_authenticator_response(password,s->nt_response,s->peer_challenge,
                                                           s->challenge,user,s->server_proof);
            s->challenged = 1;
        }
        out[0] = 26; out[1] = 2; out[2] = p[2];
        write16(out+3,len-1); out[5] = 49;
        memcpy(out+6,s->peer_challenge,16);
        memset(out+22,0,8);
        memcpy(out+30,s->nt_response,24);
        out[54] = 0;
        memcpy(out+55,user,user_len);
        *written = len;
        return 0;
    }
    if (p[1] != 3 || !s->challenged || n < 47 || cap < 2 ||
        (n > 47 && p[47] != ' ')) return -1;
    unsigned diff = 0;
    for (unsigned i = 0; i < 42; ++i) {
        uint8_t ch = p[5+i];
        if (i >= 2 && ch >= 'a' && ch <= 'f') ch -= 'a'-'A';
        diff |= ch ^ (uint8_t)s->server_proof[i];
    }
    if (diff) return -1;
    s->proof_ok = 1;
    out[0] = 26; out[1] = 3;
    *written = 2;
    return 0;
}
