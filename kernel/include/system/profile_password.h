#pragma once
#include <stdint.h>
#ifdef __cplusplus
extern "C" {
#endif
typedef struct {
    uint32_t rounds;
    uint8_t salt[16],digest[32];
} profile_password;
enum { PROFILE_ROUNDS=600000, PROFILE_MIN=12, PROFILE_MAX=64 };
int profile_password_make(profile_password *out,const char *password,unsigned length);
int profile_password_check(const profile_password *saved,const char *password,unsigned length);
#ifdef __cplusplus
}
#endif
