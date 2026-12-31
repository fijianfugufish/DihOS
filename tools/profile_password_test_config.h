#include "net/dihos_tls_build.h"
// Exclude unrelated ASN.1 envelope parsing and PSA error conversion from
// the freestanding host test. The PBKDF2 and SHA-256 sources are unchanged.
#undef MBEDTLS_ASN1_PARSE_C
#undef MBEDTLS_PSA_CRYPTO_CLIENT
