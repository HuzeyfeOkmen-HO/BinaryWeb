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

#ifndef BWC_BW_TRANSPORT_H
#define BWC_BW_TRANSPORT_H

#include "bwc/common.h"
#include "bwc/bw_security.h"
#include "bwc/bw_netaddr.h"
#include "bwc/bw_protocol.h"
#include <stddef.h>
#include <stdint.h>

#define BW_TRANSPORT_MAX_STREAMS 256
#define BW_TRANSPORT_MAX_FRAME_SIZE (65536 - BW_SECURITY_TAG_SIZE)
#define BW_TRANSPORT_DEFAULT_PORT BW_PORT_DEFAULT
#define BW_TRANSPORT_MAX_CONNECTIONS 1000
#define BW_TRANSPORT_RETRANS_BUFFER_SIZE 128

typedef enum {
    BW_TRANSPORT_FRAME_DATA = 0x01,
    BW_TRANSPORT_FRAME_ACK = 0x02,
    BW_TRANSPORT_FRAME_SYN = 0x03,
    BW_TRANSPORT_FRAME_FIN = 0x04,
    BW_TRANSPORT_FRAME_PING = 0x05,
    BW_TRANSPORT_FRAME_DISCOVERY = 0x06,
    BW_TRANSPORT_FRAME_DATA_FRAG = 0x07 /* non-final fragment of a chunked message */
} BwTransportFrameType;

typedef enum {
    BW_TRANSPORT_STATE_CLOSED = 0,
    BW_TRANSPORT_STATE_SYN_SENT,
    BW_TRANSPORT_STATE_SYN_RECEIVED,
    BW_TRANSPORT_STATE_ESTABLISHED,
    BW_TRANSPORT_STATE_FIN_SENT,
    BW_TRANSPORT_STATE_FIN_RECEIVED
} BwTransportState;

typedef enum {
    BW_TRANSPORT_BACKEND_BWKM = 0,
    /* Device network mode: frames are handed to bwkm.ko, which
     * forwards them over raw-IP sockets running BinaryWeb's own
     * L4 protocol (IPPROTO_BW, see bw_protocol.h). Not TCP, not
     * UDP: no socket is opened by userspace at all. */
    BW_TRANSPORT_BACKEND_NET = 1
} BwTransportBackend;

/* Streaming fileshare wire protocol (bw_server <-> bw_client):
 * an 8-byte little-endian size header (BW_FILESHARE_NOT_FOUND when
 * the file does not exist), then the body as a sequence of messages
 * of at most BW_FILE_STREAM_CHUNK plaintext bytes. Every message is
 * end-to-end encrypted and fragmented by the transport layer. */
#define BW_FILESHARE_HEADER_SIZE 8U
#define BW_FILESHARE_NOT_FOUND UINT64_MAX
#define BW_FILE_STREAM_CHUNK 32768U

typedef struct {
    uint8_t type;
    uint8_t length[3];
    uint32_t stream_id;
    uint64_t sequence;
    uint16_t dst_port;
    /* Ephemeral source port assigned by the sender at connect
       time. Lets a server demultiplex frames arriving on its
       shared listen socket to the right connection (each with its
       own session key), instead of assuming the first established
       connection gets everything — the v1.0.0 repeated-connection
       bug. NET mode only; local bwkm mode leaves it 0. */
    uint16_t src_port;
    uint8_t payload[BW_TRANSPORT_MAX_FRAME_SIZE];
    size_t payload_length;
} BwTransportFrame;

typedef struct {
    BwTransportFrame frame;
    uint64_t send_time;
    uint64_t retrans_count;
    bool is_acked;
} BwTransportRetransEntry;

typedef struct {
    uint32_t stream_id;
    uint64_t sent_sequence;
    uint64_t acked_sequence;
    uint64_t window_size;
    uint64_t last_activity;
    bool is_active;
    bool is_closed;
} BwTransportStream;

