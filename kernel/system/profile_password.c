#include "net/dihos_tls_build.h"
#include "mbedtls/pkcs5.h"
#include "mbedtls/platform_util.h"
#include "mbedtls/constant_time.h"
#include "system/entropy.h"
#include "system/profile_password.h"

static int derive(const profile_password *p,const char *password,unsigned length,uint8_t output[32])
{
    if(length<PROFILE_MIN || length>PROFILE_MAX || p->rounds!=PROFILE_ROUNDS)return 0;
    return mbedtls_pkcs5_pbkdf2_hmac_ext(MBEDTLS_MD_SHA256,(const unsigned char *)password,
        length,p->salt,sizeof p->salt,p->rounds,32,output)==0;
}

int profile_password_make(profile_password *out,const char *password,unsigned length)
{
    profile_password p={.rounds=PROFILE_ROUNDS};
    int ok=!dihos_entropy_fill(p.salt,sizeof p.salt) && derive(&p,password,length,p.digest);
    if(ok)*out=p;
    mbedtls_platform_zeroize(&p,sizeof p);
    return ok;
}

int profile_password_check(const profile_password *saved,const char *password,unsigned length)
{
    uint8_t digest[32];
    int ok=derive(saved,password,length,digest) && !mbedtls_ct_memcmp(digest,saved->digest,sizeof digest);
    mbedtls_platform_zeroize(digest,sizeof digest);
    return ok;
}
