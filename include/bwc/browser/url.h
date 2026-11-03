#ifndef BWC_BROWSER_URL_H
#define BWC_BROWSER_URL_H
#include <stdbool.h>
#include <stddef.h>
#define BWC_URL_MAX 4096
#define BWC_HOST_MAX 255
#define BWC_PATH_MAX 3072
typedef struct { char original[BWC_URL_MAX]; char scheme[8]; char host[BWC_HOST_MAX+1]; char path[BWC_PATH_MAX]; unsigned short port; } BwcUrl;
bool bwc_url_parse_https(const char *input, BwcUrl *out, char *error, size_t error_cap);
bool bwc_url_looks_like_url(const char *input);
#endif
