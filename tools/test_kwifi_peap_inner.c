/* RFC 2759 section 9.2, plus PEAPv0 compressed method and protected Result. */
#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "crypto/kwifi_crypto.h"
#include "crypto/kwifi_peap_inner.h"

static const uint8_t authenticator[] = {0x5b,0x5d,0x7c,0x7d,0x7b,0x3f,0x2f,0x3e,0x3c,0x2c,0x60,0x21,0x32,0x26,0x26,0x28};
static const uint8_t peer[] = {0x21,0x40,0x23,0x24,0x25,0x5e,0x26,0x2a,0x28,0x29,0x5f,0x2b,0x3a,0x33,0x7c,0x7e};
static const uint8_t nt[] = {0x82,0x30,0x9e,0xcd,0x8d,0x70,0x8b,0x5e,0xa0,0x8f,0xaa,0x39,0x81,0xcd,0x83,0x54,0x42,0x33,0x11,0x4a,0x3d,0x85,0xd6,0xdf};
static const uint8_t pw_hash[] = {0x44,0xeb,0xba,0x8d,0x53,0x12,0xb8,0xd6,0x11,0x47,0x44,0x11,0xf5,0x69,0x89,0xae};
static const char proof[] = "S=407A5589115FD0D6209F510FE9C04566932CDA56";
static const char domain_user[] = "DOMAIN\\User";
static unsigned entropy_calls;

int dihos_entropy_fill(void *output, size_t bytes)
{
    assert(bytes == sizeof(peer));
    memcpy(output, peer, bytes);
    ++entropy_calls;
    return 0;
}

static void password_encoding(void)
{
    uint8_t hash[16], expected[16];
    assert(!kwifi_mschapv2_nt_password_hash("clientPass", hash));
    assert(!memcmp(hash, pw_hash, sizeof(hash)));
    const uint8_t expected_utf16[] = {0x41,0x00,0xe9,0x00,0x34,0xd8,0x1e,0xdd};
    kwifi_md4(expected_utf16, sizeof(expected_utf16), expected);
    assert(!kwifi_mschapv2_nt_password_hash("A\xc3\xa9\xf0\x9d\x84\x9e", hash));
    assert(!memcmp(hash, expected, sizeof(hash)));
    const char *bad[] = {"\xe2\x82","\xed\xa0\x80","\xf4\x90\x80\x80","\xc0\xaf","\x80","\xe0\x80\x80"};
    for (unsigned i = 0; i < sizeof(bad) / sizeof(*bad); ++i)
        assert(kwifi_mschapv2_nt_password_hash(bad[i], hash) < 0);
    char long_password[258];
    memset(long_password, 'x', sizeof(long_password));
    long_password[256] = 0;
    assert(!kwifi_mschapv2_nt_password_hash(long_password, hash));
    long_password[256] = 'x';
    long_password[257] = 0;
    assert(kwifi_mschapv2_nt_password_hash(long_password, hash) < 0);
}

static void exchange(void)
{
    kwifi_inner_state s = {0};
    size_t written = 0;
    uint8_t out[128], previous[128], challenge[22] = {26,1,0x17,0,21,16};
    uint8_t success[47] = {26,3,0x17,0,46};
    uint8_t result[] = {1,0x91,0,11,33,0x80,3,0,2,0,1};
    uint8_t id[] = {1}, full_identity[] = {1,0x6a,0,5,1};
    uint8_t mandatory[] = {1,0x91,0,15,33,0x80,3,0,2,0,1,0x80,99,0,0};
    uint8_t duplicate_tlv[] = {1,0x91,0,17,33,0x80,3,0,2,0,1,0x80,3,0,2,0,1};
    uint8_t challenge_hash[8], upn_hash[8];
    const uint8_t expected_challenge[] = {0xd0,0x2e,0x43,0x86,0xbc,0xe9,0x12,0x26};
    kwifi_mschapv2_challenge_hash(peer, authenticator, domain_user, challenge_hash);
    kwifi_mschapv2_challenge_hash(peer, authenticator, "User@example.test", upn_hash);
    assert(!memcmp(challenge_hash, expected_challenge, 8) && memcmp(challenge_hash, upn_hash, 8));
    memcpy(challenge + 6, authenticator, 16);
    memcpy(success + 5, proof, 42);

#define REQUEST(msg) kwifi_inner_request(&s,domain_user,"clientPass",msg,sizeof(msg),out,sizeof(out),&written)
    assert(!REQUEST(id) && written == sizeof(domain_user) && out[0] == 1);
    assert(!memcmp(out + 1, domain_user, strlen(domain_user)));
    assert(!REQUEST(full_identity) && written == sizeof(domain_user) && out[0] == 1);
    assert(REQUEST(result) < 0 && !s.result_ok);
    assert(REQUEST(success) < 0 && !s.proof_ok);
    assert(!REQUEST(challenge) && written == 55 + strlen(domain_user));
    assert(out[0] == 26 && out[1] == 2 && out[2] == challenge[2] && out[3] == 0);
    assert(out[4] == written - 1 && out[5] == 49 && out[54] == 0);
    assert(!memcmp(out + 6, peer, 16) && !memcmp(out + 22, (uint8_t[8]){0}, 8));
    assert(!memcmp(out + 30, nt, 24) && !memcmp(out + 55, domain_user, strlen(domain_user)));
    assert(!strcmp(s.server_proof, proof));
    memcpy(previous, out, written);
    assert(!REQUEST(challenge) && entropy_calls == 1 && !memcmp(previous, out, written));
    challenge[6] ^= 1;
    assert(REQUEST(challenge) < 0 && written == 0 && entropy_calls == 1);
    success[1] = 4;
    assert(REQUEST(success) < 0 && !s.proof_ok && !s.result_ok);
    success[1] = 3;
    success[7] ^= 1;
    assert(REQUEST(success) < 0 && !written && !s.proof_ok);
    success[7] ^= 1;
    assert(!REQUEST(success) && s.proof_ok && !s.result_ok);
    assert(written == 2 && out[0] == 26 && out[1] == 3);
    assert(!REQUEST(success) && written == 2);
    result[10] = 2;
    assert(REQUEST(result) < 0 && !s.result_ok);
    result[10] = 1;
    result[0] = 2;
    assert(REQUEST(result) < 0 && !s.result_ok);
    result[0] = 1;
    result[3] = 10;
    assert(REQUEST(result) < 0 && !s.result_ok);
    result[3] = sizeof(result);
    assert(REQUEST(mandatory) < 0 && REQUEST(duplicate_tlv) < 0 && !s.result_ok);
    assert(!REQUEST(result) && s.result_ok && written == sizeof(result));
    assert(out[0] == 2 && !memcmp(out + 1, result + 1, written - 1));
    assert(!REQUEST(result) && s.result_ok && written == sizeof(result));
#undef REQUEST
}

int main(void)
{
    password_encoding();
    exchange();
    puts("PASS: RFC 2759 MSCHAPv2, PEAPv0 protected result, retries and UTF-16LE credentials");
    return 0;
}
