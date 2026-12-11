/* SPDX-License-Identifier: GPL-2.0-or-later
 * DoveDeX Direct dock input window, plain Xlib (no GTK).
 *
 * Live 7 Nov 2026: every GTK client (including DoveOS Settings) crashed in
 * gtk_init while the wireless DeX decoder owned the GPU desktop, although
 * plain Xlib (xset) worked. This helper therefore uses only Xlib. It keeps
 * the accepted dex-legacy pieces: KMS-style records (kms.c), physical button
 * reconciliation (mouse_state.h) and the bounded queue (input_queue.h).
 * The Android device drew no pointer for these UIBC events; cursor_fb.h (optional,
 * see below) draws a local arrow on the fb0 overlay, as dex-legacy does.
 * Ctrl+Alt+Shift+Q ends the session (stage stop file).
 * Usage: input STAGE   (STAGE = /tmp/dovedex-direct-trial-<tag>)
 */
#define _GNU_SOURCE
#include "../dex-legacy/kms.h"
#include "../dex-legacy/mouse_state.h"
#include "../dex-legacy/input_queue.h"
/* The fb0 cursor is OFF by default: the dock stopped answering during the
 * first live run with it on the GPU desktop (7 Nov 2026 13:21 UTC, cause not
 * established). Build with -DDOVEDEX_LOCAL_CURSOR only to investigate that. */
