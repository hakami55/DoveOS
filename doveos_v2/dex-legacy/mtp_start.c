/* Samsung DeX MTP activation, recovered from the owner's installed Windows
 * client. No storage/object/property writes or USB reconfiguration. */
#define _GNU_SOURCE
#include "conn.h"
#include <errno.h>
#include <fcntl.h>
#include <linux/usbdevice_fs.h>
#include <stdio.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <unistd.h>
static int fd;static unsigned ep_in,ep_out;
static unsigned u16(const uint8_t *p){return p[0]|(unsigned)p[1]<<8;}
static int bulk(unsigned ep,void *p,unsigned n){struct usbdevfs_bulktransfer x={ep,n,3000,p};return ioctl(fd,USBDEVFS_BULK,&x);}
static int packet(uint8_t *p,unsigned type,unsigned op,uint32_t id,const void *data,unsigned n){
 conn_put32(p,n+12);p[4]=type;p[5]=0;p[6]=op;p[7]=op>>8;conn_put32(p+8,id);if(n)memcpy(p+12,data,n);
 return bulk(ep_out,p,n+12)==(int)n+12?0:-1;
}
static int read_packet(uint8_t p[65536],unsigned type,unsigned op,uint32_t id){
 int n=bulk(ep_in,p,65536);if(n<12){fprintf(stderr,"MTP short read=%d errno=%d\n",n,errno);return -1;}
 uint32_t size=conn_u32(p);if(size<12||size>65536)return -1;
 while((uint32_t)n<size){int k=bulk(ep_in,p+n,size-(unsigned)n);if(k<=0)return -1;n+=k;}
 if((uint32_t)n!=size||u16(p+4)!=type||conn_u32(p+8)!=id||(type==2&&u16(p+6)!=op))return -1;
 return n;
}
static int response(uint32_t id){uint8_t p[65536];int n=read_packet(p,3,0,id);if(n<0)return -1;unsigned status=u16(p+6);printf("MTP_RESPONSE=%04x transaction=%u\n",status,id);return status==0x2001?0:-1;}
static int ptp_string(const uint8_t *p,size_t n,size_t *pos,char *out,size_t cap){
 if(*pos>=n)return -1;unsigned chars=p[(*pos)++];if(chars>(n-*pos)/2)return -1;
 size_t k=0;for(unsigned i=0;i<chars;i++){unsigned c=u16(p+*pos);*pos+=2;if(!c)break;if(k+1<cap)out[k++]=(char)(c<128?c:'?');}out[k]=0;return 0;
}
int main(int argc,char **argv){
 if(argc!=4||strcmp(argv[1],"--info")&&strcmp(argv[1],"--start")){fputs("usage: mtp-start --info|--start VERIFIED_USB_NODE VERIFIED_MTP_DESCRIPTOR\n",stderr);return 2;}
 int activate=!strcmp(argv[1],"--start"),result=1,claimed=0,session=0;unsigned iface=0;uint8_t p[65536],desc[65536];
 FILE *f=fopen(argv[3],"rb");if(!f)return 1;size_t dn=fread(desc,1,sizeof desc,f);fclose(f);
 if(dn<18||u16(desc+8)!=0x04e8||u16(desc+10)!=0x6860){fputs("Unexpected phone descriptor\n",stderr);return 1;}
 int match=0,found=0;unsigned nin=0,nout=0;
 for(size_t i=0;i+2<=dn;){unsigned n=desc[i],t=desc[i+1];if(n<2||i+n>dn)return 1;
  if(t==4&&n>=9){if(match)break;match=desc[i+5]==6&&desc[i+6]==1&&desc[i+7]==1&&desc[i+3]==0;if(match){iface=desc[i+2];found++;}}
  if(t==5&&n>=7&&match&&(desc[i+3]&3)==2){if(desc[i+2]&128){ep_in=desc[i+2];nin++;}else{ep_out=desc[i+2];nout++;}}i+=n;
 }
 if(found!=1||nin!=1||nout!=1)return 1;
 printf("MTP_INTERFACE=%u in=%02x out=%02x\n",iface,ep_in,ep_out);
 fd=open(argv[2],O_RDWR|O_CLOEXEC);if(fd<0)return 1;
 if(ioctl(fd,USBDEVFS_CLAIMINTERFACE,&iface)){perror("MTP claim");goto out;}claimed=1;
 if(packet(p,1,0x1001,0,NULL,0))goto out;
 int size=read_packet(p,2,0x1001,0);if(size<24)goto out;
 unsigned vendor=conn_u32(p+14),standard=u16(p+12);size_t pos=20;char extension[1024];
 if(ptp_string(p,(size_t)size,&pos,extension,sizeof extension)||pos+6>(size_t)size)goto out;
 pos+=2;unsigned count=conn_u32(p+pos);pos+=4;if(count>((size_t)size-pos)/2)goto out;
 int supported=0;for(unsigned i=0;i<count;i++){unsigned op=u16(p+pos);pos+=2;if(op==0x9503)supported=1;}
 printf("MTP_STANDARD=%u VENDOR=%u EXTENSION=%s SAMSUNG_9503_SUPPORTED=%d\n",standard,vendor,extension,supported);
 if(response(0))goto out;
 if(!activate){result=0;goto out;}
 if(!supported||!strstr(extension,"samsung.com/Samsung DeX")){fputs("DeX extension not verified; activation refused\n",stderr);goto out;}
 uint8_t sid[4]={1,0,0,0};if(packet(p,1,0x1002,0,sid,4)||response(0))goto out;session=1;
 /* Original Windows StartDeviceApp -> CommunicateWaitBusy -> operation9503,
  * host-to-device data272: zero DWORD, subcommand7, 264 zero bytes. */
 uint8_t body[272]={0};conn_put32(body+4,7);
 if(packet(p,1,0x9503,1,NULL,0)||packet(p,2,0x9503,1,body,sizeof body)||response(1))goto out;
 puts("SAMSUNG_MTP_START_DEVICE_APP_ACKNOWLEDGED");result=0;
out:
 if(session){if(packet(p,1,0x1003,2,NULL,0)||response(2))result=1;}
 if(claimed)ioctl(fd,USBDEVFS_RELEASEINTERFACE,&iface);close(fd);return result;
}
