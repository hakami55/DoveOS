/* SPDX-License-Identifier: GPL-2.0-or-later
 * Local pointer for wireless DeX: the phone draws no pointer for UIBC
 * touch-style mouse events (owner, live 7 Nov 2026). Same fb0 overlay method,
 * format checks and fallback arrow pixels as the accepted dex-legacy cursor.h,
 * without GTK. Only cursor pixels are written; hardware video is untouched.
 * The pointer follows the dock touchpad locally, so it has no video delay.
 */
#ifndef DOVEDEX_CURSOR_FB_H
#define DOVEDEX_CURSOR_FB_H
#include <linux/fb.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <fcntl.h>
#include <errno.h>
#include <stdint.h>
#include <stdio.h>
#include <unistd.h>
static const char *const dd_arrow[]={
 "#","##","#.#","#..#","#...#","#....#","#.....#","#......#",
 "#.......#","#........#","#.........#","#..........#","#......#####",
 "#...#..#","#..##..#","#.# #...#","##  #...#","#    #...#",
 "     #...#","      #.#","       #"};
enum{DD_ARROW_H=21,DD_ARROW_W=13};
static int dd_cursor_fd=-1,dd_cursor_tried,dd_cursor_drawn,dd_cursor_x,dd_cursor_y;
static uint32_t *dd_cursor_fb;
static unsigned long dd_cursor_moves;
static void dd_cursor_open(void){
 if(dd_cursor_tried)return;dd_cursor_tried=1;
 struct fb_var_screeninfo v={0};struct fb_fix_screeninfo f={0};
 dd_cursor_fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);
 if(dd_cursor_fd<0||ioctl(dd_cursor_fd,FBIOGET_VSCREENINFO,&v)||ioctl(dd_cursor_fd,FBIOGET_FSCREENINFO,&f)||
    v.xres!=1280||v.yres!=720||v.bits_per_pixel!=32||f.line_length!=5120||f.smem_len<1280*720*4||
    v.xoffset||v.yoffset||v.red.offset!=16||v.green.offset!=8||v.blue.offset!=0||v.transp.offset!=24||
    v.red.length!=8||v.green.length!=8||v.blue.length!=8||v.transp.length!=8){
  fprintf(stderr,"DOVEDEX_CURSOR_FRAMEBUFFER_UNAVAILABLE errno=%d\n",errno);
  if(dd_cursor_fd>=0)close(dd_cursor_fd);dd_cursor_fd=-1;return;}
 void *map=mmap(NULL,1280*720*4,PROT_READ|PROT_WRITE,MAP_SHARED,dd_cursor_fd,0);
 if(map==MAP_FAILED){fprintf(stderr,"DOVEDEX_CURSOR_MAP_FAILED errno=%d\n",errno);close(dd_cursor_fd);dd_cursor_fd=-1;return;}
 dd_cursor_fb=map;fputs("DOVEDEX_CURSOR_OVERLAY_READY size=1280x720\n",stderr);
}
static void dd_cursor_clear(void){
 if(!dd_cursor_fb||!dd_cursor_drawn)return;
 for(int y=0;y<DD_ARROW_H;y++)for(int x=0;x<DD_ARROW_W;x++){
  int px=dd_cursor_x+x,py=dd_cursor_y+y;if(px>=0&&px<1280&&py>=0&&py<720)dd_cursor_fb[py*1280+px]=0;}
 dd_cursor_drawn=0;
}
/* x,y in 1280x720 screen space; hotspot is the arrow tip (0,0). */
static void dd_cursor_move(int x,int y){
 dd_cursor_open();if(!dd_cursor_fb)return;
 if(dd_cursor_drawn&&x==dd_cursor_x&&y==dd_cursor_y)return;
 dd_cursor_clear();dd_cursor_x=x;dd_cursor_y=y;
 for(int r=0;r<DD_ARROW_H;r++)for(int c=0;dd_arrow[r][c];c++){
  char k=dd_arrow[r][c];if(k==' ')continue;
  int px=x+c,py=y+r;if(px<0||px>=1280||py<0||py>=720)continue;
  dd_cursor_fb[py*1280+px]=k=='#'?0xff101010u:0xffffffffu;
 }
 __sync_synchronize();dd_cursor_drawn=1;dd_cursor_moves++;
}
/* display_owned: clear only while the DeX decoder still owns the display;
 * after release the broker has already restored the desktop framebuffer. */
static void dd_cursor_close(int display_owned){
 if(display_owned)dd_cursor_clear();
 if(dd_cursor_fb)munmap(dd_cursor_fb,1280*720*4);dd_cursor_fb=NULL;
 if(dd_cursor_fd>=0)close(dd_cursor_fd);dd_cursor_fd=-1;
 if(dd_cursor_tried)fprintf(stderr,"DOVEDEX_CURSOR_CLOSED moves=%lu\n",dd_cursor_moves);
}
#endif
