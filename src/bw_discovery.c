#define _GNU_SOURCE

/*
 * Copyright (C) 2026 Binary Web Compiler contributors
 *
 * This file is part of Binary Web Compiler (BWC).
 *
 * BWC is free software: you can redistribute it and/or modify it under the
 * terms of the GNU General Public License as published by the Free Software
 * Foundation, either version 3 of the License, or (at your option) any later
 * version.
 *
 * BWC is distributed in the hope that it will be useful, but WITHOUT ANY
 * WARRANTY; without even the implied warranty of MERCHANTABILITY or FITNESS
 * FOR A PARTICULAR PURPOSE. See the GNU General Public License for more
 * details.
 *
 * You should have received a copy of the GNU General Public License along
 * with BWC. If not, see <https://www.gnu.org/licenses/>.
 *
 * SPDX-License-Identifier: GPL-3.0-or-later
 */

#include "bwc/bw_discovery.h"
#include "bwc/bw_netaddr.h"
#include "bwc/bw_security.h"

#include <arpa/inet.h>
#include <errno.h>
#include <net/if.h>
#include <netinet/in.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/socket.h>
#include <sys/time.h>
#include <time.h>
#include <unistd.h>

#ifndef ntohll
static inline uint64_t ntohll(uint64_t value) {
    return __builtin_bswap64(value);
}
#endif

#ifndef htonll
static inline uint64_t htonll(uint64_t value) {
    return __builtin_bswap64(value);
}
#endif

#define BW_DISCOVERY_MAX_MESSAGE_SIZE 2048
#define BW_DISCOVERY_ANNOUNCE_INTERVAL_SEC 30
#define BW_DISCOVERY_PEER_TIMEOUT_SEC 300

typedef enum {
    BW_DISCOVERY_MSG_ANNOUNCE = 0x01,
    BW_DISCOVERY_MSG_PEER_LIST = 0x02,
    BW_DISCOVERY_MSG_SERVICE_AD = 0x03,
    BW_DISCOVERY_MSG_PING = 0x04,
    BW_DISCOVERY_MSG_PONG = 0x05
} BwDiscoveryMessageType;

typedef struct {
    uint8_t type;
    uint8_t node_id[BW_DISCOVERY_NODE_ID_SIZE];
    uint16_t port;
    uint8_t data[BW_DISCOVERY_MAX_MESSAGE_SIZE - 1 - BW_DISCOVERY_NODE_ID_SIZE - 2];
    uint16_t data_length;
} BwDiscoveryMessage;

BwDiscoveryContext *bw_discovery_create(void)
{
    BwDiscoveryContext *ctx = calloc(1, sizeof(BwDiscoveryContext));
    if (ctx == nullptr) {
        (void)fprintf(stderr, "bwc: failed to allocate discovery context\n");
        return nullptr;
    }

    ctx->multicast_socket = -1;
    ctx->multicast_socket6 = -1;
    ctx->is_running = false;
    ctx->peer_count = 0U;
    ctx->service_count = 0U;
    ctx->keypair = nullptr;

    return ctx;
}

void bw_discovery_destroy(BwDiscoveryContext *const ctx)
{
    if (ctx == nullptr) {
        return;
    }

    if (ctx->is_running) {
        (void)bw_discovery_stop(ctx);
    }

    if (ctx->multicast_socket >= 0) {
        close(ctx->multicast_socket);
    }
    if (ctx->multicast_socket6 >= 0) {
        close(ctx->multicast_socket6);
    }

    free(ctx);
}

static bool setup_multicast_socket(BwDiscoveryContext *const ctx)
{
    const int sock = socket(AF_INET, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
    if (sock < 0) {
        (void)fprintf(stderr, "bwc: failed to create multicast socket: %s\n",
                      strerror(errno));
        return false;
    }

    /* Enable reuse address */
    int reuse = 1;
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        (void)fprintf(stderr, "bwc: failed to set SO_REUSEADDR: %s\n", strerror(errno));
        close(sock);
        return false;
    }

    /* Bind to multicast port */
    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    addr.sin_port = htons(BW_DISCOVERY_MULTICAST_PORT);

    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        (void)fprintf(stderr, "bwc: failed to bind multicast socket: %s\n",
                      strerror(errno));
        close(sock);
        return false;
    }

    /* Join multicast group */
    struct ip_mreq mreq;
    mreq.imr_multiaddr.s_addr = inet_addr(BW_DISCOVERY_MULTICAST_GROUP);
    mreq.imr_interface.s_addr = htonl(INADDR_ANY);

    if (setsockopt(sock, IPPROTO_IP, IP_ADD_MEMBERSHIP, &mreq, sizeof(mreq)) < 0) {
        (void)fprintf(stderr, "bwc: failed to join multicast group: %s\n",
                      strerror(errno));
        close(sock);
        return false;
    }

    /* Set multicast TTL */
    unsigned char ttl = 1;
    if (setsockopt(sock, IPPROTO_IP, IP_MULTICAST_TTL, &ttl, sizeof(ttl)) < 0) {
        (void)fprintf(stderr, "bwc: failed to set multicast TTL: %s\n", strerror(errno));
        close(sock);
        return false;
    }

    ctx->multicast_socket = sock;
    return true;
}

