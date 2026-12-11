#define _GNU_SOURCE
#include "kms.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static uint8_t output[8192];static size_t used;
static int collect(const uint8_t *p,size_t n,void *unused){(void)unused;assert(n<=sizeof output-used);memcpy(output+used,p,n);used+=n;return 0;}
static void feed(struct dex_kms *s,const uint8_t *p,size_t n){for(size_t i=0;i<n;i++)assert(dex_kms_feed(s,p+i,1,collect,NULL)==0);}
static void message(struct dex_kms *s,const char *json){
 size_t len=strlen(json);uint8_t begin[20]={3,100,0,20,0,0,0,7};begin[12]=len>>24;begin[13]=len>>16;begin[14]=len>>8;begin[15]=len;
 uint8_t body[2048]={3,101};body[2]=(len+4)>>8;body[3]=len+4;memcpy(body+4,json,len);
 uint8_t end[]={3,102,0,4};feed(s,begin,sizeof begin);feed(s,body,len+4);feed(s,end,sizeof end);
}
int main(void){
 uint8_t key[11],mouse[14];static const uint8_t captured_keyup[]={3,21,0,11,0,1,0,29,0,0,0};
 assert(dex_kms_key(key,29,0)==11&&!memcmp(key,captured_keyup,11));
 assert(dex_kms_mouse(mouse,2,1919,1079)==14&&mouse[5]==2&&mouse[8]==7&&mouse[9]==127&&mouse[12]==4&&mouse[13]==55);
 assert(dex_kms_mouse(mouse,0,1920,0)<0&&dex_kms_key(key,768,1)<0);
 struct dex_kms s={0};uint8_t hello[]={3,4,0,5,0};feed(&s,hello,sizeof hello);assert(s.hello&&memmem(output,used,"KMS_FT_SUPPORTED",16));used=0;
 message(&s,"{\"TYPE\":\"REQ\",\"MSG\":\"FeatureList\"}");assert(used>20&&output[1]==103&&output[7]==7&&memmem(output,used,"SKM",3));used=0;
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"StartStreaming\",\"PARAM\":{\"info\":3}}");assert(!s.desktop_ready);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"StartStreaming\",\"PARAM\":{\"info\":4}}");assert(s.desktop_ready&&!used);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":1008,\"IS_NIGHT_MODE\":false}}");assert(s.cursor_generation==1&&s.cursor_type==1008&&!s.cursor_night);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":1008,\"IS_NIGHT_MODE\":false}}");assert(s.cursor_generation==1);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":1017,\"IS_NIGHT_MODE\":true}}");assert(s.cursor_generation==2&&s.cursor_type==1017&&s.cursor_night);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":0}}");assert(s.cursor_generation==3&&s.cursor_type==0);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":1008.5}}");assert(s.cursor_generation==3);
 message(&s,"{\"TYPE\":\"NOTI\",\"MSG\":\"MOUSE_CURSOR_CHANGE\",\"PARAM\":{\"MOUSE_CURSOR_ID\":1008,\"IS_NIGHT_MODE\":\"false\"}}");assert(s.cursor_generation==3);
 uint8_t hb[]={3,1,0,5,1};feed(&s,hb,sizeof hb);assert(used==5&&output[1]==5&&output[4]==1);
 struct dex_kms bad={0};uint8_t invalid[]={3,101,0,5,0};assert(dex_kms_feed(&bad,invalid,sizeof invalid,collect,NULL)<0);
 uint8_t huge[]={3,4,255,255};assert(dex_kms_feed(&bad,huge,sizeof huge,collect,NULL)<0);
 puts("PASS: fragmented captured KMS handshake, feature reply, desktop notification and invalid framing");return 0;
}
