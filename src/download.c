#include "net_internal.h"
#include "bwc/network.h"
#include <stdio.h>
#include <string.h>
#include <unistd.h>

static bool same_origin_scheme_ok(const bwc_url *from, const bwc_url *to) {
    /* Never allow an HTTPS-to-HTTP downgrade. */
    return !(from->https && !to->https);
}

bool bwc_download_package(const char *input, const char *output, bool allow_http) {
    if (!input || !output) return false;
    bwc_url current;
    if (!bwc_url_parse(input,&current)) { fprintf(stderr,"bwc: invalid URL\n"); return false; }
    if (!current.https && !allow_http) { fprintf(stderr,"bwc: plain HTTP is disabled; use HTTPS or explicitly allow HTTP\n"); return false; }
    for (unsigned redirects=0;;) {
        bwc_response_headers h;
        if (!bwc_http_fetch_once(&current,output,&h)) { fprintf(stderr,"bwc: network request or response failed\n"); return false; }
        if (h.status>=200 && h.status<300) return true;
        if (h.status==301 || h.status==302 || h.status==303 || h.status==307 || h.status==308) {
            if (redirects++>=BWC_NET_MAX_REDIRECTS || !h.location[0]) { fprintf(stderr,"bwc: invalid or excessive redirects\n"); return false; }
            bwc_url next;
            if (!bwc_url_resolve_redirect(&current,h.location,&next) || !same_origin_scheme_ok(&current,&next) || (!next.https && !allow_http)) {
                fprintf(stderr,"bwc: unsafe or invalid redirect rejected\n"); return false;
            }
            current=next; continue;
        }
        fprintf(stderr,"bwc: HTTP server returned status %d\n",h.status); return false;
    }
}