/* IPv6 counterpart of setup_multicast_socket: link-local multicast group
 * ff02::b2 on the same port. Failure is non-fatal: discovery degrades
 * to IPv4-only instead of refusing to start. */
static bool setup_multicast_socket6(BwDiscoveryContext *const ctx)
{
    const int sock = socket(AF_INET6, SOCK_DGRAM | SOCK_CLOEXEC, IPPROTO_UDP);
    if (sock < 0) {
        (void)fprintf(stderr, "bwc: IPv6 multicast unavailable (%s), IPv4-only discovery\n",
                      strerror(errno));
        return false;
    }

    int reuse = 1;
    if (setsockopt(sock, SOL_SOCKET, SO_REUSEADDR, &reuse, sizeof(reuse)) < 0) {
        (void)fprintf(stderr, "bwc: failed to set SO_REUSEADDR (v6): %s\n", strerror(errno));
        close(sock);
        return false;
    }

    /* Keep this socket IPv6-only so it never collides with the IPv4 one */
    int v6only = 1;
    if (setsockopt(sock, IPPROTO_IPV6, IPV6_V6ONLY, &v6only, sizeof(v6only)) < 0) {
        (void)fprintf(stderr, "bwc: failed to set IPV6_V6ONLY: %s\n", strerror(errno));
        close(sock);
        return false;
    }

    struct sockaddr_in6 addr6;
    (void)memset(&addr6, 0, sizeof(addr6));
    addr6.sin6_family = AF_INET6;
    addr6.sin6_addr = in6addr_any;
    addr6.sin6_port = htons(BW_DISCOVERY_MULTICAST_PORT);

    if (bind(sock, (struct sockaddr *)&addr6, sizeof(addr6)) < 0) {
        (void)fprintf(stderr, "bwc: failed to bind IPv6 multicast socket: %s\n",
                      strerror(errno));
        close(sock);
        return false;
    }

    struct ipv6_mreq mreq6;
    (void)memset(&mreq6, 0, sizeof(mreq6));
    if (inet_pton(AF_INET6, BW_DISCOVERY_MULTICAST_GROUP6, &mreq6.ipv6mr_multiaddr) != 1) {
        (void)fprintf(stderr, "bwc: invalid IPv6 multicast group\n");
        close(sock);
        return false;
    }
    mreq6.ipv6mr_interface = 0; /* any interface */

    if (setsockopt(sock, IPPROTO_IPV6, IPV6_JOIN_GROUP, &mreq6, sizeof(mreq6)) < 0) {
        (void)fprintf(stderr, "bwc: failed to join IPv6 multicast group: %s\n",
                      strerror(errno));
        close(sock);
        return false;
    }

    /* IPV6_MULTICAST_HOPS takes an int (unlike the IPv4 TTL byte) */
    int hops = 1;
    if (setsockopt(sock, IPPROTO_IPV6, IPV6_MULTICAST_HOPS, &hops, sizeof(hops)) < 0) {
        (void)fprintf(stderr, "bwc: failed to set IPv6 multicast hop limit: %s\n",
                      strerror(errno));
        close(sock);
        return false;
    }

    ctx->multicast_socket6 = sock;
    return true;
}

bool bw_discovery_start(BwDiscoveryContext *const ctx)
{
    if (ctx == nullptr) {
        return false;
    }

    if (ctx->is_running) {
        return true;
    }

    if (!setup_multicast_socket(ctx)) {
        return false;
    }

    /* Dual-stack discovery: IPv6 multicast is best-effort on top of IPv4 */
    (void)setup_multicast_socket6(ctx);

    ctx->is_running = true;
    return true;
}

bool bw_discovery_stop(BwDiscoveryContext *const ctx)
{
    if (ctx == nullptr || !ctx->is_running) {
        return false;
    }

    if (ctx->multicast_socket >= 0) {
        close(ctx->multicast_socket);
        ctx->multicast_socket = -1;
    }
    if (ctx->multicast_socket6 >= 0) {
        close(ctx->multicast_socket6);
        ctx->multicast_socket6 = -1;
    }

    ctx->is_running = false;
    return true;
}

