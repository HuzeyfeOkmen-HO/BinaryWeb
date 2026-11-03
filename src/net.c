#include "net_internal.h"
#include <netdb.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <unistd.h>
#include <string.h>

int bwc_net_connect(const bwc_url *const url) {
    struct addrinfo hints, *res = NULL;
    memset(&hints, 0, sizeof(hints)); hints.ai_family = AF_UNSPEC; hints.ai_socktype = SOCK_STREAM;
    if (getaddrinfo(url->host, url->port, &hints, &res) != 0) return -1;
    int fd = -1;
    for (struct addrinfo *it=res; it; it=it->ai_next) {
        fd = socket(it->ai_family, it->ai_socktype, it->ai_protocol); if (fd < 0) continue;
        struct timeval tv = { .tv_sec = BWC_NET_TIMEOUT_SECONDS, .tv_usec = 0 };
        (void)setsockopt(fd, SOL_SOCKET, SO_RCVTIMEO, &tv, sizeof(tv));
        (void)setsockopt(fd, SOL_SOCKET, SO_SNDTIMEO, &tv, sizeof(tv));
        if (connect(fd, it->ai_addr, it->ai_addrlen) == 0) break;
        close(fd); fd = -1;
    }
    freeaddrinfo(res); return fd;
}
