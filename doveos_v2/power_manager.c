#define _GNU_SOURCE
#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <linux/input.h>
#include <poll.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/file.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
#include "power_settings.h"
#include "battery_state.h"
static volatile sig_atomic_t stopping;
static void stop(int sig){(void)sig;stopping=1;}
static double mono(void){struct timespec t;clock_gettime(CLOCK_MONOTONIC,&t);return t.tv_sec+t.tv_nsec/1e9;}
static int display(int mode){
 if(!mode){unlink("/tmp/doveos-screen-blank");unlink("/tmp/doveos-screen-dim");return 0;}
 const char *path=mode==2?"/tmp/doveos-screen-blank":"/tmp/doveos-screen-dim";
 char temp[90];snprintf(temp,sizeof temp,"%s.tmp",path);
 FILE *f=fopen(temp,"w");if(!f)return -1;
 /* A stale request expires even if the power manager crashes. */
 fprintf(f,"%.3f\n",mono()+2);if(fclose(f)||rename(temp,path))return -1;
 /* Publish the new request before removing the previous one. In particular,
    dim -> off must not briefly expose the normal brightness. */
 unlink(mode==2?"/tmp/doveos-screen-dim":"/tmp/doveos-screen-blank");return 0;
}
static void state(const char *message){
 static char previous[200];
 if(!strcmp(previous,message)&&!access("/tmp/doveos-power-status",F_OK))return;
 FILE *f=fopen("/tmp/doveos-power-status.tmp","w");if(!f)return;
 fprintf(f,"%s\n",message);if(fclose(f)||rename("/tmp/doveos-power-status.tmp","/tmp/doveos-power-status"))return;
 snprintf(previous,sizeof previous,"%s",message);
}
/* Settings are atomically renamed by the UI. Check their identity once a
   second; do not reopen the USB file on every input poll. */
static DovePower settings(void){
 static DovePower cached;static struct stat previous;static int loaded,present;
 struct stat current;int exists=!stat(DOVE_POWER_FILE,&current);
 if(!loaded||exists!=present||(exists&&(current.st_dev!=previous.st_dev||current.st_ino!=previous.st_ino||current.st_size!=previous.st_size||current.st_mtime!=previous.st_mtime||current.st_ctime!=previous.st_ctime))){
  cached=dove_power_load();loaded=1;present=exists;if(exists)previous=current;
 }
 return cached;
}
#define CPUFREQ "/sys/devices/system/cpu/cpu0/cpufreq/"
static int write_sysfs(const char *path,const char *value){
 FILE *f=fopen(path,"w");if(!f)return -1;
 int failed=fprintf(f,"%s\n",value)<0;if(fclose(f))failed=1;return failed?-1:0;
}
/* Every core has its OWN cpufreq policy on this kernel (related_cpus=0 and 1)
   and the shared clock follows the highest one: on 2026-11-09 capping cpu0
   alone left cpuinfo_cur_freq at 1099985 kHz; capping cpu0 and cpu1 gave
   899977. So write each online core's file, only when it differs (a core that
   returns from hotplug comes back at its defaults). Result is cpu0's. */
static int write_cpus(const char *file,const char *value){
 int result=-1;
 for(int cpu=0;cpu<8;cpu++){
  char path[96],now[32]={0};snprintf(path,sizeof path,"/sys/devices/system/cpu/cpu%d/cpufreq/%s",cpu,file);
  FILE *f=fopen(path,"r");if(!f){if(cpu==0)return -1;continue;}
  if(fscanf(f,"%31s",now)!=1){now[0]=0;}
  fclose(f);
  int rc=strcmp(now,value)?write_sysfs(path,value):0;
  if(cpu==0)result=rc;
 }
 return result;
}
/* Governor policy. 0 restores the governor found at startup (performance);
   1 selects the driver's existing ondemand policy, which still permits the
   full clock range. CPU hotplug is never touched here. */
