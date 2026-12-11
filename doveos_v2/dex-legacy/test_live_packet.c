#include "live_packet.h"
#include <assert.h>
#include <stdio.h>
int main(void){
 const uint8_t filler[]={0,0,0,1,12,255,255,128};
 const uint8_t slice[]={0,0,1,1,128},sps[]={0,0,1,7,128},eos[]={0,0,1,10,128};
 const uint8_t mixed[]={0,0,1,12,128,0,0,1,1,128};
 assert(dex_h264_filler_packet(filler,sizeof filler));
 assert(!dex_h264_filler_packet(slice,sizeof slice)&&!dex_h264_filler_packet(sps,sizeof sps));
 assert(!dex_h264_filler_packet(eos,sizeof eos)&&!dex_h264_filler_packet(mixed,sizeof mixed));
 for(size_t n=0;n<5;n++)assert(!dex_h264_filler_packet(filler,n));
 puts("PASS: separate H.264 filler recognized; picture, SPS, EOS, mixed and truncated packets retained");return 0;
}
