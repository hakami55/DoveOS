#ifndef DOVEOS_POWER_SETTINGS_H
#define DOVEOS_POWER_SETTINGS_H
#include <stdio.h>
#include <string.h>
#include <unistd.h>
#define DOVE_POWER_FILE "/media/usb0/DoveOS-v2/home/power-settings.txt"
/* DOVE_POWER3 adds three 0/1 flags to the DOVE_POWER2 timeouts:
   battery_ondemand  on battery, let the CPU scale with load (ondemand)
                     instead of staying at the maximum clock all the time;
   blank_cap         while the screen is off, cap the CPU clock near its
                     lowest useful step and release the cap on wake;
   idle_bt_off       screen off on battery with no Bluetooth link: power the
                     radio down until wake (opt-in; handled by power-policy.sh).
   Older files (DOVE_POWER1/2) load with the defaults 1, 1, 0. */
typedef struct { int battery_seconds, ac_seconds, inhibit_media, battery_dim, ac_dim, battery_ondemand, blank_cap, idle_bt_off; } DovePower;
static int dove_power_timeout(int v) { return v==0||v==60||v==120||v==180||v==300||v==600||v==900||v==1800; }
static int dove_power_flag(int v) { return v==0||v==1; }
static DovePower dove_power_load(void) {
 DovePower p={180,600,1,60,180,1,1,0},q=p;FILE *f=fopen(DOVE_POWER_FILE,"r");if(!f)return p;
 char tag[20];int n=fscanf(f,"%19s %d %d %d %d %d %d %d %d",tag,&q.battery_seconds,&q.ac_seconds,&q.inhibit_media,&q.battery_dim,&q.ac_dim,&q.battery_ondemand,&q.blank_cap,&q.idle_bt_off);fclose(f);
 int known=(n==9&&!strcmp(tag,"DOVE_POWER3"))||(n==6&&!strcmp(tag,"DOVE_POWER2"))||(n==4&&!strcmp(tag,"DOVE_POWER1"));
 if(n<9){q.battery_ondemand=1;q.blank_cap=1;q.idle_bt_off=0;}
 if(n<6){q.battery_dim=p.battery_dim;q.ac_dim=p.ac_dim;}
 if(known&&dove_power_timeout(q.battery_seconds)&&dove_power_timeout(q.ac_seconds)&&dove_power_timeout(q.battery_dim)&&dove_power_timeout(q.ac_dim)&&dove_power_flag(q.inhibit_media)&&dove_power_flag(q.battery_ondemand)&&dove_power_flag(q.blank_cap)&&dove_power_flag(q.idle_bt_off))p=q;
 return p;
}
static inline int dove_power_save(DovePower p) {
 char temp[180];snprintf(temp,sizeof temp,"%s.%ld.tmp",DOVE_POWER_FILE,(long)getpid());
 FILE *f=fopen(temp,"w");if(!f)return -1;
 int failed=fprintf(f,"DOVE_POWER3 %d %d %d %d %d %d %d %d\n",p.battery_seconds,p.ac_seconds,p.inhibit_media,p.battery_dim,p.ac_dim,p.battery_ondemand,p.blank_cap,p.idle_bt_off)<0;
 if(fflush(f)||fsync(fileno(f)))failed=1;
 if(fclose(f))failed=1;
 if(!failed&&rename(temp,DOVE_POWER_FILE)==0)return 0;
 unlink(temp);return -1;
}
#endif
