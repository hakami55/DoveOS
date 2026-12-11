#include "auth_protocol.h"
#include "json_fields.h"
#include <openssl/crypto.h>
#include <openssl/evp.h>
#include <stdio.h>
#include <string.h>
static int field_string(struct json_span json,const char *key,char *out,size_t cap){struct json_span v;return json_field(json,key,&v)==1?json_string(v,out,cap):-1;}
static int decode(struct json_span object,const char *key,uint8_t *out,size_t expected){
 char text[256],canonical[256];uint8_t raw[192];int n=field_string(object,key,text,sizeof text);
 if(n<4||n%4||n>252)return -1;for(int i=0;i<n;i++)if(!((text[i]>='A'&&text[i]<='Z')||(text[i]>='a'&&text[i]<='z')||(text[i]>='0'&&text[i]<='9')||text[i]=='+'||text[i]=='/'||text[i]=='='))return -1;
 int bytes=EVP_DecodeBlock(raw,(const uint8_t*)text,n);if(bytes<0)return -1;
 if(text[n-1]=='=')bytes--;if(text[n-2]=='=')bytes--;
 if(bytes!=(int)expected||(size_t)EVP_EncodeBlock((uint8_t*)canonical,raw,bytes)!=(size_t)n||memcmp(canonical,text,(size_t)n))return -1;
 memcpy(out,raw,expected);return 0;
}
int dex_auth_protocol_init(struct dex_auth_protocol *s,const char *host){
 memset(s,0,sizeof *s);size_t n=strlen(host);if(!n||n>128)return -1;
 for(size_t i=0;i<n;i++)if(!((host[i]>='a'&&host[i]<='z')||(host[i]>='A'&&host[i]<='Z')||(host[i]>='0'&&host[i]<='9')||strchr(":_-",host[i])))return -1;
 memcpy(s->host,host,n+1);s->crypto=dex_auth_new();return s->crypto?0:-1;
}
void dex_auth_protocol_destroy(struct dex_auth_protocol *s){dex_auth_free(s->crypto);OPENSSL_cleanse(s,sizeof *s);}
int dex_auth_protocol_begin(struct dex_auth_protocol *s,char *out,size_t cap){
 if(!s->crypto||s->phase)return -1;int n=snprintf(out,cap,"{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ1\",\"PARAM\":{\"MAC\":\"%s\",\"Device\":\"PC\",\"Type\":\"USB\",\"Name\":\"DoveOS DeX legacy\"}}",s->host);
 if(n<0||(size_t)n>=cap)return -1;s->phase=1;return n;
}
int dex_auth_protocol_receive(struct dex_auth_protocol *s,const char *json,size_t length,char *out,size_t cap){
 struct json_span document={json,length},params;char type[32],msg[32];int n=-1;
 if(!s->crypto||s->phase<1||s->phase>3||field_string(document,"TYPE",type,sizeof type)<0||strcmp(type,"AUTH")||field_string(document,"MSG",msg,sizeof msg)<0||json_field(document,"PARAM",&params)!=1)return -1;
 const char *expected=s->phase==1?"SEQ1":s->phase==2?"SEQ2":"SEQ3";if(strcmp(msg,expected))return -1;
 if(s->phase==1){
  uint8_t pub[133];char encoded[181];
  if(decode(params,"HPubKey",s->commitment,32)||field_string(params,"UID",s->phone,sizeof s->phone)<=0||dex_auth_public(s->crypto,pub))return -1;
  EVP_EncodeBlock((uint8_t*)encoded,pub,133);encoded[180]=0;
  n=snprintf(out,cap,"{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ2\",\"PARAM\":{\"PubKey\":\"%s\"}}",encoded);
 }else if(s->phase==2){
  uint8_t pub[133],hmac[32],reply[32];char encoded[45];
  if(decode(params,"PubKey",pub,133)||decode(params,"HMAC",hmac,32)||dex_auth_accept(s->crypto,pub,s->commitment,s->host,s->phone,hmac,reply))return -1;
  EVP_EncodeBlock((uint8_t*)encoded,reply,32);encoded[44]=0;
  n=snprintf(out,cap,"{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ3\",\"PARAM\":{\"HMAC\":\"%s\",\"Verified\":true}}",encoded);OPENSSL_cleanse(reply,sizeof reply);
 }else{
  struct json_span verified;if(json_field(params,"Verified",&verified)!=1||!json_true(verified))return -1;
  s->phase=4;return 0;
 }
 if(n<0||(size_t)n>=cap)return -1;s->phase++;return n;
}
