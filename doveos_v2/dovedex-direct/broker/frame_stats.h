/* Coarse CPU-visible brightness only; no image, pixel grid or frame is saved.
 * This cannot prove cache coherence or physical panel presentation. */
#include <stddef.h>
#include <stdint.h>
typedef struct {unsigned min,max,mean,count;} dove_luma_stats;
static int dove_luma_measure(const uint8_t *data,size_t bytes,unsigned width,
                             unsigned height,unsigned stride,dove_luma_stats *out){
 if(!data||!out||!width||!height||stride<width||
    (uint64_t)(height-1)*stride+width>bytes)return 0;
 unsigned sum=0;dove_luma_stats s={255,0,0,0};
 for(unsigned row=0;row<9;row++)for(unsigned col=0;col<16;col++){
  size_t y=(size_t)row*height/9,x=(size_t)col*width/16;
  unsigned value=data[y*stride+x];
  if(value<s.min)s.min=value;
  if(value>s.max)s.max=value;
  sum+=value;s.count++;
 }
 s.mean=sum/s.count;*out=s;return 1;
}
