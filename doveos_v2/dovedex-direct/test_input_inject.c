/* Host-side XTest injector for test_input_x11.py (offline; no dock). */
#include <X11/Xlib.h>
#include <stdio.h>
#include <unistd.h>
extern int XTestFakeMotionEvent(Display*,int,int,int,unsigned long);
extern int XTestFakeButtonEvent(Display*,unsigned,int,unsigned long);
extern int XTestFakeKeyEvent(Display*,unsigned,int,unsigned long);
static Display *d;
static void flush(void){XFlush(d);usleep(60000);}
static void key(unsigned k,int down){XTestFakeKeyEvent(d,k,down,0);flush();}
int main(void){
 d=XOpenDisplay(NULL);if(!d)return 2;
 XTestFakeMotionEvent(d,0,640,360,0);flush();
 XTestFakeButtonEvent(d,1,1,0);flush();XTestFakeButtonEvent(d,1,0,0);flush();
 XTestFakeButtonEvent(d,3,1,0);flush();XTestFakeButtonEvent(d,3,0,0);flush();
 XTestFakeButtonEvent(d,4,1,0);flush();XTestFakeButtonEvent(d,4,0,0);flush();
 key(38,1);key(38,0);          /* a: Linux 30 */
 key(111,1);key(111,0);        /* Up: Linux 103 */
 key(37,1);key(64,1);key(50,1);key(24,1);   /* Ctrl+Alt+Shift+Q ends */
 key(24,0);key(50,0);key(64,0);key(37,0);
 XCloseDisplay(d);return 0;
}
