#include "net_internal.h"
#include <ctype.h>
#include <stdio.h>
#include <string.h>

static bool copy_part(char *dst, size_t cap, const char *src, size_t n) {
    if (n == 0 || n >= cap) return false;
    memcpy(dst, src, n); dst[n] = '\0'; return true;
}

bool bwc_url_parse(const char *input, bwc_url *out) {
    if (!input || !out) return false;
    memset(out, 0, sizeof(*out));
    const char *sep = strstr(input, "://");
    if (!sep || (size_t)(sep - input) >= sizeof(out->scheme)) return false;
    size_t sn = (size_t)(sep - input);
    for (size_t i = 0; i < sn; ++i) out->scheme[i] = (char)tolower((unsigned char)input[i]);
    out->scheme[sn] = '\0';
    if (strcmp(out->scheme, "https") == 0) { out->https = true; strcpy(out->port, "443"); }
    else if (strcmp(out->scheme, "http") == 0) { out->https = false; strcpy(out->port, "80"); }
    else return false;

    const char *authority = sep + 3;
    const char *end = authority + strcspn(authority, "/?#");
    if (authority == end || memchr(authority, '@', (size_t)(end-authority))) return false;
    const char *host_start = authority, *host_end = end, *port_start = NULL;
    if (*host_start == '[') {
        const char *bracket = memchr(host_start, ']', (size_t)(end-host_start));
        if (!bracket) return false;
        host_start++; host_end = bracket;
        if (bracket + 1 < end) { if (bracket[1] != ':') return false; port_start = bracket + 2; }
    } else {
        const char *colon = memchr(authority, ':', (size_t)(end-authority));
        if (colon) { host_end = colon; port_start = colon + 1; }
    }
    if (!copy_part(out->host, sizeof(out->host), host_start, (size_t)(host_end-host_start))) return false;
    if (port_start) {
        if (!copy_part(out->port, sizeof(out->port), port_start, (size_t)(end-port_start))) return false;
        for (const char *p=port_start; p<end; ++p) if (!isdigit((unsigned char)*p)) return false;
    }
    if (*end == '\0') strcpy(out->target, "/");
    else if (*end == '#') strcpy(out->target, "/");
    else if (*end == '?') { if (snprintf(out->target, sizeof(out->target), "/%s", end) >= (int)sizeof(out->target)) return false; }
    else { size_t n = strcspn(end, "#"); if (!copy_part(out->target, sizeof(out->target), end, n)) return false; }
    return true;
}

bool bwc_url_resolve_redirect(const bwc_url *base, const char *loc, bwc_url *out) {
    if (!base || !loc || !*loc || !out) return false;
    if (strstr(loc, "://")) return bwc_url_parse(loc, out);
    char buf[8192];
    if (loc[0] == '/') {
        if (snprintf(buf, sizeof(buf), "%s://%s%s%s%s", base->scheme,
            strchr(base->host, ':') ? "[" : "", base->host,
            strchr(base->host, ':') ? "]" : "", "") >= (int)sizeof(buf)) return false;
        size_t used = strlen(buf);
        if (strcmp(base->port, base->https ? "443" : "80") != 0) {
            if (snprintf(buf+used, sizeof(buf)-used, ":%s%s", base->port, loc) >= (int)(sizeof(buf)-used)) return false;
        } else if (snprintf(buf+used, sizeof(buf)-used, "%s", loc) >= (int)(sizeof(buf)-used)) return false;
    } else if (loc[0] == '?') {
        char origin[1024];
        if (snprintf(origin, sizeof(origin), "%s://%s%s%s%s", base->scheme,
            strchr(base->host, ':') ? "[" : "", base->host,
            strchr(base->host, ':') ? "]" : "", "") >= (int)sizeof(origin)) return false;
        size_t used = strlen(origin);
        if (strcmp(base->port, base->https ? "443" : "80") != 0) used += (size_t)snprintf(origin+used, sizeof(origin)-used, ":%s", base->port);
        char *q = strchr(base->target, '?');
        size_t pathn = q ? (size_t)(q-base->target) : strlen(base->target);
        if (snprintf(buf, sizeof(buf), "%.*s%.*s", (int)strlen(origin), origin, (int)pathn, base->target) >= (int)sizeof(buf)) return false;
        if (strlen(buf) + strlen(loc) >= sizeof(buf)) return false;
        strcat(buf, loc);
    } else {
        char target[4096];
        size_t n = strlen(base->target); if (n >= sizeof(target)) return false; memcpy(target, base->target, n+1);
        char *q = strchr(target, '?'); if (q) *q = '\0';
        char *slash = strrchr(target, '/'); if (!slash) return false; slash[1] = '\0';
        char origin[1024];
        if (snprintf(origin, sizeof(origin), "%s://%s%s%s", base->scheme,
            strchr(base->host, ':') ? "[" : "", base->host,
            strchr(base->host, ':') ? "]" : "") >= (int)sizeof(origin)) return false;
        size_t used = strlen(origin);
        if (strcmp(base->port, base->https ? "443" : "80") != 0) used += (size_t)snprintf(origin+used, sizeof(origin)-used, ":%s", base->port);
        if (snprintf(buf, sizeof(buf), "%s%s%s", origin, target, loc) >= (int)sizeof(buf)) return false;
    }
    return bwc_url_parse(buf, out);
}
