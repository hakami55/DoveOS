#define _GNU_SOURCE
#include <assert.h>
#include <errno.h>
#include <linux/usbdevice_fs.h>
#include <poll.h>
#include <pthread.h>
#include <stdio.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <time.h>
#include <unistd.h>
static struct usbdevfs_urb *pending;
static int completed,status,length,usb_events,input_events,real_poll;
static int test_ioctl(int fd,unsigned long command,void *arg){
 (void)fd;
 if(command==USBDEVFS_SUBMITURB){assert(!pending);pending=arg;return 0;}
 if(command==USBDEVFS_DISCARDURB){assert(pending==arg);completed=1;status=-ENOENT;length=0;return 0;}
 assert(command==USBDEVFS_REAPURBNDELAY);
 if(!completed){errno=EAGAIN;return -1;}
 assert(pending);*(void**)arg=pending;pending->status=status;pending->actual_length=length;
 pending=NULL;completed=0;return 0;
}
static int test_poll(struct pollfd *p,nfds_t n,int timeout){
 if(real_poll)return poll(p,n,timeout);
 assert(n==2&&p[0].events==POLLOUT&&p[1].events==POLLIN);
 p[0].revents=(short)usb_events;p[1].revents=(short)input_events;
 return !!usb_events+!!input_events;
}
#define DEX_USB_READER_IOCTL test_ioctl
#define DEX_USB_READER_POLL test_poll
#include "usb_reader.h"
static void *send_input(void *arg){int fd=*(int*)arg;usleep(10000);assert(send(fd,"k",1,0)==1);return NULL;}
int main(void){
 struct dex_usb_reader r;dex_usb_reader_init(&r,9,0x85);assert(!dex_usb_reader_submit(&r));
 assert(dex_usb_reader_submit(&r)<0&&errno==EBUSY);
 usb_events=POLLOUT;input_events=POLLIN;completed=1;status=0;length=512;
 assert(dex_usb_reader_wait(&r,10,20)==2&&r.pending&&pending==&r.urb);
 input_events=0;assert(dex_usb_reader_wait(&r,10,20)==1&&!r.pending&&r.urb.actual_length==512);
 assert(!dex_usb_reader_submit(&r));assert(dex_usb_reader_wait(&r,10,20)==0&&r.pending);
 completed=1;length=0;assert(dex_usb_reader_wait(&r,10,20)==1&&r.urb.actual_length==0);
 assert(!dex_usb_reader_submit(&r));completed=1;status=-EPIPE;
 assert(dex_usb_reader_wait(&r,10,20)<0&&errno==EPIPE&&!r.pending);
 assert(!dex_usb_reader_submit(&r));usb_events=POLLHUP;
 assert(dex_usb_reader_wait(&r,10,20)<0&&errno==ENODEV&&r.pending);
 dex_usb_reader_cancel(&r);assert(!r.pending&&!pending);
 assert(!dex_usb_reader_submit(&r));usb_events=POLLOUT;completed=1;status=0;length=16385;
 assert(dex_usb_reader_wait(&r,10,20)<0&&errno==EOVERFLOW);
 int pair[2];assert(!socketpair(AF_UNIX,SOCK_DGRAM,0,pair));real_poll=1;
 dex_usb_reader_init(&r,-1,0x85);assert(!dex_usb_reader_submit(&r));
 pthread_t thread;assert(!pthread_create(&thread,NULL,send_input,&pair[1]));
 assert(dex_usb_reader_wait(&r,pair[0],500)==2&&r.pending&&r.completions==0);
 char key;assert(recv(pair[0],&key,1,0)==1&&key=='k');pthread_join(thread,NULL);
 dex_usb_reader_cancel(&r);assert(!r.pending);close(pair[0]);close(pair[1]);
 puts("PASS: USB completion ownership, short reads, input priority, unplug/error cleanup and real input wake without USB data");return 0;
}
