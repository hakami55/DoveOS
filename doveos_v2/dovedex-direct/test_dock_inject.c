/* Live self-test injector (ARM, runs on the dock): drives the DoveDeX input
 * window through XTest with SAFE events only -- pointer moves, one wheel
 * down/up and a Shift tap. No clicks or typing, so nothing changes on the
 * phone. Usage: dock-inject  (DISPLAY must point at the desktop). */
#include <X11/Xlib.h>
#include <stdio.h>
#include <unistd.h>
extern int XTestFakeMotionEvent(Display*,int,int,int,unsigned long);
extern int XTestFakeButtonEvent(Display*,unsigned,int,unsigned long);
extern int XTestFakeKeyEvent(Display*,unsigned,int,unsigned long);
int main(void){
 Display *d=XOpenDisplay(NULL);if(!d){puts("INJECT_NO_DISPLAY");return 2;}
 static const int path[][2]={{640,360},{760,360},{760,480},{520,480},{520,240},{640,360}};
 for(unsigned i=0;i<sizeof path/sizeof path[0];i++){
  for(int s=1;s<=10;s++){
   int x=i?path[i-1][0]+(path[i][0]-path[i-1][0])*s/10:path[0][0];
   int y=i?path[i-1][1]+(path[i][1]-path[i-1][1])*s/10:path[0][1];
   XTestFakeMotionEvent(d,0,x,y,0);XFlush(d);usleep(30000);
  }
 }
 XTestFakeButtonEvent(d,5,1,0);XTestFakeButtonEvent(d,5,0,0);XFlush(d);usleep(300000);
 XTestFakeButtonEvent(d,4,1,0);XTestFakeButtonEvent(d,4,0,0);XFlush(d);usleep(300000);
 XTestFakeKeyEvent(d,50,1,0);XFlush(d);usleep(100000);XTestFakeKeyEvent(d,50,0,0);XFlush(d);usleep(200000);
 puts("INJECT_DONE motions=60 wheel=2 key=shift");
 XCloseDisplay(d);return 0;
}
