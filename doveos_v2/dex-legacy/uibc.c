#include "uibc.h"
#include <string.h>
static void put16(uint8_t *p,unsigned n){p[0]=n>>8;p[1]=n;}
int dex_uibc_mouse_held(uint8_t out[18],unsigned event,unsigned x,unsigned y,unsigned held){
 if(x>=1920||y>=1080||event>12||event==9||event==10)return -1;
 if(event!=0&&event!=1&&event!=2&&event!=3&&event!=4)return 0;
 /* Original Mac UIBCMessage.data + UIBCMouseMessage.inputDetailData:
  * 00 00, BE total length, input type, BE detail length, point count,
  * point id, BE16 x/y. Right click uses two coincident points in Samsung's
  * exact order: id 1 first, then id 0 (UIBCDoubleMouseMessage). */
 unsigned two=event==3||event==4||(event==0&&(held&2)),n=two?18:13;
 memset(out,0,18);put16(out+2,n);
 out[4]=event==0?2:(event==1||event==3)?1:0;
 put16(out+5,n-7);out[7]=two?2:1;
 out[8]=two?1:0;
 put16(out+9,x);put16(out+11,y);
 if(two){out[13]=0;put16(out+14,x);put16(out+16,y);}
 return (int)n;
}
int dex_uibc_mouse(uint8_t out[18],unsigned event,unsigned x,unsigned y){return dex_uibc_mouse_held(out,event,x,y,0);}
