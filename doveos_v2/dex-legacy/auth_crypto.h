#ifndef DOVE_DEX_AUTH_CRYPTO_H
#define DOVE_DEX_AUTH_CRYPTO_H
#include <stddef.h>
#include <stdint.h>
struct dex_auth;
struct dex_auth *dex_auth_new(void);
void dex_auth_free(struct dex_auth *s);
int dex_auth_public(struct dex_auth *s,uint8_t out[133]);
int dex_auth_accept(struct dex_auth *s,const uint8_t peer[133],const uint8_t commitment[32],
    const char *host_id,const char *phone_id,const uint8_t phone_hmac[32],uint8_t host_hmac[32]);
int dex_auth_cipher(struct dex_auth *s,int encrypt,const uint8_t *input,size_t length,uint8_t *out,size_t capacity);
#ifdef DEX_AUTH_TEST
struct dex_auth *dex_auth_test_scalar(unsigned scalar);
#endif
#endif
