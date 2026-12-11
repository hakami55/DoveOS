#include "auth_protocol.h"
#include "auth_test_vectors.h"
#include "json_fields.h"
#include "idc.h"
#include <openssl/evp.h>
#include <assert.h>
#include <stdio.h>
#include <string.h>
static void json_tests(void){
 struct json_span v;char decoded[128];
 const char good[]="{\"ignored\":[1,-2.3e4,true,null,{\"x\":\"y\"}],\"PARAM\":{\"HMAC\":\"a\\/b\\u002bc\"}}";
 assert(json_field((struct json_span){good,sizeof good-1},"PARAM",&v)==1);
 assert(json_field(v,"HMAC",&v)==1&&json_string(v,decoded,sizeof decoded)==5&&!strcmp(decoded,"a/b+c"));
 const char *bad[]={"{\"PARAM\":{},\"PA\\u0052AM\":{}}","{\"PARAM\":{} garbage}","{\"PARAM\":{},}","{\"PARAM\":[1,]}","{\"PARAM\":01}","{\"PARAM\":\"bad\\q\"}"};
 for(size_t i=0;i<sizeof bad/sizeof bad[0];i++)assert(json_field((struct json_span){bad[i],strlen(bad[i])},"PARAM",&v)==-1);
}
int main(void){
 json_tests();struct dex_auth_protocol s;char request[1024],reply[1024],hp[45],pp[181],ph[45],expected[45];
 assert(dex_auth_protocol_init(&s,"DoveOS-test")==0);dex_auth_free(s.crypto);s.crypto=dex_auth_test_scalar(1);assert(s.crypto);
 assert(dex_auth_protocol_begin(&s,request,sizeof request)>0&&strstr(request,"\"Type\":\"USB\""));
 EVP_EncodeBlock((uint8_t*)hp,test_commitment,32);hp[44]=0;
 snprintf(reply,sizeof reply,"{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ1\",\"PARAM\":{\"HPubKey\":\"%s\",\"UID\":\"Phone-test\",\"Show\":true}}",hp);
 assert(dex_auth_protocol_receive(&s,reply,strlen(reply),request,sizeof request)>0&&strstr(request,"SEQ2"));
 EVP_EncodeBlock((uint8_t*)pp,test_peer_public,133);pp[180]=0;EVP_EncodeBlock((uint8_t*)ph,test_phone_hmac,32);ph[44]=0;
 snprintf(reply,sizeof reply,"{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ2\",\"PARAM\":{\"PubKey\":\"%s\",\"HMAC\":\"%s\"}}",pp,ph);
 assert(dex_auth_protocol_receive(&s,reply,strlen(reply),request,sizeof request)>0&&strstr(request,"SEQ3"));
 EVP_EncodeBlock((uint8_t*)expected,test_host_hmac,32);expected[44]=0;assert(strstr(request,expected));
 static const char reject[]="{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ3\",\"PARAM\":{\"Verified\":false}}";
 assert(dex_auth_protocol_receive(&s,reject,sizeof reject-1,request,sizeof request)==-1&&s.phase==3);
 static const char accepted[]="{\"TYPE\":\"AUTH\",\"MSG\":\"SEQ3\",\"PARAM\":{\"Verified\":true}}";
 assert(dex_auth_protocol_receive(&s,accepted,sizeof accepted-1,request,sizeof request)==0&&s.phase==4);
 assert(dex_auth_protocol_receive(&s,accepted,sizeof accepted-1,request,sizeof request)==-1);
 {
  uint8_t wire[1024];struct dex_idc_message message;
  int n=dex_idc_encode(s.crypto,1,"CONNECT","SIDESYNC_CONN","REQUEST",(const char*)test_idc_info,wire,sizeof wire);
  assert(n==sizeof test_idc_request&&!memcmp(wire,test_idc_request,sizeof test_idc_request));
  assert(dex_idc_decode(s.crypto,wire,(size_t)n,&message)==1&&!strcmp(message.main,"CONNECT")&&!strcmp(message.sub,"SIDESYNC_CONN")&&message.sequence==1&&!strcmp(message.info,(const char*)test_idc_info));
  n=dex_idc_encode(s.crypto,2,"ALIVE","ALIVE_CHECK","RESPONSE","true",wire,sizeof wire);
  assert(n>0&&dex_idc_decode(s.crypto,wire,(size_t)n,&message)==1&&!strcmp(message.info,"true"));
 }
 dex_auth_protocol_destroy(&s);assert(!s.crypto);
 assert(dex_auth_protocol_init(&s,"invalid\"id")==-1);
 puts("PASS: stock AUTH JSON sequence with independent peer vectors; strict fields, escaped keys, malformed JSON, refusal and replay rejection");return 0;
}
