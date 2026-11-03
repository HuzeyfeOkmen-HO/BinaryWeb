#ifndef BWC_NET_INTERNAL_H
#define BWC_NET_INTERNAL_H
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/types.h>
#include <openssl/ssl.h>

#define BWC_NET_MAX_BODY (64u * 1024u * 1024u)
#define BWC_NET_TIMEOUT_SECONDS 15
#define BWC_NET_MAX_REDIRECTS 5

typedef struct {
    char scheme[8];
    char host[256];
    char port[6];
    char target[4096];
    bool https;
} bwc_url;

typedef struct {
    int fd;
    SSL_CTX *ctx;
    SSL *ssl;
} bwc_connection;

typedef struct {
    int status;
    char location[4096];
    char transfer_encoding[64];
    long long content_length;
    bool has_content_length;
} bwc_response_headers;

bool bwc_url_parse(const char *input, bwc_url *out);
bool bwc_url_resolve_redirect(const bwc_url *base, const char *location, bwc_url *out);
int bwc_net_connect(const bwc_url *url);
bool bwc_tls_start(bwc_connection *conn, const bwc_url *url);
void bwc_connection_close(bwc_connection *conn);
ssize_t bwc_connection_read(bwc_connection *conn, void *buf, size_t len);
ssize_t bwc_connection_write(bwc_connection *conn, const void *buf, size_t len);
bool bwc_http_fetch_once(const bwc_url *url, const char *output_path, bwc_response_headers *headers);
#endif
