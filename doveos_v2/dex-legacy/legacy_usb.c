#define _GNU_SOURCE
#define _POSIX_C_SOURCE 200809L
#include "conn.h"
#include "auth_protocol.h"
#include "json_fields.h"
#include "idc.h"
#include "rtsp.h"
#include "usb_writer.h"
#include "usb_reader.h"
#include "kms.h"
#include "uibc.h"
#include "live_timing.h"
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <netinet/in.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

static volatile sig_atomic_t stopped;
static int live_mode,udp_fd=-1,input_fd=-1,input_owned,monitor_fd=-1;
static unsigned stream_seconds=120;
static const char input_path[]="/tmp/dex-legacy-native/input.sock";
static void interrupt_handler(int signum) { (void)signum; stopped = 1; }
static long long milliseconds(void) {
    struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts);
    return (long long)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}
static int read_file(const char *base, const char *name, uint8_t *data, size_t capacity) {
    char path[512]; int fd; ssize_t n;
    if (snprintf(path, sizeof path, "%s/%s", base, name) >= (int)sizeof path) return -1;
    fd = open(path, O_RDONLY | O_CLOEXEC); if (fd < 0) return -1;
    n = read(fd, data, capacity); close(fd); return (int)n;
}
static int number(const char *base, const char *name, int radix) {
    uint8_t text[32]; char *end; unsigned long result;
    int n = read_file(base, name, text, sizeof text - 1);
    if (n <= 0) return -1;
    text[n] = 0; errno = 0; result = strtoul((char *)text, &end, radix);
    if (errno || end == (char *)text || result > 65535) return -1;
    return (int)result;
}
struct phone { char path[512]; struct conn_usb usb; int bus, device, pid; };
static int discover(struct phone *out) {
    DIR *dir = opendir("/sys/bus/usb/devices"); struct dirent *entry; int found = 0;
    if (!dir) { perror("sysfs"); return -1; }
    while ((entry = readdir(dir))) {
        char base[512]; uint8_t descriptors[65536]; struct conn_usb usb;
        int n, config, bus, device, pid;
        if (entry->d_name[0] == '.' || strchr(entry->d_name, ':')) continue;
        if (snprintf(base, sizeof base, "/sys/bus/usb/devices/%s", entry->d_name) >= (int)sizeof base) continue;
        if (number(base, "idVendor", 16) != 0x04e8) continue;
        pid = number(base, "idProduct", 16); config = number(base, "bConfigurationValue", 10);
        n = read_file(base, "descriptors", descriptors, sizeof descriptors);
        int parsed = n > 0 && config > 0 ? conn_usb_descriptors(descriptors, (size_t)n, (unsigned)config, &usb) : -1;
        printf("SAMSUNG sysfs=%s pid=%04x configuration=%d conn_interface=%d\n", base, pid, config, parsed);
        if (parsed != 1) continue;
        bus = number(base, "busnum", 10); device = number(base, "devnum", 10);
        if (bus < 1 || device < 1) continue;
        if (found++) { fprintf(stderr, "Multiple Samsung CONN devices; refusing ambiguous selection\n"); closedir(dir); return -1; }
        snprintf(out->path, sizeof out->path, "/dev/bus/usb/%03d/%03d", bus, device);
        out->usb = usb; out->bus = bus; out->device = device; out->pid = pid;
        printf("CONN_DEVICE node=%s interface=%u protocol=%u bulk_in=%02x bulk_out=%02x packet=%u\n",
            out->path, usb.interface_number, usb.protocol, usb.ep_in, usb.ep_out, usb.max_packet);
    }
    closedir(dir); return found;
}
struct callback_socket {uint32_t local,remote;size_t used;uint8_t data[4096];};
struct session { int fd, got_response, phase, startup, retries,control_phase,rtsp_retries; long long retry_at,attach_at,check_at,media_start; struct conn_usb usb; uint32_t pending_type, pending_id, next_id, peer_socket, app_id,app_next,aux_socket,control_port,control_socket,rtsp_socket,callback_id,media_packets;size_t media_bytes; FILE *capture,*media; struct conn_config negotiated; char suid[65];uint8_t peer_ip[16],aux_ip[16],rtsp_ip[16]; struct dex_auth_protocol auth;struct dex_rtsp rtsp;uint8_t app_buffer[65536],aux_buffer[4096],rtsp_buffer[8192];size_t app_used,aux_used,rtsp_used;struct callback_socket callback[8]; };
static void record(struct session *s, char direction, const uint8_t *data, size_t n) {
    if (!s->capture) return;
    fprintf(s->capture, "%lld %c %zu ", milliseconds(), direction, n);
    size_t saved=s->startup>=8&&n>512?128:n;
    for (size_t i = 0; i < saved; ++i) fprintf(s->capture, "%02x", data[i]);
    fputc('\n', s->capture); fflush(s->capture);
}
static int send_bytes(struct session *s, uint8_t *data, size_t length) {
    extern struct dex_usb_writer output_writer;
    if(output_writer.started){
        if(dex_usb_writer_queue(&output_writer,data,length)){fputs("USB output queue failed\n",stderr);return -1;}
        record(s,'>',data,length);return 0;
    }
    size_t wire_length=dex_usb_wire_length(length,s->usb.max_packet);if(!wire_length)return -1;
    uint8_t *padded=NULL;if(wire_length>length){padded=malloc(wire_length);if(!padded)return -1;memcpy(padded,data,length);padded[length]=0x5a;}
    struct usbdevfs_bulktransfer x = {s->usb.ep_out, (unsigned)wire_length, 1000, padded?padded:data};
    int result = ioctl(s->fd, USBDEVFS_BULK, &x);
    free(padded);
    if (result != (int)wire_length) { if (result < 0) perror("USB bulk write"); else fprintf(stderr, "Short USB write\n"); return -1; }
    record(s, '>', data, length); return 0;
}
static int send_request(struct session *s, uint32_t type) {
    uint8_t request[20]; s->pending_type = type; s->pending_id=++s->next_id;
    conn_request(request, type, s->pending_id);
    printf("TX type=%u category=1 id=%u bytes=20\n", type, s->pending_id);
    return send_bytes(s, request, sizeof request);
}
static int open_main_channel(struct session *s) {
    uint8_t request[116];s->pending_type=20;s->pending_id=++s->next_id;s->phase=6;
    if(conn_open_request(request,s->pending_id,1,s->suid,15000))return -1;
    puts("OPEN_STOCK_DEX_MAIN_CHANNEL port=15000");return send_bytes(s,request,sizeof request);
}
static int application_ready(struct session *s){
    uint8_t indication[336];char tag[256],stamp[80];time_t now=time(NULL);struct tm utc;
    gmtime_r(&now,&utc);strftime(stamp,sizeof stamp,"%Y-%m-%d %H:%M:%S",&utc);
    snprintf(tag,sizeof tag,"dop pc app start | %s.000",stamp);
    if(conn_app_attached(indication,tag,"3650df37-a849-4741-b53f-00d2e30ca8ac"))return -1;
    s->attach_at=milliseconds()+1000;puts("TX_SAMSUNG_APPLICATION_READY");return send_bytes(s,indication,sizeof indication);
}
static uint32_t be32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put_be32(uint8_t *p,uint32_t v){p[0]=v>>24;p[1]=v>>16;p[2]=v>>8;p[3]=v;}
static int send_application_payload(struct session *s,const uint8_t *body,size_t n){
    uint8_t request[4096],payload[3072];
    if(n+8>sizeof payload)return -1;put_be32(payload,(uint32_t)n);put_be32(payload+4,s->app_id=++s->app_next);memcpy(payload+8,body,n);
    s->pending_type=5;s->pending_id=++s->next_id;s->phase=8;
    int count=conn_data_request(request,sizeof request,s->pending_id,1,1,s->peer_socket,15000,payload,n+8);
    printf("TX_APPLICATION_MESSAGE sid=%u payload_bytes=%zu\n",s->app_id,n);
    return count>0?send_bytes(s,request,(size_t)count):-1;
}
static int send_application(struct session *s,const char *json,size_t n){return send_application_payload(s,(const uint8_t*)json,n+1);}
static int send_encrypted_application(struct session *s,const char *json,size_t n){
    uint8_t encrypted[3072];int bytes=dex_auth_cipher(s->auth.crypto,1,(const uint8_t*)json,n,encrypted,sizeof encrypted);
    return bytes>0?send_application_payload(s,encrypted,(size_t)bytes):-1;
}
static int send_terminal_info(struct session *s){
    /* PCVer denotes the interoperable Samsung wire/capability level. The host
     * name identifies our implementation; this is a native Linux executable. */
    static const char json[]="{\"TYPE\":\"REQ\",\"MSG\":\"TerminalInfo\",\"PARAM\":{\"SinkMAC\":\"3650df37-a849-4741-b53f-00d2e30ca8ac\",\"SinkName\":\"DoveOS DeX legacy\",\"SinkIP\":\"127.0.0.1\",\"ConnectedSourceIP\":\"127.0.0.1\",\"SinkType\":\"Windows\",\"PcVer\":\"2.4.1.27\",\"KmsVer\":\"0.3\",\"SinkApkVersion\":\"0.3\",\"SinkEncryptVersion\":2,\"SinkIDCConnectBeforehand\":false,\"SinkAutoStartStatus\":false,\"SinkNotificationStatus\":false,\"SinkOSVersion\":\"10\",\"SinkUIRatio\":\"100.0\",\"SinkSilentInstallCount\":0}}";
    s->control_phase=1;puts("TX_ENCRYPTED_TERMINAL_INFO");return send_encrypted_application(s,json,sizeof json-1);
}
static int send_change_pss(struct session *s){
    static const char json[]="{\"TYPE\":\"REQ\",\"MSG\":\"ChangePSSState\",\"PARAM\":{\"PSS_STATE\":1,\"PSS_MODE\":0}}";
    s->control_phase=2;puts("TX_STOCK_SCREEN_SERVICE_START");return send_encrypted_application(s,json,sizeof json-1);
}
static struct dex_kms kms;
static uint32_t kms_socket;
static uint32_t alive_request,alive_socket;
static uint32_t control_local=4,alive_local=9,socket_serial=1000;
static uint32_t aux_local=2;
static unsigned idc_retries;
static long long idc_reply_deadline;
static uint32_t uibc_request,uibc_socket,uibc_local=10,uibc_port;
static uint8_t uibc_ip[16];
static int uibc_state;
static unsigned uibc_buttons,uibc_x=960,uibc_y=540;
static unsigned uibc_events;
static unsigned uibc_retries;
static long long uibc_retry_at;
static long long edge_written;
static unsigned input_samples;
static uint64_t input_wait_total;
static unsigned input_kinds[2];
static uint64_t input_kind_max[2];
static uint64_t input_wait_max;
static int enable_sent,control_retired;
static int alive_state;
static unsigned alive_sequence=100;
static long long alive_at;
static uint8_t alive_buffer[4096];static size_t alive_used;
static int kms_send(const uint8_t *data,size_t n,void *context);
static int send_change_kms(struct session *s){
    static const char json[]="{\"TYPE\":\"REQ\",\"MSG\":\"ChangeKMSState\",\"PARAM\":{\"KMS_STATE\":1}}";
    s->control_phase=4;puts("TX_STOCK_KMS_SERVICE_START");return send_encrypted_application(s,json,sizeof json-1);
}
static int open_extra(struct session *s,uint32_t cfg,uint32_t port,uint32_t operation,int phase){
    uint8_t request[116];s->pending_type=20;s->pending_id=++s->next_id;s->phase=phase;
    if(conn_open_request(request,s->pending_id,cfg,s->suid,port))return -1;conn_put32(request+92,operation);
    if(operation==3){if((cfg!=6||port!=19000)&&(cfg!=7||port!=19001))return -1;conn_put32(request+100,17);conn_put32(request+112,cfg==6?18000:18001);}
    printf("OPEN_STOCK_CHANNEL cfg=%u port=%u operation=%u\n",cfg,port,operation);return send_bytes(s,request,sizeof request);
}
static int send_channel_data(struct session *s,uint32_t cfg,uint32_t local,uint32_t remote,uint32_t port,const uint8_t *data,size_t n){
    uint8_t request[8192];int count=conn_data_request(request,sizeof request,++s->next_id,cfg,local,remote,port,data,n);
    return count>0?send_bytes(s,request,(size_t)count):-1;
}
static int rtsp_send(const uint8_t *data,size_t n,void *context){struct session *s=context;return send_channel_data(s,5,5,s->rtsp_socket,7236,data,n);}
static int kms_send(const uint8_t *data,size_t n,void *context){struct session *s=context;return send_channel_data(s,8,8,kms_socket,30830,data,n);}
static int kms_data(struct session *s,const uint8_t *data,size_t n){
    int before=kms.hello;uint32_t cursor_before=kms.cursor_generation;
    if(dex_kms_feed(&kms,data,n,kms_send,s))return -1;
    if(live_mode&&cursor_before!=kms.cursor_generation){
        FILE *f=fopen("/tmp/dex-legacy-native/cursor.next","w");
        if(f){int ok=fprintf(f,"%d %d\n",kms.cursor_type,kms.cursor_night)>0;if(fclose(f))ok=0;
            if(ok)rename("/tmp/dex-legacy-native/cursor.next","/tmp/dex-legacy-native/cursor.state");}
    }
    if(!before&&kms.hello)return send_change_pss(s);
    return 0;
}
static int alive_open(struct session *s){
    uint8_t request[116];alive_request=++s->next_id;
    if(conn_open_request(request,alive_request,9,s->suid,s->control_port))return -1;
    alive_state=1;return send_bytes(s,request,sizeof request);
}
static int uibc_open(struct session *s){
    uint8_t request[116];uibc_request=++s->next_id;
    uibc_port=s->rtsp.uibc_port;
    if(conn_open_request(request,uibc_request,10,s->suid,uibc_port))return -1;
    uibc_state=1;printf("OPEN_STOCK_UIBC_CHANNEL port=%u\n",s->rtsp.uibc_port);return send_bytes(s,request,sizeof request);
}
static int uibc_close(struct session *s,int disconnect){
    uibc_request=++s->next_id;
    if(disconnect){uint8_t request[44];uibc_state=6;
        conn_connect_request(request,uibc_request,10,uibc_socket);conn_put32(request+4,4);memcpy(request+24,uibc_ip,16);
        return send_bytes(s,request,sizeof request);
    }
    uint8_t request[88];uibc_state=5;if(conn_close_request(request,uibc_request,10,s->suid))return -1;
    return send_bytes(s,request,sizeof request);
}
static int input_send(struct session *s,const uint8_t *p,size_t n){
    if(n==14){uint8_t packet[18];int count=dex_uibc_mouse_held(packet,p[5],be32(p+6),be32(p+10),uibc_buttons);
        if(count<0)return -1;
        if(count){
            if(uibc_state!=3||!s->rtsp.uibc_enabled)return 0;
            if(++uibc_events==1)puts("STOCK_UIBC_MOUSE_INPUT_SENT");
            int result=send_channel_data(s,10,uibc_local,uibc_socket,uibc_port,packet,(size_t)count);
            if(!result){
                uibc_x=be32(p+6);uibc_y=be32(p+10);
                if(p[5]==2)uibc_buttons|=1;else if(p[5]==1)uibc_buttons&=~1u;
                else if(p[5]==4)uibc_buttons|=2;else if(p[5]==3)uibc_buttons&=~2u;
            }
            return result;
        }
    }
    return kms_send(p,n,s);
}
static int alive_connect(struct session *s){
    uint8_t request[44];alive_request=++s->next_id;alive_state=3;alive_used=0;
    alive_local=++socket_serial;conn_connect_request(request,alive_request,9,alive_local);return send_bytes(s,request,sizeof request);
}
static int alive_response(struct session *s,const uint8_t *data,size_t n){
    if(n>sizeof alive_buffer-alive_used)return -1;memcpy(alive_buffer+alive_used,data,n);alive_used+=n;
    struct dex_idc_message m;int got=dex_idc_decode(s->auth.crypto,alive_buffer,alive_used,&m);
    if(got<=0)return got;
    if(strcmp(m.main,"ALIVE")||strcmp(m.sub,"ALIVE_CHECK")||strcmp(m.type,"RESPONSE")||m.sequence!=alive_sequence)return -1;
    puts("STOCK_IDC_ALIVE_VERIFIED");alive_state=2;alive_at=milliseconds()+10000;return 0;
}
static int enable_screen(struct session *s){
    uint8_t payload[1024];int bytes=dex_idc_encode(s->auth.crypto,3,"SCR_SHR","ENABLE_SCR_SHR","EVENT","0/&%0/&%1920/&%1080",payload,sizeof payload);
    if(bytes<=0||send_channel_data(s,4,control_local,s->control_socket,s->control_port,payload,(size_t)bytes))return -1;
    enable_sent=1;
    puts("STOCK_SCREEN_ENABLE_SENT_PHONE_CONSENT_MAY_BE_REQUIRED");
    return s->startup>=8?open_extra(s,6,19000,3,70):open_extra(s,5,7236,2,54);
}
static int rtp_data(struct session *s,const uint8_t *p,size_t n){
    if(s->rtsp.stopping)return 0;
    if(n<12||(p[0]>>6)!=2)return -1;size_t off=12+(p[0]&15)*4;if(off>n)return -1;
    if(p[0]&16){if(n-off<4)return -1;size_t extra=(size_t)(p[off+2]*256+p[off+3])*4;if(extra>n-off-4)return -1;off+=4+extra;}
    if(p[0]&32){unsigned padding=p[n-1];if(!padding||padding>n-off)return -1;n-=padding;}
    if(n<=off||(n-off)%188)return -1;
    for(size_t i=off;i<n;i+=188)if(p[i]!=0x47){fputs("RTP_NOT_CLEAR_MPEG_TS\n",stderr);return -1;}
    if(live_mode){
        for(size_t i=off;i<n;i+=188){uint64_t pts;
            if(dex_video_pts(p+i,188,&pts)&&milliseconds()-edge_written>=100){
                long long wall=milliseconds();FILE *f=fopen("/tmp/dex-legacy-native/video-edge.next","w");
                if(f){fprintf(f,"%.6f %.6f\n",pts/90000.0,wall/1000.0);fclose(f);rename("/tmp/dex-legacy-native/video-edge.next","/tmp/dex-legacy-native/video-edge.txt");edge_written=wall;}
            }
        }
        struct sockaddr_in a={.sin_family=AF_INET,.sin_port=htons(18400),.sin_addr={htonl(INADDR_LOOPBACK)}};
        if(sendto(udp_fd,p+off,n-off,MSG_DONTWAIT,(struct sockaddr*)&a,sizeof a)!=(ssize_t)(n-off))return -1;
        /* Private opt-in metadata monitor; its socket/errors cannot affect
         * the playback socket. No external address or extra USB traffic. */
        if(monitor_fd>=0){a.sin_port=htons(18401);(void)sendto(monitor_fd,p+off,n-off,MSG_DONTWAIT,(struct sockaddr*)&a,sizeof a);}
    }else if(fwrite(p+off,1,n-off,s->media)!=n-off)return -1;
    if(!s->media_start)s->media_start=milliseconds();s->media_packets++;s->media_bytes+=n-off;
    if(s->media_packets==1)puts("STOCK_DEX_RTP_MPEG_TS_RECEIVED");return 0;
}
static int send_check_connect(struct session *s){
    static const char json[]="{\"TYPE\":\"REQ\",\"MSG\":\"CheckConnect\",\"PARAM\":[]}";uint8_t payload[512];
    put_be32(payload,sizeof json);put_be32(payload+4,++s->app_next);memcpy(payload+8,json,sizeof json);s->check_at=milliseconds()+2000;
    return send_channel_data(s,1,1,s->peer_socket,15000,payload,sizeof json+8);
}
static int close_extra(struct session *s,uint32_t cfg,int phase){
    uint8_t request[88];s->pending_type=21;s->pending_id=++s->next_id;s->phase=phase;
    if(conn_close_request(request,s->pending_id,cfg,s->suid))return -1;return send_bytes(s,request,sizeof request);
}
static int receiver_cleanup(struct session *s){
    uint8_t request[44];s->pending_type=4;s->pending_id=++s->next_id;s->phase=60;
    conn_connect_request(request,s->pending_id,5,s->rtsp_socket);conn_put32(request+4,4);memcpy(request+24,s->rtsp_ip,16);
    return send_bytes(s,request,sizeof request);
}
static int callback_data(struct session *s,uint32_t local,uint32_t remote,const uint8_t *p,size_t n){
    struct callback_socket *c=NULL;for(unsigned i=0;i<8;i++)if(s->callback[i].local==local&&s->callback[i].remote==remote)c=&s->callback[i];
    if(!c||n>sizeof c->data-c->used)return -1;memcpy(c->data+c->used,p,n);c->used+=n;
    struct dex_idc_message m;int parsed=dex_idc_decode(s->auth.crypto,c->data,c->used,&m);if(parsed<=0)return parsed;
    printf("STOCK_IDC_CALLBACK main=%s sub=%s type=%s\n",m.main,m.sub,m.type);
    if(!strcmp(m.main,"ALIVE")&&!strcmp(m.sub,"ALIVE_CHECK")&&!strcmp(m.type,"REQUEST")){
        uint8_t payload[512];int n=dex_idc_encode(s->auth.crypto,m.sequence,"ALIVE","ALIVE_CHECK","RESPONSE","true",payload,sizeof payload);
        return n>0?send_channel_data(s,3,local,remote,38001,payload,(size_t)n):-1;
    }
    if(!strcmp(m.sub,"SCR_SHR_ENABLED")){
        printf("STOCK_SCREEN_ENABLE_RESULT=%s\n",m.info);
        if(!strncmp(m.info,"-3/&%",5)&&s->startup>=7){
            puts("STOCK_DEX_ENDED_ON_PHONE");
            if(live_mode){int fd=open("/tmp/dex-legacy-native/session.stop",O_WRONLY|O_CREAT|O_CLOEXEC,0600);if(fd>=0)close(fd);}
            s->rtsp.stopping=1;
            return s->rtsp_socket?receiver_cleanup(s):close_extra(s,5,61);
        }
        if(m.info[0]=='-')return -1;
    }
    return 0;
}
static int rtsp_data(struct session *s,const uint8_t *p,size_t n){
    if(s->startup>=8){int result=dex_rtsp_feed(&s->rtsp,p,n,rtsp_send,s);return result>0?receiver_cleanup(s):result;}
    if(n>sizeof s->rtsp_buffer-s->rtsp_used-1)return -1;memcpy(s->rtsp_buffer+s->rtsp_used,p,n);s->rtsp_used+=n;s->rtsp_buffer[s->rtsp_used]=0;
    char *end=strstr((char*)s->rtsp_buffer,"\r\n\r\n");if(!end)return 0;
    if(strncmp((char*)s->rtsp_buffer,"OPTIONS ",8))return -1;
    char *seq=strcasestr((char*)s->rtsp_buffer,"\r\nCSeq:");if(!seq)return -1;unsigned long id=strtoul(seq+7,NULL,10);if(!id||id>65535)return -1;
    char response[256];int bytes=snprintf(response,sizeof response,"RTSP/1.0 200 OK\r\nCSeq: %lu\r\nPublic: org.wfa.wfd1.0, GET_PARAMETER, SET_PARAMETER\r\n\r\n",id);
    if(bytes<=0||(size_t)bytes>=sizeof response||send_channel_data(s,5,5,s->rtsp_socket,7236,(uint8_t*)response,(size_t)bytes))return -1;
    puts("STOCK_DEX_RTSP_SOURCE_OPTIONS_VERIFIED");return receiver_cleanup(s);
}
static int open_idc_channel(struct session *s){
    uint8_t request[116];s->pending_type=20;s->pending_id=++s->next_id;s->phase=30;
    if(conn_open_request(request,s->pending_id,2,s->suid,7246))return -1;
    puts("OPEN_STOCK_IDC_CHANNEL port=7246");return send_bytes(s,request,sizeof request);
}
static int send_idc_connect(struct session *s){
    uint8_t request[4096],payload[3072];
    static const char info[]="38001/&%00:00:00:00:00:00/&%02:00:00:00:00:01/&%false/&%720x1280/&%PC/&%USB/&%DoveOS";
    int n=dex_idc_encode(s->auth.crypto,1,"CONNECT","SIDESYNC_CONN","REQUEST",info,payload,sizeof payload);if(n<=0)return -1;
    s->pending_type=5;s->pending_id=++s->next_id;s->phase=32;idc_reply_deadline=milliseconds()+5000;
    int count=conn_data_request(request,sizeof request,s->pending_id,2,aux_local,s->aux_socket,7246,payload,(size_t)n);
    puts("TX_STOCK_IDC_CONNECT");return count>0?send_bytes(s,request,(size_t)count):-1;
}
static int idc_data(struct session *s,const uint8_t *p,size_t n){
    if(n>sizeof s->aux_buffer-s->aux_used)return -1;memcpy(s->aux_buffer+s->aux_used,p,n);s->aux_used+=n;
    struct dex_idc_message m;int parsed=dex_idc_decode(s->auth.crypto,s->aux_buffer,s->aux_used,&m);if(parsed<=0)return parsed;
    if(strcmp(m.main,"CONNECT")||strcmp(m.sub,"SIDESYNC_CONN")||strcmp(m.type,"RESPONSE")||m.sequence!=1)return -1;
    char *end;unsigned long port=strtoul(m.info,&end,10);if(end==m.info||strncmp(end,"/&%",3)||!port||port>65535)return -1;
    s->control_port=(uint32_t)port;printf("STOCK_IDC_CONNECTION_ACCEPTED control_port=%u\n",s->control_port);
    uint8_t request[44];s->pending_type=4;s->pending_id=++s->next_id;s->phase=40;
    conn_connect_request(request,s->pending_id,2,s->aux_socket);conn_put32(request+4,4);memcpy(request+24,s->aux_ip,16);
    return send_bytes(s,request,sizeof request);
}
static int disconnect_main(struct session *s){
    uint8_t request[44];s->pending_type=4;s->pending_id=++s->next_id;s->phase=20;
    conn_connect_request(request,s->pending_id,1,s->peer_socket);conn_put32(request+4,4);memcpy(request+24,s->peer_ip,16);
    puts("CLOSING_PROBE_TCP_CHANNEL");return send_bytes(s,request,sizeof request);
}
static int application_data(struct session *s,const uint8_t *p,size_t n){
    if(n>sizeof s->app_buffer-s->app_used)return -1;memcpy(s->app_buffer+s->app_used,p,n);s->app_used+=n;
    while(s->app_used>=8){
        uint32_t count=be32(s->app_buffer),id=be32(s->app_buffer+4);
        if(!count||count>sizeof s->app_buffer-8)return -1;
        if(s->app_used<count+8)return 0;
        const char *json=(const char*)s->app_buffer+8;size_t length=count;if(json[length-1]==0)length--;
        if(s->startup>=7&&s->control_phase>=3){
            struct json_span plain={json,length},field;char name[64];
            if(json_field(plain,"MSG",&field)==1&&json_string(field,name,sizeof name)>0&&!strcmp(name,"CheckConnect")){
                if(json_field(plain,"RESULT",&field)!=1||!json_true(field))return -1;
                s->app_used-=count+8;memmove(s->app_buffer,s->app_buffer+count+8,s->app_used);continue;
            }
        }
        if(id!=s->app_id&&s->auth.phase!=4)return -1;
        if(s->startup>=5 && s->auth.phase==4){
            uint8_t clear[4096];int n=dex_auth_cipher(s->auth.crypto,0,s->app_buffer+8,count,clear,sizeof clear);
            if(n<=0){fputs("STOCK_ENCRYPTED_REPLY_DECRYPTION_FAILED\n",stderr);return -1;}
            if(clear[n-1]==0)n--;struct json_span root={(char*)clear,(size_t)n},v;char type[32],msg[64];
            if(json_field(root,"TYPE",&v)!=1||json_string(v,type,sizeof type)<0||json_field(root,"MSG",&v)!=1||json_string(v,msg,sizeof msg)<0)return -1;
            if(!strcmp(type,"NOTI")){
                printf("STOCK_MAIN_NOTIFICATION=%s\n",msg);
                if(!strcmp(msg,"FinishApp")){char reason[128];if(json_field(root,"PARAM",&v)==1&&json_string(v,reason,sizeof reason)>0)printf("STOCK_FINISH_REASON=%s\n",reason);return -1;}
                s->app_used-=count+8;memmove(s->app_buffer,s->app_buffer+count+8,s->app_used);continue;
            }
            if(strcmp(type,"RESP")||id!=s->app_id||json_field(root,"RESULT",&v)!=1||!json_true(v))return -1;
            if(s->control_phase==1&&!strcmp(msg,"TerminalInfo")){
                puts("STOCK_ENCRYPTED_TERMINAL_INFO_VERIFIED");
                if(s->startup>=8){if(send_change_kms(s))return -1;}
                else if(s->startup>=6){if(send_change_pss(s))return -1;}
                else return disconnect_main(s);
            }else if(s->control_phase==4&&!strcmp(msg,"ChangeKMSState")){
                puts("STOCK_KMS_SERVICE_STARTED");if(open_extra(s,8,30830,2,80))return -1;
            }else if(s->control_phase==2&&!strcmp(msg,"ChangePSSState")){
                puts("STOCK_SCREEN_SERVICE_STARTED");s->control_phase=3;
                if(s->startup>=7){if(open_extra(s,3,38001,1,50))return -1;}
                else if(open_idc_channel(s))return -1;
            }else return -1;
        }else if(s->startup>=4){
            char next[2048];int bytes=dex_auth_protocol_receive(&s->auth,json,length,next,sizeof next);
            if(bytes<0){fputs("STOCK_DEX_AUTHENTICATION_REJECTED\n",stderr);return -1;}
            printf("STOCK_AUTH_SEQUENCE_PASSED phase=%u\n",s->auth.phase);
            if(!bytes){puts("STOCK_DEX_MUTUAL_AUTHENTICATION_VERIFIED");
                if(s->startup>=5){if(send_terminal_info(s))return -1;}
                else return disconnect_main(s);
            }
            else if(send_application(s,next,(size_t)bytes))return -1;
        }else if(memmem(json,length,"CheckConnect",12)){
            puts("DEX_STOCK_APPLICATION_CHECKCONNECT_REPLY");return disconnect_main(s);
        }else return -1;
        s->app_used-=count+8;memmove(s->app_buffer,s->app_buffer+count+8,s->app_used);
    }return 0;
}
static int receive_frame_inner(const uint8_t *p, size_t n, void *context) {
    struct session *s = context; struct conn_header h;
    if (conn_header(p, n, &h) != 1) return -1;
    if(!(s->media_packets&&((h.type==5&&h.category==2)||h.type==10||(h.type==5&&h.category==1&&n>=56&&conn_u32(p+24)>=6))))printf("RX type=%u category=%u id=%u bytes=%u\n", h.type, h.category, h.request_id, h.length);
    if (h.category == 3) {
        printf("ASYNC_USB_INDICATION type=%u\n",h.type);
        if(h.type==12 && n==336 && memmem(p+16,256,"dex live device app start",25)) {
            puts("STOCK_DEX_APPLICATION_READY_INDICATION");
            if(s->phase==5 || s->phase==9)return open_main_channel(s);
        }
        return 0;
    }
    if(h.type==10 && h.category==1 && n==20) {
        uint8_t reply[24]={0};conn_request(reply,10,h.request_id);conn_put32(reply+8,24);conn_put32(reply+12,2);
        return send_bytes(s,reply,sizeof reply);
    }
    if (h.type == 2 && h.category == 1 && n == 20) {
        uint8_t reply[96]; conn_version_response(reply, h.request_id);
        printf("TX version response protocol=2.0 id=%u\n", h.request_id);
        return send_bytes(s, reply, sizeof reply);
    }
    if(h.type==3&&h.category==1&&n==44&&conn_u32(p+20)==3&&s->startup>=7){
        struct callback_socket *c=NULL;for(unsigned i=0;i<8;i++)if(!s->callback[i].local){c=&s->callback[i];break;}
        if(!c)return -1;c->local=100000+(++s->callback_id);c->remote=conn_u32(p+40);c->used=0;if(!c->remote)return -1;
        uint8_t reply[52];conn_connect_response(reply,h.request_id,3,c->local);return send_bytes(s,reply,sizeof reply);
    }
    if (h.type == 5 && h.category == 1 && s->phase >= 8) {
        uint8_t reply[32];
        if(n<56 || conn_u32(p+48)!=56 || conn_u32(p+52)!=n-56)return -1;
        uint32_t cfg=conn_u32(p+24);
        uint32_t remote=conn_u32(p+32),local=conn_u32(p+36);
        if((cfg==1&&(remote!=s->peer_socket||local!=1))||(cfg==2&&(remote!=s->aux_socket||local!=aux_local))||(cfg==4&&(remote!=s->control_socket||local!=control_local))||(cfg==5&&(remote!=s->rtsp_socket||local!=5))||(cfg==8&&(remote!=kms_socket||local!=8))||(cfg==9&&(remote!=alive_socket||local!=alive_local))||(cfg==10&&(remote!=uibc_socket||local!=uibc_local))||cfg<1||cfg>(s->startup>=8?10:5))return -1;
        conn_data_response(reply,h.request_id,(uint32_t)n);
        if (send_bytes(s,reply,sizeof reply)) return -1;
        if(cfg==10)return 0;
        if(cfg==9)return s->phase>=60?0:alive_response(s,p+56,n-56);
        if(cfg==8)return kms_data(s,p+56,n-56);
        if(cfg==6||cfg==7){if(conn_u32(p+20)!=17)return -1;return cfg==6?rtp_data(s,p+56,n-56):0;}
        if(cfg==3)return s->phase>=60?0:callback_data(s,local,remote,p+56,n-56);
        if(cfg==4)return 0;
        if(cfg==5)return s->phase>=60?0:rtsp_data(s,p+56,n-56);
        if(cfg==2)return s->phase==32?idc_data(s,p+56,n-56):0;
        printf("DEX_APPLICATION_REPLY bytes=%zu\n",n-56);
        return s->phase==20||s->phase==21?0:application_data(s,p+56,n-56);
    }
    if(h.type==4 && h.category==1 && n==44 && conn_u32(p+20)>=1&&conn_u32(p+20)<=10){
        if(conn_u32(p+20)==10&&uibc_state==3&&(conn_u32(p+40)==uibc_socket||conn_u32(p+40)==uibc_local)){
            uibc_state=4;uibc_retries=0;uibc_retry_at=milliseconds()+100;puts("STOCK_UIBC_DISCONNECTED_RECONNECT_PENDING");
        }
        if(conn_u32(p+20)==4&&enable_sent){control_retired=1;puts("STOCK_IDC_SCREEN_COMMAND_SOCKET_RETIRED");}
        if(conn_u32(p+20)==3)for(unsigned i=0;i<8;i++)if(s->callback[i].local==conn_u32(p+40)||s->callback[i].remote==conn_u32(p+40))memset(&s->callback[i],0,sizeof s->callback[i]);
        uint8_t reply[24]={0};conn_request(reply,4,h.request_id);conn_put32(reply+8,24);conn_put32(reply+12,2);return send_bytes(s,reply,sizeof reply);
    }
    if(h.category==2&&h.request_id==alive_request&&alive_state){
        if(n<24||conn_u32(p+20))return -1;
        if(h.type==20&&alive_state==1){if(n!=36||conn_u32(p+24)!=9)return -1;alive_state=2;alive_at=milliseconds();return 0;}
        if(h.type==3&&alive_state==3){
            if(n!=52||conn_u32(p+28)!=9||conn_u32(p+24))return -1;alive_socket=conn_u32(p+48);if(!alive_socket)return -1;
            uint8_t payload[256];int bytes=dex_idc_encode(s->auth.crypto,++alive_sequence,"ALIVE","ALIVE_CHECK","REQUEST","null",payload,sizeof payload);
            alive_state=4;return bytes>0?send_channel_data(s,9,alive_local,alive_socket,s->control_port,payload,(size_t)bytes):-1;
        }
    }
    if(h.category==2&&h.request_id==uibc_request&&uibc_state){
        if(s->phase>=60)return 0;
        if(n<24)return -1;uint32_t status=conn_u32(p+20);
        if(h.type==4&&uibc_state==6){if(status>1)return -1;return uibc_close(s,0);}
        if(h.type==21&&uibc_state==5){
            if(status>1)return -1;uibc_socket=0;
            uibc_state=uibc_retries>=5?7:0;uibc_retry_at=milliseconds()+300;
            if(uibc_state==7)puts("STOCK_UIBC_RETRY_LIMIT_MOUSE_UNAVAILABLE");
            return 0;
        }
        if(status){
            if(h.type==3&&uibc_state==2){
                uibc_retries++;uibc_state=4;uibc_retry_at=milliseconds()+500;
                printf("STOCK_UIBC_CONNECT_RETRY attempt=%u status=%u\n",uibc_retries,status);return 0;
            }
            return -1;
        }
        if(h.type==20&&uibc_state==1){
            if(n!=36||conn_u32(p+24)!=10)return -1;
            uint8_t request[44];uibc_state=2;uibc_local=++socket_serial;uibc_request=++s->next_id;
            conn_connect_request(request,uibc_request,10,uibc_local);return send_bytes(s,request,sizeof request);
        }
        if(h.type==3&&uibc_state==2){
            if(n!=52||conn_u32(p+28)!=10||conn_u32(p+24))return -1;
            uibc_socket=conn_u32(p+48);if(!uibc_socket)return -1;memcpy(uibc_ip,p+32,16);
            uibc_state=3;uibc_retries=0;printf("STOCK_UIBC_CONNECTED port=%u\n",uibc_port);
            /* A lost channel may have swallowed the physical release. Release
             * only buttons previously sent by this session before new input. */
            for(unsigned bit=1;bit<=2;bit<<=1)if(uibc_buttons&bit){
                uint8_t release[18];int bytes=dex_uibc_mouse(release,bit==1?1:3,uibc_x,uibc_y);
                if(bytes<0||send_channel_data(s,10,uibc_local,uibc_socket,uibc_port,release,(size_t)bytes))return -1;
            }
            uibc_buttons=0;return 0;
        }
    }
    if (h.category != 2 || h.type != s->pending_type || h.request_id != s->pending_id) return 0;
    if (n < 24) { fprintf(stderr, "Response missing status field\n"); return -1; }
    uint32_t status = conn_u32(p + 20);
    printf("RESPONSE_STATUS=%u\n", status);
    if (h.type == 3 && n >= 52) printf("TCP_CONNECT_NETWORK_ERROR=%u CONFIGURATION_ID=%u\n",conn_u32(p+24),conn_u32(p+28));
    if (status && !(status==1&&((h.type==4&&(s->phase==36||s->phase==40||s->phase==60))||(h.type==21&&(s->phase==37||(s->phase>=61&&s->phase<=68)))))) {
        if(h.type==3&&s->phase==81&&n==52&&status==4&&conn_u32(p+24)==111&&s->retries++<10){s->phase=83;s->retry_at=milliseconds()+500;puts("WAITING_FOR_STOCK_KMS_LISTENER");return 0;}
        if(h.type==3&&s->phase==55&&n==52&&status==4&&conn_u32(p+24)==111&&s->rtsp_retries++<550){s->phase=57;s->retry_at=milliseconds()+1000;puts("WAITING_FOR_STOCK_RTSP_LISTENER_OR_PHONE_PERMISSION");return 0;}
        if(h.type==3 && s->phase==7 && n==52 && conn_u32(p+24)==111 && s->retries++<4) {
            s->phase=9;s->retry_at=milliseconds()+1000;puts("WAITING_FOR_STOCK_PHONE_LISTENER");return 0;
        }
        return -1;
    }
    if (h.type == 2) {
        if (n != 96) { fprintf(stderr, "Unexpected version response length\n"); return -1; }
        printf("PHONE_PROTOCOL=%u.%u SW=%.64s\n", conn_u32(p + 24), conn_u32(p + 28), (const char *)p + 32);
        s->got_response = 1;
        if (conn_u32(p + 24) != 2) { fprintf(stderr, "Unsupported protocol major\n"); return -1; }
        if (s->startup) { s->phase = 1; return send_request(s, 9); }
        return 1;
    }
    if (h.type == 9 && s->phase == 1) {
        if (n != 216 || !memchr(p+24,0,64)) return -1;
        memcpy(s->suid,p+24,64);s->suid[64]=0;
        printf("DEVICE_INFO_RESPONSE_RECEIVED\n"); s->phase = 2;
        return send_request(s, 11);
    }
    if (h.type == 11 && s->phase == 2) {
        puts("HOST_ATTACHED_ACKNOWLEDGED");
        if (s->startup >= 2) {
            uint8_t request[74]; struct conn_config config;
            conn_reference_config(&config);
            s->pending_type = 22; s->pending_id=++s->next_id; s->phase = 3;
            conn_config_request(request,s->pending_id,&config);
            puts("TX configuration from captured Windows/note9 reference");
            return send_bytes(s,request,sizeof request);
        }
        puts("NEXT_GATE=configuration-negotiation-and-DeX-application-authentication");
        s->phase = 3; return 1;
    }
    if (h.type == 22 && s->phase == 3) {
        if (conn_config_response(p,n,&s->negotiated)) {
            fputs("Invalid or unsupported configuration response\n",stderr); return -1;
        }
        printf("PHONE_CONFIGURATION os=%u keepalive_ms=%u usb_buffer=%u socket_buffer=%u\n",
            s->negotiated.os,s->negotiated.field[0],s->negotiated.field[1],s->negotiated.field[2]);
        s->phase = 4; return send_request(s,23);
    }
    if (h.type == 23 && s->phase == 4) {
        puts("USB_CONFIGURATION_ACTIVATED");
        if (s->startup >= 3) {
            s->phase=5;s->retry_at=milliseconds()+1000;
            return application_ready(s);
        }
        puts("NEXT_GATE=Samsung-DeX-application-channels-and-authentication");
        s->phase = 5; return 1;
    }
    if(h.type==20 && s->phase==6) {
        uint8_t request[44];
        if(n!=36 || conn_u32(p+24)!=1)return -1;
        puts("DEX_MAIN_CHANNEL_OPENED");s->pending_type=3;s->pending_id=++s->next_id;s->phase=7;
        conn_connect_request(request,s->pending_id,1,1);return send_bytes(s,request,sizeof request);
    }
    if(h.type==3 && s->phase==7) {
        static const char json[]="{\"TYPE\":\"REQ\",\"MSG\":\"CheckConnect\",\"PARAM\":[]}";
        if(n!=52 || conn_u32(p+28)!=1 || conn_u32(p+24)!=0)return -1;
        s->peer_socket=conn_u32(p+48);
        memcpy(s->peer_ip,p+32,16);
        if(!s->peer_socket)return -1;
        puts("STOCK_DEX_TCP_CONNECTED");
        if(s->startup>=4){char first[1024];
            if(dex_auth_protocol_init(&s->auth,"3650df37-a849-4741-b53f-00d2e30ca8ac"))return -1;
            int n=dex_auth_protocol_begin(&s->auth,first,sizeof first);return n>0?send_application(s,first,(size_t)n):-1;
        }
        return send_application(s,json,sizeof json-1);
    }
    if(h.type==4 && s->phase==20){
        uint8_t request[88];if(conn_close_request(request,s->pending_id=++s->next_id,1,s->suid))return -1;
        s->pending_type=21;s->phase=21;return send_bytes(s,request,sizeof request);
    }
    if(h.type==21 && s->phase==21){puts("PROBE_CHANNEL_CLOSED_CLEANLY");return 1;}
    if(h.type==20&&s->phase==30){
        uint8_t request[44];if(n!=36||conn_u32(p+24)!=2)return -1;s->pending_type=3;s->pending_id=++s->next_id;s->phase=31;
        conn_connect_request(request,s->pending_id,2,aux_local);return send_bytes(s,request,sizeof request);
    }
    if(h.type==3&&s->phase==31){
        if(n!=52||conn_u32(p+28)!=2||conn_u32(p+24))return -1;
        s->aux_socket=conn_u32(p+48);memcpy(s->aux_ip,p+32,16);if(!s->aux_socket)return -1;
        s->phase=35;s->retry_at=milliseconds()+500;return 0;
    }
    if(h.type==4&&s->phase==40){
        uint8_t request[88];if(conn_close_request(request,s->pending_id=++s->next_id,2,s->suid))return -1;s->pending_type=21;s->phase=41;return send_bytes(s,request,sizeof request);
    }
    if(h.type==4&&s->phase==36)return close_extra(s,2,37);
    if(h.type==21&&s->phase==37){s->aux_used=0;aux_local=++socket_serial;s->phase=34;s->retry_at=milliseconds()+500;return 0;}
    if(h.type==21&&s->phase==41)return s->startup>=7?open_extra(s,4,s->control_port,2,51):disconnect_main(s);
    if(h.type==20&&s->phase==50){if(n!=36||conn_u32(p+24)!=3)return -1;s->phase=34;s->retry_at=milliseconds()+1000;return 0;}
    if(h.type==20&&s->phase==51){
        if(n!=36||conn_u32(p+24)!=4)return -1;uint8_t request[44];s->pending_type=3;s->pending_id=++s->next_id;s->phase=52;
        conn_connect_request(request,s->pending_id,4,4);return send_bytes(s,request,sizeof request);
    }
    if(h.type==3&&s->phase==52){
        if(n!=52||conn_u32(p+28)!=4||conn_u32(p+24))return -1;s->control_socket=conn_u32(p+48);if(!s->control_socket)return -1;
        /* The phone replies before its onConnectionRequest callback runs.
         * Its native state thread must complete the 300 ms fallback before ENABLE. */
        s->phase=53;s->retry_at=milliseconds()+500;return 0;
    }
    if(h.type==3&&s->phase==59){
        if(n!=52||conn_u32(p+28)!=4||conn_u32(p+24))return -1;s->control_socket=conn_u32(p+48);
        return s->control_socket?enable_screen(s):-1;
    }
    if(h.type==20&&s->phase==54){
        if(n!=36||conn_u32(p+24)!=5)return -1;uint8_t request[44];s->pending_type=3;s->pending_id=++s->next_id;s->phase=55;
        conn_connect_request(request,s->pending_id,5,5);return send_bytes(s,request,sizeof request);
    }
    if(h.type==3&&s->phase==55){
        if(n!=52||conn_u32(p+28)!=5||conn_u32(p+24))return -1;s->rtsp_socket=conn_u32(p+48);memcpy(s->rtsp_ip,p+32,16);if(!s->rtsp_socket)return -1;
        s->phase=56;puts("STOCK_RTSP_TCP_CONNECTED");return 0;
    }
    if(h.type==4&&s->phase==60)return close_extra(s,5,61);
    if(h.type==21&&s->phase==61)return close_extra(s,4,62);
    if(h.type==21&&s->phase==62)return close_extra(s,3,63);
    if(h.type==21&&s->phase==63)return s->startup>=8?close_extra(s,6,64):disconnect_main(s);
    if(h.type==21&&s->phase==64)return close_extra(s,7,65);
    if(h.type==21&&s->phase==65)return close_extra(s,8,66);
    if(h.type==21&&s->phase==66)return close_extra(s,9,67);
    if(h.type==21&&s->phase==67)return uibc_state?close_extra(s,10,68):disconnect_main(s);
    if(h.type==21&&s->phase==68)return disconnect_main(s);
    if(h.type==20&&s->phase==70){if(n!=36||conn_u32(p+24)!=6)return -1;return open_extra(s,7,19001,3,71);}
    if(h.type==20&&s->phase==71){if(n!=36||conn_u32(p+24)!=7)return -1;return open_extra(s,5,7236,2,54);}
    if(h.type==20&&s->phase==80){
        if(n!=36||conn_u32(p+24)!=8)return -1;uint8_t request[44];s->pending_type=3;s->pending_id=++s->next_id;s->phase=81;
        conn_connect_request(request,s->pending_id,8,8);return send_bytes(s,request,sizeof request);
    }
    if(h.type==3&&s->phase==81){
        if(n!=52||conn_u32(p+28)!=8||conn_u32(p+24))return -1;kms_socket=conn_u32(p+48);if(!kms_socket)return -1;
        static const uint8_t hello[]={3,4,0,5,0};s->phase=82;return kms_send(hello,sizeof hello,s);
    }
    return 0;
}
static int receive_frame(const uint8_t *p,size_t n,void *context){
    int rc=receive_frame_inner(p,n,context);
    if(rc<0){struct session *s=context;
        fprintf(stderr,"CONN_EXCHANGE_FAILED phase=%d type=%u category=%u bytes=%zu cfg=%u\n",s->phase,n>=8?conn_u32(p+4):0,n>=16?conn_u32(p+12):0,n,n>=28?conn_u32(p+24):0);
        if(n>=60&&conn_u32(p+4)==5&&conn_u32(p+24)==8)fprintf(stderr,"KMS_FAILED_HEADER version=%u type=%u declared=%u\n",p[56],p[57],(unsigned)p[58]*256+p[59]);
    }return rc;
}
struct dex_usb_writer output_writer;
static int probe(struct phone *phone, int startup, const char *capture_path,const char *media_path) {
    struct session s = {.fd = -1, .usb = phone->usb, .startup = startup, .next_id=(uint32_t)milliseconds()}; struct conn_stream stream;
    struct dex_usb_reader reader;int async_read=live_mode;
    memset(&reader,0,sizeof reader);
    const char *read_mode=getenv("DEX_LEGACY_USB_READ");if(read_mode&&!strcmp(read_mode,"sync"))async_read=0;
    const char *codec_trial=getenv("DEX_LEGACY_HEVC_TRIAL");
    if(codec_trial&&(!strcmp(codec_trial,"1")||!strcmp(codec_trial,"2")))s.rtsp.hevc_trial=atoi(codec_trial);
    unsigned interface_number = phone->usb.interface_number; int claimed = 0, result = 1;
    struct sigaction sa; memset(&sa, 0, sizeof sa); sa.sa_handler = interrupt_handler;
    sigaction(SIGINT, &sa, NULL); sigaction(SIGTERM, &sa, NULL);
    if(s.rtsp.hevc_trial){sigaction(SIGALRM,&sa,NULL);alarm(150);}
    if (conn_stream_init(&stream)) { fprintf(stderr, "Out of memory\n"); return 1; }
    stream.allow_usb_padding=1;
    if (capture_path) { s.capture = fopen(capture_path, "wx"); if (!s.capture) { perror("Capture output (must be new)"); goto cleanup; } }
    if(startup>=8&&!live_mode){if(!media_path){fputs("Media probe requires a new --media-out file\n",stderr);goto cleanup;}s.media=fopen(media_path,"wx");if(!s.media){perror("Media output (must be new)");goto cleanup;}}
    if(live_mode){
        if(!access("/tmp/dex-legacy-native/monitor-demux",F_OK))monitor_fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);
        udp_fd=socket(AF_INET,SOCK_DGRAM|SOCK_CLOEXEC,0);input_fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
        struct sockaddr_un a={.sun_family=AF_UNIX};snprintf(a.sun_path,sizeof a.sun_path,"%s",input_path);
        if(udp_fd<0||input_fd<0||bind(input_fd,(struct sockaddr*)&a,sizeof a)){perror("Legacy local channels");goto cleanup;}
        input_owned=1;if(chmod(input_path,0600)){perror("Legacy input permissions");goto cleanup;}
    }
    s.fd = open(phone->path, O_RDWR | O_CLOEXEC);
    if (s.fd < 0) { perror("USB device open"); goto cleanup; }
    /* Never use DISCONNECT, RESET, SETCONFIGURATION or automatic driver detach. */
    if (ioctl(s.fd, USBDEVFS_CLAIMINTERFACE, &interface_number)) { perror("CONN interface claim"); goto cleanup; }
    claimed = 1;
    if(startup>=8&&dex_usb_writer_start(&output_writer,s.fd,s.usb.ep_out,s.usb.max_packet)){fputs("USB output worker failed\n",stderr);goto cleanup;}
    if (send_request(&s, 2)) goto cleanup;
    if(async_read){
        dex_usb_reader_init(&reader,s.fd,s.usb.ep_in);
        if(dex_usb_reader_submit(&reader)){perror("USB asynchronous input submit");goto cleanup;}
        puts("USB_INPUT_EVENT_LOOP asynchronous=1 input_wakes_immediately=1");
    }
    long long deadline = milliseconds() + (startup>=8?600000:startup>=7?180000:startup?20000:5000),keepalive_at=milliseconds()+750,close_deadline=0;
    while (!stopped && ((live_mode&&s.media_start&&!s.rtsp.stopping)||milliseconds() < (close_deadline?close_deadline:deadline))) {
        if(output_writer.started){int err=dex_usb_writer_error(&output_writer);if(err){fprintf(stderr,"USB output worker: %s\n",strerror(err));goto cleanup;}}
        long long now=milliseconds();
        if(s.rtsp.stopping&&!close_deadline)close_deadline=now+10000;
        /* A second forwarding configuration for the same phone port must not
         * race the one-shot screen command still being read by Android. */
        if(s.startup>=8&&control_retired&&!alive_state&&s.phase<60&&alive_open(&s))goto cleanup;
        if(live_mode&&s.phase<60&&s.rtsp.playing&&!s.rtsp.stopping){
            if(!s.rtsp.codec_query_sent&&!access("/tmp/dex-legacy-native/hevc-probe.request",F_OK)){
                unlink("/tmp/dex-legacy-native/hevc-probe.request");
                if(dex_rtsp_codec_query(&s.rtsp,rtsp_send,&s))goto cleanup;
            }
            if(uibc_state==3&&(uibc_port!=s.rtsp.uibc_port||!s.rtsp.uibc_enabled)){
                printf("STOCK_UIBC_RECONFIGURE old_port=%u new_port=%u enabled=%d\n",uibc_port,s.rtsp.uibc_port,s.rtsp.uibc_enabled);
                if(uibc_close(&s,1))goto cleanup;
            }
            if(uibc_state==4&&now>=uibc_retry_at&&uibc_close(&s,0))goto cleanup;
            if(s.rtsp.uibc_port&&s.rtsp.uibc_enabled&&(!uibc_state||(uibc_state==7&&uibc_port!=s.rtsp.uibc_port))&&now>=uibc_retry_at){
                if(uibc_port!=s.rtsp.uibc_port)uibc_retries=0;
                if(uibc_open(&s))goto cleanup;
            }
        }
        if(live_mode&&s.phase<60){
            uint8_t packet[32],check[14];ssize_t count;
            for(int i=0;i<32&&(count=recv(input_fd,packet,sizeof packet,MSG_DONTWAIT))>0;i++){
                if(!kms.desktop_ready)continue;
                if(count>=12&&!memcmp(packet,"DXI1",4)){
                    uint64_t sent;memcpy(&sent,packet+4,8);struct timespec stamp;clock_gettime(CLOCK_MONOTONIC,&stamp);
                    uint64_t received=(uint64_t)stamp.tv_sec*1000000+stamp.tv_nsec/1000;
                    if(received>=sent&&received-sent<10000000){uint64_t wait=received-sent;if(wait>input_wait_max)input_wait_max=wait;
                        unsigned kind=count==23?1:0;input_kinds[kind]++;input_wait_total+=wait;
                        if(wait>input_kind_max[kind])input_kind_max[kind]=wait;
                        if(++input_samples%128==0){printf("LOCAL_INPUT_QUEUE samples=%u max_wait_ms=%.3f mean_wait_ms=%.3f mouse_samples=%u keyboard_samples=%u mouse_max_ms=%.3f keyboard_max_ms=%.3f\n",input_samples,input_wait_max/1000.0,input_wait_total/128000.0,input_kinds[0],input_kinds[1],input_kind_max[0]/1000.0,input_kind_max[1]/1000.0);input_wait_max=0;input_wait_total=0;memset(input_kinds,0,sizeof input_kinds);memset(input_kind_max,0,sizeof input_kind_max);}}
                    count-=12;memmove(packet,packet+12,(size_t)count);
                }
                int valid=0;
                if(count==14&&packet[0]==3&&packet[1]==20&&packet[2]==0&&packet[3]==14&&packet[4]==0){
                    valid=dex_kms_mouse(check,packet[5],be32(packet+6),be32(packet+10))==14&&!memcmp(check,packet,14);
                }else if(count==11&&packet[0]==3&&packet[1]==21&&packet[2]==0&&packet[3]==11&&packet[4]==0&&packet[5]<=1&&packet[6]==0&&packet[9]==0&&packet[10]==0){
                    valid=dex_kms_key(check,(unsigned)packet[7]|(unsigned)packet[8]<<8,!packet[5])==11&&!memcmp(check,packet,11);
                }
                if(!valid||input_send(&s,packet,(size_t)count)){fputs("Invalid or blocked local input\n",stderr);goto cleanup;}
            }
        }
        if(alive_state==2&&s.phase<60&&now>=alive_at&&alive_connect(&s))goto cleanup;
        if(s.phase==83&&now>=s.retry_at){
            uint8_t request[44];s.pending_type=3;s.pending_id=++s.next_id;s.phase=81;
            conn_connect_request(request,s.pending_id,8,8);if(send_bytes(&s,request,sizeof request))goto cleanup;
        }
        if(s.phase==53&&now>=s.retry_at&&enable_screen(&s))goto cleanup;
        /* PSS activation and the forwarded TCP accept are asynchronous on
         * the phone. Allow its Java listener to become ready before IDC. */
        if(s.phase==34&&now>=s.retry_at&&open_idc_channel(&s))goto cleanup;
        if(s.phase==35&&now>=s.retry_at&&send_idc_connect(&s))goto cleanup;
        if(s.phase==32&&now>=idc_reply_deadline){
            if(idc_retries++>=2){fputs("IDC listener did not answer after three fresh connections\n",stderr);goto cleanup;}
            uint8_t request[44];s.pending_type=4;s.pending_id=++s.next_id;s.phase=36;
            conn_connect_request(request,s.pending_id,2,s.aux_socket);conn_put32(request+4,4);memcpy(request+24,s.aux_ip,16);
            printf("RETRY_STOCK_IDC_FRESH_SOCKET attempt=%u\n",idc_retries+1);
            if(send_bytes(&s,request,sizeof request))goto cleanup;
        }

        if(s.startup>=8&&s.media_start&&s.rtsp.playing&&!s.rtsp.stopping&&((live_mode?(stream_seconds&&now-s.media_start>=(long long)stream_seconds*1000):now-s.media_start>=12000)||(!live_mode&&s.media_bytes>=4*1024*1024)||
           (live_mode&&!access("/tmp/dex-legacy-native/session.stop",F_OK)))){
            printf("STOCK_MEDIA_SAMPLE packets=%u ts_bytes=%zu\n",s.media_packets,s.media_bytes);
            /* Notify the live frontend before the bounded trial stops sending
             * packets, so a normal end does not become a decoder read timeout. */
            if(live_mode){int stopfd=open("/tmp/dex-legacy-native/session.stop",O_WRONLY|O_CREAT|O_CLOEXEC,0600);if(stopfd>=0)close(stopfd);}
            if(dex_rtsp_teardown(&s.rtsp,rtsp_send,&s))goto cleanup;
        }
        if(s.phase>=4 && now>=keepalive_at) {
            uint8_t request[20];conn_request(request,10,++s.next_id);
            if(send_bytes(&s,request,sizeof request))goto cleanup;
            keepalive_at=now+750;
        }
        if(s.startup>=7&&s.control_phase>=3&&s.phase<60&&now>=s.check_at&&send_check_connect(&s))goto cleanup;
        if(s.phase==57&&now>=s.retry_at){
            uint8_t request[44];s.pending_type=3;s.pending_id=++s.next_id;s.phase=55;
            conn_connect_request(request,s.pending_id,5,5);if(send_bytes(&s,request,sizeof request))goto cleanup;
        }
        if(s.startup>=3 && (s.phase==5||s.phase==9) && now>=s.attach_at && application_ready(&s))goto cleanup;
        if((s.phase==5 || s.phase==9) && s.startup>=3 && now>=s.retry_at) {
            if(s.phase==5) {if(open_main_channel(&s))goto cleanup;}
            else {uint8_t request[44];s.pending_type=3;s.pending_id=++s.next_id;s.phase=7;
                conn_connect_request(request,s.pending_id,1,1);if(send_bytes(&s,request,sizeof request))goto cleanup;}
        }
        uint8_t sync_buffer[16384],*buffer=async_read?reader.data:sync_buffer;int n;
        if(async_read){
            if(!reader.pending&&dex_usb_reader_submit(&reader)){perror("USB asynchronous input resubmit");goto cleanup;}
            int ready=dex_usb_reader_wait(&reader,s.phase<60?input_fd:-1,20);
            if(ready<0){perror("USB asynchronous input completion");goto cleanup;}
            if(ready!=1)continue;
            n=reader.urb.actual_length;
        }else{
            struct usbdevfs_bulktransfer x = {s.usb.ep_in, sizeof sync_buffer, 500, buffer};
            n=ioctl(s.fd,USBDEVFS_BULK,&x);
        }
        if (n < 0) { if (errno == ETIMEDOUT || errno == EINTR) continue; perror("USB bulk read"); goto cleanup; }
        if (!n) continue;
        record(&s, '<', buffer, (size_t)n);
        unsigned padding_before=stream.usb_padding_bytes;
        int parsed = conn_stream_feed(&stream, buffer, (size_t)n, receive_frame, &s);
        if(stream.usb_padding_bytes!=padding_before)printf("STOCK_USB_ZLP_PADDING bytes=%u\n",stream.usb_padding_bytes);
        if (parsed < 0) {
            fprintf(stderr,"Malformed CONN frame or failed exchange; phase=%d buffered=%zu usb_read=%d header=",s.phase,stream.used,n);
            for(size_t i=0;i<stream.used&&i<20;i++)fprintf(stderr,"%02x",stream.data[i]);fputc('\n',stderr);
            /* One bounded private failure sample, not a continuous capture. */
            if(live_mode&&s.media_packets){FILE *sample=fopen("/tmp/dex-legacy-native/framing-failure.bin","wb");if(sample){fwrite(stream.data,1,stream.used<65536?stream.used:65536,sample);fclose(sample);}}
            goto cleanup;
        }
        if (parsed > 0) {
            result = 0;
            puts(startup>=8 ? "CONN_STOCK_MEDIA_CAPTURE_GATE_PASS" : startup ==7 ? "CONN_STOCK_RTSP_RECEIVER_GATE_PASS" : startup ==6 ? "CONN_STOCK_IDC_GATE_PASS" : startup ==5 ? "CONN_STOCK_ENCRYPTED_SESSION_GATE_PASS" : startup ==4 ? "CONN_STOCK_AUTHENTICATION_GATE_PASS" : startup == 3 ? "CONN_STOCK_APPLICATION_GATE_PASS" : startup == 2 ? "CONN_CONFIGURATION_GATE_PASS" : startup ? "CONN_STARTUP_GATE_PASS" : "CONN_VERSION_GATE_PASS");
            puts("DEX_DESKTOP_PROVEN=0");
            goto cleanup;
        }
    }
    fprintf(stderr, "No completed response before %s; partial_bytes=%zu\n", stopped ? "interruption" : "deadline", stream.used);
