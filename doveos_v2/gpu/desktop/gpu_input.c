#define _GNU_SOURCE
#include <arpa/inet.h>
#include <dirent.h>
#include <dlfcn.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/fb.h>
#include <linux/input.h>
#include <poll.h>
#include <pthread.h>
#include <signal.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/mount.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#include <X11/Xlib.h>
#include <X11/extensions/XTest.h>
#include <X11/extensions/Xfixes.h>
#include <X11/extensions/Xdamage.h>
#include <libyuv/convert_from_argb.h>
#include "../gpu_backend.h"
#include "../../keyboard_settings.h"
#include "../../touchpad_gesture.h"

static int W=1280,H=720;
static volatile sig_atomic_t done;
static int button_pipe[2]={-1,-1};
static volatile int raw_buttons_ready;
static void stop(int unused){(void)unused;done=1;}
static long milliseconds(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec*1000L+t.tv_nsec/1000000;}
static void *raw_buttons(void *unused){
    (void)unused;
    if(access("/sys/kernel/debug/hid",R_OK)&&mount("debugfs","/sys/kernel/debug","debugfs",0,NULL)){
        printf("PHYSICAL_BUTTON_INPUT_UNAVAILABLE mount_errno=%d\n",errno);return NULL;
    }
    DIR *d=opendir("/sys/bus/hid/devices");if(!d)return NULL;
    char path[256]={0};struct dirent *e;
    while((e=readdir(d))){
        if(strncmp(e->d_name,"0003:03F0:0B51.",15)||strlen(e->d_name)!=19)continue;
        char p[256];snprintf(p,sizeof p,"/sys/bus/hid/devices/%.19s/report_descriptor",e->d_name);
        FILE *f=fopen(p,"rb");if(!f)continue;unsigned char b[4]={0};size_t n=fread(b,1,4,f);fclose(f);
        if(n==4&&b[0]==5&&b[1]==1&&b[2]==9&&b[3]==2){
            snprintf(path,sizeof path,"/sys/kernel/debug/hid/%.19s/events",e->d_name);break;
        }
    }
    closedir(d);if(!path[0])return NULL;FILE *f=fopen(path,"r");if(!f)return NULL;
    raw_buttons_ready=1;puts("PHYSICAL_BUTTON_INPUT_READY");char line[256];
    while(!done&&fgets(line,sizeof line,f)){
        unsigned report,buttons;
        if(sscanf(line,"report (size %*u) (numbered) = %x %x",&report,&buttons)==2&&report==1){
            unsigned char b=buttons&3;if(write(button_pipe[1],&b,1)!=1)break;
        }
    }
    raw_buttons_ready=0;fclose(f);return NULL;
}
static void button(Display *d,unsigned n,int down){XTestFakeButtonEvent(d,n,down,CurrentTime);}
static void click(Display *d,unsigned n){button(d,n,1);button(d,n,0);}
static int reverse_scroll(void){
    char value[20]={0};
    FILE *file=fopen("/media/usb0/DoveOS-v2/home/scroll-direction.txt","r");
    if(!file)return 1;
    if(fgets(value,sizeof value,file))value[strcspn(value,"\r\n")]=0;
    fclose(file);
    return strcmp(value,"normal")!=0;
}
static void volume_key(unsigned code){
    static int remembered=70;
    int current=70;
    FILE *file=fopen("/media/usb0/DrMoSa/sound-volume.txt","r");
    if(file){if(fscanf(file,"%d",&current)!=1)current=70;fclose(file);}
    if(current<0||current>100)current=70;
    int next=current;
    if(code==KEY_VOLUMEUP)next=current+10;
    if(code==KEY_VOLUMEDOWN)next=current-10;
    if(code==KEY_MUTE){if(current){remembered=current;next=0;}else next=remembered;}
    if(next<0)next=0;
    if(next>100)next=100;
    char value[8];snprintf(value,sizeof value,"%d",next);
    pid_t child=fork();
    if(child==0){
        execl("/bin/sh","sh","/tmp/drmosa-usb-menu-runtime/settings.sh","sound-set",value,(char *)NULL);
        _exit(127);
    }
}
static void keyboard_chord(Display *d,int modifier,int key,int down){
    if(down){XTestFakeKeyEvent(d,modifier+8,True,CurrentTime);XTestFakeKeyEvent(d,key+8,True,CurrentTime);}
    else{XTestFakeKeyEvent(d,key+8,False,CurrentTime);XTestFakeKeyEvent(d,modifier+8,False,CurrentTime);}
}
static void keyboard_dispatch(Display *d,int action,int down){
    if(action==KEY_MUTE||action==KEY_VOLUMEUP||action==KEY_VOLUMEDOWN){if(down)volume_key((unsigned)action);return;}
    if(action==KEY_BRIGHTNESSUP||action==KEY_BRIGHTNESSDOWN){
        if(down){int value=40;FILE *f=fopen("/media/usb0/DoveOS-v2/home/display-brightness.txt","r");if(f){if(fscanf(f,"%d",&value)!=1)value=40;fclose(f);}
            value+=action==KEY_BRIGHTNESSUP?10:-10;if(value<3)value=3;if(value>100)value=100;
            char path[180];snprintf(path,sizeof path,"/media/usb0/DoveOS-v2/home/display-brightness.txt.%ld.new",(long)getpid());
            f=fopen(path,"w");if(f){fprintf(f,"%d\n",value);int bad=fflush(f)||fsync(fileno(f));bad|=fclose(f)!=0;if(!bad)rename(path,"/media/usb0/DoveOS-v2/home/display-brightness.txt");else unlink(path);}
        }return;
    }
    if(action==DOVE_KEY_SETTINGS||action==DOVE_KEY_FILES||action==DOVE_KEY_TERMINAL){
        if(down&&fork()==0){unsetenv("LD_PRELOAD");unsetenv("LD_LIBRARY_PATH");execl("/bin/sh","sh","/tmp/doveos-theme/keyboard-action.sh",action==DOVE_KEY_SETTINGS?"settings":action==DOVE_KEY_FILES?"files":"terminal",(char*)NULL);_exit(127);}return;
    }
    switch(action){
    case DOVE_KEY_ALT_TAB:keyboard_chord(d,KEY_LEFTALT,KEY_TAB,down);return;
    case DOVE_KEY_ALT_F4:keyboard_chord(d,KEY_LEFTALT,KEY_F4,down);return;
    case DOVE_KEY_COPY:keyboard_chord(d,KEY_LEFTCTRL,KEY_C,down);return;
    case DOVE_KEY_PASTE:keyboard_chord(d,KEY_LEFTCTRL,KEY_V,down);return;
    case DOVE_KEY_SELECT_ALL:keyboard_chord(d,KEY_LEFTCTRL,KEY_A,down);return;
    }
    if(action>0&&action<248)XTestFakeKeyEvent(d,(unsigned)action+8,down,CurrentTime);
}
int main(int argc,char **argv){
    if(argc>1&&!strcmp(argv[1],"--check")){puts("DOVEOS_X11_BRIDGE_CHECK_OK");return 0;}
    sigset_t allowed_signals;sigemptyset(&allowed_signals);sigprocmask(SIG_SETMASK,&allowed_signals,NULL);
    setvbuf(stdout,NULL,_IONBF,0);signal(SIGTERM,stop);signal(SIGINT,stop);signal(SIGCHLD,SIG_IGN);
    Display *display=NULL;
    for(int attempt=0;attempt<50&&!display;attempt++){
        display=XOpenDisplay(":7");
        if(!display)usleep(100000);
    }
    if(!display){puts("X11_UNAVAILABLE");return 1;}
    if(argc>1&&!strcmp(argv[1],"--cursor-check")){
        XFixesCursorImage *c=XFixesGetCursorImage(display);unsigned visible=0;
        if(c){for(unsigned i=0;i<c->width*c->height;i++)if((uint32_t)c->pixels[i]>>24)visible++;
            printf("CURSOR x=%d y=%d width=%u height=%u visible_pixels=%u\n",c->x,c->y,c->width,c->height,visible);XFree(c);}
        else puts("CURSOR_IMAGE_UNAVAILABLE");
        XCloseDisplay(display);return 0;
    }
    W=DisplayWidth(display,DefaultScreen(display));H=DisplayHeight(display,DefaultScreen(display));
    /* Xephyr renders its normal software cursor. */
    XSync(display,False);
    int event,error,major,minor;if(!XTestQueryExtension(display,&event,&error,&major,&minor)){puts("XTEST_UNAVAILABLE");return 2;}
    /* JWM grabs the server while drawing resize outlines. Input and cursor
       queries must still run, otherwise the button release cannot reach JWM. */
    XTestGrabControl(display,True);
    XSync(display,False);
    puts("XTEST_SERVER_GRAB_BYPASS_READY");
    puts("DOVE_TOUCHPAD_HOLD_DRAG_V1");
    struct pollfd fds[4]={{open("/dev/input/event1",O_RDONLY|O_NONBLOCK|O_CLOEXEC),POLLIN,0},
                        {open("/dev/input/event2",O_RDONLY|O_NONBLOCK|O_CLOEXEC),POLLIN,0},{-1,POLLIN,0},{-1,POLLIN,0}};
#ifdef CLICKPAD_RAM_TRIAL
    int trial_sock=socket(AF_INET,SOCK_DGRAM|SOCK_NONBLOCK|SOCK_CLOEXEC,0);
    struct sockaddr_in trial_addr={.sin_family=AF_INET,.sin_port=htons(18829),
                                  .sin_addr={.s_addr=htonl(INADDR_LOOPBACK)}};
    if(trial_sock<0 || bind(trial_sock,(struct sockaddr*)&trial_addr,sizeof trial_addr)){puts("CLICKPAD_TRIAL_SOCKET_FAILED");return 11;}
    fds[3].fd=trial_sock;
    long trial_seen=0;int trial_live=0,trial_button=0;unsigned trial_seq=0;
    puts("CLICKPAD_TRIAL_LISTENING right_zone=x>=2302,y>=1265");
#else
    const int trial_live=0;
#endif
    pthread_t hid;if(!pipe(button_pipe)){fcntl(button_pipe[0],F_SETFL,O_NONBLOCK);fcntl(button_pipe[1],F_SETFL,O_NONBLOCK);
        fds[2].fd=button_pipe[0];if(!pthread_create(&hid,NULL,raw_buttons,NULL))pthread_detach(hid);}
    DovePad touch={0};
    int ctrl=0,alt=0;unsigned char buttons=0;
    unsigned char modifiers[KEY_MAX+1]={0};int key_routes[KEY_MAX+1]={0};
    DoveKeyboard keyboard=dove_keyboard_load();long next_keyboard_check=0;
    long deadline=argc>1?milliseconds()+atoi(argv[1])*1000L:0;
    int scroll_reversed=reverse_scroll();long next_scroll_check=milliseconds()+5000;
    XTestFakeMotionEvent(display,-1,W/2,H/2,CurrentTime);XFlush(display);
    puts("DOVEOS_GPU_INPUT_READY keyboard=1 touchpad=1 resolution=1280x720");
    while(!done&&access("/tmp/doveos-v2-stop",F_OK)&&(!deadline||milliseconds()<deadline)){
        if(milliseconds()>=next_keyboard_check){keyboard=dove_keyboard_load();next_keyboard_check=milliseconds()+1000;}
        poll(fds,4,2);
#ifdef CLICKPAD_RAM_TRIAL
        if(fds[3].revents&POLLIN){unsigned char p[12];ssize_t n;
            while((n=recv(trial_sock,p,sizeof p,MSG_TRUNC))>0){
                if(n!=12||p[0]!=0x43||p[1]!=0x50||p[2]!=1||p[3]>1)continue;
                unsigned seq=p[4]|((unsigned)p[5]<<8)|((unsigned)p[6]<<16)|((unsigned)p[7]<<24);
                unsigned x=p[8]|((unsigned)p[9]<<8),y=p[10]|((unsigned)p[11]<<8);
                if(x>2877||y>1620||(trial_live&&seq<=trial_seq))continue;
                trial_seq=seq;trial_seen=milliseconds();
                if(!trial_live){if(buttons&1)button(display,1,0);if(buttons&2)button(display,3,0);puts("CLICKPAD_TRIAL_ACTIVE");trial_live=1;}
                int next=p[3]?(trial_button?trial_button:(x>=2302&&y>=1265?3:1)):0;
                if(next!=trial_button){
                    if(trial_button)button(display,(unsigned)trial_button,0);
                    if(next)button(display,(unsigned)next,1);
                    printf("CLICKPAD_TRIAL_BUTTON button=%d x=%u y=%u\n",next,x,y);
                    trial_button=next;
                }
                if(p[3])touch.physical=1;
            }
        }
        if(trial_live&&milliseconds()-trial_seen>250){
            if(trial_button)button(display,(unsigned)trial_button,0);
            trial_button=0;trial_live=0;touch.physical=1;puts("CLICKPAD_TRIAL_EXPIRED_ORIGINAL_BUTTONS_RESTORED");
        }
#endif
        if(fds[2].revents&POLLIN){unsigned char state;while(read(fds[2].fd,&state,1)==1){
            unsigned changed=buttons^state;if(!trial_live){if(changed&1)button(display,1,(state&1)!=0);if(changed&2)button(display,3,(state&2)!=0);}
            if(state)touch.physical=1;
            buttons=state;}}
#ifdef CLICKPAD_RAM_TRIAL
        dove_pad_hold(&touch,trial_live?trial_button:buttons,milliseconds());
#else
        dove_pad_hold(&touch,buttons,milliseconds());
#endif
        for(int device=0;device<2;device++)if(fds[device].revents&POLLIN){
            struct input_event ev;
            while(read(fds[device].fd,&ev,sizeof ev)==sizeof ev){
                if(!device&&ev.type==EV_KEY){
                    if(ev.code==KEY_LEFTCTRL||ev.code==KEY_RIGHTCTRL)ctrl=ev.value!=0;
                    if(ev.code==KEY_LEFTALT||ev.code==KEY_RIGHTALT)alt=ev.value!=0;
                    if(ev.code==KEY_BACKSPACE&&ev.value&&ctrl&&alt){done=1;break;}
                    if(ev.code>KEY_MAX||ev.value==2)continue;
                    modifiers[ev.code]=ev.value!=0;
                    int modified=modifiers[KEY_LEFTCTRL]||modifiers[KEY_RIGHTCTRL]||modifiers[KEY_LEFTALT]||modifiers[KEY_RIGHTALT]||modifiers[KEY_LEFTSHIFT]||modifiers[KEY_RIGHTSHIFT]||modifiers[KEY_LEFTMETA]||modifiers[KEY_RIGHTMETA];
                    if(ev.value==1)key_routes[ev.code]=dove_keyboard_action(&keyboard,ev.code,modified);
                    int action=key_routes[ev.code]?key_routes[ev.code]:ev.code;
                    keyboard_dispatch(display,action,ev.value!=0);
                    if(!ev.value)key_routes[ev.code]=0;
                }else if(device){
                    if(!trial_live&&!raw_buttons_ready&&ev.type==EV_KEY&&(ev.code==BTN_LEFT||ev.code==BTN_RIGHT)){
                        unsigned bit=ev.code==BTN_LEFT?1:2;
                        if(ev.value)buttons|=bit;else buttons&=(unsigned char)~bit;
                        button(display,ev.code==BTN_LEFT?1:3,ev.value!=0);
                        dove_pad_hold(&touch,buttons,milliseconds());
                    }
                    DovePadOutput motion=dove_pad_event(&touch,ev.type,ev.code,ev.value,milliseconds(),scroll_reversed);
                    if(motion.x||motion.y)XTestFakeRelativeMotionEvent(display,motion.x,motion.y,CurrentTime);
                    if(motion.tap)click(display,(unsigned)motion.tap);
                    while(motion.wheel){click(display,motion.wheel>0?4:5);motion.wheel+=motion.wheel>0?-1:1;}
                }
            }
        }
        XFlush(display);
        if(milliseconds()>=next_scroll_check){scroll_reversed=reverse_scroll();next_scroll_check=milliseconds()+5000;}
    }

#ifdef CLICKPAD_RAM_TRIAL
    if(trial_button){button(display,(unsigned)trial_button,0);XFlush(display);}
    close(trial_sock);
#endif
    XCloseDisplay(display);puts("DOVEOS_GPU_INPUT_STOP");return 0;
}
