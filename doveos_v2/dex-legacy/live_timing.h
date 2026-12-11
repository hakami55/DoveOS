#ifndef DEX_LIVE_TIMING_H
#define DEX_LIVE_TIMING_H
#include <stdint.h>
#include <stddef.h>
/* Read a video PES PTS from one MPEG-TS packet; never inspect video pixels. */
static inline int dex_video_pts(const uint8_t *p,size_t n,uint64_t *pts){
 if(n!=188||p[0]!=0x47||(p[1]&0x80)||!(p[1]&0x40)||(p[3]&0xc0)||!(p[3]&0x10))return 0;
 size_t at=4;if(p[3]&0x20){at+=1+p[4];if(at>188)return 0;}
 if(at+14>188||p[at]||p[at+1]||p[at+2]!=1||(p[at+3]&0xf0)!=0xe0||!(p[at+7]&0x80)||p[at+8]<5)return 0;
 p+=at+9;if((p[0]&0xe0)!=0x20||!(p[0]&1)||!(p[2]&1)||!(p[4]&1))return 0;
 *pts=((uint64_t)(p[0]&14)<<29)|((uint64_t)p[1]<<22)|((uint64_t)(p[2]&254)<<14)|((uint64_t)p[3]<<7)|(p[4]>>1);return 1;
}
#endif
