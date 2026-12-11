/* Samsung SideSync KMS v3 framing, verified against the original USB client. */
#include "kms.h"
#include "json_fields.h"
#include <stdio.h>
#include <string.h>
static uint32_t be32(const uint8_t *p){return (uint32_t)p[0]<<24|(uint32_t)p[1]<<16|(uint32_t)p[2]<<8|p[3];}
static void put32(uint8_t *p,uint32_t n){p[0]=n>>24;p[1]=n>>16;p[2]=n>>8;p[3]=n;}
int dex_kms_mouse(uint8_t out[14],unsigned event,unsigned x,unsigned y){
 if(event>12||event==9||event==10||x>=1920||y>=1080)return -1;
 memset(out,0,14);out[0]=3;out[1]=20;out[3]=14;out[5]=event;put32(out+6,x);put32(out+10,y);return 14;
}
int dex_kms_key(uint8_t out[11],unsigned code,int down){
 if(!code||code>767||(down!=0&&down!=1))return -1;
 memset(out,0,11);out[0]=3;out[1]=21;out[3]=11;out[5]=down?0:1;
 out[7]=code;out[8]=code>>8;return 11; /* KMS scancode field is little endian. */
}
static int common(unsigned seq,int response,const char *json,dex_kms_send send,void *ctx){
 size_t len=strlen(json)+1;if(len>2048)return -1;
 uint8_t start[20]={3,response?103:100,0,20};put32(start+4,seq);put32(start+12,(uint32_t)len);
 uint8_t data[2052]={3,response?104:101};data[2]=(len+4)>>8;data[3]=len+4;memcpy(data+4,json,len);
 uint8_t end[4]={3,response?105:102,0,4};
 return send(start,sizeof start,ctx)||send(data,len+4,ctx)||send(end,sizeof end,ctx)?-1:0;
}
int dex_kms_feature_request(dex_kms_send send,void *ctx){
 return common(1,0,"{\"TYPE\":\"REQ\",\"MSG\":\"FeatureList\",\"PARAM\":\"KMS_FT_SUPPORTED\"}",send,ctx);
}
static int common_end(struct dex_kms *s,dex_kms_send send,void *ctx){
 size_t n=s->json_used;while(n&&!s->json[n-1])n--;
 struct json_span root={s->json,n},v;char type[32],name[80];
 if(json_field(root,"TYPE",&v)!=1||json_string(v,type,sizeof type)<0||json_field(root,"MSG",&v)!=1||json_string(v,name,sizeof name)<0)return -1;
 printf("STOCK_KMS_MESSAGE type=%s name=%s\n",type,name);
 if(!strcmp(type,"NOTI")&&!strcmp(name,"MOUSE_CURSOR_CHANGE")){
  struct json_span param,id,night;unsigned icon=0;int valid=1;
  if(json_field(root,"PARAM",&param)!=1||json_field(param,"MOUSE_CURSOR_ID",&id)!=1||!id.length||id.length>5)valid=0;
  if(valid)for(size_t i=0;i<id.length;i++){if(id.data[i]<'0'||id.data[i]>'9'){valid=0;break;}icon=icon*10+(unsigned)(id.data[i]-'0');}
  int dark=0,has_night=valid?json_field(param,"IS_NIGHT_MODE",&night):0;
  if(has_night==1){if(json_true(night))dark=1;else if(night.length!=5||memcmp(night.data,"false",5))valid=0;}
  if(has_night<0||icon>65535)valid=0;
  if(valid&&(!s->cursor_generation||s->cursor_type!=(int)icon||s->cursor_night!=dark)){
   s->cursor_type=(int)icon;s->cursor_night=dark;s->cursor_generation++;
   printf("STOCK_KMS_CURSOR id=%u night=%d\n",icon,dark);
  }else if(!valid)puts("STOCK_KMS_CURSOR_INVALID_IGNORED");
 }
 if(!strcmp(name,"StartStreaming")){
  struct json_span param,info;
  if(json_field(root,"PARAM",&param)!=1||json_field(param,"info",&info)!=1||info.length!=1||info.data[0]<'0'||info.data[0]>'4')return -1;
  s->desktop_ready=info.data[0]=='4';
  printf("STOCK_KMS_DESKTOP_STATE=%c\n",info.data[0]);
  if(s->desktop_ready)puts("STOCK_KMS_DESKTOP_READY_NOTIFICATION");
 }
 if(!strcmp(type,"REQ")){
  if(!strcmp(name,"FeatureList"))return common(s->sequence,1,"{\"TYPE\":\"RESP\",\"MSG\":\"FeatureList\",\"PARAM\":{\"Version\":\"0.3\",\"Feature\":[\"SKM\"]},\"RESULT\":true}",send,ctx);
  fputs("STOCK_KMS_UNSUPPORTED_REQUEST\n",stderr);return -1;
 }
 return 0;
}
int dex_kms_feed(struct dex_kms *s,const uint8_t *p,size_t n,dex_kms_send send,void *ctx){
 if(n>sizeof s->buffer-s->used)return -1;memcpy(s->buffer+s->used,p,n);s->used+=n;
 while(s->used>=4){
  p=s->buffer;size_t len=(size_t)p[2]*256+p[3];if(p[0]!=3||len<4||len>sizeof s->buffer)return -1;if(len>s->used)return 0;
  unsigned type=p[1];
  if(type==1){uint8_t reply[]={3,5,0,5,1};if(len!=5||p[4]!=1||send(reply,sizeof reply,ctx))return -1;}
  else if(type==5){if(len!=5||p[4]!=1)return -1;}
  else if(type==4){if(len!=5||p[4]!=0||s->hello)return -1;s->hello=1;puts("STOCK_KMS_CONNECTION_ACKNOWLEDGED");if(dex_kms_feature_request(send,ctx))return -1;}
  else if(type==100||type==103){if(len!=20||s->common_type||!be32(p+12)||be32(p+12)>sizeof s->json)return -1;s->sequence=be32(p+4);s->json_expected=be32(p+12);s->json_used=0;s->common_type=type;}
  else if(type==101||type==104){if(s->common_type!=(int)type-1||len-4>sizeof s->json-s->json_used)return -1;memcpy(s->json+s->json_used,p+4,len-4);s->json_used+=len-4;}
  else if(type==102||type==105){if(len!=4||s->common_type!=(int)type-2||s->json_used!=s->json_expected||common_end(s,send,ctx))return -1;s->common_type=0;s->json_used=0;}
  else if(type==51){if(len!=13)return -1;printf("STOCK_KMS_DISPLAY=%ux%u\n",be32(p+5),be32(p+9));}
  else {printf("STOCK_KMS_OTHER type=%u bytes=%zu\n",type,len);}
  s->used-=len;memmove(s->buffer,s->buffer+len,s->used);
 }return 0;
}
