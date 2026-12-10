/*
 * bw_netaddr — BinaryWeb network addressing & configuration.
 *
 * Single source of truth for network endpoints. No endpoint (host/port)
 * may be hardcoded in callers; everything resolves through here so the
 * public network can be launched and reconfigured without recompiling.
 *
 * Environment overrides:
 *   BW_PORT        listen/connect port (decimal 1..65535, default 8443)
 *   BW_HOST        default peer host for local clients (default: the
 *                  device's real interface IP, else 127.0.0.1)
 *   BW_BIND_ADDR   server bind address (default: wildcard, empty)
 *   BW_IFACE        force a specific network interface (e.g. "eth0")
 *   BW_BOOTSTRAP   comma-separated "host:port,[ipv6]:port,..." peer list
 *
 * Device identity: the node never invents addresses. It reports the
 * addressing of its real network interface (IP + MAC as seen by the
 * modem/DHCP/ARP) via bw_primary_interface() / bw_device_identity().
 *
 * Header-only by design: leaf utilities, no link dependency.
 */

#ifndef BWC_BW_NETADDR_H
#define BWC_BW_NETADDR_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <arpa/inet.h>
#include <netinet/in.h>
#ifdef __linux__
#include <ifaddrs.h>
#include <linux/if_packet.h>
#include <net/if.h>
#include <sys/socket.h>
/* ifa_flags bits (stable kernel ABI); glibc hides the macros without
 * _DEFAULT_SOURCE, so provide fallbacks when they are missing. */
#ifndef IFF_UP
#define IFF_UP 0x0001
#endif
#ifndef IFF_LOOPBACK
#define IFF_LOOPBACK 0x0008
#endif
#endif

/* Canonical default port of the BW network. */
#define BW_PORT_DEFAULT 8443U

/* Bounded string copy: always NUL-terminates when out_size > 0. */
static inline void bw_copy_text(char *out, size_t out_size, const char *src)
{
    if (!out || out_size == 0) return;
    size_t len = strlen(src);
    if (len >= out_size) len = out_size - 1;
    (void)memcpy(out, src, len);
    out[len] = '\0';
}

/* Debug logging gate: BW_DEBUG=1 enables BW_DEBUG(...) lines. */
static inline bool bw_debug_enabled(void)
{
    static int cached = -1;
    if (cached < 0) {
        const char *e = getenv("BW_DEBUG");
        cached = (e && *e && strcmp(e, "0") != 0) ? 1 : 0;
    }
    return cached == 1;
}

#define BW_DEBUG(...)                                                    \
    do {                                                                 \
        if (bw_debug_enabled()) {                                        \
            (void)fprintf(stderr, __VA_ARGS__);                          \
        }                                                                \
    } while (0)

/* Default network port: BW_PORT env override, else BW_PORT_DEFAULT. */
static inline uint16_t bw_default_port(void)
{
    const char *e = getenv("BW_PORT");
    if (e && *e) {
        unsigned long v = 0;
        bool ok = true;
        for (const char *p = e; *p; p++) {
            if (*p < '0' || *p > '9') { ok = false; break; }
            v = v * 10UL + (unsigned long)(*p - '0');
            if (v > 65535UL) { ok = false; break; }
        }
        if (ok && v >= 1) return (uint16_t)v;
    }
    return (uint16_t)BW_PORT_DEFAULT;
}

/* ------------------------------------------------------------------ */
/* Local device identity: real interface IP + MAC (modem-visible).     */
/* The node never invents addresses: it reports the addressing of the  */
/* physical interface the modem/DHCP/ARP actually sees.                 */
/* ------------------------------------------------------------------ */

typedef struct {
    char name[16];         /* interface name, e.g. "eth0" */
    uint8_t mac[6];        /* hardware address (valid when has_mac) */
    bool has_mac;
    char ipv4[16];         /* dotted quad, "" when absent */
    char ipv6[46];         /* preferred IPv6 literal, "" when absent */
    bool has_global_ipv6;  /* ipv6 is global (not link-local/loopback) */
    bool is_loopback;
    bool is_up;
} BwLocalInterface;

