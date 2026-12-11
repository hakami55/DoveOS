#ifndef DEX_USB_WRITER_H
#define DEX_USB_WRITER_H
#include <stddef.h>
#include <stdint.h>
#include <pthread.h>
/* The phone may fill its IN pipe before reading host acknowledgements. Keep
 * draining IN while this bounded worker drains OUT; never block IN on OUT. */
struct dex_usb_write_item;
struct dex_usb_writer {
 pthread_t thread; pthread_mutex_t mutex; pthread_cond_t changed;
 struct dex_usb_write_item *head,*tail;
 size_t bytes,peak; unsigned packet_size,padded_writes;int fd,endpoint,closing,error,started;
};
static inline size_t dex_usb_wire_length(size_t n,unsigned packet_size){
 return !n||!packet_size||n==SIZE_MAX?0:n+(n%packet_size==0);
}
int dex_usb_writer_start(struct dex_usb_writer *w,int fd,unsigned endpoint,unsigned packet_size);
int dex_usb_writer_queue(struct dex_usb_writer *w,const uint8_t *p,size_t n);
int dex_usb_writer_error(struct dex_usb_writer *w);
int dex_usb_writer_finish(struct dex_usb_writer *w,int drain);
#endif
