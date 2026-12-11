/* Samsung/WFD RTSP sink negotiation; the source requests no HDCP in USB mode. */
#define _GNU_SOURCE
#include "rtsp.h"
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
static int header(const char *h,const char *name,char *out,size_t cap){
 char needle[80];if(snprintf(needle,sizeof needle,"\r\n%s:",name)>=(int)sizeof needle)return -1;
 const char *p=strcasestr(h,needle);if(!p)return 0;p+=strlen(needle);while(*p==' '||*p=='\t')p++;
 const char *end=strstr(p,"\r\n");if(!end)return -1;size_t n=(size_t)(end-p);if(n>=cap)return -1;
 memcpy(out,p,n);out[n]=0;return 1;
}
static int emit(dex_rtsp_send send,void *ctx,const char *text){return send((const uint8_t*)text,strlen(text),ctx);}
/* Log only public codec capability syntax, never arbitrary RTSP contents. */
static void log_format(const char *body,size_t n,const char *key){
 const char *p=memmem(body,n,key,strlen(key));if(!p)return;p+=strlen(key);
 size_t size=0;while(p+size<body+n&&p[size]!='\r'&&p[size]!='\n')size++;
 if(!size||size>=512)return;
 for(size_t i=0;i<size;i++)if(!isxdigit((unsigned char)p[i])&&p[i]!=' '&&p[i]!=',')return;
 printf("STOCK_WFD_SELECTED %s%.*s\n",key,(int)size,p);
}
static int ok(unsigned cseq,const char *body,dex_rtsp_send send,void *ctx){
 char response[2048];int n=body?snprintf(response,sizeof response,"RTSP/1.0 200 OK\r\nCSeq: %u\r\nContent-Type: text/parameters\r\nContent-Length: %zu\r\n\r\n%s",cseq,strlen(body),body):snprintf(response,sizeof response,"RTSP/1.0 200 OK\r\nCSeq: %u\r\n\r\n",cseq);
 return n<0||(size_t)n>=sizeof response?-1:send((uint8_t*)response,(size_t)n,ctx);
}
static int message(struct dex_rtsp *s,const char *h,const char *body,size_t bodylen,dex_rtsp_send send,void *ctx){
 char seq[32];if(header(h,"CSeq",seq,sizeof seq)!=1)return -1;char *end;unsigned long c=strtoul(seq,&end,10);if(*end||!c||c>65535)return -1;
 if(!strncmp(h,"RTSP/1.0 ",9)){
  unsigned code;if(sscanf(h,"RTSP/1.0 %u",&code)!=1)return -1;
  if(c==80&&s->codec_query_sent){
   s->codec_query_status=(int)code;printf("STOCK_WFD_CODEC_QUERY_RESPONSE code=%u\n",code);
   const char *key="wfd2_video_formats:";const char *value=memmem(body,bodylen,key,strlen(key));
   if(value){value+=strlen(key);while(value<body+bodylen&&*value==' ')value++;
    size_t len=0;while(value+len<body+bodylen&&value[len]!='\r'&&value[len]!='\n')len++;
    int safe=len>0&&len<512;
    for(size_t i=0;i<len&&safe;i++)if(!isxdigit((unsigned char)value[i])&&value[i]!=' '&&value[i]!=',')safe=0;
    if(len==4&&!memcmp(value,"none",4)){puts("STOCK_WFD_CODEC_QUERY_R2=none");}
    else if(safe)printf("STOCK_WFD_CODEC_QUERY_R2=%.*s\n",(int)len,value);
    else puts("STOCK_WFD_CODEC_QUERY_R2=unrecognized");
   }else puts("STOCK_WFD_CODEC_QUERY_R2=not_present");
   return 0;
  }
  if(code!=200)return -1;
  if(c==3){
   char value[128];if(header(h,"Session",value,sizeof value)!=1)return -1;size_t n=strcspn(value,"; ");if(!n||n>=sizeof s->session)return -1;
   for(size_t i=0;i<n;i++)if(!isalnum((unsigned char)value[i])&&value[i]!='-'&&value[i]!='_')return -1;
   memcpy(s->session,value,n);s->session[n]=0;char request[384];
   snprintf(request,sizeof request,"PLAY rtsp://127.0.0.1/wfd1.0/streamid=0 RTSP/1.0\r\nCSeq: 4\r\nUser-Agent: DoveOS-DeX-legacy/0.3\r\nSession: %s\r\n\r\n",s->session);
   return emit(send,ctx,request);
  }
  if(c==4){s->playing=1;puts("STOCK_RTSP_PLAY_ACKNOWLEDGED");}
  if(c==5&&s->stopping){s->stopped=1;return 1;}return 0;
 }
 if(!strncmp(h,"OPTIONS ",8)){
  char response[256];snprintf(response,sizeof response,"RTSP/1.0 200 OK\r\nCSeq: %lu\r\nPublic: org.wfa.wfd1.0, GET_PARAMETER, SET_PARAMETER\r\n\r\n",c);
  if(emit(send,ctx,response))return -1;
  puts("STOCK_WFD_OPTIONS_EXCHANGED");
  return emit(send,ctx,"OPTIONS rtsp://127.0.0.1:7236 RTSP/1.0\r\nCSeq: 2\r\nUser-Agent: DoveOS-DeX-legacy/0.3\r\n\r\n");
 }
 if(!strncmp(h,"GET_PARAMETER ",14)){
  if(!bodylen)return ok((unsigned)c,NULL,send,ctx);
  static const char caps[]="wfd_audio_codecs: AAC 00000001 00\r\nwfd_video_formats: 02 00 02 04 000000C1 00000000 00000000 00 0000 0000 00 none none\r\nwfd_client_rtp_ports: RTP/AVP/UDP;unicast 18000 0 mode=play\r\nwfd_uibc_capability: input_category_list=GENERIC;generic_cap_list=Keyboard, SingleTouch;hidc_cap_list=none;port=5000\r\n";
  if(s->hevc_trial){
   /* WFD R2: codec bitmap 02=HEVC, profile 01=Main8, level 0002=4.
    * Only 720p30/60 and 1080p30; no 4K or ten-bit capability is claimed.
    * This opt-in transport is first used with a metadata-only receiver. */
   const char *legacy=s->hevc_trial==1?"wfd_video_formats: 02 00 02 04 000000C1 00000000 00000000 00 0000 0000 00 none none\r\n":"";
   char trial[1536];
   int n=snprintf(trial,sizeof trial,"wfd_audio_codecs: AAC 00000001 00\r\n%s"
     "wfd2_video_formats: 14 02 01 0002 0000000000E0 000000000000 000000000000 00 0000 0000 00 00\r\n"
     "wfd2_audio_codecs: AAC 00000001 00\r\n"
     "wfd_client_rtp_ports: RTP/AVP/UDP;unicast 18000 0 mode=play\r\n"
     "wfd_uibc_capability: input_category_list=GENERIC;generic_cap_list=Keyboard, SingleTouch;hidc_cap_list=none;port=5000\r\n",legacy);
   if(n<0||(size_t)n>=sizeof trial)return -1;
   printf("STOCK_WFD_HEVC_TRIAL_CAPABILITIES main8=720p30,720p60,1080p30 h264_fallback=%d\n",s->hevc_trial==1);
   return ok((unsigned)c,trial,send,ctx);
  }
  puts("STOCK_WFD_CAPABILITIES_SENT h264=480p60,720p60,1080p30 audio=AAC");return ok((unsigned)c,caps,send,ctx);
 }
 if(!strncmp(h,"SET_PARAMETER ",14)){
  log_format(body,bodylen,"wfd_video_formats:");
  log_format(body,bodylen,"wfd2_video_formats:");
  const char *cap=memmem(body,bodylen,"wfd_uibc_capability:",20);
  if(cap){
   const char *line_end=memmem(cap,(size_t)(body+bodylen-cap),"\r\n",2);
   size_t line_len=line_end?(size_t)(line_end-cap):(size_t)(body+bodylen-cap);
   const char *port=memmem(cap,line_len,"port=",5);
   if(!port)return -1;port+=5;
   if((size_t)(cap+line_len-port)==4&&!memcmp(port,"none",4))s->uibc_port=0;
   else {unsigned v=0;const char *at=port;
    while(at<cap+line_len&&isdigit((unsigned char)*at)){v=v*10+(*at++-'0');if(v>65535)return -1;}
    if(at==port||at!=cap+line_len||!v)return -1;s->uibc_port=v;
   }
   printf("STOCK_WFD_UIBC_PORT=%u\n",s->uibc_port);
  }
  if(memmem(body,bodylen,"wfd_uibc_setting: enable",sizeof "wfd_uibc_setting: enable"-1))s->uibc_enabled=1;
  if(memmem(body,bodylen,"wfd_uibc_setting: disable",sizeof "wfd_uibc_setting: disable"-1))s->uibc_enabled=0;
  if(ok((unsigned)c,NULL,send,ctx))return -1;
  if(memmem(body,bodylen,"wfd_trigger_method: SETUP",25)){
   puts("STOCK_RTSP_SETUP_REQUESTED");return emit(send,ctx,"SETUP rtsp://127.0.0.1/wfd1.0/streamid=0 RTSP/1.0\r\nCSeq: 3\r\nUser-Agent: DoveOS-DeX-legacy/0.3\r\nTransport: RTP/AVP;unicast;client_port=18000-18001\r\n\r\n");
  }
  puts("STOCK_WFD_SELECTED_FORMAT_ACCEPTED");return 0;
 }
 return -1;
}
int dex_rtsp_feed(struct dex_rtsp *s,const uint8_t *p,size_t n,dex_rtsp_send send,void *ctx){
 if(n>sizeof s->buffer-s->used-1)return -1;memcpy(s->buffer+s->used,p,n);s->used+=n;s->buffer[s->used]=0;
 for(;;){
  char *sep=strstr((char*)s->buffer,"\r\n\r\n");if(!sep)return 0;size_t hlen=(size_t)(sep-(char*)s->buffer)+4;
  if(hlen>=4096)return -1;char h[4096];memcpy(h,s->buffer,hlen);h[hlen]=0;
  char length[32];int got=header(h,"Content-Length",length,sizeof length);size_t bodylen=0;
  if(got<0)return -1;if(got){char *end;unsigned long v=strtoul(length,&end,10);if(*end||v>4096)return -1;bodylen=(size_t)v;}
  if(s->used<hlen+bodylen)return 0;
  int rc=message(s,h,(char*)s->buffer+hlen,bodylen,send,ctx);if(rc)return rc;
  s->used-=hlen+bodylen;memmove(s->buffer,s->buffer+hlen+bodylen,s->used);s->buffer[s->used]=0;
 }
}
int dex_rtsp_teardown(struct dex_rtsp *s,dex_rtsp_send send,void *ctx){
 if(!s->playing||s->stopping||!s->session[0])return -1;char request[384];
 snprintf(request,sizeof request,"TEARDOWN rtsp://127.0.0.1/wfd1.0/streamid=0 RTSP/1.0\r\nCSeq: 5\r\nSession: %s\r\n\r\n",s->session);
 s->stopping=1;return emit(send,ctx,request);
}
int dex_rtsp_codec_query(struct dex_rtsp *s,dex_rtsp_send send,void *ctx){
 if(!s->playing||s->stopping||!s->session[0]||s->codec_query_sent)return -1;
 char request[384];const char body[]="wfd2_video_formats\r\n";
 snprintf(request,sizeof request,"GET_PARAMETER rtsp://127.0.0.1/wfd1.0/streamid=0 RTSP/1.0\r\nCSeq: 80\r\nSession: %s\r\nContent-Type: text/parameters\r\nContent-Length: %zu\r\n\r\n%s",s->session,strlen(body),body);
 s->codec_query_sent=1;puts("STOCK_WFD_CODEC_QUERY_SENT R2_video_formats");return emit(send,ctx,request);
}
