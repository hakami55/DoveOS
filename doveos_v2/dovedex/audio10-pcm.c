/* SPDX-License-Identifier: MIT
 * Bounded loopback PCM receiver for a user-approved Android audio helper.
 * Only 127.0.0.1:27194; raw 48000Hz stereo S16_LE to stdout, diagnostics to stderr.
 */
#define _POSIX_C_SOURCE 200809L
#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static volatile sig_atomic_t stopped;
static void stop(int signum){(void)signum;stopped=1;}
static double now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
int main(int argc,char **argv){
 if(argc<2||argc>3)return 2;
 char *end;unsigned long seconds=strtoul(argv[1],&end,10);
 if(!*argv[1]||*end||seconds<1||seconds>1800)return 2;
 unsigned long delay=0;
 if(argc==3){delay=strtoul(argv[2],&end,10);if(!*argv[2]||*end||delay>250)return 2;}
 size_t silence=delay*192;
 sigset_t empty;sigemptyset(&empty);sigprocmask(SIG_SETMASK,&empty,NULL);
 struct sigaction action={0};action.sa_handler=stop;sigemptyset(&action.sa_mask);
 sigaction(SIGTERM,&action,NULL);sigaction(SIGINT,&action,NULL);signal(SIGPIPE,SIG_IGN);
 double deadline=now()+seconds;int fd=-1,failure=0;
 while(!stopped&&now()<deadline){
  fd=socket(AF_INET,SOCK_STREAM,0);if(fd<0)return 3;
  struct sockaddr_in address={.sin_family=AF_INET,.sin_port=htons(27194)};
  address.sin_addr.s_addr=htonl(INADDR_LOOPBACK);
  if(!connect(fd,(struct sockaddr*)&address,sizeof address))break;
  close(fd);fd=-1;struct timespec pause={0,100000000};nanosleep(&pause,NULL);
 }
 if(fd<0)return 4;
 int flags=fcntl(STDOUT_FILENO,F_GETFL);if(flags<0||fcntl(STDOUT_FILENO,F_SETFL,flags|O_NONBLOCK)){close(fd);return 3;}
 unsigned char data[4096],low=0;int pending=0,peak=0;
 unsigned long long total=0,samples=0,nonzero=0;
 while(!stopped&&now()<deadline){
  ssize_t n;
  if(silence){n=silence<sizeof data?(ssize_t)silence:(ssize_t)sizeof data;for(ssize_t i=0;i<n;i++)data[i]=0;silence-=(size_t)n;}else{
  struct pollfd input={fd,POLLIN,0};int ready=poll(&input,1,100);
  if(ready<0){if(errno==EINTR)continue;failure=1;break;}if(!ready)continue;
  n=read(fd,data,sizeof data);
  if(n<0){if(errno==EINTR||errno==EAGAIN)continue;failure=1;break;}if(!n)break;
  for(ssize_t i=0;i<n;i++){
   if(!pending){low=data[i];pending=1;continue;}
   int sample=(int16_t)((unsigned)low|((unsigned)data[i]<<8));int magnitude=sample<0?-sample:sample;
   if(magnitude>peak)peak=magnitude;
   if(sample)nonzero++;
   samples++;pending=0;
  }
  }
  size_t offset=0;
  while(offset<(size_t)n&&!stopped&&now()<deadline){
   ssize_t written=write(STDOUT_FILENO,data+offset,(size_t)n-offset);
   if(written>0){offset+=(size_t)written;total+=(unsigned long long)written;continue;}
   if(written<0&&errno==EINTR)continue;
   if(written<0&&(errno==EAGAIN||errno==EWOULDBLOCK)){struct pollfd out={STDOUT_FILENO,POLLOUT,0};poll(&out,1,100);continue;}
   failure=1;stopped=1;break;
  }
 }
 close(fd);fcntl(STDOUT_FILENO,F_SETFL,flags);
 fprintf(stderr,"AUDIO10_PCM_END bytes=%llu samples=%llu nonzero=%llu peak=%d stopped=%d failure=%d\n",total,samples,nonzero,peak,(int)stopped,failure);
 return failure||!total?5:0;
}
