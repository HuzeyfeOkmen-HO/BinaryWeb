#include "net_internal.h"
#include <openssl/err.h>
#include <openssl/x509v3.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>

bool bwc_tls_start(bwc_connection *c, const bwc_url *url) {
    c->ctx = SSL_CTX_new(TLS_client_method());
    if (!c->ctx) return false;
    if (SSL_CTX_set_min_proto_version(c->ctx, TLS1_2_VERSION) != 1 ||
        SSL_CTX_set_default_verify_paths(c->ctx) != 1) return false;
    SSL_CTX_set_verify(c->ctx, SSL_VERIFY_PEER, NULL);
    c->ssl = SSL_new(c->ctx); if (!c->ssl) return false;
    if (SSL_set_fd(c->ssl, c->fd) != 1) return false;
    X509_VERIFY_PARAM *param = SSL_get0_param(c->ssl);
    if (X509_VERIFY_PARAM_set1_host(param, url->host, 0) != 1) return false;
    if (SSL_set_tlsext_host_name(c->ssl, url->host) != 1) return false;
    if (SSL_connect(c->ssl) != 1 || SSL_get_verify_result(c->ssl) != X509_V_OK) return false;
    return true;
}

void bwc_connection_close(bwc_connection *c) {
    if (!c) return;
    if (c->ssl) { (void)SSL_shutdown(c->ssl); SSL_free(c->ssl); }
    if (c->ctx) SSL_CTX_free(c->ctx);
    if (c->fd >= 0) close(c->fd);
    c->ssl = NULL; c->ctx = NULL; c->fd = -1;
}
ssize_t bwc_connection_read(bwc_connection *c, void *buf, size_t n) {
    if (c->ssl) { int r = SSL_read(c->ssl, buf, n > 2147483647u ? 2147483647 : (int)n); if (r > 0) return r; int e=SSL_get_error(c->ssl,r); if (e==SSL_ERROR_ZERO_RETURN) return 0; errno=EIO; return -1; }
    return read(c->fd, buf, n);
}
ssize_t bwc_connection_write(bwc_connection *c, const void *buf, size_t n) {
    if (c->ssl) { int r = SSL_write(c->ssl, buf, n > 2147483647u ? 2147483647 : (int)n); if (r > 0) return r; errno=EIO; return -1; }
    return write(c->fd, buf, n);
}
