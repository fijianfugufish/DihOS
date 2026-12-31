#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "../kernel/mesart/mesart_roots.c"

int main(void)
{
    const mesart_trust_root *root=mesart_kernel_trust_root();
#if MESART_RELEASE_ROOT_CONFIGURED
    const unsigned char expected[]=MESART_RELEASE_ROOT_BYTES;
#elif MESART_DEVELOPMENT_ROOT_CONFIGURED
    const unsigned char expected[]=MESART_DEVELOPMENT_ROOT_BYTES;
#else
    assert(!root);
    puts("PASS: no configured Mesart signer remains unavailable");
    return 0;
#endif
#if MESART_RELEASE_ROOT_CONFIGURED || MESART_DEVELOPMENT_ROOT_CONFIGURED
    assert(root && root->public_key[0]==0x04u);
    assert(sizeof(expected)==sizeof(root->public_key));
    assert(!memcmp(root->public_key,expected,sizeof(expected)));
    printf("PASS: configured Mesart signer admitted with DIHOS_BUILD_DEBUG=%d\n",DIHOS_BUILD_DEBUG);
#endif
    return 0;
}