static inline bool bw_mac_nonzero(const uint8_t mac[6])
{
    bool nonzero = false;
    for (size_t i = 0; i < 6; i++) {
        if (mac[i] != 0) nonzero = true;
    }
    return nonzero;
}

static inline bool bw_mac_to_string(const uint8_t mac[6], char *out, size_t out_size)
{
    static const char hex[] = "0123456789abcdef";
    if (!mac || !out || out_size < 18) return false;
    size_t o = 0;
    for (size_t i = 0; i < 6; i++) {
        out[o++] = hex[(mac[i] >> 4) & 0xF];
        out[o++] = hex[mac[i] & 0xF];
        if (i < 5) out[o++] = ':';
    }
    out[o] = '\0';
    return true;
}

static inline int bw_hex_value(char c)
{
    if (c >= '0' && c <= '9') return c - '0';
    if (c >= 'a' && c <= 'f') return c - 'a' + 10;
    if (c >= 'A' && c <= 'F') return c - 'A' + 10;
    return -1;
}

/* Parse "aa:bb:cc:dd:ee:ff" into 6 bytes. False on any malformed input. */
static inline bool bw_mac_parse(const char *s, uint8_t mac_out[6])
{
    if (!s || !mac_out) return false;
    uint8_t tmp[6];
    for (size_t i = 0; i < 6; i++) {
        const int hi = bw_hex_value(s[0]);
        if (hi < 0 || s[0] == '\0') return false;
        const int lo = bw_hex_value(s[1]);
        if (lo < 0) return false;
        tmp[i] = (uint8_t)((hi << 4) | lo);
        s += 2;
        if (i < 5) {
            if (*s != ':') return false;
            s++;
        }
    }
    if (*s != '\0') return false;
    (void)memcpy(mac_out, tmp, 6);
    return true;
}

/* Global = routable unicast: has scope 0 and is not unspecified,
 * loopback, or link-local (fe80::/10). */
static inline bool bw_ipv6_is_global(const struct in6_addr *addr, uint32_t scope_id)
{
    if (scope_id != 0) return false;
    if (IN6_IS_ADDR_UNSPECIFIED(addr) || IN6_IS_ADDR_LOOPBACK(addr)) return false;
    if (addr->s6_addr[0] == 0xfe && (addr->s6_addr[1] & 0xc0) == 0x80) return false;
    return true;
}

/* Fill *out with the addressing of one named interface (IP + MAC from
 * the OS interface table). Returns false when the interface is unknown. */
static inline bool bw_interface_by_name(const char *name, BwLocalInterface *out)
{
    if (!name || !*name || !out) return false;
    (void)memset(out, 0, sizeof(*out));
    bw_copy_text(out->name, sizeof(out->name), name);
#ifdef __linux__
    struct ifaddrs *addrs = nullptr;
    if (getifaddrs(&addrs) != 0) return false;
    bool found = false;
    for (struct ifaddrs *p = addrs; p; p = p->ifa_next) {
        if (!p->ifa_name || strcmp(p->ifa_name, name) != 0) continue;
        found = true;
        if (p->ifa_flags & (unsigned)IFF_UP) out->is_up = true;
        if (p->ifa_flags & (unsigned)IFF_LOOPBACK) out->is_loopback = true;
        if (!p->ifa_addr) continue;
        if (p->ifa_addr->sa_family == AF_PACKET) {
            const struct sockaddr_ll *ll =
                (const struct sockaddr_ll *)(const void *)p->ifa_addr;
            if (ll->sll_halen == 6) {
                uint8_t m[6];
                for (size_t i = 0; i < 6; i++) m[i] = ll->sll_addr[i];
                if (bw_mac_nonzero(m)) {
                    (void)memcpy(out->mac, m, 6);
                    out->has_mac = true;
                }
            }
        } else if (p->ifa_addr->sa_family == AF_INET) {
            const struct sockaddr_in *sin =
                (const struct sockaddr_in *)(const void *)p->ifa_addr;
            char buf[16];
            if (!out->ipv4[0] &&
                inet_ntop(AF_INET, &sin->sin_addr, buf, sizeof(buf))) {
                bw_copy_text(out->ipv4, sizeof(out->ipv4), buf);
            }
        } else if (p->ifa_addr->sa_family == AF_INET6) {
            const struct sockaddr_in6 *sin6 =
                (const struct sockaddr_in6 *)(const void *)p->ifa_addr;
            const bool global =
                bw_ipv6_is_global(&sin6->sin6_addr, sin6->sin6_scope_id);
            char buf[46];
            if (inet_ntop(AF_INET6, &sin6->sin6_addr, buf, sizeof(buf))) {
                if (!out->ipv6[0] || (global && !out->has_global_ipv6)) {
                    bw_copy_text(out->ipv6, sizeof(out->ipv6), buf);
                    out->has_global_ipv6 = global;
                }
            }
        }
    }
    freeifaddrs(addrs);
    return found;
#else
    return false;
#endif
}

