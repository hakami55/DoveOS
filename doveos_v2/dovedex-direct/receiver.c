/* DoveDeX Direct: bounded WFD sink session (RTSP/RTP) with optional UIBC input.
 * Protocol reference: WFA WFD M1-M7 and the existing DoveOS RTSP implementation.
 * This independent receiver accepts one expected IPv4 peer on one interface.
 *
 * Full-support revision (7 November 2026, offline): AAC audio offer, UIBC
 * capability/port negotiation and TCP channel, dock input from a private
 * local datagram socket, IDR requests after RTP loss, unlimited sessions
 * (SECONDS=0) and a media-loss timeout. See README "FULL SUPPORT CANDIDATE".
 */
#define _GNU_SOURCE
#include <arpa/inet.h>
#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <netinet/tcp.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include "../dex-legacy/uibc.h"
#include "../dex-legacy/input_queue.h"
#include "uibc_direct.h"
#include "../dex-legacy/live_timing.h"

static volatile sig_atomic_t stopping;
static int control = -1;
static unsigned cseq = 1;
enum {REQ_OPTIONS=1,REQ_SETUP,REQ_PLAY,REQ_IDR,REQ_TEARDOWN,REQ_PAUSE};
static struct {unsigned seq,kind;} outstanding[8];
static int options_sent, setup_sent, playing, ended, failed;
static char session[96], url[512];
static unsigned char incoming[32768];
static size_t used;
static uint64_t packets, bytes, transport_packets, malformed, other_peer;
static uint16_t last_sequence;
static int have_sequence;
static uint64_t discontinuities;
static uint32_t expected_ip;
static struct in_addr peer_addr;
static unsigned rtp_port = 19000;
static int media_out = -1;
/* Live edge for the player (same "pts wall" file and 100 ms cadence as the
 * accepted dex-legacy transport), so presentation anchors near live. */
