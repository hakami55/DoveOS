#ifndef DEX_LIVE_PACKET_H
#define DEX_LIVE_PACKET_H
#include <stdint.h>
#include <stddef.h>
/* Samsung sends separate, duplicate-PTS filler PES packets. Filler carries
 * no picture/configuration data; never discard a mixed or unknown packet. */
static inline int dex_h264_filler_packet(const uint8_t *p,size_t n){
 int found=0;if(!p||n<5)return 0;
 size_t first=0;while(first<n&&p[first]==0)first++;
 if(first<2||first>=n||p[first]!=1)return 0;
 for(size_t i=0;i+3<n;i++)if(!p[i]&&!p[i+1]&&p[i+2]==1){
  unsigned h=p[i+3];if((h&0x80)||(h&31)!=12)return 0;found=1;i+=3;
 }
 return found;
}
#endif