static inline int bw_interface_score(const BwLocalInterface *iface)
{
    if (!iface) return -1;
    if (iface->is_loopback) return 1; /* last-resort fallback */
    int score = 0;
    if (iface->is_up) score += 10;
    if (iface->has_mac) score += 20;
    if (iface->ipv4[0]) score += 30;
    if (iface->has_global_ipv6 && iface->ipv6[0]) score += 60;
    else if (iface->ipv6[0]) score += 5;
    return score;
}

/* Primary device interface: BW_IFACE env override, else the best real
 * (non-loopback, MAC-bearing) interface. Loopback only as last resort.
 * Returns false when no interface could be read at all. */
static inline bool bw_primary_interface(BwLocalInterface *out)
{
    if (!out) return false;
    (void)memset(out, 0, sizeof(*out));
    const char *forced = getenv("BW_IFACE");
    if (forced && *forced) return bw_interface_by_name(forced, out);
#ifdef __linux__
    struct ifaddrs *addrs = nullptr;
    if (getifaddrs(&addrs) != 0) return false;
    char names[32][16];
    size_t count = 0;
    for (struct ifaddrs *p = addrs; p; p = p->ifa_next) {
        if (!p->ifa_name) continue;
        bool seen = false;
        for (size_t i = 0; i < count; i++) {
            if (strcmp(names[i], p->ifa_name) == 0) { seen = true; break; }
        }
        if (!seen && count < 32) {
            bw_copy_text(names[count], sizeof(names[count]), p->ifa_name);
            count++;
        }
    }
    freeifaddrs(addrs);
    BwLocalInterface best;
    (void)memset(&best, 0, sizeof(best));
    int best_score = 0;
    bool have_best = false;
    for (size_t i = 0; i < count; i++) {
        BwLocalInterface cur;
        if (!bw_interface_by_name(names[i], &cur)) continue;
        if (!cur.has_mac && !cur.is_loopback) continue; /* modem needs the real MAC */
        const int s = bw_interface_score(&cur);
        if (!have_best || s > best_score) {
            best = cur;
            best_score = s;
            have_best = true;
        }
    }
    if (have_best) {
        *out = best;
        return true;
    }
    return false;
#else
    return false;
#endif
}

/* Bounded append used to build identity strings without snprintf. */
static inline void bw_append_text(char *out, size_t out_size, size_t *len, const char *s)
{
    if (!out || out_size == 0 || !len || !s) return;
    while (*s && *len < out_size - 1) {
        out[*len] = *s;
        (*len)++;
        s++;
    }
    out[*len] = '\0';
}

/* One-line device identity: "eth0 mac=aa:.. ipv4=.. ipv6=..".
 * On failure writes "loopback" (when out is usable) and returns false. */
static inline bool bw_device_identity(BwLocalInterface *iface_out, char *out,
                                      size_t out_size)
{
    BwLocalInterface dev;
    const bool ok = bw_primary_interface(&dev);
    if (iface_out) *iface_out = dev;
    if (!out || out_size == 0) return ok;
    if (!ok) {
        bw_copy_text(out, out_size, "loopback");
        return false;
    }
    char mac_str[18];
    const char *mac_txt = "-";
    if (dev.has_mac && bw_mac_to_string(dev.mac, mac_str, sizeof(mac_str))) {
        mac_txt = mac_str;
    }
    size_t len = 0;
    out[0] = '\0';
    bw_append_text(out, out_size, &len, dev.name[0] ? dev.name : "-");
    bw_append_text(out, out_size, &len, " mac=");
    bw_append_text(out, out_size, &len, mac_txt);
    bw_append_text(out, out_size, &len, " ipv4=");
    bw_append_text(out, out_size, &len, dev.ipv4[0] ? dev.ipv4 : "-");
    bw_append_text(out, out_size, &len, " ipv6=");
    bw_append_text(out, out_size, &len, dev.ipv6[0] ? dev.ipv6 : "-");
    return true;
}