bool bw_discovery_is_running(const BwDiscoveryContext *const ctx)
{
    return ctx != nullptr && ctx->is_running;
}

bool bw_discovery_set_keypair(BwDiscoveryContext *const ctx, BwSecurityKeyPair *const keypair)
{
    if (ctx == nullptr) {
        return false;
    }

    ctx->keypair = keypair;
    return true;
}

bool bw_discovery_announce(BwDiscoveryContext *const ctx, const uint16_t port)
{
    if (ctx == nullptr || !ctx->is_running) {
        return false;
    }

    /* Build announce message */
    BwDiscoveryMessage msg;
    (void)memset(&msg, 0, sizeof(msg));
    msg.type = BW_DISCOVERY_MSG_ANNOUNCE;
    msg.port = htons(port);

    /* Fill node_id from security keypair */
    if (ctx->keypair != nullptr) {
        (void)memcpy(msg.node_id, ctx->keypair->node_id, BW_DISCOVERY_NODE_ID_SIZE);
    } else {
        /* Fallback to random bytes if no keypair */
        for (size_t i = 0; i < BW_DISCOVERY_NODE_ID_SIZE; i++) {
            msg.node_id[i] = (uint8_t)(rand() % 256);
        }
    }

    /* Advertise the real device identity (interface name, MAC, IPs) so
     * peers and the LAN/modem see the hardware address, not an invented
     * one. Payload format: "ifname mac=aa:.. ipv4=.. ipv6=.." */
    {
        char identity[160];
        if (bw_device_identity(nullptr, identity, sizeof(identity))) {
            size_t len = 0;
            bw_append_text((char *)(void *)msg.data, sizeof(msg.data), &len, identity);
            msg.data_length = (uint16_t)len;
        }
    }

    /* Send to both multicast groups (dual-stack discovery) */
    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(BW_DISCOVERY_MULTICAST_GROUP);
    addr.sin_port = htons(BW_DISCOVERY_MULTICAST_PORT);

    const ssize_t sent = sendto(ctx->multicast_socket, &msg, sizeof(msg), 0,
                                (struct sockaddr *)&addr, sizeof(addr));

    ssize_t sent6 = -1;
    if (ctx->multicast_socket6 >= 0) {
        struct sockaddr_in6 addr6;
        (void)memset(&addr6, 0, sizeof(addr6));
        addr6.sin6_family = AF_INET6;
        addr6.sin6_port = htons(BW_DISCOVERY_MULTICAST_PORT);
        if (inet_pton(AF_INET6, BW_DISCOVERY_MULTICAST_GROUP6, &addr6.sin6_addr) == 1) {
            sent6 = sendto(ctx->multicast_socket6, &msg, sizeof(msg), 0,
                           (struct sockaddr *)&addr6, sizeof(addr6));
        }
    }

    if (sent < 0 && sent6 < 0) {
        (void)fprintf(stderr, "bwc: failed to send announce: %s\n", strerror(errno));
        return false;
    }

    BW_DEBUG("bwc[discovery]: announce sent v4=%zd v6=%zd port=%u\n",
             sent, sent6, (unsigned)port);
    return true;
}

bool bw_discovery_add_peer(BwDiscoveryContext *const ctx, const BwDiscoveryPeer *const peer)
{
    if (ctx == nullptr || peer == nullptr) {
        return false;
    }

    if (ctx->peer_count >= BW_DISCOVERY_MAX_PEERS) {
        (void)fprintf(stderr, "bwc: peer table full\n");
        return false;
    }

    /* Check if peer already exists */
    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (memcmp(ctx->peers[i].node_id, peer->node_id, BW_DISCOVERY_NODE_ID_SIZE) == 0) {
            /* Update existing peer */
            ctx->peers[i] = *peer;
            ctx->peers[i].last_seen = (uint64_t)time(nullptr);
            return true;
        }
    }

    /* Add new peer */
    ctx->peers[ctx->peer_count] = *peer;
    ctx->peers[ctx->peer_count].last_seen = (uint64_t)time(nullptr);
    ctx->peer_count++;

    return true;
}

bool bw_discovery_remove_peer(BwDiscoveryContext *const ctx, const uint8_t *const node_id)
{
    if (ctx == nullptr || node_id == nullptr) {
        return false;
    }

    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (memcmp(ctx->peers[i].node_id, node_id, BW_DISCOVERY_NODE_ID_SIZE) == 0) {
            /* Remove peer by shifting */
            for (size_t j = i; j + 1 < ctx->peer_count; j++) {
                ctx->peers[j] = ctx->peers[j + 1];
            }
            ctx->peer_count--;
            return true;
        }
    }

    return false;
}

