#ifndef BW_URI_H
#define BW_URI_H
#include <stdbool.h>
#include <stddef.h>
typedef enum { BW_URI_INVALID=0, BW_URI_NATIVE } BwUriScheme;
typedef struct { BwUriScheme scheme; char host[256]; char domain[256]; char path[1024]; unsigned port; bool has_explicit_port; } BwUri;
bool bw_uri_parse(const char *input, BwUri *out);
const char *bw_uri_scheme_name(BwUriScheme scheme);
#endif
