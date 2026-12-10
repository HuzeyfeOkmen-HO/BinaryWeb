/*
 * bwkm.h — BinaryWeb userspace side of the bwkm.ko char device.
 *
 * Kernel ABI (kernel/bwkm.c):
 *   - /dev/bwkm misc device, 8 slots (4 peer pairs) in v0.7.0.
 *   - ioctl BWKM_SET_SLOT selects endpoint's slot (0=server, 1=client, 2..7=peer pairs).
 *   - write() delivers one message (max 66048 bytes, covering the
 *     largest bw_transport frame since v0.6.1) to the peer ring.
 *   - Network mode (v0.7.0+): the driver owns raw-IP sockets for
 *     BinaryWeb's own L4 protocol (IPPROTO_BW 253; not TCP, not UDP).
 *     BWKM_NET_PEER/BWKM_NET_LISTEN bind a slot to a network
 *     endpoint; write() then forwards to the network and incoming
 *     BW frames are delivered to the slot ring. Userspace stays
 *     rootless - only insmod is privileged (CAP_NET_RAW is used
 *     inside the kernel, not by processes).
 *   - read() pops one message from own ring; poll() reports
 *     POLLIN (data ready), POLLOUT (peer ring has space) and
 *     POLLHUP (peer closed, ring empty).
 *   - Blocking semantics honored since v0.6.0: blocking read/write
 *     sleep until data/space or peer close (EOF/-EPIPE); non-blocking
 *     return -1/EAGAIN. O_NONBLOCK is the default for open();
 *     blocking mode requires explicit bwkm_set_blocking().
 *   - version/get_stats/peer_is_open queries available from v0.5.0+.
 */
#ifndef BWC_BWKM_H
#define BWC_BWKM_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <sys/ioctl.h>
#include <sys/socket.h>
#include <sys/types.h>

#define BWKM_MAX_MESSAGE 66048U
#define BWKM_SLOT_SERVER 0
#define BWKM_SLOT_CLIENT 1
#define BWKM_MAX_SLOTS 8
/* Kernel version code for bwkm.ko >= 1.0.0: (major<<16)|(minor<<8)|patch. */
#define BWKM_VERSION_CODE ((1U << 16) | (0U << 8) | 0U)
#define BWKM_VERSION_MAJOR ((BWKM_VERSION_CODE >> 16) & 0xFFU)
#define BWKM_VERSION_MINOR ((BWKM_VERSION_CODE >> 8) & 0xFFU)
#define BWKM_VERSION_PATCH (BWKM_VERSION_CODE & 0xFFU)

/* ioctl command to select endpoint slot. Mirrors kernel/bwkm.c. */
#define BWKM_SET_SLOT _IOW('B', 1, int)
#define BWKM_GET_VERSION _IOR('B', 2, int)
#define BWKM_GET_STATS _IOR('B', 3, struct bwkm_stats)
#define BWKM_NET_PEER _IOW('B', 4, struct bwkm_net_peer)
#define BWKM_NET_LISTEN _IOW('B', 5, struct bwkm_net_listen)

/* Connection statistics snapshot (mirrors kernel/bwkm.c struct bwkm_stats).
 * Timestamps are CLOCK_MONOTONIC nanoseconds. */
struct bwkm_stats {
    uint32_t version_code; /* (major<<16)|(minor<<8)|patch */
    uint32_t slot;
    uint32_t peer_slot;    /* counterpart slot, -1 if none */
    uint32_t peer_open;    /* peer endpoint currently has an open fd */
    uint32_t queued;       /* messages waiting in my incoming ring */
    uint32_t peer_queued;  /* messages waiting in the peer ring */
    uint32_t dropped;      /* peer messages rejected: my ring was full */
    uint32_t fw_dropped;   /* network packets dropped by the kernel firewall (v1.0.0+) */
    uint64_t rx_total;
    uint64_t tx_total;
    uint64_t last_rx_ns;   /* last time I read a message */
    uint64_t last_tx_ns;   /* last time I sent a message */
    uint64_t peer_last_ns; /* last peer activity (read or sent), for idle checks */
    uint64_t rx_net_total; /* network datagrams delivered to my ring (v1.0.0+) */
    uint64_t tx_net_total; /* network datagrams sent from my slot (v1.0.0+) */
};

