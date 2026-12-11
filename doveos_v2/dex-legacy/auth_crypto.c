/* Interoperability with the stock Android device DeXonPC protocol. Ephemeral keys and
 * established crypto primitives come from the existing portable BoringSSL. */
#include "auth_crypto.h"
#include <openssl/bn.h>
#include <openssl/crypto.h>
#include <openssl/ec.h>
#include <openssl/ecdh.h>
#include <openssl/evp.h>
#include <openssl/hmac.h>
#include <openssl/md5.h>
#include <openssl/obj_mac.h>
#include <openssl/sha.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
struct dex_auth {EC_KEY *key;uint8_t session[32];int ready;};
struct dex_auth *dex_auth_new(void){
 struct dex_auth *s=calloc(1,sizeof *s);if(!s)return NULL;
 s->key=EC_KEY_new_by_curve_name(NID_secp521r1);
 if(!s->key||EC_KEY_generate_key(s->key)!=1){dex_auth_free(s);return NULL;}return s;
}
void dex_auth_free(struct dex_auth *s){if(s){EC_KEY_free(s->key);OPENSSL_cleanse(s,sizeof *s);free(s);}}
int dex_auth_public(struct dex_auth *s,uint8_t out[133]){
 if(!s||!s->key)return -1;
 return EC_POINT_point2oct(EC_KEY_get0_group(s->key),EC_KEY_get0_public_key(s->key),POINT_CONVERSION_UNCOMPRESSED,out,133,NULL)==133?0:-1;
}
static int mac(const uint8_t secret[66],const char *message,uint8_t out[32]){
 unsigned n=0;return HMAC(EVP_sha256(),secret,66,(const uint8_t*)message,strlen(message),out,&n)&&n==32?0:-1;
}
int dex_auth_accept(struct dex_auth *s,const uint8_t peer[133],const uint8_t commitment[32],
 const char *host,const char *phone,const uint8_t phone_hmac[32],uint8_t host_hmac[32]){
 uint8_t own[133],digest[32],secret[66]={0},expected[32];char local_b64[181],peer_b64[181],message[1024],hex[133];
 EC_POINT *point=NULL;int result=-1;
 if(!s||!s->key||!host||!phone||strlen(host)>128||strlen(phone)>128)return -1;
 s->ready=0;OPENSSL_cleanse(s->session,sizeof s->session);
 SHA256(peer,133,digest);if(CRYPTO_memcmp(digest,commitment,32)||peer[0]!=4||dex_auth_public(s,own))goto out;
 const EC_GROUP *group=EC_KEY_get0_group(s->key);point=EC_POINT_new(group);
 if(!point||EC_POINT_oct2point(group,point,peer,133,NULL)!=1||EC_POINT_is_on_curve(group,point,NULL)!=1||EC_POINT_is_at_infinity(group,point))goto out;
 if(ECDH_compute_key(secret,sizeof secret,point,s->key,NULL)!=66)goto out;
 if(EVP_EncodeBlock((uint8_t*)local_b64,own,133)!=180||EVP_EncodeBlock((uint8_t*)peer_b64,peer,133)!=180)goto out;
 local_b64[180]=peer_b64[180]=0;
 int count=snprintf(message,sizeof message,"%s%s%s%s",local_b64,peer_b64,host,phone);
 if(count<0||(size_t)count>=sizeof message||mac(secret,message,expected)||CRYPTO_memcmp(expected,phone_hmac,32))goto out;
 count=snprintf(message,sizeof message,"%s%s%s%s",peer_b64,local_b64,phone,host);
 if(count<0||(size_t)count>=sizeof message||mac(secret,message,host_hmac))goto out;
 static const char digits[]="0123456789ABCDEF";
 for(unsigned i=0;i<66;i++){hex[i*2]=digits[secret[i]>>4];hex[i*2+1]=digits[secret[i]&15];}hex[132]=0;
 count=snprintf(message,sizeof message,"%s%s%s",hex,host,phone);
 if(count<0||(size_t)count>=sizeof message)goto out;
 SHA256((uint8_t*)message,(size_t)count,s->session);s->ready=1;result=0;
out:
 EC_POINT_free(point);OPENSSL_cleanse(secret,sizeof secret);OPENSSL_cleanse(message,sizeof message);
 OPENSSL_cleanse(hex,sizeof hex);OPENSSL_cleanse(expected,sizeof expected);return result;
}
int dex_auth_cipher(struct dex_auth *s,int encrypt,const uint8_t *input,size_t length,uint8_t *out,size_t capacity){
 static const char seed[]="com.sec.android.sidesync";uint8_t iv[16];EVP_CIPHER_CTX *ctx=NULL;int n=0,last=0,result=-1;
 if(!s||!s->ready||!input||!length||length>1048576||capacity<length+16)return -1;
 MD5((const uint8_t*)seed,sizeof seed-1,iv);ctx=EVP_CIPHER_CTX_new();if(!ctx)return -1;
 if(EVP_CipherInit_ex(ctx,EVP_aes_256_cbc(),NULL,s->session,iv,encrypt)!=1||
    EVP_CipherUpdate(ctx,out,&n,input,(int)length)!=1||EVP_CipherFinal_ex(ctx,out+n,&last)!=1)goto out;
 result=n+last;
out:
 if(result<0)OPENSSL_cleanse(out,capacity);EVP_CIPHER_CTX_free(ctx);OPENSSL_cleanse(iv,sizeof iv);return result;
}
#ifdef DEX_AUTH_TEST
struct dex_auth *dex_auth_test_scalar(unsigned scalar){
 struct dex_auth *s=calloc(1,sizeof *s);BIGNUM *d=BN_new();EC_POINT *p=NULL;
 if(!s||!d)goto fail;s->key=EC_KEY_new_by_curve_name(NID_secp521r1);if(!s->key)goto fail;
 const EC_GROUP *g=EC_KEY_get0_group(s->key);p=EC_POINT_new(g);
 if(!p||!scalar||BN_set_word(d,scalar)!=1||EC_POINT_mul(g,p,d,NULL,NULL,NULL)!=1||
 EC_KEY_set_private_key(s->key,d)!=1||EC_KEY_set_public_key(s->key,p)!=1)goto fail;
 BN_clear_free(d);EC_POINT_free(p);return s;
fail:BN_clear_free(d);EC_POINT_free(p);dex_auth_free(s);return NULL;
}
#endif
