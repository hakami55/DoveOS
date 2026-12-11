/* SPDX-License-Identifier: GPL-2.0-or-later
 * Standard boot-keyboard descriptor/report and scrcpy4.1 control framing.
 * Protocol reference: Genymobile/scrcpy v4.1, app/src/hid/hid_keyboard.c.
 * Linux event codes below follow USB HID Usage Tables and Linux usbkbd.
 */
#include <stdint.h>
#include <string.h>
static const uint8_t dove_hid_desc[]={
 0x05,0x01,0x09,0x06,0xa1,0x01,0x05,0x07,0x19,0xe0,0x29,0xe7,
 0x15,0x00,0x25,0x01,0x75,0x01,0x95,0x08,0x81,0x02,
 0x75,0x08,0x95,0x01,0x81,0x01,0x05,0x08,0x19,0x01,0x29,0x05,
 0x75,0x01,0x95,0x05,0x91,0x02,0x75,0x03,0x95,0x01,0x91,0x01,
 0x05,0x07,0x19,0x00,0x29,0x65,0x15,0x00,0x25,0x65,
 0x75,0x08,0x95,0x06,0x81,0x00,0xc0
};
/* HID usage -> Linux event code. Physical positions are independent of the
 * GTK/desktop language; Android applies the configured keyboard/IME layout. */
static const uint8_t dove_hid_linux[102]={
 0,0,0,0,30,48,46,32,18,33,34,35,23,36,37,38,50,49,24,25,16,19,31,20,22,47,17,45,21,44,
 2,3,4,5,6,7,8,9,10,11,28,1,14,15,57,12,13,26,27,43,43,39,40,41,51,52,53,58,
 59,60,61,62,63,64,65,66,67,68,87,88,99,70,119,110,102,104,111,107,109,106,105,108,103,
 69,98,55,74,78,96,79,80,81,75,76,77,71,72,73,82,83,86,127
};
struct dove_hid_state { uint8_t held[256]; };
static unsigned dove_hid_usage(unsigned linux_code){
 static const unsigned mods[8]={29,42,56,125,97,54,100,126};
 for(unsigned i=0;i<8;i++)if(mods[i]==linux_code)return 224+i;
 for(unsigned i=4;i<sizeof dove_hid_linux;i++)if(dove_hid_linux[i]==linux_code)return i;
 return 0;
}
static void dove_hid_report(const struct dove_hid_state *s,uint8_t p[8]){
 memset(p,0,8);unsigned n=0;
 for(unsigned i=0;i<8;i++)if(s->held[224+i])p[0]|=1u<<i;
 for(unsigned i=4;i<102;i++)if(s->held[i]){if(n<6)p[2+n]=i;n++;}
 if(n>6)memset(p+2,1,6);
}
static int dove_hid_event(struct dove_hid_state *s,unsigned linux_code,int down,uint8_t p[8]){
 unsigned usage=dove_hid_usage(linux_code);
 if(!usage||s->held[usage]==!!down)return 0;
 s->held[usage]=!!down;dove_hid_report(s,p);return 1;
}
static unsigned dove_hid_create(uint8_t p[128]){
 static const char name[]="DoveDeX keyboard";
 memset(p,0,128);p[0]=12;p[2]=1; /* UHID_CREATE id1, vendor0/product0 */
 p[7]=sizeof name-1;memcpy(p+8,name,sizeof name-1);
 unsigned at=8+sizeof name-1;p[at++]=0;p[at++]=sizeof dove_hid_desc;
 memcpy(p+at,dove_hid_desc,sizeof dove_hid_desc);return at+sizeof dove_hid_desc;
}
static void dove_hid_input(const uint8_t report[8],uint8_t p[13]){
 p[0]=13;p[1]=0;p[2]=1;p[3]=0;p[4]=8;memcpy(p+5,report,8);
}
