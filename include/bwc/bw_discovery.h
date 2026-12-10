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

#ifndef BWC_BW_DISCOVERY_H
#define BWC_BW_DISCOVERY_H

#include "bwc/common.h"
#include "bwc/bw_security.h"
#include <stddef.h>
#include <stdint.h>

#define BW_DISCOVERY_MULTICAST_PORT 5353
#define BW_DISCOVERY_MULTICAST_GROUP "224.0.0.1"
#define BW_DISCOVERY_MULTICAST_GROUP6 "ff02::b2"
#define BW_DISCOVERY_MAX_PEERS 256
#define BW_DISCOVERY_NODE_ID_SIZE 32U
#define BW_DISCOVERY_MAX_ADVERTISED_SERVICES 16

typedef struct {
    uint8_t node_id[BW_DISCOVERY_NODE_ID_SIZE];
    char address[64];  /* IPv4 or IPv6 string */
    char mac[18];      /* peer hardware MAC "aa:bb:...", "" when unknown */
    uint16_t port;
    uint64_t last_seen;
    uint32_t latency_ms;
    bool is_online;
} BwDiscoveryPeer;

typedef struct {
    char name[64];
    uint16_t port;
    char description[256];
} BwDiscoveryService;

typedef struct {
    BwDiscoveryPeer peers[BW_DISCOVERY_MAX_PEERS];
    size_t peer_count;
    BwDiscoveryService services[BW_DISCOVERY_MAX_ADVERTISED_SERVICES];
    size_t service_count;
    int multicast_socket;
    int multicast_socket6;
    bool is_running;
    BwSecurityKeyPair *keypair;
    void *user_data;
} BwDiscoveryContext;

typedef void (*BwDiscoveryPeerCallback)(const BwDiscoveryPeer *peer, void *user_data);
typedef void (*BwDiscoveryServiceCallback)(const BwDiscoveryService *service, void *user_data);

/* Context management */
BwDiscoveryContext *bw_discovery_create(void);
void bw_discovery_destroy(BwDiscoveryContext *ctx);
bool bw_discovery_set_keypair(BwDiscoveryContext *ctx, BwSecurityKeyPair *keypair);

/* Discovery lifecycle */
bool bw_discovery_start(BwDiscoveryContext *ctx);
bool bw_discovery_stop(BwDiscoveryContext *ctx);
bool bw_discovery_is_running(const BwDiscoveryContext *ctx);

/* Peer management */
bool bw_discovery_announce(BwDiscoveryContext *ctx, uint16_t port);
bool bw_discovery_add_peer(BwDiscoveryContext *ctx, const BwDiscoveryPeer *peer);
bool bw_discovery_remove_peer(BwDiscoveryContext *ctx, const uint8_t *node_id);
const BwDiscoveryPeer *bw_discovery_find_peer(const BwDiscoveryContext *ctx,
                                               const uint8_t *node_id);
const BwDiscoveryPeer *bw_discovery_get_peers(const BwDiscoveryContext *ctx,
                                                size_t *peer_count);

/* Service advertisement */
bool bw_discovery_advertise_service(BwDiscoveryContext *ctx, const BwDiscoveryService *service);
bool bw_discovery_remove_service(BwDiscoveryContext *ctx, const char *service_name);
const BwDiscoveryService *bw_discovery_get_services(const BwDiscoveryContext *ctx,
                                                     size_t *service_count);

/* Callbacks */
bool bw_discovery_set_peer_callback(BwDiscoveryContext *ctx,
                                    BwDiscoveryPeerCallback callback,
                                    void *user_data);
bool bw_discovery_set_service_callback(BwDiscoveryContext *ctx,
                                       BwDiscoveryServiceCallback callback,
                                       void *user_data);

/* Discovery events */
bool bw_discovery_process_events(BwDiscoveryContext *ctx, int timeout_ms);

/* Utility functions */
bool bw_discovery_ping_peer(BwDiscoveryContext *ctx, const uint8_t *node_id);
uint32_t bw_discovery_measure_latency(BwDiscoveryContext *ctx, const uint8_t *node_id);

#endif
