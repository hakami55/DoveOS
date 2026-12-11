#ifndef DEX_JSON_FIELDS_H
#define DEX_JSON_FIELDS_H
#include <stddef.h>
struct json_span {const char *data;size_t length;};
int json_field(struct json_span object,const char *name,struct json_span *out);
int json_string(struct json_span value,char *out,size_t capacity);
int json_true(struct json_span value);
#endif