const BwDiscoveryPeer *bw_discovery_find_peer(const BwDiscoveryContext *const ctx,
                                               const uint8_t *const node_id)
{
    if (ctx == nullptr || node_id == nullptr) {
        return nullptr;
    }

    for (size_t i = 0; i < ctx->peer_count; i++) {
        if (memcmp(ctx->peers[i].node_id, node_id, BW_DISCOVERY_NODE_ID_SIZE) == 0) {
            return &ctx->peers[i];
        }
    }

    return nullptr;
}

const BwDiscoveryPeer *bw_discovery_get_peers(const BwDiscoveryContext *const ctx,
                                                size_t *const peer_count)
{
    if (ctx == nullptr) {
        return nullptr;
    }

    if (peer_count != nullptr) {
        *peer_count = ctx->peer_count;
    }

    return ctx->peers;
}

bool bw_discovery_advertise_service(BwDiscoveryContext *const ctx,
                                    const BwDiscoveryService *const service)
{
    if (ctx == nullptr || service == nullptr) {
        return false;
    }

    if (ctx->service_count >= BW_DISCOVERY_MAX_ADVERTISED_SERVICES) {
        (void)fprintf(stderr, "bwc: service table full\n");
        return false;
    }

    /* Check if service already exists */
    for (size_t i = 0; i < ctx->service_count; i++) {
        if (strcmp(ctx->services[i].name, service->name) == 0) {
            /* Update existing service */
            ctx->services[i] = *service;
            return true;
        }
    }

    /* Add new service */
    ctx->services[ctx->service_count] = *service;
    ctx->service_count++;

    return true;
}

bool bw_discovery_remove_service(BwDiscoveryContext *const ctx, const char *const service_name)
{
    if (ctx == nullptr || service_name == nullptr) {
        return false;
    }

    for (size_t i = 0; i < ctx->service_count; i++) {
        if (strcmp(ctx->services[i].name, service_name) == 0) {
            /* Remove service by shifting */
            for (size_t j = i; j + 1 < ctx->service_count; j++) {
                ctx->services[j] = ctx->services[j + 1];
            }
            ctx->service_count--;
            return true;
        }
    }

    return false;
}

const BwDiscoveryService *bw_discovery_get_services(const BwDiscoveryContext *const ctx,
                                                     size_t *const service_count)
{
    if (ctx == nullptr) {
        return nullptr;
    }

    if (service_count != nullptr) {
        *service_count = ctx->service_count;
    }

    return ctx->services;
}

bool bw_discovery_set_peer_callback(BwDiscoveryContext *const ctx,
                                    const BwDiscoveryPeerCallback callback,
                                    void *const user_data)
{
    if (ctx == nullptr) {
        return false;
    }

    /* TODO: Implement callback storage and invocation */
    (void)callback;
    (void)user_data;
    return true;
}

bool bw_discovery_set_service_callback(BwDiscoveryContext *const ctx,
                                       const BwDiscoveryServiceCallback callback,
                                       void *const user_data)
{
    if (ctx == nullptr) {
        return false;
    }

    /* TODO: Implement callback storage and invocation */
    (void)callback;
    (void)user_data;
    return true;
}

/* Extract "mac=aa:bb:..." from an announce payload. Empty on absence
 * or malformed input. Bounds are clamped to what was actually received. */
static void bw_discovery_parse_payload_mac(const BwDiscoveryMessage *const msg,
                                           const ssize_t received,
                                           char *const mac_out,
                                           const size_t mac_size)
{
    if (!mac_out || mac_size == 0) return;
    mac_out[0] = '\0';
    const size_t header = offsetof(BwDiscoveryMessage, data);
    if (!msg || received <= (ssize_t)header) return;
    size_t avail = (size_t)received - header;
    if (avail > sizeof(msg->data)) avail = sizeof(msg->data);
    size_t want = msg->data_length;
    if (want > avail) want = avail;
    for (size_t i = 0; i + 4 <= want; i++) {
        if (memcmp(msg->data + i, "mac=", 4) != 0) continue;
        char token[18];
        size_t tlen = 0;
        size_t j = i + 4;
        while (j < want && tlen < sizeof(token) - 1 &&
               msg->data[j] != ' ' && msg->data[j] != '\0') {
            token[tlen++] = (char)msg->data[j];
            j++;
        }
        token[tlen] = '\0';
        uint8_t mac[6];
        if (bw_mac_parse(token, mac)) {
            (void)bw_mac_to_string(mac, mac_out, mac_size);
        }
        return;
    }
}

