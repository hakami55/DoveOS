#ifndef DEX_KMS_H
#define DEX_KMS_H
#include <stdint.h>
#include <stddef.h>
typedef int (*dex_kms_send)(const uint8_t*,size_t,void*);
struct dex_kms {uint8_t buffer[8192];size_t used,json_used,json_expected;char json[4096];uint32_t sequence,cursor_generation;int common_type,hello,desktop_ready,cursor_type,cursor_night;};
int dex_kms_feed(struct dex_kms*,const uint8_t*,size_t,dex_kms_send,void*);
int dex_kms_feature_request(dex_kms_send,void*);
int dex_kms_mouse(uint8_t out[14],unsigned event,unsigned x,unsigned y);
int dex_kms_key(uint8_t out[11],unsigned code,int down);
#endif
