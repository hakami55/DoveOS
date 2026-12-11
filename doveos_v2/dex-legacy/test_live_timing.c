#include "live_timing.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
 uint8_t p[188]={0x47,0x41,0,0x10,0,0,1,0xe0,0,0,0x80,0x80,5,0x21,0,5,0xbf,0x21};uint64_t pts=0;
 assert(dex_video_pts(p,sizeof p,&pts)&&pts==90000);
 p[1]|=0x80;assert(!dex_video_pts(p,sizeof p,&pts));p[1]&=0x7f;
 p[3]|=0x80;assert(!dex_video_pts(p,sizeof p,&pts));p[3]&=0x7f;
 p[7]=0xc0;assert(!dex_video_pts(p,sizeof p,&pts));p[7]=0xe0;
 assert(!dex_video_pts(p,187,&pts));p[15]&=254;assert(!dex_video_pts(p,sizeof p,&pts));p[15]|=1;
 uint8_t adapted[188];memset(adapted,255,sizeof adapted);memcpy(adapted,p,4);adapted[3]=0x30;adapted[4]=7;memcpy(adapted+12,p+4,14);
 assert(dex_video_pts(adapted,sizeof adapted,&pts)&&pts==90000);adapted[4]=183;assert(!dex_video_pts(adapted,sizeof adapted,&pts));
 puts("PASS: TS video PTS fixture, adaptation offset, audio exclusion and malformed bounds");
}
