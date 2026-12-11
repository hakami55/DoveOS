#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE
/* One-shot DNS-SD without an Avahi/D-Bus daemon dependency.
 * RFC 6762 sections 5.1 and 6.7. Only advertised addresses and already-learned
 * neighbors are probed; no subnet sweep or fabricated default PC. */
#include <arpa/inet.h>
#include <fcntl.h>
#include <ifaddrs.h>
#include <net/if.h>
#include <poll.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
#define MAX_HOSTS 32
static char found[MAX_HOSTS][INET_ADDRSTRLEN];
static unsigned found_count;
static double seconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static unsigned u16(const uint8_t *p){return (unsigned)p[0]*256+p[1];}
static int dns_name(const uint8_t *packet,size_t size,size_t *offset,char out[256]){
 size_t pos=*offset,used=0,end=0;unsigned hops=0;
 for(;;){
  if(pos>=size||++hops>128)return 0;
  unsigned n=packet[pos++];
  if((n&0xc0)==0xc0){if(pos>=size)return 0;if(!end)end=pos+1;pos=((size_t)(n&63)<<8)|packet[pos];continue;}
  if(n&0xc0)return 0;
  if(!n){out[used]=0;*offset=end?end:pos;return 1;}
  if(n>63||pos+n>size||used+n+(used?1:0)>254)return 0;
  if(used)out[used++]='.';
  for(unsigned i=0;i<n;i++){unsigned char c=packet[pos++];if(c<32||c==127)return 0;out[used++]=(char)c;}
 }
}
static int service_name(const char *s){const char *tail="_nvstream._tcp.local";size_t n=strlen(s),m=strlen(tail);return n>=m&&!strcasecmp(s+n-m,tail)&&(n==m||s[n-m-1]=='.');}
/* A truncated or malformed resource rejects the complete packet. */
static int advertised_addresses(const uint8_t *p,size_t size,struct in_addr ips[MAX_HOSTS],unsigned *count){
 *count=0;if(size<12||!(p[2]&0x80)||(p[3]&15))return 0;
 unsigned q=u16(p+4),rr=u16(p+6)+u16(p+8)+u16(p+10);if(q>16||rr>128)return 0;
 size_t at=12;char name[256];int service=0;
 for(unsigned i=0;i<q;i++){if(!dns_name(p,size,&at,name)||size-at<4)return 0;at+=4;}
 for(unsigned i=0;i<rr;i++){
  if(!dns_name(p,size,&at,name)||size-at<10)return 0;
  unsigned type=u16(p+at),cls=u16(p+at+2)&0x7fff,n=u16(p+at+8);at+=10;if(n>size-at)return 0;
  if(cls==1&&service_name(name))service=1;
  if(cls==1&&type==1&&n==4&&*count<MAX_HOSTS)memcpy(&ips[(*count)++],p+at,4);
  at+=n;
 }
 return service;
}
static int sunshine_at(const char *address){
 int fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 0;
 struct sockaddr_in peer={.sin_family=AF_INET,.sin_port=htons(47989)};
 if(inet_pton(AF_INET,address,&peer.sin_addr)!=1||fcntl(fd,F_SETFL,O_NONBLOCK)<0){close(fd);return 0;}
 if(connect(fd,(struct sockaddr *)&peer,sizeof peer)<0){
  struct pollfd p={.fd=fd,.events=POLLOUT};int error=0;socklen_t n=sizeof error;
  if(poll(&p,1,250)<=0||getsockopt(fd,SOL_SOCKET,SO_ERROR,&error,&n)<0||error){close(fd);return 0;}
 }
 const char request[]="GET /serverinfo HTTP/1.0\r\nHost: localhost\r\n\r\n";
 if(send(fd,request,sizeof request-1,MSG_NOSIGNAL)!=(ssize_t)(sizeof request-1)){close(fd);return 0;}
 char response[8192];size_t used=0;double end=seconds()+.4;int ok=0;
 while(used<sizeof response-1&&seconds()<end){
  struct pollfd p={.fd=fd,.events=POLLIN};if(poll(&p,1,100)<=0)continue;
  ssize_t n=recv(fd,response+used,sizeof response-1-used,0);if(n<=0)break;used+=(size_t)n;response[used]=0;
  if(strstr(response,"<hostname>")&&strstr(response,"<root")){ok=1;break;}
 }
 close(fd);return ok;
}
static void candidate(struct in_addr ip){
 uint32_t value=ntohl(ip.s_addr);if(!value||(value>>24)==127||(value>>24)>=224)return;
 char address[INET_ADDRSTRLEN];if(!inet_ntop(AF_INET,&ip,address,sizeof address))return;
 for(unsigned i=0;i<found_count;i++)if(!strcmp(found[i],address))return;
 if(found_count==MAX_HOSTS||!sunshine_at(address))return;
 snprintf(found[found_count++],INET_ADDRSTRLEN,"%s",address);printf("FOUND_PC=%s\n",address);
}
static void send_queries(int fd){
 static const uint8_t query[]={0xd0,0x7e,0,0,0,1,0,0,0,0,0,0,9,'_','n','v','s','t','r','e','a','m',4,'_','t','c','p',5,'l','o','c','a','l',0,0,12,0,1};
 struct sockaddr_in group={.sin_family=AF_INET,.sin_port=htons(5353)};inet_pton(AF_INET,"224.0.0.251",&group.sin_addr);
 struct ifaddrs *ifs=NULL;if(getifaddrs(&ifs))return;unsigned sent=0;
 for(struct ifaddrs *p=ifs;p&&sent<8;p=p->ifa_next){
  if(!p->ifa_addr||p->ifa_addr->sa_family!=AF_INET||!(p->ifa_flags&IFF_UP)||(p->ifa_flags&IFF_LOOPBACK))continue;
  struct in_addr ip=((struct sockaddr_in *)p->ifa_addr)->sin_addr;
  if(!setsockopt(fd,IPPROTO_IP,IP_MULTICAST_IF,&ip,sizeof ip)&&sendto(fd,query,sizeof query,0,(struct sockaddr *)&group,sizeof group)==(ssize_t)sizeof query)sent++;
 }
 freeifaddrs(ifs);
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);int fd=socket(AF_INET,SOCK_DGRAM,0);
 if(fd>=0){
  struct sockaddr_in local={.sin_family=AF_INET};unsigned char ttl=255;setsockopt(fd,IPPROTO_IP,IP_MULTICAST_TTL,&ttl,sizeof ttl);
  if(!bind(fd,(struct sockaddr *)&local,sizeof local)){
   send_queries(fd);double start=seconds(),end=start+4;int retried=0;
   while(seconds()<end){
    if(!retried&&seconds()>start+1.5){send_queries(fd);retried=1;}
    struct pollfd p={.fd=fd,.events=POLLIN};if(poll(&p,1,100)<=0)continue;
    uint8_t packet[9000];struct sockaddr_in peer;socklen_t len=sizeof peer;
    ssize_t n=recvfrom(fd,packet,sizeof packet,0,(struct sockaddr *)&peer,&len);if(n<12||peer.sin_port!=htons(5353))continue;
    struct in_addr ips[MAX_HOSTS];unsigned count;if(!advertised_addresses(packet,(size_t)n,ips,&count))continue;
    candidate(peer.sin_addr);for(unsigned i=0;i<count&&seconds()<end;i++)candidate(ips[i]);
   }
  }
  close(fd);
 }
 if(!found_count){
  FILE *arp=fopen("/proc/net/arp","r");char line[256];unsigned tried=0;
  if(arp){
   if(fgets(line,sizeof line,arp))while(tried<12&&fgets(line,sizeof line,arp)){
    char address[64],mac[64],mask[64],device[64];unsigned type,flags;struct in_addr ip;
    if(sscanf(line,"%63s 0x%x 0x%x %63s %63s %63s",address,&type,&flags,mac,mask,device)==6&&(flags&2)&&inet_pton(AF_INET,address,&ip)==1){candidate(ip);tried++;}
   }
   fclose(arp);
  }
 }
 if(!found_count){puts("PC_NOT_FOUND");return 1;}return 0;
}
