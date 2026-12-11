#include "rtsp.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static char output[16384];static size_t used;
static int collect(const uint8_t *p,size_t n,void *unused){(void)unused;assert(used+n<sizeof output);memcpy(output+used,p,n);used+=n;output[used]=0;return 0;}
static void feed(struct dex_rtsp *s,const char *text){for(size_t i=0;i<strlen(text);i++)assert(dex_rtsp_feed(s,(const uint8_t*)text+i,1,collect,NULL)==0);}
int main(void){
 struct dex_rtsp s={0};
 feed(&s,"OPTIONS * RTSP/1.0\r\nCSeq: 1\r\nRequire: org.wfa.wfd1.0\r\n\r\n");assert(strstr(output,"CSeq: 1")&&strstr(output,"OPTIONS rtsp://127.0.0.1:7236"));used=0;
 feed(&s,"RTSP/1.0 200 OK\r\nCSeq: 2\r\nPublic: SETUP, PLAY\r\n\r\n");
 feed(&s,"GET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0\r\nCSeq: 2\r\nContent-Length: 19\r\n\r\nwfd_video_formats\r\n");assert(strstr(output,"000000C1")&&strstr(output,"18000 0 mode=play"));used=0;
 const char body[]="wfd_uibc_capability: input_category_list=GENERIC;generic_cap_list=Keyboard, SingleTouch;hidc_cap_list=none;port=34365\r\nwfd_uibc_setting: enable\r\n";
 char selected[512];snprintf(selected,sizeof selected,"SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0\r\nCSeq: 3\r\nContent-Length: %zu\r\n\r\n%s",strlen(body),body);
 feed(&s,selected);assert(s.uibc_enabled&&s.uibc_port==34365);used=0;
 feed(&s,"SET_PARAMETER rtsp://localhost/wfd1.0 RTSP/1.0\r\nCSeq: 4\r\nContent-Length: 27\r\n\r\nwfd_trigger_method: SETUP\r\n");assert(strstr(output,"SETUP rtsp://127.0.0.1/wfd1.0/streamid=0"));used=0;
 feed(&s,"RTSP/1.0 200 OK\r\nCSeq: 3\r\nSession: 123456;timeout=30\r\n\r\n");assert(strstr(output,"PLAY ")&&strstr(output,"Session: 123456"));
 feed(&s,"RTSP/1.0 200 OK\r\nCSeq: 4\r\nSession: 123456\r\n\r\n");assert(s.playing);
 assert(dex_rtsp_codec_query(&s,collect,NULL)==0&&strstr(output,"CSeq: 80")&&strstr(output,"wfd2_video_formats"));
 feed(&s,"RTSP/1.0 451 Parameter Not Understood\r\nCSeq: 80\r\n\r\n");assert(s.playing&&s.codec_query_status==451);
 const char changed[]="wfd_uibc_capability: input_category_list=GENERIC;generic_cap_list=Keyboard, SingleTouch;hidc_cap_list=none;port=34559\r\nwfd_uibc_setting: enable\r\n";
 snprintf(selected,sizeof selected,"SET_PARAMETER * RTSP/1.0\r\nCSeq: 14\r\nContent-Length: %zu\r\n\r\n%s",strlen(changed),changed);
 feed(&s,selected);assert(s.uibc_port==34559&&s.uibc_enabled&&s.playing);
 const char disabled[]="wfd_uibc_setting: disable\r\n";
 snprintf(selected,sizeof selected,"SET_PARAMETER * RTSP/1.0\r\nCSeq: 15\r\nContent-Length: %zu\r\n\r\n%s",strlen(disabled),disabled);
 feed(&s,selected);assert(!s.uibc_enabled&&s.uibc_port==34559&&s.playing);
 assert(dex_rtsp_teardown(&s,collect,NULL)==0&&strstr(output,"TEARDOWN "));
 static const char done[]="RTSP/1.0 200 OK\r\nCSeq: 5\r\n\r\n";assert(dex_rtsp_feed(&s,(const uint8_t*)done,sizeof done-1,collect,NULL)==1&&s.stopped);
 const char badbody[]="wfd_uibc_capability: port=70000\r\n";struct dex_rtsp bad={0};
 snprintf(selected,sizeof selected,"SET_PARAMETER * RTSP/1.0\r\nCSeq: 6\r\nContent-Length: %zu\r\n\r\n%s",strlen(badbody),badbody);
 assert(dex_rtsp_feed(&bad,(const uint8_t*)selected,strlen(selected),collect,NULL)<0);
 for(int trial=1;trial<=2;trial++){
  struct dex_rtsp probe={.hevc_trial=trial};used=0;
  feed(&probe,"GET_PARAMETER * RTSP/1.0\r\nCSeq: 2\r\nContent-Length: 19\r\n\r\nwfd_video_formats\r\n");
  assert(strstr(output,"wfd2_video_formats: 14 02 01 0002 0000000000E0")&&strstr(output,"wfd2_audio_codecs: AAC"));
  assert((strstr(output,"wfd_video_formats:")!=NULL)==(trial==1));
 }
 puts("PASS: fragmented WFD RTSP capabilities, setup, play, session parsing and teardown");return 0;
}
