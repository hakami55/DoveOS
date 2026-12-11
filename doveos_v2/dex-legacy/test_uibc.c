#include "uibc.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
 uint8_t p[18];
 const uint8_t move[]={0,0,0,13,2,0,6,1,0,7,127,4,55};
 assert(dex_uibc_mouse(p,0,1919,1079)==13&&!memcmp(p,move,13));
 assert(dex_uibc_mouse(p,2,100,200)==13&&p[4]==0&&p[10]==100&&p[12]==200);
 assert(dex_uibc_mouse(p,1,100,200)==13&&p[4]==1);
 /* Expected bytes reconstructed independently from the original Mac
  * UIBCDoubleMouseMessage append sequence at 0x10013f469: ids 1 then 0.
  * The first regression mistakenly assumed ids 0 then 1. */
 const uint8_t right_down[]={0,0,0,18,0,0,11,2,1,0,100,0,200,0,0,100,0,200};
 const uint8_t right_up[]={0,0,0,18,1,0,11,2,1,0,100,0,200,0,0,100,0,200};
 assert(dex_uibc_mouse(p,4,100,200)==18&&!memcmp(p,right_down,18));
 assert(dex_uibc_mouse(p,3,100,200)==18&&!memcmp(p,right_up,18));
 /* A held right click must not lose its second contact during motion. */
 const uint8_t right_move[]={0,0,0,18,2,0,11,2,1,0,110,0,210,0,0,110,0,210};
 assert(dex_uibc_mouse_held(p,0,110,210,2)==18&&!memcmp(p,right_move,18));
 assert(dex_uibc_mouse_held(p,0,110,210,0)==13&&p[7]==1);
 assert(dex_uibc_mouse_held(p,0,110,210,1)==13&&p[7]==1);
 assert(dex_uibc_mouse(p,7,100,200)==0);
 assert(dex_uibc_mouse(p,0,1920,200)<0&&dex_uibc_mouse(p,9,0,0)<0);
 puts("PASS: original Mac UIBC pointer wire layout, buttons, bounds and KMS wheel fallback");
}
