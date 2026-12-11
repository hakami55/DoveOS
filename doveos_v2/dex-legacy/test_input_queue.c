#include "input_queue.h"
#include <assert.h>
#include <stdio.h>
static int block,error,short_send;static unsigned used;static unsigned char received[1024];
static ssize_t fake(void *ctx,const void *p,size_t n){
 (void)ctx;if(block){errno=EAGAIN;return -1;}if(error){errno=ECONNREFUSED;return -1;}
 if(short_send)return 0;
 received[used++]=*(const unsigned char*)p;return n;
}
int main(void){
 struct dex_input_queue q={0};unsigned char x;
 block=1;
 for(unsigned i=0;i<1000;i++){x=i%200;assert(!dex_input_enqueue(&q,&x,1,1,100+i));assert(!dex_input_flush(&q,100+i,fake,NULL));}
 assert(q.count==1&&q.coalesced==999);x=201;assert(!dex_input_enqueue(&q,&x,1,0,1200));
 x=202;assert(!dex_input_enqueue(&q,&x,1,1,1201));x=203;assert(!dex_input_enqueue(&q,&x,1,0,1202));
 block=0;assert(!dex_input_flush(&q,1300,fake,NULL));assert(used==4);
 assert(received[0]==199&&received[1]==201&&received[2]==202&&received[3]==203);
 /* Release events and keys must survive wraparound and repeated stalls. */
 for(unsigned round=0;round<3;round++){
  for(unsigned i=0;i<128;i++){x=i;assert(!dex_input_enqueue(&q,&x,1,0,1400));}
  assert(dex_input_enqueue(&q,&x,1,0,1400)==-1&&errno==ENOBUFS);
  unsigned start=used;assert(!dex_input_flush(&q,1500,fake,NULL));
  for(unsigned i=0;i<128;i++)assert(received[start+i]==i);
 }
 x=9;assert(!dex_input_enqueue(&q,&x,1,1,2000));block=1;
 assert(!dex_input_enqueue(&q,&x,1,1,999999));assert(dex_input_flush(&q,1002001,fake,NULL)==-1&&errno==ETIMEDOUT);
 q=(struct dex_input_queue){0};block=0;assert(!dex_input_enqueue(&q,&x,1,0,0));error=1;
 assert(dex_input_flush(&q,1,fake,NULL)==-1&&errno==ECONNREFUSED);error=0;short_send=1;
 assert(dex_input_flush(&q,1,fake,NULL)==-1&&errno==EIO);
 puts("input queue: burst pressure, ordered clicks/releases, wraparound, bounded stall and peer failure PASS");return 0;
}