#ifdef DOVEDEX_LOCAL_CURSOR
#include "cursor_fb.h"
#else
static void dd_cursor_move(int x,int y){(void)x;(void)y;}
static void dd_cursor_close(int display_owned){(void)display_owned;}
#endif
#include <X11/Xlib.h>
#include <X11/XKBlib.h>
#include <X11/keysym.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <poll.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static int fd=-1,screen_w=1280,screen_h=720;
static unsigned last_x=960,last_y=540;
static struct dex_mouse_state mouse_state;
static unsigned char held[768];
static volatile sig_atomic_t stop_requested;
static struct dex_input_queue input_queue;
static char stop_path[200],socket_path[200];
static unsigned long sent_events;
static void mark_stop(void){int f=open(stop_path,O_WRONLY|O_CREAT|O_CLOEXEC,0600);if(f>=0)close(f);}
static uint64_t input_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static ssize_t input_send(void *unused,const void *p,size_t n){
 (void)unused;ssize_t r=send(fd,p,n,MSG_DONTWAIT|MSG_NOSIGNAL);
 if(r<0&&(errno==ECONNREFUSED||errno==ENOENT))return (ssize_t)n; /* receiver gone: drop */
 if(r>0)sent_events++;
 return r;
}
static int input_flush(void){
 if(dex_input_flush(&input_queue,input_now(),input_send,NULL)){
  fprintf(stderr,"DOVEDEX_INPUT_QUEUE_FAILED errno=%d pending=%u\n",errno,input_queue.count);stop_requested=1;return -1;
 }return 0;
}
static int forward(const uint8_t *p,size_t n){
 uint8_t local[32];if(fd<0||n>sizeof local-12)return -1;memcpy(local,"DXI1",4);
 uint64_t stamp=input_now();memcpy(local+4,&stamp,8);memcpy(local+12,p,n);
 if(input_flush())return -1;
 int motion=n==14&&p[0]==3&&p[1]==20&&p[5]==0;
 if(dex_input_enqueue(&input_queue,local,n+12,motion,stamp)){
  fprintf(stderr,"DOVEDEX_INPUT_QUEUE_FULL errno=%d pending=%u\n",errno,input_queue.count);stop_requested=1;return -1;
 }return input_flush();
}
static void mouse(unsigned type){uint8_t p[14];if(dex_kms_mouse(p,type,last_x,last_y)==14)forward(p,sizeof p);}
static void emit_mouse(unsigned type,void *context){(void)context;mouse(type);}
static unsigned physical_buttons(unsigned state){return (state&Button1Mask?1:0)|(state&Button3Mask?2:0)|(state&Button2Mask?4:0);}
static void position(int x,int y){
 if(x<0)x=0;if(y<0)y=0;
 last_x=(unsigned)((long)x*1920/(screen_w>0?screen_w:1));if(last_x>1919)last_x=1919;
 last_y=(unsigned)((long)y*1080/(screen_h>0?screen_h:1));if(last_y>1079)last_y=1079;
}
static void release_all(void){
 for(unsigned i=1;i<768;i++)if(held[i]){uint8_t p[11];if(dex_kms_key(p,i,0)==11)forward(p,sizeof p);held[i]=0;}
 dex_mouse_release(&mouse_state,emit_mouse,NULL);
}
static void stop(int signal_number){(void)signal_number;stop_requested=1;}
static int valid_stage(const char *s){
 if(strncmp(s,"/tmp/dovedex-direct-trial-",26)||strlen(s)>160)return 0;
 for(const char *c=s+26;*c;c++)if(!((*c>='a'&&*c<='z')||(*c>='A'&&*c<='Z')||(*c>='0'&&*c<='9')||*c=='-'))return 0;
 return s[26]!=0;
}
static int grab(Display *d,Window w){
 /* The window manager may briefly hold a grab; retry for about 2 seconds. */
 for(int i=0;i<40;i++){
  int k=XGrabKeyboard(d,w,True,GrabModeAsync,GrabModeAsync,CurrentTime);
  int p=XGrabPointer(d,w,True,ButtonPressMask|ButtonReleaseMask|PointerMotionMask,GrabModeAsync,GrabModeAsync,w,None,CurrentTime);
  if(k==GrabSuccess&&p==GrabSuccess)return 0;
  if(k==GrabSuccess)XUngrabKeyboard(d,CurrentTime);
  if(p==GrabSuccess)XUngrabPointer(d,CurrentTime);
  usleep(50000);
 }
 return -1;
}
int main(int argc,char **argv){
 if(argc!=2||!valid_stage(argv[1]))return 2;
 snprintf(stop_path,sizeof stop_path,"%s/stop",argv[1]);
 snprintf(socket_path,sizeof socket_path,"%s/input.sock",argv[1]);
 signal(SIGTERM,stop);signal(SIGINT,stop);signal(SIGPIPE,SIG_IGN);
 fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);struct sockaddr_un a={.sun_family=AF_UNIX};
 if(strlen(socket_path)>=sizeof a.sun_path)return 2;
 memcpy(a.sun_path,socket_path,strlen(socket_path)+1);
 if(fd<0||connect(fd,(struct sockaddr*)&a,sizeof a))return 3;
 Display *d=XOpenDisplay(NULL);if(!d){fputs("DOVEDEX_INPUT_DISPLAY_FAILED\n",stderr);return 4;}
 int s=DefaultScreen(d);screen_w=DisplayWidth(d,s);screen_h=DisplayHeight(d,s);
 XSetWindowAttributes at={0};at.override_redirect=True;
 at.event_mask=KeyPressMask|KeyReleaseMask|ButtonPressMask|ButtonReleaseMask|PointerMotionMask|FocusChangeMask;
 /* InputOnly: captures dock input; the decoder's video plane stays visible. */
 Window w=XCreateWindow(d,RootWindow(d,s),0,0,(unsigned)screen_w,(unsigned)screen_h,0,0,InputOnly,CopyFromParent,CWOverrideRedirect|CWEventMask,&at);
 XStoreName(d,w,"DoveDeX Direct");XMapRaised(d,w);XSync(d,False);
 Bool detectable=False;XkbSetDetectableAutoRepeat(d,True,&detectable);
 if(grab(d,w)){fputs("DOVEDEX_INPUT_GRAB_FAILED\n",stderr);XDestroyWindow(d,w);XCloseDisplay(d);return 5;}
 XSetInputFocus(d,w,RevertToParent,CurrentTime);
 fprintf(stderr,"DOVEDEX_INPUT_READY screen=%dx%d detectable_repeat=%d\n",screen_w,screen_h,detectable);fflush(stderr);
 {Window r,c;int rx,ry,wx,wy;unsigned m;if(XQueryPointer(d,w,&r,&c,&rx,&ry,&wx,&wy,&m)){position(rx,ry);dd_cursor_move(rx*1280/screen_w,ry*720/screen_h);}}
 struct pollfd pfd={ConnectionNumber(d),POLLIN,0};int ended=0;
 while(!ended&&!stop_requested){
  while(XPending(d)){
   XEvent e;XNextEvent(d,&e);
   if(e.type==MotionNotify){position(e.xmotion.x,e.xmotion.y);dd_cursor_move(e.xmotion.x*1280/(screen_w>0?screen_w:1),e.xmotion.y*720/(screen_h>0?screen_h:1));dex_mouse_sync(&mouse_state,physical_buttons(e.xmotion.state),emit_mouse,NULL);mouse(0);}
   else if(e.type==ButtonPress||e.type==ButtonRelease){
    position(e.xbutton.x,e.xbutton.y);unsigned b=e.xbutton.button;int down=e.type==ButtonPress;
    if(b>=4&&b<=7){if(down){dex_mouse_sync(&mouse_state,physical_buttons(e.xbutton.state),emit_mouse,NULL);mouse(b==4?7:b==5?8:b==6?11:12);}}
    else if(dex_mouse_bit(b)){
     /* Same as the accepted GTK path: state is the mask before this event. */
     dex_mouse_button(&mouse_state,b,down,physical_buttons(e.xbutton.state),emit_mouse,NULL);
    }
   }else if(e.type==KeyPress||e.type==KeyRelease){
    KeySym sym=XkbKeycodeToKeysym(d,(KeyCode)e.xkey.keycode,0,0);int down=e.type==KeyPress;
    if(down&&(sym==XK_q||sym==XK_Q)&&(e.xkey.state&(ControlMask|Mod1Mask|ShiftMask))==(ControlMask|Mod1Mask|ShiftMask)){ended=1;break;}
    unsigned code=e.xkey.keycode>=8?e.xkey.keycode-8:0; /* X keycode = Linux code + 8 */
    if(code&&code<768){if(down&&held[code])continue;held[code]=(unsigned char)down;uint8_t p[11];if(dex_kms_key(p,code,down)==11)forward(p,sizeof p);}
   }else if(e.type==FocusOut){release_all();XSetInputFocus(d,w,RevertToParent,CurrentTime);}
  }
  if(ended)break;
  input_flush();
  if(!access(stop_path,F_OK)||access("/tmp/doveos-direct-display",F_OK))break;
  poll(&pfd,1,16);
 }
 release_all();
 uint64_t until=input_now()+60000;
 while(input_queue.count&&input_now()<until){if(input_flush())break;usleep(1000);}
 dd_cursor_close(!access("/tmp/doveos-direct-display",F_OK));
 XUngrabPointer(d,CurrentTime);XUngrabKeyboard(d,CurrentTime);XDestroyWindow(d,w);XCloseDisplay(d);
 fprintf(stderr,"DOVEDEX_INPUT_EXIT sent=%lu peak=%u coalesced=%u pending=%u quit=%d\n",sent_events,input_queue.peak,input_queue.coalesced,input_queue.count,ended);
 if(ended)mark_stop();
 close(fd);return 0;
}
