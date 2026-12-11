/* One owned usbfs IN request. poll also wakes for the local input socket.
 * All protocol state and input dispatch remain on the caller's single thread. */
#ifndef DEX_USB_READER_H
#define DEX_USB_READER_H
#include <errno.h>
#include <linux/usbdevice_fs.h>
#include <poll.h>
#include <stdint.h>
#include <string.h>
#include <sys/ioctl.h>
#ifndef DEX_USB_READER_IOCTL
#define DEX_USB_READER_IOCTL ioctl
#endif
#ifndef DEX_USB_READER_POLL
#define DEX_USB_READER_POLL poll
#endif
struct dex_usb_reader {
 struct usbdevfs_urb urb;
 uint8_t data[16384];
 int fd,pending;
 unsigned completions;
};
static inline void dex_usb_reader_init(struct dex_usb_reader *r,int fd,unsigned endpoint){
 memset(r,0,sizeof *r);r->fd=fd;r->urb.type=USBDEVFS_URB_TYPE_BULK;
 r->urb.endpoint=(unsigned char)endpoint;r->urb.buffer=r->data;r->urb.buffer_length=sizeof r->data;
}
static inline int dex_usb_reader_submit(struct dex_usb_reader *r){
 if(r->pending){errno=EBUSY;return -1;}
 r->urb.status=0;r->urb.actual_length=0;
 if(DEX_USB_READER_IOCTL(r->fd,USBDEVFS_SUBMITURB,&r->urb)<0)return -1;
 r->pending=1;return 0;
}
/* 1=USB packet, 2=local input ready, 0=timer/no completion, -1=error. */
static inline int dex_usb_reader_wait(struct dex_usb_reader *r,int input_fd,int timeout){
 if(!r->pending){errno=EINVAL;return -1;}
 struct pollfd p[2]={{r->fd,POLLOUT,0},{input_fd,POLLIN,0}};
 int ready=DEX_USB_READER_POLL(p,2,timeout);
 if(ready<0)return errno==EINTR?0:-1;
 if(!ready)return 0;
 if(p[0].revents&(POLLERR|POLLHUP|POLLNVAL)){errno=ENODEV;return -1;}
 if(p[1].revents&(POLLERR|POLLHUP|POLLNVAL)){errno=EIO;return -1;}
 if(p[1].revents&POLLIN)return 2;
 if(!(p[0].revents&POLLOUT))return 0;
 void *completed=NULL;
 if(DEX_USB_READER_IOCTL(r->fd,USBDEVFS_REAPURBNDELAY,&completed)<0)
  return errno==EAGAIN||errno==EINTR?0:-1;
 if(completed!=&r->urb){errno=EPROTO;return -1;}
 r->pending=0;r->completions++;
 if(r->urb.status){errno=r->urb.status<0?-r->urb.status:EIO;return -1;}
 if(r->urb.actual_length<0||(unsigned)r->urb.actual_length>sizeof r->data){errno=EOVERFLOW;return -1;}
 return 1;
}
/* The caller retains this object/buffer until after its USB fd is closed.
 * Cancel before releasing the interface; close also retires any unreaped URB. */
static inline void dex_usb_reader_cancel(struct dex_usb_reader *r){
 if(!r->pending)return;
 (void)DEX_USB_READER_IOCTL(r->fd,USBDEVFS_DISCARDURB,&r->urb);
 void *completed=NULL;
 if(DEX_USB_READER_IOCTL(r->fd,USBDEVFS_REAPURBNDELAY,&completed)==0&&completed==&r->urb)r->pending=0;
}
#endif