/* Default peer host: BW_HOST env override, else the device's real
 * interface IP (global IPv6 preferred, then IPv4, then any IPv6),
 * else loopback. NOTE: the interface answer lives in thread-local
 * storage; copy it if it must survive the next call on this thread. */
static inline const char *bw_default_host(void)
{
    const char *e = getenv("BW_HOST");
    if (e && *e) return e;
    static _Thread_local char addr[46];
    BwLocalInterface iface;
    if (bw_primary_interface(&iface)) {
        const char *pick = nullptr;
        if (iface.has_global_ipv6 && iface.ipv6[0]) pick = iface.ipv6;
        else if (iface.ipv4[0]) pick = iface.ipv4;
        else if (iface.ipv6[0]) pick = iface.ipv6;
        if (pick) {
            bw_copy_text(addr, sizeof(addr), pick);
            return addr;
        }
    }
    return "127.0.0.1";
}

/* Server bind address: BW_BIND_ADDR env override, else empty (wildcard). */
static inline void bw_bind_addr(char *out, size_t out_size)
{
    const char *e = getenv("BW_BIND_ADDR");
    bw_copy_text(out, out_size, (e && *e) ? e : "");
}

/* Bootstrap peer list (comma-separated endpoints): BW_BOOTSTRAP env
 * override, else the built-in seed peers. */
static inline void bw_bootstrap_list(char *out, size_t out_size)
{
    const char *e = getenv("BW_BOOTSTRAP");
    bw_copy_text(out, out_size,
                 (e && *e) ? e : "127.0.0.1:9443,bw.binaryweb.com:8443");
}

/*
 * Parse one endpoint token into host + port.
 * Accepted forms:
 *   "host"            -> default_port
 *   "host:port"       -> explicit port (single colon, all-digit port)
 *   "[ipv6]:port"     -> bracketed IPv6 with port
 *   "[ipv6]"          -> bracketed IPv6, default_port
 *   "2001:db8::1"     -> bare IPv6 literal (>1 colon), default_port
 * Host is copied NUL-terminated (brackets stripped). Returns false on
 * malformed input, empty host, oversized host, or bad port.
 */
static inline bool bw_parse_endpoint(const char *tok, char *host, size_t host_size,
                                     uint16_t *port_out, uint16_t default_port)
{
    if (!tok || !host || host_size == 0 || !port_out) return false;
    *port_out = default_port;

    const char *host_begin = tok;
    const char *host_end = NULL; /* one past the last host character */
    const char *port_str = NULL;

    if (tok[0] == '[') {
        const char *close = strchr(tok, ']');
        if (!close) return false;
        host_begin = tok + 1;
        host_end = close;
        if (close[1] == ':') {
            port_str = close + 2;
        } else if (close[1] != '\0') {
            return false;
        }
    } else {
        size_t colons = 0;
        const char *last_colon = NULL;
        for (const char *p = tok; *p; p++) {
            if (*p == ':') { colons++; last_colon = p; }
        }
        if (colons == 1 && last_colon) {
            host_end = last_colon;
            port_str = last_colon + 1;
        } else {
            host_end = tok + strlen(tok);
        }
    }

    const size_t host_len = (size_t)(host_end - host_begin);
    if (host_len == 0 || host_len >= host_size) return false;

    if (port_str) {
        if (*port_str == '\0') return false;
        unsigned long v = 0;
        for (const char *p = port_str; *p; p++) {
            if (*p < '0' || *p > '9') return false;
            v = v * 10UL + (unsigned long)(*p - '0');
            if (v > 65535UL) return false;
        }
        if (v == 0) return false;
        *port_out = (uint16_t)v;
    }

    (void)memcpy(host, host_begin, host_len);
    host[host_len] = '\0';
    return true;
}

#endif /* BWC_BW_NETADDR_H */