typedef struct {
    int socket;
    BwSecuritySessionKey session_key;
    BwSecurityNonce send_nonce;
    BwSecurityNonce recv_nonce;
    BwTransportStream streams[BW_TRANSPORT_MAX_STREAMS];
    size_t active_streams;
    uint64_t last_activity;
    bool is_established;
    uint32_t next_stream_id;
    uint64_t cwnd;
    uint64_t ssthresh;
    uint64_t rtt_min;
    uint64_t rtt_avg;
    uint64_t bytes_in_flight;
    BwTransportRetransEntry retrans_buffer[BW_TRANSPORT_RETRANS_BUFFER_SIZE];
    size_t retrans_count;
    BwTransportState state;
    uint16_t peer_port;
    /* This connection's own ephemeral port (client side, NET
       mode): stamped into frame.src_port so the server can match
       replies and DATA frames to this connection. 0 on the server
       side and in local bwkm mode. */
    uint16_t local_port;
    bool owns_socket;
    /* True for connections accepted by a transport server. In NET
       mode server-side replies are addressed with dst_port 0 (see
       bw_transport_out_dst_port) so same-host loopback traffic is
       routed by configured-peer match instead of being captured by
       the server's own listen slot. */
    bool is_server_side;
    uint8_t recv_buf[BW_TRANSPORT_MAX_FRAME_SIZE];
    size_t recv_len;
    uint32_t recv_stream;
    BwTransportBackend backend;
    /* Message reassembly for chunked sends (NET backend):
     * DATA_FRAG chunks append here until the final DATA chunk. */
    uint8_t frag_buf[BW_TRANSPORT_MAX_FRAME_SIZE];
    size_t frag_len;
    uint32_t frag_stream;
    /* Next in-order sequence expected on frag_stream. Persists
       across messages (never reset on delivery) so duplicates of a
       completed message are recognised; see bw_transport_ingest_data. */
    uint64_t frag_next_seq;
    bool frag_seq_init;
    bool frag_active;
} BwTransportConnection;

typedef struct {
    BwTransportConnection connections[BW_TRANSPORT_MAX_CONNECTIONS];
    size_t connection_count;
    int listen_socket;
    uint16_t port;
    bool is_running;
    void *user_data;
    BwTransportBackend backend;
    /* Server ML-KEM keypair for the encrypted handshake (optional;
     * when set, SYN-ACK carries the public key and the client
     * encapsulates the session secret to it). Not owned. */
    const BwSecurityKeyPair *key_pair;
} BwTransportServer;

typedef struct {
    BwTransportConnection *active_connection;
    BwTransportConnection connections[BW_TRANSPORT_MAX_CONNECTIONS];
    size_t connection_count;
    bool is_connected;
    BwTransportBackend backend;
} BwTransportClient;

/* Frame operations */
bool bw_transport_frame_init(BwTransportFrame *frame, BwTransportFrameType type,
                             uint32_t stream_id, const uint8_t *payload,
                             size_t payload_length);
bool bw_transport_frame_serialize(const BwTransportFrame *frame, uint8_t *buffer,
                                  size_t buffer_size, size_t *out_length);
bool bw_transport_frame_deserialize(const uint8_t *buffer, size_t buffer_length,
                                    BwTransportFrame *frame);

/* Server operations */
BwTransportServer *bw_transport_server_create(uint16_t port);
void bw_transport_server_destroy(BwTransportServer *server);
bool bw_transport_server_start(BwTransportServer *server);
bool bw_transport_server_stop(BwTransportServer *server);
bool bw_transport_server_accept(BwTransportServer *server,
                                 BwTransportConnection **connection);
bool bw_transport_server_set_keypair(BwTransportServer *server,
                                     const BwSecurityKeyPair *key_pair);
bool bw_transport_server_process(BwTransportServer *server, int timeout_ms);

/* Client operations */
BwTransportClient *bw_transport_client_create(void);
void bw_transport_client_destroy(BwTransportClient *client);
bool bw_transport_client_connect(BwTransportClient *client, const char *address,
                                 uint16_t port, const BwSecurityKeyPair *local_key,
                                 const uint8_t *remote_node_id);
bool bw_transport_client_disconnect(BwTransportClient *client);
bool bw_transport_client_send(BwTransportClient *client, const uint8_t *data,
                              size_t data_length, uint32_t stream_id);
bool bw_transport_client_receive(BwTransportClient *client, uint8_t *buffer,
                                 size_t buffer_size, size_t *out_length,
                                 uint32_t *stream_id);

/* Connection operations */
bool bw_transport_connection_send(BwTransportConnection *conn, const uint8_t *data,
                                   size_t data_length, uint32_t stream_id);
bool bw_transport_connection_receive(BwTransportConnection *conn, uint8_t *buffer,
                                     size_t buffer_size, size_t *out_length,
                                     uint32_t *stream_id);
void bw_transport_connection_close(BwTransportConnection *conn);

/* Stream operations */
uint32_t bw_transport_stream_create(BwTransportConnection *conn);
bool bw_transport_stream_close(BwTransportConnection *conn, uint32_t stream_id);
bool bw_transport_stream_is_active(const BwTransportConnection *conn, uint32_t stream_id);

/* Utility functions */
bool bw_transport_ping(BwTransportConnection *conn, uint32_t *latency_ms);
uint64_t bw_transport_get_rtt(const BwTransportConnection *conn);
uint64_t bw_transport_get_throughput(const BwTransportConnection *conn);

#endif