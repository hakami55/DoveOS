/* Bounded, single-GTK-thread queue. Preserve discrete event order; only
 * consecutive unsent pointer motions may replace one another. */
#ifndef DEX_INPUT_QUEUE_H
#define DEX_INPUT_QUEUE_H
#include <stdint.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <sys/types.h>
#define DEX_INPUT_QUEUE_CAP 128
struct dex_input_event { uint8_t data[32]; size_t size; uint64_t since; int motion; };
struct dex_input_queue {
 struct dex_input_event events[DEX_INPUT_QUEUE_CAP];
 unsigned head,count,peak,coalesced,backpressure;
};
typedef ssize_t (*dex_input_send)(void *,const void *,size_t);
static int dex_input_flush(struct dex_input_queue *q,uint64_t now,dex_input_send send_fn,void *ctx){
 while(q->count){
  struct dex_input_event *e=&q->events[q->head];
  /* A persistent stall is a real failure; never replay seconds-old keys. */
  if(now-e->since>1000000){errno=ETIMEDOUT;return -1;}
  ssize_t n=send_fn(ctx,e->data,e->size);
  if(n<0){if(errno==EAGAIN||errno==EWOULDBLOCK||errno==EINTR){q->backpressure++;return 0;}return -1;}
  if((size_t)n!=e->size){errno=EIO;return -1;}
  q->head=(q->head+1)%DEX_INPUT_QUEUE_CAP;q->count--;
 }
 return 0;
}
static int dex_input_enqueue(struct dex_input_queue *q,const void *data,size_t size,int motion,uint64_t now){
 if(!size||size>32){errno=EINVAL;return -1;}
 unsigned i=(q->head+q->count)%DEX_INPUT_QUEUE_CAP;
 if(motion&&q->count){
  unsigned last=(i+DEX_INPUT_QUEUE_CAP-1)%DEX_INPUT_QUEUE_CAP;
  if(q->events[last].motion){
   /* Retain the original age so a stalled queue cannot live forever. */
   memcpy(q->events[last].data,data,size);q->events[last].size=size;q->coalesced++;return 0;
  }
 }
 if(q->count==DEX_INPUT_QUEUE_CAP){errno=ENOBUFS;return -1;}
 struct dex_input_event *e=&q->events[i];memcpy(e->data,data,size);e->size=size;e->since=now;e->motion=motion;
 if(++q->count>q->peak)q->peak=q->count;
 return 0;
}
#endif
