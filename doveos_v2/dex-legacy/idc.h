#ifndef DEX_IDC_H
#define DEX_IDC_H
#include "auth_crypto.h"
struct dex_idc_message {unsigned sequence;char main[32],sub[64],type[32],info[2048];};
int dex_idc_encode(struct dex_auth *auth,unsigned sequence,const char *main,const char *sub,const char *type,const char *info,uint8_t *out,size_t capacity);
int dex_idc_decode(struct dex_auth *auth,const uint8_t *data,size_t length,struct dex_idc_message *out);
#endif
