#ifndef DEX_AUTH_PROTOCOL_H
#define DEX_AUTH_PROTOCOL_H
#include "auth_crypto.h"
struct dex_auth_protocol {struct dex_auth *crypto;unsigned phase;uint8_t commitment[32];char host[129],phone[129];};
int dex_auth_protocol_init(struct dex_auth_protocol *s,const char *host);
void dex_auth_protocol_destroy(struct dex_auth_protocol *s);
int dex_auth_protocol_begin(struct dex_auth_protocol *s,char *out,size_t capacity);
/* Returns JSON bytes for next request, zero for verified authentication, -1 on failure. */
int dex_auth_protocol_receive(struct dex_auth_protocol *s,const char *json,size_t length,char *out,size_t capacity);
#endif
