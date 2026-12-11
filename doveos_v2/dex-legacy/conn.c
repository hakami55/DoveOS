#include "conn.h"
#include <stdlib.h>
#include <string.h>

uint32_t conn_u32(const uint8_t *p) {
    return (uint32_t)p[0] | (uint32_t)p[1] << 8 | (uint32_t)p[2] << 16 | (uint32_t)p[3] << 24;
}
void conn_put32(uint8_t *p, uint32_t n) {
    p[0] = (uint8_t)n; p[1] = (uint8_t)(n >> 8);
    p[2] = (uint8_t)(n >> 16); p[3] = (uint8_t)(n >> 24);
}
int conn_header(const uint8_t *p, size_t n, struct conn_header *out) {
    if (n < 12) return 0;
    if (memcmp(p, "CONN", 4)) return -1;
    out->type = conn_u32(p + 4); out->length = conn_u32(p + 8);
    if (out->length < 16 || out->length > CONN_MAX_FRAME) return -1;
    if (n < 16) return 0;
    out->category = conn_u32(p + 12);
    if (out->category < 1 || out->category > 3 || (out->category != 3 && out->length < 20)) return -1;
    if (out->category == 3) out->request_id = 0;
    else { if (n < 20) return 0; out->request_id = conn_u32(p + 16); }
    return n >= out->length ? 1 : 0;
}
void conn_request(uint8_t out[20], uint32_t type, uint32_t id) {
    memcpy(out, "CONN", 4); conn_put32(out + 4, type); conn_put32(out + 8, 20);
    conn_put32(out + 12, 1); conn_put32(out + 16, id);
}
void conn_version_response(uint8_t out[96], uint32_t id) {
    memset(out, 0, 96); conn_request(out, 2, id);
    conn_put32(out + 8, 96); conn_put32(out + 12, 2);
    conn_put32(out + 24, 2); /* Mac service advertises protocol 2.0. */
    memcpy(out + 32, "DoveOS USB DeX research", 22);
}
void conn_reference_config(struct conn_config *out) {
    static const uint32_t values[13] = {
        3000, 4095, 4095, 262080, 65520, 1048576, 1048576,
        1048576, 1048576, 524288, 262144, 524288, 262144
    };
    out->os = 1; /* The legacy Windows host's negotiated compatibility mode. */
    memcpy(out->field, values, sizeof values);
}
void conn_config_request(uint8_t out[74], uint32_t id, const struct conn_config *config) {
    memset(out, 0, 74); conn_request(out, 22, id); conn_put32(out + 8, 74);
    out[20] = (uint8_t)config->os; out[21] = (uint8_t)(config->os >> 8);
    for (unsigned i = 0; i < 13; ++i) conn_put32(out + 22 + i * 4, config->field[i]);
}
int conn_config_response(const uint8_t *p, size_t n, struct conn_config *out) {
    struct conn_header h;
    if (n != 78 || conn_header(p,n,&h) != 1 || h.type != 22 ||
        h.category != 2 || h.length != 78 || conn_u32(p+20) != 0) return -1;
    out->os = (uint16_t)(p[24] | (uint16_t)p[25] << 8);
    for (unsigned i = 0; i < 13; ++i) out->field[i] = conn_u32(p + 26 + i*4);
    /* Transport sizes used in allocations must remain bounded on this dock. */
    if (out->field[0] < 100 || out->field[0] > 60000 ||
        out->field[1] < 116 || out->field[1] > CONN_MAX_FRAME ||
        out->field[2] < 116 || out->field[2] > CONN_MAX_FRAME) return -1;
    return 0;
}
int conn_open_request(uint8_t out[116], uint32_t id, uint32_t cfg, const char *suid, uint32_t port) {
    size_t len = strlen(suid);
    if (!len || len > 63 || !port || port > 65535) return -1;
    memset(out,0,116); conn_request(out,20,id); conn_put32(out+8,116);
    conn_put32(out+20,cfg); memcpy(out+24,suid,len);
    out[88]=1;out[89]=1;out[90]=28; /* Captured packed parameter version/size header. */
    conn_put32(out+92,2); /* Connect to a TCP listener on the phone. */
    conn_put32(out+96,4);conn_put32(out+100,6);conn_put32(out+104,port);
    return 0;
}
void conn_connect_request(uint8_t out[44], uint32_t id, uint32_t cfg, uint32_t local_socket) {
    memset(out,0,44);conn_request(out,3,id);conn_put32(out+8,44);
    conn_put32(out+20,cfg);conn_put32(out+40,local_socket);
}
int conn_data_request(uint8_t *out, size_t capacity, uint32_t id, uint32_t cfg,
    uint32_t local_socket, uint32_t peer_socket, uint32_t port, const void *payload, size_t n) {
    if (!payload || !n || n > CONN_MAX_FRAME-56 || capacity < n+56 || port>65535) return -1;
    memset(out,0,56);conn_request(out,5,id);conn_put32(out+8,(uint32_t)n+56);
    conn_put32(out+20,6);conn_put32(out+24,cfg);conn_put32(out+28,4);
    conn_put32(out+32,local_socket);conn_put32(out+36,peer_socket);
    conn_put32(out+40,port);conn_put32(out+44,port);conn_put32(out+48,56);conn_put32(out+52,(uint32_t)n);
    memcpy(out+56,payload,n);return (int)n+56;
}
void conn_data_response(uint8_t out[32], uint32_t id, uint32_t message_length) {
    memset(out,0,32);conn_request(out,5,id);conn_put32(out+8,32);conn_put32(out+12,2);conn_put32(out+24,message_length);
}
int conn_app_attached(uint8_t out[336], const char *tag, const char *host_id) {
    size_t t=strlen(tag),h=strlen(host_id);
    if(!t || t>255 || !h || h>63)return -1;
    memset(out,0,336);memcpy(out,"CONN",4);conn_put32(out+4,12);
    conn_put32(out+8,336);conn_put32(out+12,3);
    memcpy(out+16,tag,t);memcpy(out+272,host_id,h);return 0;
}
int conn_close_request(uint8_t out[88], uint32_t id, uint32_t cfg, const char *suid) {
    size_t n=strlen(suid);if(!n||n>63||!cfg)return -1;
    memset(out,0,88);conn_request(out,21,id);conn_put32(out+8,88);
    memcpy(out+20,suid,n);conn_put32(out+84,cfg);return 0;
}
void conn_connect_response(uint8_t out[52],uint32_t id,uint32_t cfg,uint32_t local_socket){
    memset(out,0,52);conn_request(out,3,id);conn_put32(out+8,52);conn_put32(out+12,2);
    conn_put32(out+28,cfg);memcpy(out+32,"127.0.0.1",9);conn_put32(out+48,local_socket);
}
int conn_stream_init(struct conn_stream *s) {
    memset(s,0,sizeof *s);s->data = malloc(CONN_MAX_FRAME); return s->data ? 0 : -1;
}
void conn_stream_destroy(struct conn_stream *s) { free(s->data); s->data = NULL; s->used = 0; }
int conn_stream_feed(struct conn_stream *s, const uint8_t *data, size_t n,
                     conn_callback callback, void *context) {
    while (n) {
        size_t room = CONN_MAX_FRAME - s->used, take = n < room ? n : room;
        if (!take) return -1;
        memcpy(s->data + s->used, data, take); s->used += take; data += take; n -= take;
        for (;;) {
            /* Samsung's original USB writer appends exactly 0x5a to a
             * max-packet-aligned batch to avoid a ZLP. This is outside CONN
             * lengths. Recognize it only between messages and only before a
             * valid next header, including when USB reads split the padding.
             * Do not search for magic or discard arbitrary damaged bytes. */
            if(s->allow_usb_padding&&s->messages&&s->used&&s->data[0]==0x5a){
                if(s->used<5)break;
                if(memcmp(s->data+1,"CONN",4))return -1;
                struct conn_header next;int candidate=conn_header(s->data+1,s->used-1,&next);
                if(candidate<0)return -1;
                if(!candidate&&s->used<21)break;
                s->used--;memmove(s->data,s->data+1,s->used);s->usb_padding_bytes++;
            }
            struct conn_header h;
            int status = conn_header(s->data, s->used, &h);
            if (status < 0) return -1;
            if (!status) break;
            int result = callback(s->data, h.length, context);
            if (result) return result;
            s->messages++;
            s->used -= h.length; memmove(s->data, s->data + h.length, s->used);
        }
    }
    return 0;
}
static int finish_interface(struct conn_usb *candidate, unsigned in_count,
                            unsigned out_count, int matched, struct conn_usb *out,
                            unsigned *found) {
    if (!matched) return 0;
    if (in_count != 1 || out_count != 1 || !candidate->max_packet) return -1;
    *out = *candidate; ++*found; return 0;
}
int conn_usb_descriptors(const uint8_t *p, size_t n, unsigned configuration,
                         struct conn_usb *out) {
    unsigned active = 0, in_count = 0, out_count = 0, found = 0;
    int matched = 0;
    struct conn_usb candidate = {0};
    if (n < 18 || p[0] != 18 || p[1] != 1) return -1;
    for (size_t pos = 0; pos < n;) {
        unsigned len = p[pos], type;
        if (len < 2 || len > n - pos) return -1;
        type = p[pos + 1];
        if (type == 2 || type == 4) {
            if (finish_interface(&candidate, in_count, out_count, matched, out, &found)) return -1;
            matched = 0; in_count = out_count = 0; memset(&candidate, 0, sizeof candidate);
        }
        if (type == 2) {
            if (len < 9) return -1;
            active = p[pos + 5] == configuration;
        } else if (type == 4) {
            if (len < 9) return -1;
            matched = active && p[pos + 3] == 0 && p[pos + 5] == 0xff &&
                p[pos + 6] == 0x40 && (p[pos + 7] == 2 || p[pos + 7] == 3);
            candidate.interface_number = p[pos + 2]; candidate.protocol = p[pos + 7];
        } else if (type == 5 && matched) {
            if (len < 7) return -1;
            if ((p[pos + 3] & 3) == 2) {
                unsigned packet = p[pos + 4] | (unsigned)p[pos + 5] << 8;
                if (p[pos + 2] & 0x80) { candidate.ep_in = p[pos + 2]; ++in_count; }
                else { candidate.ep_out = p[pos + 2]; ++out_count; }
                if (packet > candidate.max_packet) candidate.max_packet = packet;
            }
        }
        pos += len;
    }
    if (finish_interface(&candidate, in_count, out_count, matched, out, &found)) return -1;
    return found == 1 ? 1 : found ? -1 : 0;
}
