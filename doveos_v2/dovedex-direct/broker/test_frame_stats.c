#include <assert.h>
#include <stdio.h>
#include <string.h>
#include "frame_stats.h"
int main(void){
 uint8_t frame[40*18];dove_luma_stats s;
 memset(frame,16,sizeof frame);
 assert(dove_luma_measure(frame,sizeof frame,32,18,40,&s));
 assert(s.min==16&&s.max==16&&s.mean==16&&s.count==144);
 for(unsigned y=0;y<18;y++)for(unsigned x=16;x<32;x++)frame[y*40+x]=235;
 assert(dove_luma_measure(frame,sizeof frame,32,18,40,&s));
 assert(s.min==16&&s.max==235&&s.mean>100&&s.mean<150);
 assert(!dove_luma_measure(frame,32,32,18,40,&s));
 assert(!dove_luma_measure(frame,sizeof frame,32,18,31,&s));
 assert(!dove_luma_measure(frame,sizeof frame,0,18,40,&s));
 assert(!dove_luma_measure(NULL,sizeof frame,32,18,40,&s));
 puts("PASS bounded coarse luma statistics");return 0;
}