static void idle_cpu(int ondemand){
 static int initialized,available,changed;static char original[32];
 if(!initialized){
  initialized=1;FILE *f=fopen(CPUFREQ "scaling_governor","r");
  if(f){if(fscanf(f,"%31s",original)==1&&!strcmp(original,"performance"))available=1;fclose(f);}
  f=fopen(CPUFREQ "scaling_available_governors","r");char line[160]={0};
  if(f){if(!fgets(line,sizeof line,f))line[0]=0;fclose(f);}
  if(!strstr(line,"ondemand"))available=0;
 }
 static double recheck;
 if(!available)return;
 if(ondemand==changed){
  /* While active, re-apply every 5 s for a core back from hotplug. */
  if(changed&&mono()>=recheck){recheck=mono()+5;write_cpus("scaling_governor","ondemand");}
  return;
 }
 if(!write_cpus("scaling_governor",ondemand?"ondemand":original)){changed=ondemand;recheck=mono()+5;}
}
/* Clock cap while the screen is off. The Realtek driver exposes no
   scaling_available_frequencies; its stats table lists the real steps
   (289997 ... 1099998 kHz on this dock). Pick the lowest step of at least
   500 MHz so background services stay responsive, and restore the original
   limit on wake or exit. Nothing is written when the table is unreadable. */
static void cap_cpu(int cap){
 static int initialized,available,changed;static char original[32],low[32];
 if(!initialized){
  initialized=1;FILE *f=fopen(CPUFREQ "scaling_max_freq","r");
  if(f){if(fscanf(f,"%31s",original)!=1)original[0]=0;fclose(f);}
  long best=0;f=fopen(CPUFREQ "stats/time_in_state","r");
  /* "About 500 MHz": the RTD1195 table lists 499994 kHz, which a >=500000
     test skipped (it chose 599997). 2026-11-09 fix. */
  if(f){long freq,ticks;while(fscanf(f,"%ld %ld",&freq,&ticks)==2)if(freq>=495000&&(!best||freq<best))best=freq;fclose(f);}
  long max=original[0]?atol(original):0;
  if(best&&max>best){snprintf(low,sizeof low,"%ld",best);available=1;}
 }
 static double recheck;
 if(!available)return;
 if(cap==changed){
  if(changed&&mono()>=recheck){recheck=mono()+5;write_cpus("scaling_max_freq",low);}
  return;
 }
 if(!write_cpus("scaling_max_freq",cap?low:original)){changed=cap;recheck=mono()+5;}
}
/* Optional shell policy for things best kept out of this process: Bluetooth
   radio idle-off, second-core offline and future experiments. Runs from the
   USB in the stock namespace; a missing file disables it. Never waited on. */
static void policy_hook(const char *event,int ac,DovePower p){
 const char *script="/media/usb0/DoveOS-v2/Power/power-policy.sh";
 if(access(script,R_OK))return;
 char bt[4];snprintf(bt,sizeof bt,"%d",p.idle_bt_off);
 pid_t child=fork();
 if(child==0){
  int null=open("/dev/null",O_RDWR);if(null>=0){dup2(null,0);dup2(null,1);dup2(null,2);}
  execl("/bin/sh","sh",script,event,ac==1?"ac":ac==0?"battery":"unknown",bt,(char*)NULL);_exit(127);
 }
}
/* Low-battery protection (2026-11-10). On 9/10 Nov the dock ran to 0% and the
   FAT system USB came back "not properly unmounted". On battery: warn once at
   10% and once at 5%; at 3% held for 60 s, ask the Power helper (event
   "critical", repeated every 60 s until it succeeds) to close DoveOS and
   release the USB. The charger re-arms everything. The empty file
   home/no-low-battery-guard disables it. Pure step for the PC test. */