bool bw_discovery_process_events(BwDiscoveryContext *const ctx, const int timeout_ms)
{
    if (ctx == nullptr || !ctx->is_running) {
        return false;
    }

    if (ctx->multicast_socket < 0) {
        return false;
    }

    /* Set up timeout */
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    fd_set read_fds;
    FD_ZERO(&read_fds);
    FD_SET(ctx->multicast_socket, &read_fds);
    int maxfd = ctx->multicast_socket;
    if (ctx->multicast_socket6 >= 0) {
        FD_SET(ctx->multicast_socket6, &read_fds);
        if (ctx->multicast_socket6 > maxfd) {
            maxfd = ctx->multicast_socket6;
        }
    }

    const int ready = select(maxfd + 1, &read_fds, nullptr, nullptr, &tv);
    if (ready < 0) {
        (void)fprintf(stderr, "bwc: select error: %s\n", strerror(errno));
        return false;
    }

    if (ready == 0) {
        /* Timeout */
        return true;
    }

    /* Receive from whichever family signalled readiness */
    int src_fd = -1;
    if (ctx->multicast_socket6 >= 0 && FD_ISSET(ctx->multicast_socket6, &read_fds)) {
        src_fd = ctx->multicast_socket6;
    } else if (FD_ISSET(ctx->multicast_socket, &read_fds)) {
        src_fd = ctx->multicast_socket;
    }
    if (src_fd < 0) {
        return true;
    }

    BwDiscoveryMessage msg;
    struct sockaddr_storage from_storage;
    (void)memset(&from_storage, 0, sizeof(from_storage));
    socklen_t from_len = (socklen_t)sizeof(from_storage);

    const ssize_t received = recvfrom(src_fd, &msg, sizeof(msg), 0,
                                      (struct sockaddr *)&from_storage, &from_len);
    if (received < 0) {
        (void)fprintf(stderr, "bwc: recvfrom error: %s\n", strerror(errno));
        return false;
    }

    /* Process message based on type */
    switch (msg.type) {
        case BW_DISCOVERY_MSG_ANNOUNCE: {
            BwDiscoveryPeer peer;
            (void)memset(&peer, 0, sizeof(peer));
            (void)memcpy(peer.node_id, msg.node_id, BW_DISCOVERY_NODE_ID_SIZE);
            peer.port = ntohs(msg.port);
            if (from_storage.ss_family == AF_INET6) {
                const struct sockaddr_in6 *sin6 =
                    (const struct sockaddr_in6 *)(const void *)&from_storage;
                (void)inet_ntop(AF_INET6, &sin6->sin6_addr,
                                peer.address, sizeof(peer.address));
            } else if (from_storage.ss_family == AF_INET) {
                const struct sockaddr_in *sin =
                    (const struct sockaddr_in *)(const void *)&from_storage;
                (void)snprintf(peer.address, sizeof(peer.address), "%s",
                               inet_ntoa(sin->sin_addr));
            }
            bw_discovery_parse_payload_mac(&msg, received, peer.mac, sizeof(peer.mac));
            BW_DEBUG("bwc[discovery]: peer seen %02x%02x%02x%02x @ %s:%u mac %s\n",
                     peer.node_id[0], peer.node_id[1], peer.node_id[2], peer.node_id[3],
                     peer.address, (unsigned)peer.port, peer.mac[0] ? peer.mac : "-");
            peer.last_seen = (uint64_t)time(nullptr);
            peer.latency_ms = 0;
            peer.is_online = true;

            (void)bw_discovery_add_peer(ctx, &peer);
            break;
        }
        case BW_DISCOVERY_MSG_PING:
            /* TODO: Send PONG response */
            break;
        case BW_DISCOVERY_MSG_PONG:
            /* TODO: Update peer latency */
            break;
        default:
            break;
    }

    return true;
}

bool bw_discovery_ping_peer(BwDiscoveryContext *const ctx, const uint8_t *const node_id)
{
    if (ctx == nullptr || node_id == nullptr) {
        return false;
    }

    /* TODO: Implement ping */
    (void)node_id;
    return true;
}

uint32_t bw_discovery_measure_latency(BwDiscoveryContext *const ctx, const uint8_t *const node_id)
{
    if (ctx == nullptr || node_id == nullptr) {
        return 0;
    }

    /* TODO: Implement latency measurement */
    (void)node_id;
    return 0;
}
