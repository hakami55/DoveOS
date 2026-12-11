/* Stock DeX IDC: Java writeUTF length + ASCII base64 of the session cipher.
 * ALIVE_CHECK uses clear ASCII inside writeUTF in the original protocol. */
#include "idc.h"
#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>
static int word(const char *s){if(!*s)return 0;for(;*s;s++)if(!((*s>='A'&&*s<='Z')||*s=='_'))return 0;return 1;}
int dex_idc_encode(struct dex_auth *auth,unsigned sequence,const char *main,const char *sub,const char *type,const char *info,uint8_t *out,size_t capacity){
 char plain[3072];uint8_t encrypted[4096];if(!sequence||sequence>32767||strlen(info)>2047||!word(main)||!word(sub)||!word(type)||capacity<2)return -1;
 int n=snprintf(plain,sizeof plain,"%zu %u %s %s %s %s",strlen(info),sequence,main,sub,type,info);if(n<0||(size_t)n>=sizeof plain)return -1;
 if(!strcmp(main,"ALIVE")&&!strcmp(sub,"ALIVE_CHECK")){
  if(capacity<(size_t)n+2)return -1;memcpy(out+2,plain,(size_t)n);
 }else{
  int bytes=dex_auth_cipher(auth,1,(uint8_t*)plain,(size_t)n,encrypted,sizeof encrypted);if(bytes<=0)return -1;
  size_t needed=4*(((size_t)bytes+2)/3);if(capacity<needed+3)return -1;
  n=(int)EVP_EncodeBlock(out+2,encrypted,(size_t)bytes);
 }
 if(n>65535)return -1;out[0]=(uint8_t)((unsigned)n>>8);out[1]=(uint8_t)n;return n+2;
}
int dex_idc_decode(struct dex_auth *auth,const uint8_t *data,size_t length,struct dex_idc_message *out){
 uint8_t encrypted[4096],clear[4096];if(length<2)return 0;size_t n=(unsigned)data[0]*256+data[1];if(n>3072)return -1;if(n+2>length)return 0;
 if(n+2!=length)return -1;int bytes;
 if(memchr(data+2,' ',n)){
  memcpy(clear,data+2,n);bytes=(int)n;
 }else{
  if(n%4||n<4)return -1;bytes=EVP_DecodeBlock(encrypted,data+2,n);if(bytes<0)return -1;
  if(data[n+1]=='=')bytes--;if(data[n]=='=')bytes--;
  bytes=dex_auth_cipher(auth,0,encrypted,(size_t)bytes,clear,sizeof clear);if(bytes<=0)return -1;
 }
 clear[bytes]=0;unsigned info_length;int offset=0;
 if(sscanf((char*)clear,"%u %u %31s %63s %31s %n",&info_length,&out->sequence,out->main,out->sub,out->type,&offset)!=5||offset<=0||info_length>2047||!out->sequence||out->sequence>32767||!word(out->main)||!word(out->sub)||!word(out->type))return -1;
 if((size_t)offset>=(size_t)bytes||strlen((char*)clear+offset)>=sizeof out->info)return -1;
 strcpy(out->info,(char*)clear+offset);
 if(memchr(data+2,' ',n)&&(strcmp(out->main,"ALIVE")||strcmp(out->sub,"ALIVE_CHECK")))return -1;
 return 1;
}
