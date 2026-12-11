/* Bounded JSON field reader for the legacy protocol's small control messages. */
#include "json_fields.h"
#include <string.h>
struct parser {const char *p,*end;};
static void ws(struct parser *s){while(s->p<s->end&&(*s->p==' '||*s->p=='\r'||*s->p=='\n'||*s->p=='\t'))s->p++;}
static int hex(char c){return c>='0'&&c<='9'?c-'0':c>='a'&&c<='f'?c-'a'+10:c>='A'&&c<='F'?c-'A'+10:-1;}
static int string_end(struct parser *s){
 if(s->p==s->end||*s->p++!='"')return -1;
 while(s->p<s->end){unsigned char c=*s->p++;if(c=='"')return 0;if(c<32)return -1;
  if(c=='\\'){if(s->p==s->end)return -1;char e=*s->p++;
   if(e=='u'){for(int i=0;i<4;i++)if(s->p==s->end||hex(*s->p++)<0)return -1;}
   else if(!strchr("\"\\/bfnrt",e))return -1;
  }
 }return -1;
}
static int value(struct parser *s,unsigned depth){
 ws(s);if(s->p==s->end||depth>16)return -1;char c=*s->p;
 if(c=='"')return string_end(s);
 if(c=='{'||c=='['){char end=c=='{'?'}':']';s->p++;ws(s);if(s->p<s->end&&*s->p==end){s->p++;return 0;}
  for(;;){if(c=='{'){ws(s);if(string_end(s))return -1;ws(s);if(s->p==s->end||*s->p++!=':')return -1;}
   if(value(s,depth+1))return -1;ws(s);if(s->p==s->end)return -1;
   if(*s->p==end){s->p++;return 0;}if(*s->p++!=',')return -1;
  }
 }
 for(unsigned i=0;i<3;i++){const char *literal=i==0?"true":i==1?"false":"null";size_t n=strlen(literal);
  if((size_t)(s->end-s->p)>=n&&!memcmp(s->p,literal,n)){s->p+=n;return 0;}}
 if(*s->p=='-')s->p++;if(s->p==s->end)return -1;
 if(*s->p=='0')s->p++;else{if(*s->p<'1'||*s->p>'9')return -1;do{s->p++;}while(s->p<s->end&&*s->p>='0'&&*s->p<='9');}
 if(s->p<s->end&&*s->p=='.'){s->p++;const char *start=s->p;while(s->p<s->end&&*s->p>='0'&&*s->p<='9')s->p++;if(s->p==start)return -1;}
 if(s->p<s->end&&(*s->p=='e'||*s->p=='E')){s->p++;if(s->p<s->end&&(*s->p=='+'||*s->p=='-'))s->p++;const char *start=s->p;while(s->p<s->end&&*s->p>='0'&&*s->p<='9')s->p++;if(s->p==start)return -1;}
 return 0;
}
int json_string(struct json_span v,char *out,size_t cap){
 struct parser s={v.data,v.data+v.length};if(!cap||string_end(&s)||s.p!=s.end)return -1;size_t n=0;
 for(size_t i=1;i+1<v.length;i++){unsigned char c=v.data[i];if(c=='\\'){char e=v.data[++i];
   if(e=='u'){unsigned x=0;for(int k=0;k<4;k++)x=x*16+(unsigned)hex(v.data[++i]);if(!x||x>127)return -1;c=x;}
   else{static const char codes[]="bfnrt",values[]="\b\f\n\r\t";const char *f=strchr(codes,e);c=f?(unsigned char)values[f-codes]:(unsigned char)e;}
  }if(n+1>=cap)return -1;out[n++]=(char)c;
 }out[n]=0;return (int)n;
}
int json_field(struct json_span object,const char *name,struct json_span *out){
 if(!object.data||object.length>1048576)return -1;struct parser s={object.data,object.data+object.length};ws(&s);
 if(s.p==s.end||*s.p++!='{')return -1;int found=0;ws(&s);
 if(s.p<s.end&&*s.p=='}'){s.p++;ws(&s);return s.p==s.end?0:-1;}
 for(;;){ws(&s);const char *key=s.p;if(string_end(&s))return -1;struct json_span k={key,(size_t)(s.p-key)};char decoded[128];int matches=json_string(k,decoded,sizeof decoded)>=0&&!strcmp(decoded,name);
  ws(&s);if(s.p==s.end||*s.p++!=':')return -1;ws(&s);const char *start=s.p;if(value(&s,0))return -1;
  if(matches){if(found)return -1;found=1;out->data=start;out->length=(size_t)(s.p-start);}
  ws(&s);if(s.p==s.end)return -1;if(*s.p=='}'){s.p++;break;}if(*s.p++!=',')return -1;
 }ws(&s);return s.p==s.end?found:-1;
}
int json_true(struct json_span v){return v.length==4&&!memcmp(v.data,"true",4);}