static char edge_path[200],edge_next[208];
static int64_t edge_written;
static uint64_t forwarded;
static int64_t started_at, last_media, last_idr;
static unsigned idr_requests;
/* UIBC state. Negotiated in M4 (or a later SET_PARAMETER). */
static int input_fd=-1,uibc_fd=-1,uibc_connecting,uibc_enabled,uibc_hid_keyboard,uibc_generic_keyboard,uibc_mouse;
static unsigned uibc_port,uibc_retries,neg_w=1280,neg_h=720,uibc_held;
static int64_t uibc_retry_at;
static char input_path[108];
static struct dex_input_queue uibc_queue;
static struct dd_keyboard keyboard;
static int key_shift;
static uint64_t input_events,uibc_sent,input_dropped;
static void sigstop(int sig) { (void)sig; stopping = 1; }
static int64_t ms(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (int64_t)t.tv_sec*1000+t.tv_nsec/1000000; }
static uint64_t us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t); return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000; }
static void log_tcp(const char *when){
 struct tcp_info info={0};socklen_t len=sizeof info;
 if(control<0||getsockopt(control,IPPROTO_TCP,TCP_INFO,&info,&len))return;
 printf("RTSP_TCP when=%s elapsed_ms=%lld state=%u unacked=%u retrans=%u total_retrans=%u rtt_us=%u rto_us=%u last_ack_ms=%u\n",
  when,(long long)(ms()-started_at),info.tcpi_state,info.tcpi_unacked,info.tcpi_retrans,
  info.tcpi_total_retrans,info.tcpi_rtt,info.tcpi_rto,info.tcpi_last_ack_recv);
}
static int wait_fd(int fd, short events, int timeout) {
 struct pollfd p={fd,events,0}; int r;
 do { r=poll(&p,1,timeout); } while(r<0&&errno==EINTR&&!stopping);
 return r>0&&(p.revents&events)?1:0;
}
static int send_text(const char *text) {
 size_t left=strlen(text); const char *p=text; int64_t until=ms()+1500;
 while(left&&!stopping&&ms()<until) {
  ssize_t n=send(control,p,left,MSG_NOSIGNAL|MSG_DONTWAIT);
  if(n>0){p+=n;left-=(size_t)n;}
  else if(n<0&&(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR))wait_fd(control,POLLOUT,50);
  else return -1;
 }
 return left?-1:0;
}
static int header(const char *h,const char *key,char *value,size_t cap) {
 const char *p=strstr(h,"\r\n"); size_t k=strlen(key); int found=0;
 while(p&&p[2]) {
  p+=2; const char *e=strstr(p,"\r\n"); if(!e)return -1;
  if((size_t)(e-p)>k&&p[k]==':'&&!strncasecmp(p,key,k)) {
   if(found++)return -1;
   const char *v=p+k+1; while(v<e&&(*v==' '||*v=='\t'))v++;
   const char *end=e;while(end>v&&(end[-1]==' '||end[-1]=='\t'))end--;
   size_t n=(size_t)(end-v); if(n>=cap)return -1;
   memcpy(value,v,n);value[n]=0;
  }
  p=e;
 }
 return found;
}
static int number(const char *s,unsigned *out) {
 if(!*s)return -1; unsigned long n=0;
 for(;*s;s++){if(!isdigit((unsigned char)*s))return -1;n=n*10+(*s-'0');if(n>1000000)return -1;}
 *out=(unsigned)n;return 0;
}
static int response(unsigned seq,unsigned status,const char *body,const char *extra) {
 char b[4096];size_t n=body?strlen(body):0;
 int len=snprintf(b,sizeof b,"RTSP/1.0 %u %s\r\nCSeq: %u\r\n%sContent-Length: %zu\r\n%s\r\n%s",
  status,status==200?"OK":"Error",seq,extra?extra:"",n,n?"Content-Type: text/parameters\r\n":"",body?body:"");
 if(len<0||(size_t)len>=sizeof b)return -1;
 int rc=send_text(b);
 printf("RTSP_REPLY cseq=%u status=%u sent=%d elapsed_ms=%lld\n",seq,status,rc==0,(long long)(ms()-started_at));
 log_tcp("reply");
 return rc;
}
static int remember(unsigned seq,unsigned kind){
 for(unsigned i=0;i<8;i++)if(!outstanding[i].seq){outstanding[i].seq=seq;outstanding[i].kind=kind;return 0;}
 return -1;
}
static unsigned take(unsigned seq){
 for(unsigned i=0;i<8;i++)if(outstanding[i].seq==seq){unsigned k=outstanding[i].kind;outstanding[i].seq=0;return k;}
 return 0;
}
static int request_body(const char *method,unsigned kind,const char *extra,const char *body) {
 char b[2048],s[140]="";unsigned seq=cseq++;size_t bl=body?strlen(body):0;
 if(session[0])snprintf(s,sizeof s,"Session: %s\r\n",session);
 int n=snprintf(b,sizeof b,"%s %s RTSP/1.0\r\nCSeq: %u\r\nUser-Agent: DoveDeX-Direct-Probe/0.2\r\n%s%s%sContent-Length: %zu\r\n\r\n%s",
  method,!strcmp(method,"OPTIONS")?"*":!strcmp(method,"SET_PARAMETER")?"rtsp://localhost/wfd1.0":url,
  seq,s,extra?extra:"",bl?"Content-Type: text/parameters\r\n":"",bl,body?body:"");
 if(n<0||(size_t)n>=sizeof b)return -1;
 if(kind&&remember(seq,kind))return -1;
 printf("RTSP_SEND method=%s cseq=%u elapsed_ms=%lld\n",method,seq,(long long)(ms()-started_at));return send_text(b);
}
static int request(const char *method,unsigned kind,const char *extra){return request_body(method,kind,extra,NULL);}
static int parameter(const char *body,const char *key,char *value,size_t cap) {
 size_t k=strlen(key);const char *p=body;
 while(*p){const char *end=strstr(p,"\r\n");if(!end)end=p+strlen(p);
  if((size_t)(end-p)>k&&p[k]==':'&&!strncmp(p,key,k)){
   p+=k+1;while(p<end&&(*p==' '||*p=='\t'))p++;
   size_t n=(size_t)(end-p);if(n>=cap)return -1;memcpy(value,p,n);value[n]=0;return 1;
  }p=*end?end+2:end;
 }return 0;
}
static int valid_url(const char *value) {
 if(strncmp(value,"rtsp://",7))return 0;
 const char *p=value+7;size_t n=strcspn(p,"/:");char ip[32];if(n==0||n>=sizeof ip)return 0;
 memcpy(ip,p,n);ip[n]=0;struct in_addr a;if(inet_pton(AF_INET,ip,&a)!=1||a.s_addr!=expected_ip)return 0;
 for(p=value;*p;p++)if((unsigned char)*p<=32||(unsigned char)*p>=127)return 0;
 return 1;
}
/* Only negotiated protocol values, never arbitrary headers or screen data. */
static void log_selection(const char *body,const char *key,const char *label) {
 char value[256];int got=parameter(body,key,value,sizeof value);
 if(got<=0)return;
 printf("%s ",label);
 for(const unsigned char *p=(const unsigned char*)value;*p;p++){
  if(*p>=32&&*p<127)putchar(*p);else printf("\\x%02x",*p);
 }
 putchar('\n');
}
/* Section of a UIBC capability value, e.g. "generic_cap_list=" up to ';'. */
static int uibc_field(const char *value,const char *key,char *out,size_t cap){
 const char *p=strstr(value,key);if(!p)return 0;p+=strlen(key);
 size_t n=strcspn(p,";");if(n>=cap)return -1;memcpy(out,p,n);out[n]=0;return 1;
}
static void uibc_release_all(void);
static void uibc_close(const char *why){
 if(uibc_fd>=0){close(uibc_fd);uibc_fd=-1;printf("UIBC_CLOSED reason=%s sent=%llu\n",why,(unsigned long long)uibc_sent);}
 uibc_connecting=0;uibc_queue.head=uibc_queue.count=0;uibc_held=0;memset(&keyboard,0,sizeof keyboard);
}
/* Parse wfd_uibc_capability. Returns -1 only for malformed input. */
static int uibc_capability(const char *value){
 if(!strcmp(value,"none")){uibc_port=0;uibc_mouse=uibc_hid_keyboard=uibc_generic_keyboard=0;puts("UIBC_CAPABILITY none");return 0;}
 char generic[160]="",hidc[160]="",port[16]="";
 if(uibc_field(value,"generic_cap_list=",generic,sizeof generic)<0||uibc_field(value,"hidc_cap_list=",hidc,sizeof hidc)<0||
    uibc_field(value,"port=",port,sizeof port)<0)return -1;
 unsigned p=0;
 if(port[0]&&strcmp(port,"none")){if(number(port,&p)||p<1||p>65535)return -1;}
 unsigned old=uibc_port;uibc_port=p;
 uibc_mouse=strstr(generic,"Mouse")||strstr(generic,"SingleTouch")||strstr(generic,"MultiTouch");
 uibc_hid_keyboard=strstr(hidc,"Keyboard")!=NULL;
 uibc_generic_keyboard=strstr(generic,"Keyboard")!=NULL;
 printf("UIBC_CAPABILITY port=%u mouse=%d hid_keyboard=%d generic_keyboard=%d\n",uibc_port,uibc_mouse,uibc_hid_keyboard,uibc_generic_keyboard);
 if(old&&old!=uibc_port)uibc_close("port_changed");
 uibc_retries=0;return 0;
}
static void video_resolution(const char *value){
 /* native profile level CEA VESA HH ... ; offer is CEA only. */
 unsigned native,profile,level;char cea[16];
 if(sscanf(value,"%x %x %x %15s",&native,&profile,&level,cea)!=4)return;
 unsigned long mask=strtoul(cea,NULL,16);
 if(mask&0x80){neg_w=1920;neg_h=1080;}else if(mask&0x20){neg_w=1280;neg_h=720;}else if(mask&1){neg_w=640;neg_h=480;}
 printf("NEGOTIATED_SIZE %ux%u\n",neg_w,neg_h);
}
static int handle(char *h,char *body) {
 char seqtext[32],value[1024];unsigned seq;
 if(header(h,"CSeq",seqtext,sizeof seqtext)!=1||number(seqtext,&seq)||!seq)return -1;
 if(!strncmp(h,"RTSP/1.0 ",9)) {
  unsigned status;if(sscanf(h,"RTSP/1.0 %u",&status)!=1)return -1;
  printf("RTSP_RESPONSE cseq=%u status=%u elapsed_ms=%lld\n",seq,status,(long long)(ms()-started_at));
  unsigned kind=take(seq);
  if(!kind)return -1;
  if(kind==REQ_IDR||kind==REQ_TEARDOWN||kind==REQ_PAUSE){
   if(kind==REQ_IDR&&status!=200)printf("IDR_REQUEST_STATUS %u\n",status);
   return 0;
  }
  if(status!=200)return -1;
  if(kind==REQ_OPTIONS)return 0;
  if(kind==REQ_SETUP){
   if(header(h,"Session",value,sizeof value)!=1)return -1;
   size_t n=strcspn(value,"; ");if(!n||n>=sizeof session)return -1;
   for(size_t i=0;i<n;i++)if(!isalnum((unsigned char)value[i])&&value[i]!='-'&&value[i]!='_')return -1;
   memcpy(session,value,n);session[n]=0;
   return request("PLAY",REQ_PLAY,NULL);
  }
  playing=1;last_media=ms();puts("WFD_PLAY_CONFIRMED");return 0;
 }
 char method[32];if(sscanf(h,"%31s",method)!=1)return -1;
 printf("RTSP_REQUEST method=%s cseq=%u elapsed_ms=%lld\n",method,seq,(long long)(ms()-started_at));
 if(!strcmp(method,"OPTIONS")) {
  if(response(seq,200,NULL,"Public: org.wfa.wfd1.0, GET_PARAMETER, SET_PARAMETER, SETUP, PLAY, PAUSE, TEARDOWN\r\n"))return -1;
  if(!options_sent){options_sent=1;return request("OPTIONS",REQ_OPTIONS,"Require: org.wfa.wfd1.0\r\n");}
  return 0;
 }
 if(!strcmp(method,"GET_PARAMETER")) {
  if(!*body)return response(seq,200,NULL,NULL);
  char caps[2048];
  /* Video-only metadata probes keep the original LPCM offer. Playback mode
   * offers AAC 48 kHz stereo, the codec Samsung chose with HP's receiver and
   * the one the accepted native USB player already decodes. */
  int n=snprintf(caps,sizeof caps,
   "wfd_video_formats: %s\r\n"
   "wfd_audio_codecs: %s\r\n"
   "wfd_client_rtp_ports: RTP/AVP/UDP;unicast %u 0 mode=play\r\n"
   "wfd_content_protection: none\r\nwfd_display_edid: none\r\n"
   "wfd_coupled_sink: none\r\nwfd_uibc_capability: %s\r\n"
   "wfd_connector_type: 05\r\n",
   media_out<0?"02 00 02 04 000000C1 00000000 00000000 00 0000 0000 00 none none":
               "28 00 02 04 00000020 00000000 00000000 00 0000 0000 00 none none",
   media_out<0?"LPCM 00000002 00":"AAC 00000001 00",rtp_port,
   input_fd<0?"none":"input_category_list=GENERIC, HIDC;generic_cap_list=Keyboard, Mouse, MultiTouch;hidc_cap_list=Keyboard/USB;port=none");
  if(n<0||(size_t)n>=sizeof caps)return -1;
  if(strstr(body,"wfd_sec_dex_support"))strcat(caps,"wfd_sec_dex_support: 1\r\n");
  if(strstr(body,"wfd_sec_dex_mouse_support"))strcat(caps,"wfd_sec_dex_mouse_support: 0\r\n");
  if(strstr(body,"wfd_sec_tv_ble_mac"))strcat(caps,"wfd_sec_tv_ble_mac: none\r\n");
  return response(seq,200,caps,NULL);
 }
 if(!strcmp(method,"SET_PARAMETER")) {
  log_selection(body,"wfd_audio_codecs","SELECTED_AUDIO");
  log_selection(body,"wfd_content_protection","SELECTED_PROTECTION");
  log_selection(body,"wfd_uibc_capability","SELECTED_UIBC");
  log_selection(body,"wfd_uibc_setting","SELECTED_UIBC_SETTING");
  log_selection(body,"wfd_trigger_method","SELECTED_TRIGGER");
  int got=parameter(body,"wfd_presentation_URL",value,sizeof value);
  if(got<0)return -1;
  if(got){value[strcspn(value," ")]=0;if(!valid_url(value)||strlen(value)>=sizeof url)return -1;strcpy(url,value);}
  got=parameter(body,"wfd_video_formats",value,sizeof value);
  if(got<0)return -1;
  if(got){for(char *v=value;*v;v++)if(!isxdigit((unsigned char)*v)&&*v!=' '&&*v!=','&&*v!='n'&&*v!='o')return -1;
   printf("SELECTED_VIDEO %s\n",value);video_resolution(value);}
  got=parameter(body,"wfd_content_protection",value,sizeof value);
  if(got<0||(got&&strcmp(value,"none")))return -1;
  got=parameter(body,"wfd_uibc_capability",value,sizeof value);
  if(got<0||(got&&uibc_capability(value)))return -1;
  got=parameter(body,"wfd_uibc_setting",value,sizeof value);
  if(got<0)return -1;
  if(got){
   if(!strcmp(value,"enable"))uibc_enabled=1;
   else if(!strcmp(value,"disable")){uibc_enabled=0;uibc_close("disabled");}
   else return -1;
   printf("UIBC_SETTING enabled=%d\n",uibc_enabled);
  }
  if(response(seq,200,NULL,NULL))return -1;
  got=parameter(body,"wfd_trigger_method",value,sizeof value);
  if(got<0)return -1;
  if(got&&!strcmp(value,"SETUP")){
   if(!url[0]||setup_sent)return -1;setup_sent=1;char transport[128];
   snprintf(transport,sizeof transport,"Transport: RTP/AVP/UDP;unicast;client_port=%u\r\n",rtp_port);
   return request("SETUP",REQ_SETUP,transport);
  }
  if(got&&!strcmp(value,"TEARDOWN")){request("TEARDOWN",REQ_TEARDOWN,NULL);ended=1;}
  if(got&&!strcmp(value,"PAUSE")){request("PAUSE",REQ_PAUSE,NULL);ended=1;}
  return 0;
 }
 if(!strcmp(method,"TEARDOWN")){ended=1;return response(seq,200,NULL,NULL);}
 return response(seq,405,NULL,NULL);
}
static int feed(const unsigned char *data,size_t n) {
 if(n>=sizeof incoming-used)return -1;
 memcpy(incoming+used,data,n);used+=n;incoming[used]=0;
 while(used) {
  char *sep=strstr((char*)incoming,"\r\n\r\n");if(!sep)return used>8192?-1:0;
  size_t hlen=(size_t)(sep-(char*)incoming)+4;if(hlen>8192)return -1;
  char h[8193],body[16385],length[32];memcpy(h,incoming,hlen);h[hlen]=0;
  int got=header(h,"Content-Length",length,sizeof length);unsigned blen=0;
  if(got<0||(got&&(number(length,&blen)||blen>16384)))return -1;
  if(used<hlen+blen)return 0;
  if(memchr(incoming,0,hlen+blen))return -1;
  memcpy(body,incoming+hlen,blen);body[blen]=0;
  if(handle(h,body))return -1;
  used-=hlen+blen;memmove(incoming,incoming+hlen+blen,used);incoming[used]=0;
  if(ended)return 0;
 }
 return 0;
}
/* Ask the source for a fresh IDR after loss, at most once per 1.5 seconds, so
 * corrupted reference frames recover instead of waiting for the GOP period. */
