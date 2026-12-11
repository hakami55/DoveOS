/* Fault injection of the actual candidate teardown functions. No hardware. */
#define _POSIX_C_SOURCE 200809L
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>
#include <sys/wait.h>
#include <poll.h>
#include <assert.h>
#include <time.h>
typedef int OMX_BUFFERHEADERTYPE;
typedef struct Device Device;
struct Device {
 int (*SendCommand)(Device*,int,int,void*);
 int (*FreeBuffer)(Device*,unsigned,OMX_BUFFERHEADERTYPE*);
 int (*ComponentDeInit)(Device*);
};
enum {OMX_ErrorNone=0,OMX_CommandStateSet=0,OMX_StateIdle=1,OMX_StateLoaded=2};
static Device *component;
static struct {unsigned nBufferCountActual;} ports[2]={{1},{1}};
static OMX_BUFFERHEADERTYPE sample[2],*in[1]={sample},*out[1]={sample+1};
static int failing,hanging;
static int step(int n){
 char event=(char)('A'+n-1);assert(write(STDERR_FILENO,&event,1)==1);
 if(hanging==n){
  /* A slow vendor call can return after the deadline. It must still not
   * advance to another teardown step or release the desktop. */
  struct timespec remaining={2,0};while(nanosleep(&remaining,&remaining)){}
 }
 return failing==n?-1:0;
}
static void output_close(void){(void)step(1);}
static void release_display(void){assert(!component);(void)step(9);}
static int command(Device*d,int c,int state,void*p){(void)d;(void)c;(void)p;return step(state==OMX_StateIdle?2:4);}
static int wait_state(int state){return step(state==OMX_StateIdle?3:7);}
static int free_buffer(Device*d,unsigned p,OMX_BUFFERHEADERTYPE*b){(void)d;(void)b;return step(p?6:5);}
static int deinit(Device*d){(void)d;return step(8);}
static int cursor_quiesce(void){return failing==9?-1:0;}
static void cursor_guard_release(void){}
#define DEX_TEARDOWN_SECONDS 1
#include "exit_guard.h"
static void run_case(int fail,int hang,int absent){
 int channel[2];assert(!pipe(channel));pid_t child=fork();assert(child>=0);
 if(!child){
  close(channel[0]);assert(dup2(channel[1],STDERR_FILENO)>=0);close(channel[1]);
  assert(freopen("/dev/null","w",stdout));
  Device device={command,free_buffer,deinit};component=absent?NULL:&device;
  failing=fail;hanging=hang;close_hardware();_exit(0);
 }
 close(channel[1]);char log[1024]={0};size_t used=0;int retained=0;
 for(;;){
  struct pollfd p={channel[0],POLLIN,0};assert(poll(&p,1,3000)>0);
  ssize_t n=read(channel[0],log+used,sizeof(log)-used-1);assert(n>=0);
  if(!n)break;used+=(size_t)n;assert(used<sizeof(log)-1);
  if(strstr(log,"DOVEPLAYER_TEARDOWN_RETAINED")){retained=1;break;}
 }
 if(fail||hang){
  assert(retained);int stopped=fail==9?0:(fail?fail:hang);
  for(int i=0;i<stopped;i++)assert(log[i]=='A'+i);
  assert(log[stopped]=='D'); /* Retention message starts immediately. */
  assert(!strstr(log,"ABCDEFGHI"));
  assert(!kill(child,SIGTERM));
  struct timespec delay={hang?1:0,hang?200000000:20000000};nanosleep(&delay,NULL);
  struct pollfd p={channel[0],POLLIN,0};
  if(poll(&p,1,0)>0){
   ssize_t n=read(channel[0],log+used,sizeof(log)-used-1);assert(n>=0);used+=(size_t)n;
   const char *retained_message="DOVEPLAYER_TEARDOWN_RETAINED resume_withheld=1\n";
   for(const char *next=log+stopped;*next;next+=strlen(retained_message))
    assert(!strncmp(next,retained_message,strlen(retained_message)));
  }
  int status;assert(waitpid(child,&status,WNOHANG)==0);
  assert(!kill(child,SIGKILL));assert(waitpid(child,&status,0)==child);
 }else{
  int status;assert(waitpid(child,&status,0)==child);
  assert(WIFEXITED(status)&&WEXITSTATUS(status)==0);
  assert(!strcmp(log,absent?"AI":"ABCDEFGHI"));
 }
 close(channel[0]);printf("PASS fail=%d hang=%d absent=%d\n",fail,hang,absent);
}
int main(void){
 setvbuf(stdout,NULL,_IONBF,0);
 run_case(0,0,0);run_case(0,0,1);
 for(int step=2;step<=9;step++)run_case(step,0,0);
 run_case(0,1,0);run_case(0,8,0);
 puts("12 teardown cases passed");return 0;
}
