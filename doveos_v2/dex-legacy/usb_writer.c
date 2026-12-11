#include "usb_writer.h"
#include <errno.h>
#include <linux/usbdevice_fs.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
struct dex_usb_write_item {struct dex_usb_write_item *next;size_t n;uint8_t data[];};
#define WRITE_QUEUE_LIMIT (256u*1024u)
static void *worker(void *arg){
 struct dex_usb_writer *w=arg;
 pthread_mutex_lock(&w->mutex);
 for(;;){
  while(!w->head&&!w->closing)pthread_cond_wait(&w->changed,&w->mutex);
  if(!w->head)break;
  struct dex_usb_write_item *item=w->head;w->head=item->next;if(!w->head)w->tail=NULL;
  w->bytes-=item->n;pthread_mutex_unlock(&w->mutex);
  struct usbdevfs_bulktransfer x={(unsigned)w->endpoint,(unsigned)item->n,3000,item->data};
  int n=ioctl(w->fd,USBDEVFS_BULK,&x),failure=n==(int)item->n?0:n<0?errno:EIO;
  free(item);pthread_mutex_lock(&w->mutex);
  if(failure){w->error=failure;break;}
 }
 pthread_mutex_unlock(&w->mutex);return NULL;
}
int dex_usb_writer_start(struct dex_usb_writer *w,int fd,unsigned endpoint,unsigned packet_size){
 if(!packet_size||packet_size>1024)return -1;
 memset(w,0,sizeof *w);w->fd=fd;w->endpoint=(int)endpoint;w->packet_size=packet_size;
 if(pthread_mutex_init(&w->mutex,NULL))return -1;
 if(pthread_cond_init(&w->changed,NULL)){pthread_mutex_destroy(&w->mutex);return -1;}
 if(pthread_create(&w->thread,NULL,worker,w)){pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);return -1;}
 w->started=1;return 0;
}
int dex_usb_writer_queue(struct dex_usb_writer *w,const uint8_t *p,size_t n){
 if(!n||n>8192)return -1;
 size_t wire=dex_usb_wire_length(n,w->packet_size);if(!wire)return -1;
 struct dex_usb_write_item *item=malloc(sizeof *item+wire);if(!item)return -1;
 item->next=NULL;item->n=wire;memcpy(item->data,p,n);if(wire>n)item->data[n]=0x5a;
 pthread_mutex_lock(&w->mutex);
 if(w->error||w->closing||wire>WRITE_QUEUE_LIMIT-w->bytes){
  if(!w->error)w->error=ENOBUFS;
  pthread_mutex_unlock(&w->mutex);free(item);return -1;
 }
 if(w->tail)w->tail->next=item;else w->head=item;w->tail=item;
 w->bytes+=wire;if(w->bytes>w->peak)w->peak=w->bytes;if(wire>n)w->padded_writes++;
 pthread_cond_signal(&w->changed);pthread_mutex_unlock(&w->mutex);return 0;
}
int dex_usb_writer_error(struct dex_usb_writer *w){
 pthread_mutex_lock(&w->mutex);int err=w->error;pthread_mutex_unlock(&w->mutex);return err;
}
int dex_usb_writer_finish(struct dex_usb_writer *w,int drain){
 if(!w->started)return 0;
 pthread_mutex_lock(&w->mutex);w->closing=1;
 if(!drain){while(w->head){struct dex_usb_write_item *i=w->head;w->head=i->next;free(i);}w->tail=NULL;w->bytes=0;}
 pthread_cond_signal(&w->changed);pthread_mutex_unlock(&w->mutex);pthread_join(w->thread,NULL);
 while(w->head){struct dex_usb_write_item *i=w->head;w->head=i->next;free(i);}
 int err=w->error;pthread_cond_destroy(&w->changed);pthread_mutex_destroy(&w->mutex);w->started=0;return err;
}