/* Network endpoint configuration for BWKM_NET_PEER (mirrors
 * kernel/bwkm.c). addr holds the raw IPv4 (4) or IPv6 (16) bytes;
 * addr_len is sizeof(struct sockaddr_in[6]). Port is unused for
 * raw-IP delivery and kept for symmetry/logging. */
struct bwkm_net_peer {
    uint16_t family;
    uint16_t enabled;
    uint32_t port;
    uint8_t addr[16];
    uint8_t addr_len;
    uint8_t reserved[3];
};

/* Listen configuration for BWKM_NET_LISTEN: incoming BW frames
 * whose header dst_port equals dst_port are routed to this slot. */
struct bwkm_net_listen {
    uint16_t dst_port;
    uint8_t enabled;
    uint8_t reserved;
};

/* Open /dev/bwkm and bind it to a slot. Returns fd or -1 (errno set). */
int bwkm_open(int slot);
/* Send one message to the peer slot. False when len > BWKM_MAX_MESSAGE
 * or the ring is full; errno preserves the kernel error. */
bool bwkm_send(int fd, const uint8_t *data, size_t len);
/* Receive one message. Returns length, or -1 with errno == EAGAIN
 * when no message is queued. */
ssize_t bwkm_recv(int fd, uint8_t *buf, size_t bufsize);
void bwkm_close(int fd);

/* Smart-connection queries against the prefs in bwkm.ko >= 0.5.0:
 * feature negotiation and peer liveness/backpressure checks. */
int bwkm_version(int fd); /* version code, or -1 on failure */
bool bwkm_get_stats(int fd, struct bwkm_stats *out);
static inline bool bwkm_peer_is_open(const struct bwkm_stats *st)
{
    return st && st->peer_open != 0;
}

/* Counterpart slot in the same peer pair (slot ^ 1). */
static inline int bwkm_peer_slot(int slot)
{
    return slot ^ 1;
}

/* Toggle blocking mode (default after bwkm_open() is non-blocking).
 * Blocking read returns 0 on peer EOF, blocking write fails with
 * EPIPE once the peer has closed. False on error (errno set). */
bool bwkm_set_blocking(int fd, bool blocking);

/* Wait until the fd is readable (data or peer close), writable
 * (peer ring has space), or the timeout expires. timeout_ms < 0
 * waits forever. Returns true when readable or writable,
 * false on timeout/error (errno preserved for errors). */
bool bwkm_wait_ready(int fd, int timeout_ms, bool want_read, bool want_write);

/* Receive with an overall timeout: polls first, then reads one
 * message. Returns length >= 0, or -1 with errno == ETIMEDOUT
 * when no message arrived before the deadline. */
ssize_t bwkm_recv_timeout(int fd, uint8_t *buf, size_t bufsize, int timeout_ms);

/* Network mode (bwkm.ko >= 1.0.0): bind this fd's slot to a remote
 * peer address so write() forwards over the network and incoming
 * frames from that peer are delivered to this slot's ring.
 * peer_addr is a resolved sockaddr_in[6] (port ignored, raw-IP).
 * False on error; errno == ENODEV when the driver has no network
 * sockets. */
bool bwkm_net_set_peer(int fd, const struct sockaddr_storage *peer_addr,
                       socklen_t peer_addr_len, bool enabled);

/* Network listen mode: route incoming BW frames whose header
 * dst_port matches to this fd's slot; replies go to the last
 * sender. False on error (errno set as above). */
bool bwkm_net_set_listen(int fd, uint16_t dst_port, bool enabled);

#endif /* BWC_BWKM_H */