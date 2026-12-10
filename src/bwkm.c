/*
 * bwkm.c — BinaryWeb userspace side of the bwkm.ko char device.
 *
 * API: bwkm_open(slot), bwkm_send/recv/close, bwkm_version(), bwkm_get_stats(),
 *      bwkm_peer_is_open().
 *
 * Default mode: O_NONBLOCK open; poll()/select() driven; SIGINT no longer hangs.
 */

#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

#include "bwc/bwkm.h"

#include <errno.h>
#include <arpa/inet.h>
#include <fcntl.h>
#include <netinet/in.h>
#include <poll.h>
#include <stdio.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/types.h>
#include <sys/stat.h>
#include <sys/time.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>

int bwkm_open(int slot)
{
    if (slot < 0 || slot >= BWKM_MAX_SLOTS) {
        errno = EINVAL;
        return -1;
    }

    const char *dev = "/dev/bwkm";
    int fd = open(dev, O_RDWR | O_CLOEXEC);
    if (fd < 0) {
        (void)fprintf(stderr, "bwc: failed to open %s: %s\n", dev, strerror(errno));
        return -1;
    }

    /* Set O_NONBLOCK as default (poll-driven) */
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags >= 0) {
        if (fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
            (void)fprintf(stderr, "bwc: failed to set O_NONBLOCK: %s\n", strerror(errno));
        }
    }

    /* Select the endpoint slot */
    if (ioctl(fd, BWKM_SET_SLOT, slot) < 0) {
        (void)fprintf(stderr, "bwc: ioctl BWKM_SET_SLOT failed: %s\n", strerror(errno));
        close(fd);
        return -1;
    }

    return fd;
}

bool bwkm_send(int fd, const uint8_t *data, size_t len)
{
    if (fd < 0 || data == NULL || len == 0 || len > BWKM_MAX_MESSAGE) {
        errno = EINVAL;
        return false;
    }
    ssize_t wrote = write(fd, data, len);
    if (wrote < 0) {
        return false;
    }
    if ((size_t)wrote != len) {
        errno = EIO;
        return false;
    }
    return true;
}

ssize_t bwkm_recv(int fd, uint8_t *buf, size_t bufsize)
{
    if (fd < 0 || buf == NULL || bufsize == 0) {
        errno = EINVAL;
        return -1;
    }
    ssize_t got = read(fd, buf, bufsize);
    if (got < 0) {
        return -1;
    }
    if ((size_t)got > bufsize) got = (ssize_t)bufsize;
    return got;
}

void bwkm_close(int fd)
{
    if (fd >= 0) close(fd);
}

int bwkm_version(int fd)
{
    if (fd < 0) {
        errno = EINVAL;
        return -1;
    }
    int ver = -1;
    if (ioctl(fd, BWKM_GET_VERSION, &ver) < 0) {
        return (int)BWKM_VERSION_CODE; /* fallback v0.7.0 */
    }
    return ver;
}

bool bwkm_get_stats(int fd, struct bwkm_stats *out)
{
    if (fd < 0 || out == NULL) { errno = EINVAL; return false; }
    if (ioctl(fd, BWKM_GET_STATS, out) < 0) {
        return false;
    }
    return true;
}

bool bwkm_set_blocking(int fd, bool blocking)
{
    if (fd < 0) { errno = EINVAL; return false; }
    int flags = fcntl(fd, F_GETFL, 0);
    if (flags < 0) return false;
    int want = blocking ? (flags & ~O_NONBLOCK) : (flags | O_NONBLOCK);
    if (want == flags) return true;
    return fcntl(fd, F_SETFL, want) == 0;
}

bool bwkm_wait_ready(int fd, int timeout_ms, bool want_read, bool want_write)
{
    if (fd < 0 || (!want_read && !want_write)) { errno = EINVAL; return false; }
    struct pollfd pfd;
    pfd.fd = fd;
    pfd.events = (short)((want_read ? POLLIN : 0) | (want_write ? POLLOUT : 0));
    pfd.revents = 0;
    int rc;
    do {
        rc = poll(&pfd, 1, timeout_ms);
    } while (rc < 0 && errno == EINTR);
    if (rc <= 0) return false;
    if (pfd.revents & (POLLERR | POLLNVAL)) { errno = EIO; return false; }
    if ((want_read && (pfd.revents & (POLLIN | POLLHUP))) ||
        (want_write && (pfd.revents & (POLLOUT | POLLHUP)))) {
        return true;
    }
    return false;
}

ssize_t bwkm_recv_timeout(int fd, uint8_t *buf, size_t bufsize, int timeout_ms)
{
    if (!bwkm_wait_ready(fd, timeout_ms, true, false)) {
        if (errno == 0) errno = ETIMEDOUT;
        return -1;
    }
    return bwkm_recv(fd, buf, bufsize);
}

bool bwkm_net_set_peer(int fd, const struct sockaddr_storage *peer_addr,
                       const socklen_t peer_addr_len, const bool enabled)
{
    if (fd < 0 || peer_addr == nullptr) { errno = EINVAL; return false; }
    if (peer_addr->ss_family != AF_INET && peer_addr->ss_family != AF_INET6) {
        errno = EAFNOSUPPORT;
        return false;
    }
    struct bwkm_net_peer cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.family = (uint16_t)peer_addr->ss_family;
    cfg.enabled = enabled ? 1U : 0U;
    cfg.addr_len = (uint8_t)peer_addr_len;
    if (peer_addr->ss_family == AF_INET) {
        const struct sockaddr_in *sin = (const struct sockaddr_in *)peer_addr;
        cfg.port = ntohs(sin->sin_port);
        memcpy(cfg.addr, &sin->sin_addr, sizeof(sin->sin_addr));
    } else {
        const struct sockaddr_in6 *sin6 = (const struct sockaddr_in6 *)peer_addr;
        cfg.port = ntohs(sin6->sin6_port);
        memcpy(cfg.addr, &sin6->sin6_addr, sizeof(sin6->sin6_addr));
    }
    return ioctl(fd, BWKM_NET_PEER, &cfg) == 0;
}

bool bwkm_net_set_listen(int fd, const uint16_t dst_port, const bool enabled)
{
    if (fd < 0) { errno = EINVAL; return false; }
    struct bwkm_net_listen cfg;
    memset(&cfg, 0, sizeof(cfg));
    cfg.dst_port = dst_port;
    cfg.enabled = enabled ? 1U : 0U;
    return ioctl(fd, BWKM_NET_LISTEN, &cfg) == 0;
}