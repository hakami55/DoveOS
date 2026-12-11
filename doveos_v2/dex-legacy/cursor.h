/* SPDX-License-Identifier: GPL-2.0-or-later
 * Samsung selects the shape over KMS; motion stays on the local fb0 plane.
 * Only cursor pixels are copied. Hardware video buffers are untouched.
 */
struct cursor_definition {const char *name;GdkCursorType fallback;};
static const struct cursor_definition cursor_definitions[]={
 {"left_ptr",GDK_LEFT_PTR},{"context-menu",GDK_LEFT_PTR},
 {"hand2",GDK_HAND2},{"question_arrow",GDK_QUESTION_ARROW},
 {"watch",GDK_WATCH},{"left_ptr",GDK_LEFT_PTR},
 {"cell",GDK_PLUS},{"crosshair",GDK_CROSSHAIR},
 {"xterm",GDK_XTERM},{"vertical-text",GDK_XTERM},
 {"alias",GDK_LEFT_PTR},{"copy",GDK_LEFT_PTR},
 {"not-allowed",GDK_X_CURSOR},{"fleur",GDK_FLEUR},
 {"sb_h_double_arrow",GDK_SB_H_DOUBLE_ARROW},{"sb_v_double_arrow",GDK_SB_V_DOUBLE_ARROW},
 {"fd_double_arrow",GDK_BOTTOM_LEFT_CORNER},{"bd_double_arrow",GDK_BOTTOM_RIGHT_CORNER},
 {"zoom-in",GDK_PLUS},{"zoom-out",GDK_CIRCLE},
 {"openhand",GDK_HAND1},{"closedhand",GDK_HAND2}
};
struct cursor_asset {GdkPixbuf *image;int hot_x,hot_y,attempted,themed;};
static struct cursor_asset cursor_assets[G_N_ELEMENTS(cursor_definitions)];
static int cursor_fd=-1,cursor_attempted,cursor_x,cursor_y,cursor_drawn,cursor_w,cursor_h;
static unsigned cursor_moves,cursor_type=1000,cursor_rendered_type=~0u;
static uint32_t *cursor_fb;
static const char *cursor_arrow[]={
 "#","##","#.#","#..#","#...#","#....#","#.....#","#......#",
 "#.......#","#........#","#.........#","#..........#","#......#####",
 "#...#..#","#..##..#","#.# #...#","##  #...#","#    #...#",
 "     #...#","      #.#","       #"};
