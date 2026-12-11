#define _POSIX_C_SOURCE 200809L
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/wait.h>
#include <unistd.h>
#include <signal.h>
#include <poll.h>
#include <time.h>
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <ctype.h>

/* A bounded, attached control socket. wpa_cli 2.4 -a omits PBC/GO requests.
 * Only sanitized event name/address/role reach logs or the action script;
 * GROUP-STARTED may contain a credential, which must never be forwarded. */
static volatile sig_atomic_t stopping;
static int tracing;
static void stop(int sig) { (void)sig; stopping=1; }
static long long now_ms(void) {
 struct timespec t; clock_gettime(CLOCK_MONOTONIC,&t);
 return (long long)t.tv_sec*1000+t.tv_nsec/1000000;
}
static int mac_ok(const char *s) {
 if(strlen(s)!=17) return 0;
 for(int i=0;i<17;i++) if(i%3==2 ? s[i]!=':' : !isxdigit((unsigned char)s[i])) return 0;
 return 1;
}
static int action(const char *path,const char *event,long long deadline) {
 pid_t p=fork(); if(p<0) return -1;
 if(!p) { setpgid(0,0); execl("/bin/sh","sh",path,"p2p0",event,(char *)NULL); _exit(127); }
 setpgid(p,p);
 long long end=now_ms()+5000; if(end>deadline) end=deadline;
 int status;
 for(;;) {
  pid_t r=waitpid(p,&status,WNOHANG);
  if(r==p) return WIFEXITED(status)?WEXITSTATUS(status):-1;
  if(r<0 && errno!=EINTR) return -1;
  if(stopping || now_ms()>=end) {
   kill(-p,SIGKILL); while(waitpid(p,&status,0)<0 && errno==EINTR) {}
   return -1;
  }
  struct timespec pause={0,20000000}; nanosleep(&pause,NULL);
 }
}
static int dispatch(char *buf,const char *path,long long end) {
 char *p=buf;
 if(!strncmp(p,"IFNAME=",7)) {
  if(strncmp(p,"IFNAME=p2p0 ",12)) return 0;
  p+=12;
 }
 if(*p=='<') { char *close=strchr(p,'>'); if(!close || close-p>4) return 0; p=close+1; }
 if(tracing) {
  const char *prefixes[]={"P2P: State ","P2P: Starting ","P2P: Short listen", "P2P: Listen", "P2P: Scan", "P2P: Search", "P2P: Failed", "P2P: Waiting", "P2P: Stop", "P2P: Remain", "P2P: Probe", "P2P: RX", "P2P: Reply", "P2P: Not", "P2P: Could", "P2P: Peer", "Event ", "Scan completed", "Scan results", "Own scan", "Reject scan", "Could not get scan", "Failed to start scan", "Control interface command"};
  for(size_t i=0;i<sizeof(prefixes)/sizeof(prefixes[0]);i++) if(!strncmp(p,prefixes[i],strlen(prefixes[i]))) {
   /* Do not emit credentials, SSIDs, arbitrary frame payloads or commands. */
   char lower[4096];size_t j;for(j=0;p[j] && j<sizeof(lower)-1;j++)lower[j]=(char)tolower((unsigned char)p[j]);lower[j]=0;
   if(!strstr(lower,"key") && !strstr(lower,"psk") && !strstr(lower,"pass") && !strstr(lower,"ssid") && !strstr(lower,"hexdump") && !strstr(lower,"command")) printf("TRACE %.256s\n",p);
   break;
  }
 }
 char event[64]={0},a[64]={0},b[64]={0},safe[192];
 int n=sscanf(p,"%63s %63s %63s",event,a,b); if(n<1) return 0;
 for(char *c=event;*c;c++) if(!isalnum((unsigned char)*c) && *c!='-') return 0;
 if(!strcmp(event,"P2P-DEVICE-LOST")) {
  if(mac_ok(a)) printf("EVENT %s %s\n",event,a);
  return 0;
 }
 /* DEVICE-FOUND is forwarded (address only; name and other fields dropped) so
  * the expected peer can be pre-authorized before it starts negotiating. */
 if(!strcmp(event,"P2P-DEVICE-FOUND") || !strcmp(event,"P2P-PROV-DISC-PBC-REQ") || !strcmp(event,"P2P-GO-NEG-REQUEST")) {
  if(!mac_ok(a)) return 0;
  snprintf(safe,sizeof(safe),"%s %s",event,a);
 } else if(!strcmp(event,"P2P-GROUP-STARTED")) {
  if(strcmp(a,"p2p0") || (strcmp(b,"client") && strcmp(b,"GO"))) return -1;
  snprintf(safe,sizeof(safe),"%s %s %s",event,a,b);
 } else if(!strcmp(event,"P2P-GO-NEG-SUCCESS") || !strcmp(event,"P2P-GO-NEG-FAILURE") ||
           !strcmp(event,"P2P-GROUP-FORMATION-FAILURE") || !strcmp(event,"P2P-GROUP-REMOVED")) {
  snprintf(safe,sizeof(safe),"%s",event);
 } else {
  if(!strncmp(event,"P2P-",4) || !strncmp(event,"WPS-",4) || !strncmp(event,"CTRL-EVENT-",11))
   printf("EVENT %s\n",event);
  return 0;
 }
 printf("EVENT %s\n",safe);
 return action(path,safe,end);
}
int main(int argc,char **argv) {
 if(argc!=4 && argc!=5) { fprintf(stderr,"usage: events CONTROL_SOCKET ACTION_SCRIPT SECONDS [trace]\n");return 2; }
 if(argc==5) {if(strcmp(argv[4],"trace"))return 2;tracing=1;}
 char *tail; long seconds=strtol(argv[3],&tail,10);
 /* 190 s for probes; full-support sessions wait up to an hour for the phone. */
 if(*tail || seconds<1 || seconds>3660 || argv[1][0]!='/' || argv[2][0]!='/') return 2;
 struct sockaddr_un local={0},remote={0}; local.sun_family=remote.sun_family=AF_UNIX;
 if(strlen(argv[1])>=sizeof(remote.sun_path)) return 2;
 strcpy(remote.sun_path,argv[1]);
 const char *slash=strrchr(argv[2],'/');
 int len=snprintf(local.sun_path,sizeof(local.sun_path),"%.*s/ev-%ld.sock",(int)(slash-argv[2]),argv[2],(long)getpid());
 if(len<0 || len>=(int)sizeof(local.sun_path)) return 2;
 setvbuf(stdout,NULL,_IOLBF,0);
 struct sigaction sa={0};sa.sa_handler=stop;sigemptyset(&sa.sa_mask);
 sigaction(SIGTERM,&sa,NULL);sigaction(SIGINT,&sa,NULL);sigaction(SIGHUP,&sa,NULL);
 int fd=socket(AF_UNIX,SOCK_DGRAM,0); if(fd<0) return 3;
 if(bind(fd,(struct sockaddr *)&local,sizeof(local)) || connect(fd,(struct sockaddr *)&remote,sizeof(remote))) {
  perror("control socket");close(fd);unlink(local.sun_path);return 3;
 }
 int result=0,attached=0;long long end=now_ms()+seconds*1000;
 if(send(fd,"ATTACH",6,0)!=6) result=3;
 struct pollfd pollfd={fd,POLLIN,0};
 if(!result && poll(&pollfd,1,2000)>0) {
  char ack[64]; ssize_t n=recv(fd,ack,sizeof(ack)-1,0);
  if(n>0) {ack[n]=0;attached=!strcmp(ack,"OK\n") || !strcmp(ack,"OK");}
 }
 if(!attached) {puts("CONTROL_ATTACH_FAILED");result=3;}
 else puts("CONTROL_ATTACHED");
 if(attached && tracing) { if(send(fd,"LEVEL 1",7,0)!=7)result=3; }
 while(!result && !stopping && now_ms()<end) {
  int r=poll(&pollfd,1,200);
  if(r<0) {if(errno==EINTR) continue; result=4;break;}
  if(!r) continue;
  if(pollfd.revents&(POLLERR|POLLHUP|POLLNVAL)) {result=4;break;}
  char buf[4096];ssize_t n=recv(fd,buf,sizeof(buf)-1,MSG_TRUNC);
  if(n<=0 || n>=(ssize_t)sizeof(buf)) {puts("EVENT_REJECTED_LENGTH");continue;}
  buf[n]=0;
  if(dispatch(buf,argv[2],end)) {puts("ACTION_FAILED");result=5;break;}
 }
 if(attached) send(fd,"DETACH",6,MSG_DONTWAIT);
 close(fd);unlink(local.sun_path);puts("CONTROL_CLOSED");return result;
}
