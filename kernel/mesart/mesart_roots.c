#include "mesart/mesart_roots.h"
#include "mesart/mesart_development_root.h"
#include "mesart/mesart_release_root.h"

/* Runtime admission depends on a configured signer, not compiler optimisation
 * or debug mode. Prefer the release signer when provisioned; otherwise accept
 * the configured development signer in both Release and Debug kernels. Bundle
 * signatures and file hashes are still checked against this exact key. */
#if MESART_RELEASE_ROOT_CONFIGURED
static const mesart_trust_root g_mesart_root = {
    MESART_RELEASE_ROOT_BYTES
};
#define MESART_SELECTED_ROOT_CONFIGURED 1
#elif MESART_DEVELOPMENT_ROOT_CONFIGURED
static const mesart_trust_root g_mesart_root = {
    MESART_DEVELOPMENT_ROOT_BYTES
};
#define MESART_SELECTED_ROOT_CONFIGURED 1
#else
#define MESART_SELECTED_ROOT_CONFIGURED 0
#endif

const mesart_trust_root *mesart_kernel_trust_root(void)
{
#if MESART_SELECTED_ROOT_CONFIGURED
    return g_mesart_root.public_key[0] == 0x04u ? &g_mesart_root : 0;
#else
    return 0;
#endif
}

