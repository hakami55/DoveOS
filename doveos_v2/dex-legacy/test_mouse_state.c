#include "mouse_state.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned events[16],count;
static void emit(unsigned action,void *unused){(void)unused;assert(count<16);events[count++]=action;}
static void expect(const unsigned *want,unsigned n){assert(count==n&&!memcmp(events,want,n*sizeof *want));count=0;}
int main(void){
 struct dex_mouse_state s={0};
 /* Normal right gesture and later left click, with GDK's pre-event masks. */
 dex_mouse_button(&s,3,1,0,emit,0);dex_mouse_sync(&s,2,emit,0);
 dex_mouse_button(&s,3,0,2,emit,0);dex_mouse_button(&s,1,1,0,emit,0);
 dex_mouse_button(&s,1,0,1,emit,0);
 const unsigned normal[]={4,3,2,1};expect(normal,4);assert(!s.held);
 /* Dropped right-up is repaired before a subsequent left press. */
 dex_mouse_button(&s,3,1,0,emit,0);dex_mouse_button(&s,1,1,0,emit,0);
 dex_mouse_button(&s,1,0,1,emit,0);expect(normal,4);assert(!s.held);
 /* Motion after a missed up repairs state once; focus loss is idempotent. */
 dex_mouse_button(&s,3,1,0,emit,0);dex_mouse_sync(&s,0,emit,0);dex_mouse_release(&s,emit,0);
 const unsigned right[]={4,3};expect(right,2);
 /* Ordinary left drag stays held, and duplicate held presses are ignored. */
 dex_mouse_button(&s,1,1,0,emit,0);dex_mouse_sync(&s,1,emit,0);
 dex_mouse_button(&s,1,1,1,emit,0);assert(s.held==1);dex_mouse_release(&s,emit,0);
 const unsigned left[]={2,1};expect(left,2);
 /* Middle buttons and unrelated physical bits do not disturb right state. */
 dex_mouse_button(&s,3,1,0,emit,0);dex_mouse_button(&s,2,1,2,emit,0);
 dex_mouse_sync(&s,6,emit,0);dex_mouse_release(&s,emit,0);
 const unsigned middle[]={4,6,3,5};expect(middle,4);
 for(unsigned i=0;i<100;i++){
  dex_mouse_button(&s,3,1,0,emit,0);dex_mouse_button(&s,3,0,2,emit,0);
  dex_mouse_button(&s,1,1,0,emit,0);dex_mouse_button(&s,1,0,1,emit,0);expect(normal,4);
 }
 puts("PASS: right/left cycles, lost releases, drag, middle and focus cleanup");
}