cleanup:;
    if(s.rtsp.hevc_trial)alarm(0);
    if(live_mode)printf("STOCK_UIBC_RESULT state=%d mouse_events=%u\n",uibc_state,uibc_events);
    /* An unanswered phone confirmation or user stop must also retire the
     * authenticated main socket; closing usbfs alone leaves a stale app. */
    int close_sent=0;
    if(result&&s.fd>=0&&claimed&&s.peer_socket&&s.auth.phase==4&&
       (!output_writer.started||!dex_usb_writer_error(&output_writer)))
        close_sent=disconnect_main(&s)==0;
    if(output_writer.started){int err=dex_usb_writer_finish(&output_writer,result==0||close_sent);printf("USB_OUTPUT_QUEUE_PEAK=%zu ERROR=%d PADDED_WRITES=%u\n",output_writer.peak,err,output_writer.padded_writes);if(err)result=1;}
    if(async_read){dex_usb_reader_cancel(&reader);printf("USB_INPUT_COMPLETIONS=%u\n",reader.completions);}
    if(live_mode&&result){int errfd=open("/tmp/dex-legacy-native/session.error",O_WRONLY|O_CREAT|O_CLOEXEC,0600);if(errfd>=0)close(errfd);}
    if (claimed && ioctl(s.fd, USBDEVFS_RELEASEINTERFACE, &interface_number)) perror("Interface release");
    if (s.fd >= 0) close(s.fd);
    if (s.capture) fclose(s.capture);
    if(s.media)fclose(s.media);
    if(udp_fd>=0)close(udp_fd);
    if(monitor_fd>=0)close(monitor_fd);
    if(input_fd>=0)close(input_fd);
    if(input_owned)unlink(input_path);
    dex_auth_protocol_destroy(&s.auth);
    conn_stream_destroy(&stream); return result;
}
int main(int argc, char **argv) {
    int mode = 0; const char *capture = NULL,*media=NULL; struct phone phone;
    setvbuf(stdout, NULL, _IOLBF, 0);
    for (int i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--list")) mode = 0;
        else if (!strcmp(argv[i], "--probe-version")) mode = 1;
        else if (!strcmp(argv[i], "--probe-startup")) mode = 2;
        else if (!strcmp(argv[i], "--probe-configuration")) mode = 3;
        else if (!strcmp(argv[i], "--probe-channel")) mode = 4;
        else if (!strcmp(argv[i], "--probe-auth")) mode = 5;
        else if (!strcmp(argv[i], "--probe-session")) mode = 6;
        else if (!strcmp(argv[i], "--probe-idc")) mode = 7;
        else if (!strcmp(argv[i], "--probe-receiver")) mode = 8;
        else if (!strcmp(argv[i], "--probe-media")) mode = 9;
        else if (!strcmp(argv[i], "--stream")){mode=9;live_mode=1;}
        else if (!strcmp(argv[i], "--seconds")&&i+1<argc){char *end;unsigned long n=strtoul(argv[++i],&end,10);if(*end||n>600)return 2;stream_seconds=(unsigned)n;}
        else if (!strcmp(argv[i], "--media-out") && i+1<argc)media=argv[++i];
        else if (!strcmp(argv[i], "--capture") && i + 1 < argc) capture = argv[++i];
        else { fprintf(stderr, "Usage: %s [--list|--probe-version|--probe-startup|--probe-configuration|--probe-channel|--probe-auth] [--capture NEW_FILE]\n", argv[0]); return 2; }
    }
    puts("DeX (legacy) native CONN2 transport prototype v0.3");
    int found = discover(&phone);
    if (found < 0) return 1;
    if (!found) { puts("NO_SAMSUNG_CONN_DEVICE"); return 3; }
    if (!mode) { puts("DESCRIPTOR_GATE_PASS"); return 0; }
    return probe(&phone, mode>=3?mode-1:mode==2, capture,media);
}
