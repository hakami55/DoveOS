#include "auth_crypto.h"
#include "auth_test_vectors.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
int main(void){
 struct dex_auth *s=dex_auth_test_scalar(1);assert(s);
 uint8_t pub[133],mac[32],out[512],bad[133];
 assert(dex_auth_public(s,pub)==0&&!memcmp(pub,test_host_public,133));
 assert(dex_auth_accept(s,test_peer_public,test_commitment,"DoveOS-test","Phone-test",test_phone_hmac,mac)==0);
 assert(!memcmp(mac,test_host_hmac,32));
 int n=dex_auth_cipher(s,1,test_plaintext,sizeof test_plaintext,out,sizeof out);
 assert(n==sizeof test_ciphertext&&!memcmp(out,test_ciphertext,sizeof test_ciphertext));
 n=dex_auth_cipher(s,0,test_ciphertext,sizeof test_ciphertext,out,sizeof out);
 assert(n==sizeof test_plaintext&&!memcmp(out,test_plaintext,sizeof test_plaintext));
 memcpy(bad,test_peer_public,133);bad[23]^=1;
 assert(dex_auth_accept(s,bad,test_commitment,"DoveOS-test","Phone-test",test_phone_hmac,mac)==-1);
 assert(dex_auth_cipher(s,1,test_plaintext,sizeof test_plaintext,out,sizeof out)==-1);
 memcpy(bad,test_phone_hmac,32);bad[3]^=1;
 assert(dex_auth_accept(s,test_peer_public,test_commitment,"DoveOS-test","Phone-test",bad,mac)==-1);
 dex_auth_free(s);s=dex_auth_new();assert(s&&dex_auth_public(s,pub)==0&&memcmp(pub,test_host_public,133));dex_auth_free(s);
 puts("PASS: independent P-521, SHA commitment, both HMAC directions, session key, AES-CBC, tamper rejection, fresh key generation");return 0;
}
