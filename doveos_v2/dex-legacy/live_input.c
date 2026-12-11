/* SPDX-License-Identifier: GPL-2.0-or-later
 * SDK input window for native Samsung KMS. No ADB or scrcpy control path. */
#define _GNU_SOURCE
#include "doveos.h"
#include "kms.h"
#include "mouse_state.h"
#include "input_queue.h"
#include <gdk/gdkkeysyms.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <linux/fb.h>
#include <fcntl.h>
#include <unistd.h>
#include <stdint.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
static GtkWidget *window,*area;
static int fd=-1,ended,view_x,view_y,view_w=1280,view_h=720;
static unsigned last_x=960,last_y=540;
static struct dex_mouse_state mouse_state;
static unsigned char held[768];
static volatile sig_atomic_t stop_requested;
static struct dex_input_queue input_queue;
#include "cursor.h"
static void mark_stop(void){int f=open("/tmp/dex-legacy-native/session.stop",O_WRONLY|O_CREAT|O_CLOEXEC,0600);if(f>=0)close(f);}
static uint64_t input_now(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return (uint64_t)t.tv_sec*1000000+t.tv_nsec/1000;}
static ssize_t input_send(void *unused,const void *p,size_t n){(void)unused;return send(fd,p,n,MSG_DONTWAIT|MSG_NOSIGNAL);}
static int input_flush(void){
 if(dex_input_flush(&input_queue,input_now(),input_send,NULL)){
  fprintf(stderr,"DEX_INPUT_QUEUE_FAILED errno=%d pending=%u\n",errno,input_queue.count);stop_requested=1;return -1;
 }return 0;
}
static int forward(const uint8_t *p,size_t n){
 if(fd<0)return -1;
 uint8_t local[32];if(n>sizeof local-12)return -1;memcpy(local,"DXI1",4);
 uint64_t stamp=input_now();
 memcpy(local+4,&stamp,8);memcpy(local+12,p,n);
 if(input_flush())return -1;
 int motion=n==14&&p[0]==3&&p[1]==20&&p[5]==0;
 if(dex_input_enqueue(&input_queue,local,n+12,motion,stamp)){
  fprintf(stderr,"DEX_INPUT_QUEUE_FULL errno=%d pending=%u\n",errno,input_queue.count);stop_requested=1;return -1;
 }return input_flush();
}
static void mouse(unsigned type){uint8_t p[14];if(dex_kms_mouse(p,type,last_x,last_y)==14)forward(p,sizeof p);}
static void emit_mouse(unsigned type,void *context){(void)context;mouse(type);}
static unsigned physical_buttons(guint state){return (state&GDK_BUTTON1_MASK?1:0)|(state&GDK_BUTTON3_MASK?2:0)|(state&GDK_BUTTON2_MASK?4:0);}
static void release_all(void){
 for(unsigned i=1;i<768;i++)if(held[i]){uint8_t p[11];if(dex_kms_key(p,i,0)==11)forward(p,sizeof p);held[i]=0;}
 dex_mouse_release(&mouse_state,emit_mouse,NULL);
}
static void close_window(GtkWidget *w,gpointer unused){
 (void)w;(void)unused;if(ended)return;ended=1;release_all();
 uint64_t until=input_now()+60000;
 while(input_queue.count&&input_now()<until){if(input_flush())break;usleep(1000);}
 fprintf(stderr,"DEX_INPUT_QUEUE_END peak=%u pressure=%u coalesced=%u pending=%u requested=%d\n",input_queue.peak,input_queue.backpressure,input_queue.coalesced,input_queue.count,stop_requested);
 mark_stop();
 /* The broker restores its framebuffer before dropping display ownership. */
 if(access("/tmp/doveos-direct-display",F_OK))cursor_drawn=0;
 cursor_close();gtk_main_quit();
}
static void position(double x,double y){
 last_x=CLAMP((int)((x-view_x)*1920.0/view_w),0,1919);
 last_y=CLAMP((int)((y-view_y)*1080.0/view_h),0,1079);
}
static gboolean motion(GtkWidget *w,GdkEventMotion *e,gpointer unused){(void)w;(void)unused;position(e->x,e->y);dex_mouse_sync(&mouse_state,physical_buttons(e->state),emit_mouse,NULL);mouse(0);return TRUE;}
static gboolean click(GtkWidget *w,GdkEventButton *e,gpointer unused){
 if(e->type!=GDK_BUTTON_PRESS&&e->type!=GDK_BUTTON_RELEASE)return TRUE;
 (void)unused;gtk_widget_grab_focus(w);position(e->x,e->y);
 if(!dex_mouse_bit(e->button))return FALSE;
 dex_mouse_button(&mouse_state,e->button,e->type==GDK_BUTTON_PRESS,physical_buttons(e->state),emit_mouse,NULL);return TRUE;
}
static gboolean scroll(GtkWidget *w,GdkEventScroll *e,gpointer unused){
 (void)w;(void)unused;position(e->x,e->y);
 dex_mouse_sync(&mouse_state,physical_buttons(e->state),emit_mouse,NULL);
 mouse(e->direction==GDK_SCROLL_UP?7:e->direction==GDK_SCROLL_DOWN?8:e->direction==GDK_SCROLL_LEFT?11:12);return TRUE;
}
static gboolean key(GtkWidget *w,GdkEventKey *e,gpointer unused){
 (void)w;(void)unused;
 if(e->type==GDK_KEY_PRESS&&(e->keyval==GDK_q||e->keyval==GDK_Q)&&
    (e->state&(GDK_CONTROL_MASK|GDK_MOD1_MASK|GDK_SHIFT_MASK))==(GDK_CONTROL_MASK|GDK_MOD1_MASK|GDK_SHIFT_MASK)){
  gtk_widget_destroy(window);return TRUE;
 }
 /* DoveOS's X11 evdev mapping uses X keycode = Linux event code + 8. */
 unsigned code=e->hardware_keycode>=8?e->hardware_keycode-8:0;
 if(code&&code<768){uint8_t p[11];int down=e->type==GDK_KEY_PRESS;
  held[code]=down;if(dex_kms_key(p,code,down)==11)forward(p,sizeof p);
 }return TRUE;
}
static gboolean focus_out(GtkWidget *w,GdkEventFocus *e,gpointer unused){(void)w;(void)e;(void)unused;release_all();return FALSE;}
static gboolean expose(GtkWidget *w,GdkEventExpose *e,gpointer unused){
 (void)e;(void)unused;view_w=w->allocation.width;view_h=w->allocation.height;return FALSE;
}
static gboolean tick(gpointer unused){
 (void)unused;
 if(!stop_requested)input_flush();
 if(stop_requested||!access("/tmp/dex-legacy-native/session.stop",F_OK)||access("/tmp/doveos-direct-display",F_OK)){
  gtk_widget_destroy(window);return FALSE;
 }
 cursor_update();return TRUE;
}
static void stop(int signal_number){(void)signal_number;stop_requested=1;}
int main(int argc,char **argv){
 /* This helper runs outside the desktop chroot; resolve the same theme files
  * through its mounted root. These environment changes affect this process. */
 g_setenv("XCURSOR_PATH","/tmp/doveos-v2-root/root/.icons:/tmp/doveos-v2-root/usr/share/icons",TRUE);
 g_setenv("XCURSOR_THEME","DoveClassicCursor",FALSE);g_setenv("XCURSOR_SIZE","32",FALSE);
 if(argc==2&&!strcmp(argv[1],"--cursor-check")){gtk_init(&argc,&argv);return cursor_check();}
 signal(SIGTERM,stop);signal(SIGINT,stop);signal(SIGPIPE,SIG_IGN);
 fd=socket(AF_UNIX,SOCK_DGRAM|SOCK_CLOEXEC,0);struct sockaddr_un a={.sun_family=AF_UNIX};
 snprintf(a.sun_path,sizeof a.sun_path,"/tmp/dex-legacy-native/input.sock");
 if(fd<0||connect(fd,(struct sockaddr*)&a,sizeof a))return 2;
 gtk_init(&argc,&argv);window=dove_form("DeX (legacy)",1280,720);
 gtk_window_set_decorated(GTK_WINDOW(window),FALSE);gtk_window_set_keep_above(GTK_WINDOW(window),TRUE);
 area=gtk_drawing_area_new();GTK_WIDGET_SET_FLAGS(area,GTK_CAN_FOCUS);gtk_container_add(GTK_CONTAINER(window),area);
 gtk_widget_add_events(area,GDK_POINTER_MOTION_MASK|GDK_BUTTON_PRESS_MASK|GDK_BUTTON_RELEASE_MASK|GDK_SCROLL_MASK|GDK_KEY_PRESS_MASK|GDK_KEY_RELEASE_MASK|GDK_FOCUS_CHANGE_MASK);
 g_signal_connect(area,"expose-event",G_CALLBACK(expose),NULL);
 g_signal_connect(area,"motion-notify-event",G_CALLBACK(motion),NULL);
 g_signal_connect(area,"button-press-event",G_CALLBACK(click),NULL);g_signal_connect(area,"button-release-event",G_CALLBACK(click),NULL);
 g_signal_connect(area,"scroll-event",G_CALLBACK(scroll),NULL);g_signal_connect(area,"key-press-event",G_CALLBACK(key),NULL);g_signal_connect(area,"key-release-event",G_CALLBACK(key),NULL);
 g_signal_connect(area,"focus-out-event",G_CALLBACK(focus_out),NULL);g_signal_connect(window,"destroy",G_CALLBACK(close_window),NULL);
 g_signal_connect(window,"focus-out-event",G_CALLBACK(focus_out),NULL);
 gtk_widget_show_all(window);gtk_window_fullscreen(GTK_WINDOW(window));gtk_window_move(GTK_WINDOW(window),0,0);
 gtk_window_resize(GTK_WINDOW(window),gdk_screen_width(),gdk_screen_height());gtk_widget_grab_focus(area);
 g_timeout_add(16,tick,NULL);gtk_main();close(fd);return 0;
}
