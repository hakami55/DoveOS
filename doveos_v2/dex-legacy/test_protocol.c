#include "conn.h"
#include "capture_fixtures.h"
#include "usb_writer.h"
#include <assert.h>
#include <stdio.h>
#include <string.h>
static unsigned stream_count;
static int count_frame(const uint8_t *p,size_t n,void *unused){
    (void)unused;struct conn_header h;assert(conn_header(p,n,&h)==1&&n==h.length);
    stream_count++;return 0;
}

int main(void) {
    assert(dex_usb_wire_length(512,512)==513&&dex_usb_wire_length(1024,512)==1025);
    assert(dex_usb_wire_length(511,512)==511&&dex_usb_wire_length(64,64)==65);
    assert(!dex_usb_wire_length(1,0)&&!dex_usb_wire_length(SIZE_MAX,512));
    uint8_t request[74],bad[78]; struct conn_config config,phone;
    conn_reference_config(&config);
    conn_config_request(request,conn_u32(captured_config_request+16),&config);
    assert(sizeof captured_config_request==sizeof request);
    assert(memcmp(request,captured_config_request,sizeof request)==0);
    assert(conn_config_response(captured_config_response,sizeof captured_config_response,&phone)==0);
    assert(phone.os==4);
    assert(memcmp(phone.field,config.field,sizeof config.field)==0);
    {
        uint8_t out[4096],body[1024]={0};const char *uuid="00000000-0000-4000-8000-000000000000";
        assert(conn_open_request(out,conn_u32(captured_main_open_request+16),conn_u32(captured_main_open_request+20),uuid,15000)==0);
        assert(!memcmp(out,captured_main_open_request,sizeof captured_main_open_request));
        conn_connect_request(out,conn_u32(captured_connect_request+16),conn_u32(captured_connect_request+20),conn_u32(captured_connect_request+40));
        assert(!memcmp(out,captured_connect_request,sizeof captured_connect_request));
        const uint8_t *p=captured_data_request_prefix;size_t n=conn_u32(p+52);assert(n>=sizeof captured_data_request_prefix-56&&n<sizeof body);
        memcpy(body,p+56,sizeof captured_data_request_prefix-56);
        assert(conn_data_request(out,sizeof out,conn_u32(p+16),conn_u32(p+24),conn_u32(p+32),conn_u32(p+36),conn_u32(p+40),body,n)==(int)n+56);
        assert(!memcmp(out,p,sizeof captured_data_request_prefix));
        p=captured_data_response;conn_data_response(out,conn_u32(p+16),conn_u32(p+24));
        assert(!memcmp(out,p,sizeof captured_data_response));
        p=captured_app_attached;
        assert(conn_app_attached(out,(const char*)p+16,uuid)==0&&!memcmp(out,p,sizeof captured_app_attached));
        /* Close layout independently recovered from the original Mac builder. */
        assert(conn_close_request(out,42,7,uuid)==0&&conn_u32(out+4)==21&&conn_u32(out+8)==88&&conn_u32(out+84)==7&&!strcmp((char*)out+20,uuid));
    }
    for(size_t n=0;n<78;++n)assert(conn_config_response(captured_config_response,n,&phone)==-1);
    memcpy(bad,captured_config_response,78);conn_put32(bad+20,1);
    assert(conn_config_response(bad,78,&phone)==-1);
    {
        static const uint8_t detach[]={0x43,0x4f,0x4e,0x4e,13,0,0,0,16,0,0,0,3,0,0,0};
        struct conn_header h;
        assert(conn_header(detach,sizeof detach,&h)==1 && h.type==13 && h.category==3 && h.request_id==0);
        memcpy(bad,detach,16);conn_put32(bad+12,2);
        assert(conn_header(bad,16,&h)==-1);
    }
    memcpy(bad,captured_config_response,78);conn_put32(bad+30,CONN_MAX_FRAME+1);
    assert(conn_config_response(bad,78,&phone)==-1);
    memcpy(bad,captured_config_response,78);conn_put32(bad+12,1);
    assert(conn_config_response(bad,78,&phone)==-1);
    {
        /* USB reads can split any header/payload and coalesce many messages. */
        uint8_t wire[336+78+16];memcpy(wire,captured_app_attached,336);
        memcpy(wire+336,captured_config_response,78);
        memcpy(wire+414,"CONN",4);conn_put32(wire+418,13);conn_put32(wire+422,16);conn_put32(wire+426,3);
        const size_t chunks[]={1,3,12,16,20,32,64,511,512,4095,16384};
        for(unsigned i=0;i<sizeof chunks/sizeof chunks[0];i++){
            struct conn_stream s;assert(!conn_stream_init(&s));stream_count=0;
            for(unsigned repeat=0;repeat<50;repeat++)for(size_t at=0;at<sizeof wire;){
                size_t n=sizeof wire-at;if(n>chunks[i])n=chunks[i];
                assert(!conn_stream_feed(&s,wire+at,n,count_frame,NULL));at+=n;
            }
            assert(stream_count==150&&!s.used);conn_stream_destroy(&s);
        }
    }
    {
        /* Samsung's ZLP-avoidance byte can arrive by itself, or beside any
         * fragment of the next header. Its value inside a payload is data. */
        uint8_t wire[336+1+78+336];memcpy(wire,captured_app_attached,336);wire[336]=0x5a;
        memcpy(wire+337,captured_config_response,78);memcpy(wire+415,captured_app_attached,336);
        wire[415+100]=0x5a;memcpy(wire+415+101,"CONN",4);
        const size_t chunks[]={1,2,4,12,20,21,64,336,337,511,512,16384};
        for(unsigned i=0;i<sizeof chunks/sizeof chunks[0];i++){
            struct conn_stream s;assert(!conn_stream_init(&s));s.allow_usb_padding=1;stream_count=0;
            for(size_t at=0;at<sizeof wire;){size_t n=sizeof wire-at;if(n>chunks[i])n=chunks[i];
                assert(!conn_stream_feed(&s,wire+at,n,count_frame,NULL));at+=n;}
            assert(stream_count==3&&s.usb_padding_bytes==1&&!s.used);conn_stream_destroy(&s);
        }
        struct conn_stream strict;assert(!conn_stream_init(&strict));
        assert(conn_stream_feed(&strict,wire,sizeof wire,count_frame,NULL)<0);conn_stream_destroy(&strict);
        struct conn_stream first;assert(!conn_stream_init(&first));first.allow_usb_padding=1;
        assert(conn_stream_feed(&first,wire+336,79,count_frame,NULL)<0);conn_stream_destroy(&first);
        wire[336]=0x59;struct conn_stream other;assert(!conn_stream_init(&other));other.allow_usb_padding=1;
        assert(conn_stream_feed(&other,wire,sizeof wire,count_frame,NULL)<0);conn_stream_destroy(&other);
    }
    puts("PASS: CONN framing, fragmentation, Samsung USB padding and strict rejection of other bytes");
    return 0;
}
