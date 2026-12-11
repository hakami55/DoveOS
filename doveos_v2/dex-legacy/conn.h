#ifndef DOVE_CONN_H
#define DOVE_CONN_H
#include <stddef.h>
#include <stdint.h>
#define CONN_MAX_FRAME (1024u * 1024u)
struct conn_header { uint32_t type, length, category, request_id; };
uint32_t conn_u32(const uint8_t *p);
void conn_put32(uint8_t *p, uint32_t n);
int conn_header(const uint8_t *p, size_t n, struct conn_header *out);
void conn_request(uint8_t out[20], uint32_t type, uint32_t id);
void conn_version_response(uint8_t out[96], uint32_t id);
/* Interoperability fields verified against a real Windows/note9 exchange. */
struct conn_config { uint16_t os; uint32_t field[13]; };
void conn_reference_config(struct conn_config *out);
void conn_config_request(uint8_t out[74], uint32_t id, const struct conn_config *config);
int conn_config_response(const uint8_t *p, size_t n, struct conn_config *out);
int conn_open_request(uint8_t out[116], uint32_t id, uint32_t cfg, const char *suid, uint32_t port);
void conn_connect_request(uint8_t out[44], uint32_t id, uint32_t cfg, uint32_t local_socket);
int conn_data_request(uint8_t *out, size_t capacity, uint32_t id, uint32_t cfg,
    uint32_t local_socket, uint32_t peer_socket, uint32_t port, const void *payload, size_t n);
void conn_data_response(uint8_t out[32], uint32_t id, uint32_t message_length);
int conn_app_attached(uint8_t out[336], const char *tag, const char *host_id);
int conn_close_request(uint8_t out[88], uint32_t id, uint32_t cfg, const char *suid);
void conn_connect_response(uint8_t out[52], uint32_t id,uint32_t cfg,uint32_t local_socket);
typedef int (*conn_callback)(const uint8_t *, size_t, void *);
struct conn_stream { uint8_t *data; size_t used; unsigned messages,usb_padding_bytes;int allow_usb_padding; };
int conn_stream_init(struct conn_stream *s);
void conn_stream_destroy(struct conn_stream *s);
int conn_stream_feed(struct conn_stream *s, const uint8_t *data, size_t n,
                     conn_callback callback, void *context);
/* Parse the active configuration's CONN interface at alt 0. Never match ADB/MTP. */
struct conn_usb { unsigned interface_number, protocol, ep_in, ep_out, max_packet; };
int conn_usb_descriptors(const uint8_t *p, size_t n, unsigned configuration,
                         struct conn_usb *out);
#endif
