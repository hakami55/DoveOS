#ifndef DEX_RTSP_H
#define DEX_RTSP_H
#include <stddef.h>
#include <stdint.h>
typedef int (*dex_rtsp_send)(const uint8_t *,size_t,void *);
struct dex_rtsp {uint8_t buffer[8192];size_t used;char session[80];int playing,stopping,stopped;unsigned uibc_port;int uibc_enabled,codec_query_sent,codec_query_status,hevc_trial;};
int dex_rtsp_feed(struct dex_rtsp *s,const uint8_t *p,size_t n,dex_rtsp_send send,void *ctx);
int dex_rtsp_teardown(struct dex_rtsp *s,dex_rtsp_send send,void *ctx);
int dex_rtsp_codec_query(struct dex_rtsp *s,dex_rtsp_send send,void *ctx);
#endif
