/* bw_tun.c — BWT over TUN: IPv4 encapsulation (protocol 253). */
#define _DEFAULT_SOURCE
#include "bwc/bw_tun.h"
#include <linux/if.h>
#include <linux/if_tun.h>
#include <sys/ioctl.h>
#include <fcntl.h>
#include <unistd.h>
#include <string.h>
#include <errno.h>
#include <stdlib.h>
#include <stdio.h>

static uint16_t ip_checksum(const uint8_t *h, size_t n) {
    uint32_t s = 0;
    for (size_t i = 0; i < n; i += 2) s += ((uint16_t)h[i] << 8) | (i+1<n ? h[i+1] : 0);
    while (s >> 16) s = (s & 0xffff) + (s >> 16);
    return (uint16_t)~s;
}

static int g_is_bwkm = 0;

int bw_tun_open(const char *name) {
    (void)name;
    int fd = open("/dev/bwkm", O_RDWR);
    if (fd >= 0) {
        g_is_bwkm = 1;
        /* deterministic slot: server (bwt0)=0, client (bwt1)=1 */
        int slot = (strstr(name, "1") != NULL) ? 1 : 0;
        ioctl(fd, _IOW('B', 1, int), slot);
        fprintf(stderr, "bwc: bwkm slot=%d (name=%s)\n", slot, name);
        return fd;
    }
    g_is_bwkm = 0;
    fd = open("/dev/net/tun", O_RDWR);
    if (fd < 0) return -1;
    struct ifreq ifr;
    memset(&ifr, 0, sizeof ifr);
    ifr.ifr_flags = IFF_TUN | IFF_NO_PI;
    strncpy(ifr.ifr_name, name, IFNAMSIZ-1);
    if (ioctl(fd, TUNSETIFF, &ifr) < 0) { close(fd); return -1; }
    /* self-configure: unique IP, route, forwarding, up */
    char cmd[512];
    const char *ip = (strstr(name, "1") != NULL) ? "10.9.0.2/24" : "10.9.0.1/24";
    snprintf(cmd, sizeof cmd,
        "sysctl -w net.ipv4.ip_forward=1 >/dev/null 2>&1; "
        "ip addr add %s dev %s 2>/dev/null; "
        "ip link set %s up 2>/dev/null; "
        "ip route add 10.9.0.0/24 dev %s 2>/dev/null",
        ip, name, name, name);
    (void)system(cmd);
    return fd;
}

bool bw_tun_send(int fd, const uint8_t *frame, size_t len, uint32_t dst_ip, uint32_t src_ip) {
    if (g_is_bwkm) { ssize_t w = write(fd, frame, len); return w == (ssize_t)len; }
    size_t total = 20 + len;
    uint8_t pkt[2048];
    if (total > sizeof pkt) return false;
    memset(pkt, 0, 20);
    pkt[0] = 0x45;
    pkt[2] = (total >> 8) & 0xff; pkt[3] = total & 0xff;
    pkt[8] = 64;
    pkt[9] = 253; /* BW protocol */
    uint16_t ck = ip_checksum(pkt, 20);
    pkt[10] = ck >> 8; pkt[11] = ck & 0xff;
    memcpy(pkt+12, &src_ip, 4);
    memcpy(pkt+16, &dst_ip, 4);
    memcpy(pkt+20, frame, len);
    return write(fd, pkt, total) == (ssize_t)total;
}

size_t bw_tun_recv(int fd, uint8_t *buf, size_t bufsize) {
    if (g_is_bwkm) { ssize_t n = read(fd, buf, bufsize); return n > 0 ? (size_t)n : 0; }
    uint8_t pkt[2048];
    ssize_t n = read(fd, pkt, sizeof pkt);
    if (n < 20) return 0;
    size_t ihl = (size_t)(pkt[0] & 0x0f) * 4;
    if (pkt[9] != 253) return 0;
    size_t len = (size_t)n - ihl;
    if (len > bufsize) len = bufsize;
    memcpy(buf, pkt + ihl, len);
    return len;
}

void bw_tun_close(int fd) { if (fd >= 0) close(fd); }

/* 1-bit connection check: send 1 byte, expect it echoed. Returns true if link ok. */
bool bw_tun_ping(int fd) {
    uint8_t bit = 0x01, rbuf[8];
    if (bw_tun_send(fd, &bit, 1, 0, 0) == false) return false;
    for (int i = 0; i < 20; i++) {
        size_t n = bw_tun_recv(fd, rbuf, sizeof rbuf);
        if (n > 0) return true; /* any response = link alive */
        usleep(1000);
    }
    return false;
}