typedef struct { unsigned warned; double low_since,next_critical; } DoveBatteryGuard;
static const char *battery_guard_step(DoveBatteryGuard *g,int known,int external,unsigned pct,double now){
 if(!known)return NULL;
 if(external){g->warned=100;g->low_since=0;g->next_critical=0;return NULL;}
 if(pct<=3){
  if(g->low_since<=0)g->low_since=now;
  if(now-g->low_since>=60&&now>=g->next_critical){g->next_critical=now+60;return "critical";}
  return NULL;
 }
 g->low_since=0;
 if(pct<=5&&g->warned>5){g->warned=5;return "low5";}
 if(pct<=10&&g->warned>10){g->warned=10;return "low10";}
 return NULL;
}
static void battery_guard(int known,const DoveBattery *b,DovePower p){
 static DoveBatteryGuard g={100,0,0};
 if(known&&!b->external&&!access("/media/usb0/DoveOS-v2/home/no-low-battery-guard",F_OK))return;
 const char *event=battery_guard_step(&g,known,known?b->external:0,known?b->percent:0,mono());
 if(event)policy_hook(event,0,p);
}
static void reap(void){while(waitpid(-1,NULL,WNOHANG)>0);}
static int media(void){
 /* A validated direct-display lease covers AirPlay and other native decoders.
    Listening without a video frame does not acquire this lease. */
 const char *leases[]={"/tmp/doveos-direct-display","/tmp/doveos-usb-video-active"};
 for(unsigned i=0;i<sizeof leases/sizeof leases[0];i++){
  FILE *owner=fopen(leases[i],"r");long pid=0;
  if(owner){if(fscanf(owner,"%ld",&pid)!=1)pid=0;fclose(owner);}
  if(pid>1&&pid<4194304&&!kill((pid_t)pid,0))return 1;
 }
 DIR *d=opendir("/proc");if(!d)return 1;struct dirent *e;int active=0;
 while((e=readdir(d))){if(e->d_name[0]<'0'||e->d_name[0]>'9')continue;
  char path[128],name[64];snprintf(path,sizeof path,"/proc/%.20s/comm",e->d_name);FILE *f=fopen(path,"r");if(!f)continue;
  if(fgets(name,sizeof name,f)){name[strcspn(name,"\n")]=0;
   if(!strcmp(name,"vlc")||!strcmp(name,"dock-stream-hw")||!strcmp(name,"dock-stream-vie")||!strcmp(name,"hdmi-viewer")||!strcmp(name,"dex-input")||!strcmp(name,"doveos-retro"))active=1;
  }fclose(f);if(active)break;
 }closedir(d);return active;
}
static int hardware_ready(void){
 double sampled=0;int duty=0,mode=0;FILE *f=fopen("/tmp/doveos-backlight-state","r");if(!f)return 0;
 int n=fscanf(f,"DOVE_BACKLIGHT1 %lf %d %d",&sampled,&duty,&mode);fclose(f);
 return n==3&&duty>=3&&duty<=100&&mode>=0&&mode<=2&&mono()-sampled>=0&&mono()-sampled<3;
}
int main(void){
 /* ITE owner applies short leases to its verified PWM control. Never suspend Linux. */
 int lock=open("/tmp/doveos-power.lock",O_CREAT|O_RDWR|O_CLOEXEC,0600);if(lock<0||flock(lock,LOCK_EX|LOCK_NB))return 1;
 signal(SIGTERM,stop);signal(SIGINT,stop);
 sigset_t signals;sigemptyset(&signals);sigaddset(&signals,SIGTERM);sigaddset(&signals,SIGINT);sigprocmask(SIG_UNBLOCK,&signals,NULL);
 struct pollfd inputs[32];memset(inputs,0,sizeof inputs);int count=0,off=0,previous_ac=-1,previous_blank=0;
 double activity=mono(),scan=0,test_until=0,next_media=0,next_settings=0,next_lease=0;int inhibited=0,verified=0,manual_off=0;
 DovePower p={0}; /* Loaded before the first timeout decision. */
 unsigned held[32]={0};unsigned char pressed[32][KEY_MAX+1]={0};
 while(!stopping){
  double now=mono();
  if(now>=scan){
   for(int i=0;i<count;i++)close(inputs[i].fd);
   count=0;memset(held,0,sizeof held);memset(pressed,0,sizeof pressed);DIR *d=opendir("/dev/input");struct dirent *e;
   if(d){while((e=readdir(d))&&count<32){if(strncmp(e->d_name,"event",5))continue;
    char path[128];snprintf(path,sizeof path,"/dev/input/%.30s",e->d_name);int fd=open(path,O_RDONLY|O_NONBLOCK|O_CLOEXEC);
    if(fd>=0){inputs[count].fd=fd;inputs[count].events=POLLIN;count++;}
   }closedir(d);}scan=now+30;
  }
  poll(inputs,(nfds_t)count,200);
  int used=0;
  for(int i=0;i<count;i++){
   if(inputs[i].revents&POLLIN){struct input_event ev;
    while(read(inputs[i].fd,&ev,sizeof ev)==sizeof ev){
     if(ev.type==EV_KEY){used=1;if(ev.code<=KEY_MAX){int down=ev.value!=0;if(down!=pressed[i][ev.code]){if(down)held[i]++;else if(held[i])held[i]--;pressed[i][ev.code]=(unsigned char)down;}}}
     if(ev.type==EV_REL||ev.type==EV_ABS)used=1;
    }
   }
   if(held[i])used=1;
   if(inputs[i].revents&(POLLHUP|POLLERR|POLLNVAL)){used=1;scan=0;}
  }
  if(used){activity=mono();test_until=0;manual_off=0;}
  if(!access("/tmp/doveos-power-wake",F_OK)){unlink("/tmp/doveos-power-wake");activity=mono();test_until=0;manual_off=0;}
  if(!access("/tmp/doveos-power-standby",F_OK)){unlink("/tmp/doveos-power-standby");manual_off=1;}
  if(!access("/tmp/doveos-power-test",F_OK)){unlink("/tmp/doveos-power-test");test_until=mono()+10;}
  if(mono()>=next_settings){DovePower updated=settings();if(memcmp(&p,&updated,sizeof p))activity=mono();p=updated;verified=access("/media/usb0/DoveOS-v2/home/power-screen-verified",F_OK)==0;next_settings=mono()+1;reap();}
  DoveBattery b;int known=dove_battery_read(&b);
  battery_guard(known,&b,p);
  int ac=known?b.external:-1;
  if(ac!=previous_ac){activity=mono();previous_ac=ac;policy_hook(ac==1?"ac":ac==0?"battery":"unknown",ac,p);}
  int seconds=ac==1?p.ac_seconds:p.battery_seconds;
  int dim_seconds=ac==1?p.ac_dim:p.battery_dim;
  if(mono()>=next_media){inhibited=p.inhibit_media&&media();next_media=mono()+1;}
  if(inhibited)activity=mono();
  int hardware=hardware_ready();
  if(manual_off&&(!verified||!hardware||!known||count==0))manual_off=0;
  int next=0;if(manual_off||test_until>mono())next=2;
  else if(verified&&known&&hardware&&count>0&&!inhibited){
   if(seconds>0&&mono()-activity>=seconds)next=2;
   else if(dim_seconds>0&&mono()-activity>=dim_seconds)next=1;
  }
  if(test_until&&test_until<=mono()){test_until=0;activity=mono();next=0;}
  if(next!=off){if(display(next)){activity=mono();state("Screen control failed; screen-off paused.");}else {off=next;next_lease=mono()+0.5;}}
  /* Renew well inside the two-second hardware lease, preserving the
     existing 200 ms evdev poll and crash-expiry protection. */
  if(off&&mono()>=next_lease){display(off);next_lease=mono()+0.5;}
  int blank=off==2&&verified&&known&&hardware&&!inhibited;
  /* Battery saver: on battery the CPU scales with load unless media is
     active; while blank it always does. Charging keeps full performance. */
  int saver=!blank&&ac==0&&p.battery_ondemand&&!inhibited;
  idle_cpu(blank||saver);
  cap_cpu(blank&&p.blank_cap);
  if(blank!=previous_blank){previous_blank=blank;policy_hook(blank?"blank":"wake",ac,p);}
  const char *base=off==2?(hardware?"Backlight off; touchpad or keyboard wakes it.":"Black-screen test; hardware control unavailable."):off==1?"Display dimmed; touchpad or keyboard restores brightness.":!verified?"Automatic screen control awaits wake verification.":!hardware?"Backlight control unavailable; keeping screen on.":!known?"Battery state unavailable; keeping screen on.":inhibited?"Screen kept on while a media app is open.":seconds||dim_seconds?"Automatic dimming and backlight-off ready.":"Screen timeout disabled for this power source.";
  char text[200];snprintf(text,sizeof text,"%s%s",base,saver?" Battery saver: CPU scales with load.":"");
  state(text);
 }
 idle_cpu(0);cap_cpu(0);display(0);policy_hook("exit",previous_ac,p);reap();
 for(int i=0;i<count;i++)close(inputs[i].fd);
 state("Power manager stopped; screen restored.");close(lock);return 0;
}
