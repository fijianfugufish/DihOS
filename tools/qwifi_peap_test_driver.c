/* Host process for test_qwifi_peap.py. Its peer is a locally generated fixture. */
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include "crypto/kwifi_peap_tls.h"

static uint64_t live_pages;
static unsigned inner_calls;
static int64_t clock_offset;
extern void mbedtls_psa_crypto_free(void);

void *pmem_alloc_pages(uint64_t pages)
{
    void *p = calloc(pages, 4096);
    if (p) live_pages += pages;
    return p;
}
void pmem_free_pages(void *p, uint64_t pages) { live_pages -= pages; free(p); }
void knet_link_checkpoint(void) {}
int dihos_time_utc(uint64_t *out) { *out = (uint64_t)((int64_t)time(NULL) + clock_offset); return 0; }
uint64_t dihos_time_monotonic_ms(void) { return 1000; }
int dihos_entropy_fill(void *p, size_t size)
{
    FILE *f = fopen("/dev/urandom","rb");
    if (!f) return -1;
    int ok = fread(p,1,size,f) == size;
    fclose(f);
    return ok ? 0 : -1;
}
static int inner(const uint8_t *request, size_t n, uint8_t *reply, size_t cap, size_t *length)
{
    ++inner_calls;
    if (n != 8 || memcmp(request, "request!", 8) || cap < 6) return -1;
    memcpy(reply, "reply!", 6);
    *length = 6;
    return 0;
}
static int decode(const char *s, uint8_t *out, size_t cap)
{
    size_t chars = strlen(s);
    if ((chars & 1) || chars / 2 > cap) return -1;
    for (size_t i = 0; i < chars / 2; ++i) {
        unsigned x;
        if (sscanf(s + 2*i, "%2x", &x) != 1) return -1;
        out[i] = (uint8_t)x;
    }
    return (int)(chars/2);
}
static void result(int rc, const uint8_t *data, size_t n)
{
    printf("%d %u ", rc, inner_calls);
    for (size_t i = 0; i < n; ++i) printf("%02x", data[i]);
    printf("\n");
    fflush(stdout);
}
int main(int argc, char **argv)
{
    static uint8_t ca[8192], input[65541], out[1400], pin[1][20];
    static char text[sizeof(input)*2 + 1];
    if (argc != 5 && argc != 6) return 2;
    size_t ca_size = 0;
    clock_offset = strtoll(argv[4], NULL, 10);
    if (strcmp(argv[3], "-")) {
        FILE *f = fopen(argv[3], "rb");
        if (!f) return 3;
        ca_size = fread(ca, 1, sizeof(ca)-1, f);
        if (!feof(f)) return 3;
        fclose(f);
        if (ca_size && ca[0] == '-') ca_size++;
    }
    int rc;
    if (!strcmp(argv[1],"pin")) {
        if (decode(argv[2], pin[0], 20) != 20) return 4;
        rc = kwifi_peap_tls_begin_pinned(pin, 1, ca_size ? ca : NULL, ca_size);
    } else rc = kwifi_peap_tls_begin(argv[2], ca_size ? ca : NULL, ca_size);
    if (!rc && argc == 6) {
        uint8_t digest[32];
        if (decode(argv[5], digest, sizeof(digest)) != 32) return 4;
        kwifi_peap_allow_sha1_leaf(digest);
    }
    result(rc,NULL,0);
    char op;
    while (scanf(" %c", &op) == 1) {
        if (op == 'q') break;
        if (op == 'k') {
            rc = kwifi_peap_tls_msk(out);
            result(rc,out,rc ? 0 : 64);
        } else if (op == 'h') {
            size_t size;
            const uint8_t *cert = kwifi_peap_issuer_hint(&size);
            result(0,cert,size);
        } else if (op == 'v') {
            size_t size;
            uint32_t flags;
            const uint8_t *cert = kwifi_peap_rejected_server(&size);
            kwifi_peap_verify_failure(&flags);
            result((int)flags,cert,size);
        } else if (op == 'f') {
            unsigned id;
            size_t length = 0;
            if (scanf("%u %131082s", &id, text) != 2) return 5;
            int n = decode(text,input,sizeof(input));
            if (n < 0) return 6;
            rc = kwifi_peap_tls_request(id,input,(size_t)n,out,149,&length,inner);
            result(rc,out,length);
        } else return 7;
    }
    kwifi_peap_tls_end();
    mbedtls_psa_crypto_free();
    return live_pages ? 8 : 0;
}
