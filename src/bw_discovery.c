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

    /* Send to multicast group */
    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = inet_addr(BW_DISCOVERY_MULTICAST_GROUP);
    addr.sin_port = htons(BW_DISCOVERY_MULTICAST_PORT);

    const ssize_t sent = sendto(ctx->multicast_socket, &msg, sizeof(msg), 0,
                                (struct sockaddr *)&addr, sizeof(addr));
    if (sent < 0) {
        (void)fprintf(stderr, "bwc: failed to send announce: %s\n", strerror(errno));
        return false;
    }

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

    const int ready = select(ctx->multicast_socket + 1, &read_fds, nullptr, nullptr, &tv);
    if (ready < 0) {
        (void)fprintf(stderr, "bwc: select error: %s\n", strerror(errno));
        return false;
    }

    if (ready == 0) {
        /* Timeout */
        return true;
    }

    /* Receive message */
    BwDiscoveryMessage msg;
    struct sockaddr_in from_addr;
    socklen_t from_len = sizeof(from_addr);

    const ssize_t received = recvfrom(ctx->multicast_socket, &msg, sizeof(msg), 0,
                                      (struct sockaddr *)&from_addr, &from_len);
    if (received < 0) {
        (void)fprintf(stderr, "bwc: recvfrom error: %s\n", strerror(errno));
        return false;
    }

    /* Process message based on type */
    switch (msg.type) {
        case BW_DISCOVERY_MSG_ANNOUNCE: {
            BwDiscoveryPeer peer;
            (void)memcpy(peer.node_id, msg.node_id, BW_DISCOVERY_NODE_ID_SIZE);
            peer.port = ntohs(msg.port);
            (void)snprintf(peer.address, sizeof(peer.address), "%s",
                          inet_ntoa(from_addr.sin_addr));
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