static void request_idr(void){
 if(!playing||control<0||ms()-last_idr<1500)return;
 last_idr=ms();idr_requests++;
 if(request_body("SET_PARAMETER",REQ_IDR,NULL,"wfd_idr_request\r\n")){puts("IDR_REQUEST_SEND_FAILED");failed=1;}
}
static void rtp(const unsigned char *p,size_t n) {
 if(n<12||(p[0]>>6)!=2||(p[1]&127)!=33){malformed++;return;}
 size_t off=12+4*(p[0]&15);if(off>n){malformed++;return;}
 if(p[0]&16){if(off+4>n){malformed++;return;}off+=4+4*((p[off+2]<<8)|p[off+3]);if(off>n){malformed++;return;}}
 size_t end=n;if(p[0]&32){unsigned pad=p[n-1];if(!pad||pad>n-off){malformed++;return;}end-=pad;}
 if(end==off||(end-off)%188){malformed++;return;}
 for(size_t i=off;i<end;i+=188)if(p[i]!=0x47){malformed++;return;}
 unsigned seq=(p[2]<<8)|p[3];
 if(have_sequence&&(uint16_t)(last_sequence+1)!=(uint16_t)seq){discontinuities++;if(media_out>=0)request_idr();}
 last_sequence=(uint16_t)seq;have_sequence=1;packets++;bytes+=end-off;transport_packets+=(end-off)/188;last_media=ms();
 if(packets==1)puts("RTP_MPEGTS_CONFIRMED");
 if(media_out>=0){
  /* One datagram remains one whole TS payload. No blocking file/FIFO writer
   * may stall RTSP keepalives. Loopback refusal/overrun ends this trial. */
  if(edge_path[0]&&ms()-edge_written>=100){
   for(size_t i=off;i+188<=end;i+=188){uint64_t pts;
    if(dex_video_pts(p+i,188,&pts)){
     int64_t wall=ms();FILE *f=fopen(edge_next,"w");
     if(f){fprintf(f,"%.6f %.6f\n",pts/90000.0,wall/1000.0);fclose(f);rename(edge_next,edge_path);edge_written=wall;}
     break;
    }
   }
  }
  ssize_t sent=send(media_out,p+off,end-off,MSG_DONTWAIT|MSG_NOSIGNAL);
  if(sent!=(ssize_t)(end-off)){puts("MEDIA_FORWARD_FAILED");failed=1;}
  else forwarded++;
 }
}
static int bound_socket(int type,struct in_addr addr,unsigned port) {
 int fd=socket(AF_INET,type,0);if(fd<0)return -1;
 int yes=1;setsockopt(fd,SOL_SOCKET,SO_REUSEADDR,&yes,sizeof yes);
 struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons((uint16_t)port),.sin_addr=addr};
 if(bind(fd,(void*)&a,sizeof a)){close(fd);return -1;}return fd;
}
/* ---- UIBC output ---- */
static ssize_t uibc_send_cb(void *unused,const void *p,size_t n){(void)unused;return send(uibc_fd,p,n,MSG_DONTWAIT|MSG_NOSIGNAL);}
static void uibc_flush(void){
 if(uibc_fd<0||uibc_connecting||!uibc_queue.count)return;
 unsigned before=uibc_queue.count;
 if(dex_input_flush(&uibc_queue,us(),uibc_send_cb,NULL)){printf("UIBC_SEND_FAILED errno=%d\n",errno);uibc_close("send_failed");uibc_retry_at=ms()+300;return;}
 uibc_sent+=before-uibc_queue.count;
}
static int uibc_ready(void){return uibc_fd>=0&&!uibc_connecting;}
static void uibc_queue_packet(const uint8_t *p,size_t n,int motion){
 if(!uibc_ready())return;
 if(dex_input_enqueue(&uibc_queue,p,n,motion,us())){input_dropped++;puts("UIBC_QUEUE_FULL");uibc_close("queue_full");uibc_retry_at=ms()+300;return;}
 if(uibc_sent+uibc_queue.count==1)puts("UIBC_FIRST_INPUT_QUEUED");
}
static void uibc_keyboard_report(void){
 uint8_t pkt[18];dd_uibc_hid_keyboard(pkt,keyboard.modifiers,keyboard.keys);uibc_queue_packet(pkt,sizeof pkt,0);
}
static void uibc_release_all(void){
 if(!uibc_ready())return;
 for(unsigned bit=1;bit<=2;bit<<=1)if(uibc_held&bit){
  uint8_t pkt[18];int n=dex_uibc_mouse(pkt,bit==1?1:3,neg_w/2,neg_h/2);if(n>0)uibc_queue_packet(pkt,(size_t)n,0);
 }
 uibc_held=0;
 if(dd_keyboard_held(&keyboard)){memset(&keyboard,0,sizeof keyboard);if(uibc_hid_keyboard)uibc_keyboard_report();}
 uibc_flush();
}
static void uibc_maintain(void){
 if(uibc_fd<0&&uibc_enabled&&uibc_port&&playing&&input_fd>=0&&ms()>=uibc_retry_at&&uibc_retries<20){
  int s=socket(AF_INET,SOCK_STREAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
  if(s<0)return;
  int yes=1;setsockopt(s,IPPROTO_TCP,TCP_NODELAY,&yes,sizeof yes);
  struct sockaddr_in dest={.sin_family=AF_INET,.sin_addr=peer_addr,.sin_port=htons((uint16_t)uibc_port)};
  uibc_retries++;
  int rc=connect(s,(void*)&dest,sizeof dest);
  if(rc&&errno!=EINPROGRESS){close(s);uibc_retry_at=ms()+500;printf("UIBC_CONNECT_RETRY attempt=%u errno=%d\n",uibc_retries,errno);return;}
  uibc_fd=s;uibc_connecting=rc!=0;uibc_retry_at=ms()+3000;
  if(!uibc_connecting){printf("UIBC_CONNECTED port=%u\n",uibc_port);uibc_retries=0;}
 }
 if(uibc_fd>=0&&uibc_connecting&&ms()>=uibc_retry_at){uibc_close("connect_timeout");uibc_retry_at=ms()+500;}
}
static void uibc_connect_done(void){
 int err=0;socklen_t len=sizeof err;
 if(getsockopt(uibc_fd,SOL_SOCKET,SO_ERROR,&err,&len)||err){printf("UIBC_CONNECT_RETRY attempt=%u errno=%d\n",uibc_retries,err);uibc_close("connect_failed");uibc_retry_at=ms()+500;return;}
 uibc_connecting=0;uibc_retries=0;printf("UIBC_CONNECTED port=%u\n",uibc_port);
}
static unsigned be32(const uint8_t *p){return (unsigned)p[0]<<24|(unsigned)p[1]<<16|(unsigned)p[2]<<8|p[3];}
/* Local datagram from the DoveDeX input helper: "DXI1", 8-byte local stamp,
 * then a KMS-style mouse (14 bytes) or key (11 bytes) record (dex-legacy/kms.c).
 * Coordinates arrive in 1920x1080 space and are scaled to the negotiated size. */
static void input_record(const uint8_t *p,size_t n){
 if(n<12||memcmp(p,"DXI1",4)){input_dropped++;return;}
 p+=12;n-=12;input_events++;
 if(n==14&&p[0]==3&&p[1]==20&&p[3]==14){
  unsigned event=p[5],x=be32(p+6),y=be32(p+10);
  if(x>=1920||y>=1080){input_dropped++;return;}
  if(!uibc_mouse)return;
  unsigned sx=x*neg_w/1920,sy=y*neg_h/1080;
  if(event<=4){
   uint8_t pkt[18];int len=dex_uibc_mouse_held(pkt,event,sx,sy,uibc_held);
   if(len<=0)return;
   if(!uibc_ready())return;
   uibc_queue_packet(pkt,(size_t)len,event==0);
   if(event==2)uibc_held|=1;else if(event==1)uibc_held&=~1u;else if(event==4)uibc_held|=2;else if(event==3)uibc_held&=~2u;
  }else if(event==7||event==8||event==11||event==12){
   uint8_t pkt[10];dd_uibc_scroll(pkt,event==7||event==8,event==7||event==12);uibc_queue_packet(pkt,sizeof pkt,0);
  }
  return;
 }
 if(n==11&&p[0]==3&&p[1]==21&&p[3]==11){
  unsigned code=p[7]|(unsigned)p[8]<<8;int down=p[5]==0;
  if(code==42||code==54)key_shift=down;
  if(!uibc_ready())return;
  if(uibc_hid_keyboard){if(dd_keyboard_event(&keyboard,code,down))uibc_keyboard_report();}
  else if(uibc_generic_keyboard){
   unsigned c=dd_linux_to_char(code,key_shift);uint8_t pkt[12];
   if(c&&dd_uibc_generic_key(pkt,down,c)>0)uibc_queue_packet(pkt,sizeof pkt,0);
  }
  return;
 }
 input_dropped++;
}
static int open_input(const char *path){
 if(strlen(path)>=sizeof input_path||path[0]!='/')return -1;
 strcpy(input_path,path);unlink(input_path);
 int fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);if(fd<0)return -1;
 struct sockaddr_un a={.sun_family=AF_UNIX};memcpy(a.sun_path,input_path,strlen(input_path)+1);
 mode_t old=umask(077);int rc=bind(fd,(void*)&a,sizeof a);umask(old);
 if(rc){close(fd);return -1;}
 chmod(input_path,0600);return fd;
}
int main(int argc,char **argv) {
 if(argc<4||argc>8){fprintf(stderr,"usage: receiver LOCAL_IPV4 PEER_IPV4 SECONDS(0=until ended) [CONTROL_PORT [LOOPBACK_TS_PORT [INPUT_SOCKET [EDGE_FILE]]]]\n");return 2;}
 struct in_addr local,peer;unsigned seconds,port=7236;
 if(inet_pton(AF_INET,argv[1],&local)!=1||!local.s_addr||inet_pton(AF_INET,argv[2],&peer)!=1||!peer.s_addr||number(argv[3],&seconds)||seconds>180||(argc>=5&&(number(argv[4],&port)||port<1024||port>65535)))return 2;
 if(argc>=6){
  unsigned out_port;if(number(argv[5],&out_port)||out_port<1024||out_port>65535||out_port==rtp_port||out_port==port)return 2;
  media_out=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
  struct sockaddr_in destination={.sin_family=AF_INET,.sin_port=htons((uint16_t)out_port),.sin_addr.s_addr=htonl(INADDR_LOOPBACK)};
  if(media_out<0||connect(media_out,(void*)&destination,sizeof destination)){perror("loopback media");return 3;}
 }
 if(argc>=7){input_fd=open_input(argv[6]);if(input_fd<0){perror("input socket");return 3;}}
 if(argc==8){if(argv[7][0]!='/'||strlen(argv[7])>=sizeof edge_path)return 2;strcpy(edge_path,argv[7]);snprintf(edge_next,sizeof edge_next,"%s.next",edge_path);}
 expected_ip=peer.s_addr;peer_addr=peer;started_at=ms();last_idr=-100000;setvbuf(stdout,NULL,_IOLBF,0);signal(SIGINT,sigstop);signal(SIGTERM,sigstop);signal(SIGPIPE,SIG_IGN);
 snprintf(url,sizeof url,"rtsp://%s/wfd1.0/streamid=0",argv[2]);
 int udp=bound_socket(SOCK_DGRAM,local,rtp_port),listener=bound_socket(SOCK_STREAM,local,port);
 if(udp<0||listener<0||listen(listener,1)){perror("bind/listen");if(udp>=0)close(udp);if(listener>=0)close(listener);return 3;}
 int sz=1024*1024;setsockopt(udp,SOL_SOCKET,SO_RCVBUF,&sz,sizeof sz);
 printf("RECEIVER_READY media=%s input=%s\n",media_out<0?"metadata_only":"loopback_ts",input_fd<0?"none":"uibc");
 int64_t deadline=seconds?ms()+(int64_t)seconds*1000:INT64_MAX,next_try=0,last_report=0,last_control=ms(),last_tcp=0;
 while(!stopping&&!ended&&!failed&&ms()<deadline) {
  if(control<0&&ms()>=next_try){
   next_try=ms()+1000;int s=bound_socket(SOCK_STREAM,local,0);
   if(s>=0){fcntl(s,F_SETFL,O_NONBLOCK);struct sockaddr_in dest={.sin_family=AF_INET,.sin_addr=peer,.sin_port=htons((uint16_t)port)};
    int rc=connect(s,(void*)&dest,sizeof dest),err=0;socklen_t en=sizeof err;
    if(!rc||(errno==EINPROGRESS&&wait_fd(s,POLLOUT,150)&&!getsockopt(s,SOL_SOCKET,SO_ERROR,&err,&en)&&!err)){control=s;puts("RTSP_CONNECTED direction=outgoing");last_control=ms();}
    else close(s);
   }
  }
  uibc_maintain();
  struct pollfd fds[5]={{listener,control<0?POLLIN:0,0},{udp,POLLIN,0},{control,POLLIN,0},
   {input_fd,POLLIN,0},{uibc_fd,(short)(uibc_fd<0?0:(uibc_connecting||uibc_queue.count)?POLLOUT|POLLIN:POLLIN),0}};
  int pr=poll(fds,5,uibc_queue.count?10:100);if(pr<0){if(errno==EINTR)continue;failed=1;break;}
  if(control<0&&(fds[0].revents&POLLIN)){
   struct sockaddr_in from;socklen_t len=sizeof from;int s=accept(listener,(void*)&from,&len);
   if(s>=0){if(from.sin_addr.s_addr!=expected_ip)close(s);else{control=s;fcntl(s,F_SETFL,O_NONBLOCK);last_control=ms();puts("RTSP_CONNECTED direction=incoming");}}
  }
  if(fds[1].revents&POLLIN){
   /* Drain a bounded burst so a video spike cannot starve RTSP/input. */
   for(int burst=0;burst<64;burst++){
    unsigned char buf[65536];struct sockaddr_in from;socklen_t len=sizeof from;
    ssize_t n=recvfrom(udp,buf,sizeof buf,MSG_DONTWAIT,(void*)&from,&len);
    if(n<=0)break;
    if(from.sin_addr.s_addr==expected_ip)rtp(buf,(size_t)n);else other_peer++;
    if(failed)break;
   }
  }
  if(control>=0&&(fds[2].revents&(POLLIN|POLLHUP|POLLERR))){
   unsigned char buf[8192];ssize_t n=recv(control,buf,sizeof buf,0);
   if(n>0){last_control=ms();if(feed(buf,(size_t)n)){puts("RTSP_REJECTED");failed=1;}}
   else if(n==0){ended=1;printf("RTSP_PEER_CLOSED playing=%d elapsed_ms=%lld\n",playing,(long long)(ms()-started_at));log_tcp("peer_closed");}
   else if(errno!=EAGAIN&&errno!=EINTR){failed=1;}
  }
  if(input_fd>=0&&(fds[3].revents&POLLIN)){
   for(int burst=0;burst<64;burst++){uint8_t b[64];ssize_t n=recv(input_fd,b,sizeof b,MSG_DONTWAIT);if(n<=0)break;input_record(b,(size_t)n);}
  }
  if(uibc_fd>=0&&fds[4].revents){
   if(uibc_connecting&&(fds[4].revents&(POLLOUT|POLLERR|POLLHUP)))uibc_connect_done();
   else if(fds[4].revents&(POLLIN|POLLHUP|POLLERR)){
    uint8_t b[512];ssize_t n=recv(uibc_fd,b,sizeof b,MSG_DONTWAIT);
    if(n==0||(n<0&&errno!=EAGAIN&&errno!=EINTR)){uibc_close("peer_closed");uibc_retry_at=ms()+300;}
   }
  }
  uibc_flush();
  if(control>=0&&!playing&&ms()-last_control>15000){puts("HANDSHAKE_TIMEOUT");failed=1;}
  if(control>=0&&!playing&&ms()-last_tcp>1000){last_tcp=ms();log_tcp("negotiation");}
  /* A vanished phone stops RTP; Samsung sends continuously while mirroring. */
  if(playing&&ms()-last_media>15000){puts("MEDIA_TIMEOUT");failed=1;}
  if(ms()-last_report>5000){last_report=ms();printf("MEDIA packets=%llu ts=%llu malformed=%llu gaps=%llu idr=%u uibc=%llu\n",(unsigned long long)packets,(unsigned long long)transport_packets,(unsigned long long)malformed,(unsigned long long)discontinuities,idr_requests,(unsigned long long)uibc_sent);}
 }
 uibc_release_all();
 if(uibc_fd>=0)uibc_close("session_end");
 if(control>=0){if(playing&&!ended){stopping=0;request("TEARDOWN",0,NULL);}close(control);}
 close(listener);close(udp);
 if(media_out>=0)close(media_out);
 if(input_fd>=0){close(input_fd);unlink(input_path);}
 if(!playing||!packets){
  failed=1;
  printf("INCOMPLETE_SESSION phase=%s peer_closed=%d elapsed_ms=%lld\n",playing?"awaiting_media":"negotiation",ended,(long long)(ms()-started_at));
 }
 printf("FORWARD_RESULT packets=%llu\n",(unsigned long long)forwarded);
 printf("INPUT_RESULT events=%llu uibc_sent=%llu dropped=%llu idr_requests=%u\n",(unsigned long long)input_events,(unsigned long long)uibc_sent,(unsigned long long)input_dropped,idr_requests);
 printf("RESULT playing=%d rtp_packets=%llu ts_packets=%llu bytes=%llu malformed=%llu sequence_discontinuities=%llu foreign=%llu failed=%d\n",playing,(unsigned long long)packets,(unsigned long long)transport_packets,(unsigned long long)bytes,(unsigned long long)malformed,(unsigned long long)discontinuities,(unsigned long long)other_peer,failed);
 return failed?4:(playing&&packets?0:5);
}