static unsigned cursor_index(unsigned id){
 switch(id){case 10121:case 10126:id=1000;break;case 10122:id=1014;break;
 case 10123:id=1015;break;case 10124:id=1017;break;case 10125:id=1016;break;}
 return id>=1000&&id<=1021?id-1000:0;
}
static int cursor_hotspot(GdkPixbuf *p,const char *key,int limit){
 const char *v=gdk_pixbuf_get_option(p,key);if(!v)return 0;char *end;
 long n=strtol(v,&end,10);return *v&&!*end&&n>=0&&n<limit?(int)n:0;
}
static struct cursor_asset *cursor_asset(unsigned index){
 struct cursor_asset *a=&cursor_assets[index];if(a->attempted)return a;a->attempted=1;
 GdkCursor *c=gdk_cursor_new_from_name(gdk_display_get_default(),cursor_definitions[index].name);
 if(c){a->image=gdk_cursor_get_image(c);gdk_cursor_unref(c);}
 if(!a->image){c=gdk_cursor_new(cursor_definitions[index].fallback);
  if(c){a->image=gdk_cursor_get_image(c);gdk_cursor_unref(c);}}
 if(a->image){int w=gdk_pixbuf_get_width(a->image),h=gdk_pixbuf_get_height(a->image);
  if(w<1||h<1||w>64||h>64||gdk_pixbuf_get_bits_per_sample(a->image)!=8){g_object_unref(a->image);a->image=NULL;}
  else {a->hot_x=cursor_hotspot(a->image,"x_hot",w);a->hot_y=cursor_hotspot(a->image,"y_hot",h);a->themed=1;}}
 if(!a->image){
  /* A failed lookup must not leave the user without a pointer. */
  a->image=gdk_pixbuf_new(GDK_COLORSPACE_RGB,TRUE,8,13,21);if(!a->image)return a;
  gdk_pixbuf_fill(a->image,0);guchar *p=gdk_pixbuf_get_pixels(a->image);int stride=gdk_pixbuf_get_rowstride(a->image);
  for(int y=0;y<21;y++)for(int x=0;cursor_arrow[y][x];x++)if(cursor_arrow[y][x]!=' '){
   guchar *q=p+y*stride+x*4;q[0]=q[1]=q[2]=cursor_arrow[y][x]=='#'?16:255;q[3]=255;}
 }
 return a;
}
static void cursor_clear(void){
 if(!cursor_fb||!cursor_drawn)return;
 for(int y=0;y<cursor_h;y++)for(int x=0;x<cursor_w;x++){
  int px=cursor_x+x,py=cursor_y+y;if(px>=0&&px<1280&&py>=0&&py<720)cursor_fb[py*1280+px]=0;}
 cursor_drawn=0;
}
static void cursor_close(void){
 cursor_clear();if(cursor_fb)munmap(cursor_fb,1280*720*4);cursor_fb=NULL;
 if(cursor_fd>=0)close(cursor_fd);cursor_fd=-1;
 for(unsigned i=0;i<G_N_ELEMENTS(cursor_assets);i++)if(cursor_assets[i].image){g_object_unref(cursor_assets[i].image);cursor_assets[i].image=NULL;}
 if(cursor_attempted)printf("DEX_LEGACY_CURSOR_CLOSED moves=%u\n",cursor_moves);
}
static void cursor_update(void){
 if(!cursor_attempted){
  cursor_attempted=1;struct fb_var_screeninfo v={0};struct fb_fix_screeninfo f={0};
  cursor_fd=open("/dev/fb0",O_RDWR|O_CLOEXEC);
  if(cursor_fd<0||ioctl(cursor_fd,FBIOGET_VSCREENINFO,&v)||ioctl(cursor_fd,FBIOGET_FSCREENINFO,&f)||
     v.xres!=1280||v.yres!=720||v.bits_per_pixel!=32||f.line_length!=5120||f.smem_len<1280*720*4||
     v.xoffset||v.yoffset||v.red.offset!=16||v.green.offset!=8||v.blue.offset!=0||v.transp.offset!=24||
     v.red.length!=8||v.green.length!=8||v.blue.length!=8||v.transp.length!=8){
   fprintf(stderr,"DEX_LEGACY_CURSOR_FRAMEBUFFER_UNAVAILABLE errno=%d\n",errno);
   if(cursor_fd>=0)close(cursor_fd);cursor_fd=-1;return;}
  void *map=mmap(NULL,1280*720*4,PROT_READ|PROT_WRITE,MAP_SHARED,cursor_fd,0);
  if(map==MAP_FAILED){fprintf(stderr,"DEX_LEGACY_CURSOR_MAP_FAILED errno=%d\n",errno);close(cursor_fd);cursor_fd=-1;return;}
  cursor_fb=map;puts("DEX_LEGACY_CURSOR_OVERLAY_READY size=1280x720");fflush(stdout);
 }
 if(!cursor_fb)return;
 FILE *state=fopen("/tmp/dex-legacy-native/cursor.state","r");
 if(state){unsigned id,dark;char extra;int n=fscanf(state,"%u %u %c",&id,&dark,&extra);fclose(state);
  if(n==2&&id<=65535&&dark<=1)cursor_type=id;}
 if(!cursor_type){cursor_clear();cursor_rendered_type=0;return;}
 unsigned index=cursor_index(cursor_type);struct cursor_asset *a=cursor_asset(index);if(!a->image)return;
 gint x,y;gdk_window_get_pointer(area->window,&x,&y,NULL);
 int px=CLAMP((int)((x-view_x)*1280.0/MAX(view_w,1)),0,1279)-a->hot_x;
 int py=CLAMP((int)((y-view_y)*720.0/MAX(view_h,1)),0,719)-a->hot_y;
 if(cursor_drawn&&px==cursor_x&&py==cursor_y&&cursor_type==cursor_rendered_type)return;
 cursor_clear();cursor_x=px;cursor_y=py;cursor_w=gdk_pixbuf_get_width(a->image);cursor_h=gdk_pixbuf_get_height(a->image);
 if(cursor_type!=cursor_rendered_type){
  printf("DEX_LEGACY_CURSOR_SHAPE id=%u name=%s image=%dx%d hotspot=%d,%d source=%s\n",cursor_type,cursor_definitions[index].name,cursor_w,cursor_h,a->hot_x,a->hot_y,a->themed?"theme":"fallback");fflush(stdout);}
 cursor_rendered_type=cursor_type;
 guchar *p=gdk_pixbuf_get_pixels(a->image);int stride=gdk_pixbuf_get_rowstride(a->image),channels=gdk_pixbuf_get_n_channels(a->image);
 int alpha=gdk_pixbuf_get_has_alpha(a->image);
 for(int cy=0;cy<cursor_h;cy++)for(int cx=0;cx<cursor_w;cx++){
  int dx=px+cx,dy=py+cy;if(dx<0||dx>=1280||dy<0||dy>=720)continue;
  const guchar *q=p+cy*stride+cx*channels;unsigned opacity=alpha?q[3]:255;
  if(opacity)cursor_fb[dy*1280+dx]=(opacity<<24)|(q[0]<<16)|(q[1]<<8)|q[2];
 }
 __sync_synchronize();cursor_drawn=1;cursor_moves++;
}
static int cursor_check(void){
 int failed=0;
 for(unsigned i=0;i<G_N_ELEMENTS(cursor_assets);i++){
  struct cursor_asset *a=cursor_asset(i);int w=a->image?gdk_pixbuf_get_width(a->image):0,h=a->image?gdk_pixbuf_get_height(a->image):0;
  printf("CURSOR_CHECK id=%u name=%s image=%dx%d hotspot=%d,%d source=%s\n",i+1000,cursor_definitions[i].name,w,h,a->hot_x,a->hot_y,a->themed?"theme":"fallback");
  if((i==0||i==2||i==8||(i>=14&&i<=17))&&!a->themed)failed=1;
 }
 cursor_close();return failed?2:0;
}
