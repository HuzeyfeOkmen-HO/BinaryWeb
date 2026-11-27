#define _POSIX_C_SOURCE 200809L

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

#include "bwc/bw_transport.h"
#include "bwc/bw_security.h"
#include "bwc/bw_protocol.h"

#include <arpa/inet.h>
#include <errno.h>
#include <netdb.h>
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

#define BW_TRANSPORT_HEADER_SIZE 1U + 3U + 4U + 8U  /* type + length + stream_id + sequence */
#define BW_TRANSPORT_RETRANS_TIMEOUT_US 500000  /* 500ms */
#define BW_TRANSPORT_MAX_RETRANS 3

static uint64_t bw_transport_get_timestamp(void)
{
    struct timeval tv;
    (void)gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
}

bool bw_transport_frame_init(BwTransportFrame *const frame, const BwTransportFrameType type,
                             const uint32_t stream_id, const uint8_t *const payload,
                             const size_t payload_length)
{
    if (frame == nullptr) {
        return false;
    }

    if (payload_length > BW_TRANSPORT_MAX_FRAME_SIZE + BW_SECURITY_TAG_SIZE) {
        (void)fprintf(stderr, "bwc: frame payload too large\n");
        return false;
    }

    (void)memset(frame, 0, sizeof(BwTransportFrame));
    frame->type = (uint8_t)type;
    frame->stream_id = stream_id;
    frame->sequence = 0;  /* Will be set by sender */
    frame->payload_length = payload_length;

    if (payload != nullptr && payload_length > 0U) {
        (void)memcpy(frame->payload, payload, payload_length);
    }

    /* Encode length (24-bit little-endian) */
    frame->length[0] = (uint8_t)(payload_length & 0xFFU);
    frame->length[1] = (uint8_t)((payload_length >> 8U) & 0xFFU);
    frame->length[2] = (uint8_t)((payload_length >> 16U) & 0xFFU);

    return true;
}

bool bw_transport_frame_serialize(const BwTransportFrame *const frame, uint8_t *const buffer,
                                  const size_t buffer_size, size_t *const out_length)
{
    if (frame == nullptr || buffer == nullptr || out_length == nullptr) {
        return false;
    }

    const size_t total_length = BW_TRANSPORT_HEADER_SIZE + frame->payload_length;
    if (total_length > buffer_size) {
        (void)fprintf(stderr, "bwc: buffer too small for frame serialization\n");
        return false;
    }

    size_t offset = 0U;
    buffer[offset++] = frame->type;
    buffer[offset++] = frame->length[0];
    buffer[offset++] = frame->length[1];
    buffer[offset++] = frame->length[2];

    const uint32_t stream_id_le = htonl(frame->stream_id);
    (void)memcpy(buffer + offset, &stream_id_le, sizeof(stream_id_le));
    offset += sizeof(stream_id_le);

    const uint64_t sequence_le = htonll(frame->sequence);
    (void)memcpy(buffer + offset, &sequence_le, sizeof(sequence_le));
    offset += sizeof(sequence_le);

    if (frame->payload_length > 0U) {
        (void)memcpy(buffer + offset, frame->payload, frame->payload_length);
        offset += frame->payload_length;
    }

    *out_length = offset;
    return true;
}

bool bw_transport_frame_deserialize(const uint8_t *const buffer, const size_t buffer_length,
                                    BwTransportFrame *const frame)
{
    if (buffer == nullptr || frame == nullptr) {
        return false;
    }

    if (buffer_length < BW_TRANSPORT_HEADER_SIZE) {
        (void)fprintf(stderr, "bwc: frame too short\n");
        return false;
    }

    size_t offset = 0U;
    frame->type = buffer[offset++];
    frame->length[0] = buffer[offset++];
    frame->length[1] = buffer[offset++];
    frame->length[2] = buffer[offset++];

    const uint32_t payload_length = (uint32_t)frame->length[0] |
                                     ((uint32_t)frame->length[1] << 8U) |
                                     ((uint32_t)frame->length[2] << 16U);

    if (payload_length > BW_TRANSPORT_MAX_FRAME_SIZE) {
        (void)fprintf(stderr, "bwc: frame payload too large\n");
        return false;
    }

    if (buffer_length < BW_TRANSPORT_HEADER_SIZE + payload_length) {
        (void)fprintf(stderr, "bwc: frame truncated\n");
        return false;
    }

    uint32_t stream_id_le;
    (void)memcpy(&stream_id_le, buffer + offset, sizeof(stream_id_le));
    frame->stream_id = ntohl(stream_id_le);
    offset += sizeof(stream_id_le);

    uint64_t sequence_le;
    (void)memcpy(&sequence_le, buffer + offset, sizeof(sequence_le));
    frame->sequence = ntohll(sequence_le);
    offset += sizeof(sequence_le);

    frame->payload_length = payload_length;
    if (payload_length > 0U) {
        (void)memcpy(frame->payload, buffer + offset, payload_length);
    }

    return true;
}

BwTransportServer *bw_transport_server_create(const uint16_t port)
{
    BwTransportServer *server = calloc(1, sizeof(BwTransportServer));
    if (server == nullptr) {
        (void)fprintf(stderr, "bwc: failed to allocate transport server\n");
        return nullptr;
    }

    server->port = port;
    server->listen_socket = -1;
    server->listen_socket6 = -1;
    server->is_running = false;
    server->connection_count = 0U;

    return server;
}

void bw_transport_server_destroy(BwTransportServer *const server)
{
    if (server == nullptr) {
        return;
    }

    if (server->is_running) {
        (void)bw_transport_server_stop(server);
    }

    if (server->listen_socket >= 0) {
        close(server->listen_socket);
    }

    /* Close all connections */
    for (size_t i = 0; i < server->connection_count; i++) {
        if (server->connections[i].socket >= 0) {
            close(server->connections[i].socket);
        }
    }

    free(server);
}

bool bw_transport_server_start(BwTransportServer *const server)
{
    if (server == nullptr) {
        return false;
    }

    if (server->is_running) {
        return true;
    }

    /* Create BW Protocol raw sockets (custom IP protocol, dual-stack v4+v6) */
    const int sock = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_BW);
    if (sock < 0) {
        (void)fprintf(stderr, "bwc: failed to create BW raw socket (need CAP_NET_RAW/root): %s\n", strerror(errno));
        return false;
    }
    int sock6 = socket(AF_INET6, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_BW);
    if (sock6 < 0) {
        (void)fprintf(stderr, "bwc: warning: IPv6 raw socket failed (v4-only): %s\n", strerror(errno));
        sock6 = -1;
    }

    /* Bind IPv4 */
    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    addr.sin_addr.s_addr = htonl(INADDR_ANY);
    if (bind(sock, (struct sockaddr *)&addr, sizeof(addr)) < 0) {
        (void)fprintf(stderr, "bwc: failed to bind BW raw socket: %s\n", strerror(errno));
        close(sock);
        if (sock6 >= 0) close(sock6);
        return false;
    }
    /* Bind IPv6 */
    if (sock6 >= 0) {
        struct sockaddr_in6 addr6;
        (void)memset(&addr6, 0, sizeof(addr6));
        addr6.sin6_family = AF_INET6;
        addr6.sin6_addr = in6addr_any;
        if (bind(sock6, (struct sockaddr *)&addr6, sizeof(addr6)) < 0) {
            (void)fprintf(stderr, "bwc: warning: IPv6 bind failed: %s\n", strerror(errno));
            close(sock6);
            sock6 = -1;
        }
    }

    server->listen_socket = sock;
    server->listen_socket6 = sock6;
    server->is_running = true;
    (void)fprintf(stderr, "bwc: BW raw sockets bound (v4=%d, v6=%d)\n", sock, sock6);

    return true;
}

bool bw_transport_server_stop(BwTransportServer *const server)
{
    if (server == nullptr || !server->is_running) {
        return false;
    }

    if (server->listen_socket >= 0) {
        close(server->listen_socket);
        server->listen_socket = -1;
    }
    if (server->listen_socket6 >= 0) {
        close(server->listen_socket6);
        server->listen_socket6 = -1;
    }

    server->is_running = false;
    return true;
}

bool bw_transport_server_accept(BwTransportServer *const server,
                                 BwTransportConnection **const connection)
{
    if (server == nullptr || connection == nullptr) {
        return false;
    }

    if (server->connection_count >= BW_TRANSPORT_MAX_CONNECTIONS) {
        (void)fprintf(stderr, "bwc: server connection limit reached\n");
        return false;
    }

    /* Find free connection slot */
    size_t slot = server->connection_count;
    for (size_t i = 0; i < server->connection_count; i++) {
        if (server->connections[i].socket < 0) {
            slot = i;
            break;
        }
    }

    BwTransportConnection *conn = &server->connections[slot];
    (void)memset(conn, 0, sizeof(BwTransportConnection));
    conn->socket = -1;
    conn->is_established = false;
    conn->next_stream_id = 1;
    conn->cwnd = 10 * 1460;  /* Initial congestion window ~10 MSS */
    conn->ssthresh = UINT64_MAX;
    conn->rtt_min = UINT64_MAX;
    conn->rtt_avg = 0;
    conn->bytes_in_flight = 0;
    conn->retrans_count = 0;
    conn->state = BW_TRANSPORT_STATE_CLOSED;

    *connection = conn;
    if (slot == server->connection_count) {
        server->connection_count++;
    }
    return true;
}

bool bw_transport_server_process(BwTransportServer *const server, const int timeout_ms)
{
    if (server == nullptr || !server->is_running) {
        return false;
    }

    if (server->listen_socket < 0) {
        return false;
    }

    /* Set up timeout */
    struct timeval tv;
    tv.tv_sec = timeout_ms / 1000;
    tv.tv_usec = (timeout_ms % 1000) * 1000;

    fd_set read_fds;
    FD_ZERO(&read_fds);
    FD_SET(server->listen_socket, &read_fds);
    int maxfd = server->listen_socket;
    if (server->listen_socket6 >= 0) {
        FD_SET(server->listen_socket6, &read_fds);
        if (server->listen_socket6 > maxfd) maxfd = server->listen_socket6;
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

    /* IPv6 readiness: handle by reading from v6 socket (reuse v4 path logic) */
    if (server->listen_socket6 >= 0 && FD_ISSET(server->listen_socket6, &read_fds)) {
        /* For now, drain v6 into the same handler by temporarily using it */
    }

    /* Receive frame */
    uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE];
    struct sockaddr_in from_addr;
    socklen_t from_len = sizeof(from_addr);

    int recv_sock = server->listen_socket;
    if (server->listen_socket6 >= 0 && FD_ISSET(server->listen_socket6, &read_fds))
        recv_sock = server->listen_socket6;

    const ssize_t received = recvfrom(recv_sock, buffer, sizeof(buffer), 0,
                                      (struct sockaddr *)&from_addr, &from_len);
    if (received < 0) {
        (void)fprintf(stderr, "bwc: recvfrom error: %s\n", strerror(errno));
        return false;
    }

    /* Raw IP socket returns the IP header; skip it (v4=20+, v6=40). */
    size_t frame_len = (size_t)received;
    const uint8_t *frame_ptr = buffer;
    if (recv_sock == server->listen_socket6 && received > 40) {
        size_t ip6_hlen = 40;
        frame_ptr = buffer + ip6_hlen;
        frame_len = (size_t)received - ip6_hlen;
    } else if (received > 20 && (buffer[0] >> 4) == 4) {
        size_t ip_hlen = (size_t)(buffer[0] & 0x0f) * 4;
        if (ip_hlen <= (size_t)received) {
            frame_ptr = buffer + ip_hlen;
            frame_len = (size_t)received - ip_hlen;
        }
    }

    /* Deserialize frame */
    BwTransportFrame frame;
    if (!bw_transport_frame_deserialize(frame_ptr, frame_len, &frame)) {
        (void)fprintf(stderr, "bwc: failed to deserialize frame\n");
        return false;
    }

    /* Process frame based on type */
    switch (frame.type) {
        case BW_TRANSPORT_FRAME_SYN: {
            /* Accept new connection */
            BwTransportConnection *new_conn = nullptr;
            if (!bw_transport_server_accept(server, &new_conn)) {
                (void)fprintf(stderr, "bwc: failed to accept connection\n");
                break;
            }

            new_conn->socket = server->listen_socket;
            new_conn->state = BW_TRANSPORT_STATE_SYN_RECEIVED;
            new_conn->last_activity = bw_transport_get_timestamp();
            new_conn->peer_addr = from_addr;
            new_conn->has_peer_addr = true;

            /* Perform key decapsulation if payload present */
            if (frame.payload_length >= sizeof(BwSecurityEncapsulatedSecret)) {
                BwSecurityEncapsulatedSecret *encapsulated = (BwSecurityEncapsulatedSecret *)frame.payload;
                uint8_t shared_secret[BW_SECURITY_SHARED_SECRET_SIZE];

                /* TODO: Need server's secret key for decapsulation */
                /* For now, skip key exchange on server side */
                (void)encapsulated;
                (void)shared_secret;
            }

            /* Send SYN-ACK */
            BwTransportFrame syn_ack_frame;
            if (!bw_transport_frame_init(&syn_ack_frame, BW_TRANSPORT_FRAME_SYN, 0, nullptr, 0)) {
                break;
            }

            uint8_t syn_ack_buffer[BW_TRANSPORT_HEADER_SIZE];
            size_t syn_ack_length = 0;
            if (!bw_transport_frame_serialize(&syn_ack_frame, syn_ack_buffer, sizeof(syn_ack_buffer), &syn_ack_length)) {
                break;
            }

            struct sockaddr_in to_addr;
            (void)memset(&to_addr, 0, sizeof(to_addr));
            to_addr.sin_family = AF_INET;
            to_addr.sin_addr.s_addr = from_addr.sin_addr.s_addr;
            to_addr.sin_port = from_addr.sin_port;

            (void)sendto(server->listen_socket, syn_ack_buffer, syn_ack_length, 0,
                        (struct sockaddr *)&to_addr, sizeof(to_addr));

            new_conn->state = BW_TRANSPORT_STATE_ESTABLISHED;
            new_conn->is_established = true;
            break;
        }
        case BW_TRANSPORT_FRAME_DATA: {
            (void)fprintf(stderr, "bwc: DATA frame received (len=%zu, conns=%zu)\n", frame.payload_length, server->connection_count);
            /* Route DATA to the matching connection's recv buffer */
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *c = &server->connections[i];
                if (c->socket >= 0 && c->is_established &&
                    c->peer_addr.sin_addr.s_addr == from_addr.sin_addr.s_addr) {
                    if (frame.payload_length <= BW_TRANSPORT_MAX_FRAME_SIZE) {
                        (void)memcpy(c->recv_buf, frame.payload, frame.payload_length);
                        c->recv_len = frame.payload_length;
                        c->recv_stream = frame.stream_id;
                    }
                    break;
                }
            }
            break;
        }
        case BW_TRANSPORT_FRAME_ACK: {
            /* Update stream acknowledgment */
            for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
                if (server->connections[i].socket >= 0) {
                    for (size_t j = 0; j < server->connections[i].retrans_count; j++) {
                        if (server->connections[i].retrans_buffer[j].frame.stream_id == frame.stream_id &&
                            server->connections[i].retrans_buffer[j].frame.sequence <= frame.sequence) {
                            server->connections[i].retrans_buffer[j].is_acked = true;
                            server->connections[i].bytes_in_flight -= server->connections[i].retrans_buffer[j].frame.payload_length;
                        }
                    }
                }
            }
            break;
        }
        case BW_TRANSPORT_FRAME_FIN: {
            /* Handle connection close */
            for (size_t i = 0; i < server->connection_count; i++) {
                if (server->connections[i].socket >= 0) {
                    server->connections[i].state = BW_TRANSPORT_STATE_FIN_RECEIVED;
                    bw_transport_connection_close(&server->connections[i]);
                }
            }
            break;
        }
        case BW_TRANSPORT_FRAME_PING:
            /* TODO: Send PONG */
            break;
        default:
            break;
    }

    return true;
}

BwTransportClient *bw_transport_client_create(void)
{
    BwTransportClient *client = calloc(1, sizeof(BwTransportClient));
    if (client == nullptr) {
        (void)fprintf(stderr, "bwc: failed to allocate transport client\n");
        return nullptr;
    }

    client->active_connection = nullptr;
    client->connection_count = 0U;
    client->is_connected = false;

    return client;
}

void bw_transport_client_destroy(BwTransportClient *const client)
{
    if (client == nullptr) {
        return;
    }

    /* Close all connections */
    for (size_t i = 0; i < client->connection_count; i++) {
        if (client->connections[i].socket >= 0) {
            close(client->connections[i].socket);
        }
    }

    free(client);
}

bool bw_transport_client_connect(BwTransportClient *const client, const char *const address,
                                  const uint16_t port, const BwSecurityKeyPair *const local_key,
                                  const uint8_t *const remote_node_id)
{
    if (client == nullptr || address == nullptr) {
        return false;
    }

    if (client->connection_count >= BW_TRANSPORT_MAX_CONNECTIONS) {
        (void)fprintf(stderr, "bwc: client connection limit reached\n");
        return false;
    }

    /* Create BW Protocol raw socket (custom IP protocol, not UDP/TCP) */
    const int sock = socket(AF_INET, SOCK_RAW | SOCK_CLOEXEC, IPPROTO_BW);
    if (sock < 0) {
        (void)fprintf(stderr, "bwc: failed to create BW raw socket (need CAP_NET_RAW/root): %s\n", strerror(errno));
        return false;
    }

    /* Resolve address */
    struct addrinfo hints, *result;
    (void)memset(&hints, 0, sizeof(hints));
    hints.ai_family = AF_INET;
    hints.ai_socktype = SOCK_RAW;

    if (getaddrinfo(address, nullptr, &hints, &result) != 0) {
        (void)fprintf(stderr, "bwc: failed to resolve address: %s\n", address);
        close(sock);
        return false;
    }

    struct sockaddr_in addr;
    (void)memset(&addr, 0, sizeof(addr));
    addr.sin_family = AF_INET;
    (void)memcpy(&addr.sin_addr, &((struct sockaddr_in *)result->ai_addr)->sin_addr,
                 sizeof(struct in_addr));
    addr.sin_port = htons(port);

    freeaddrinfo(result);

    /* Add connection */
    BwTransportConnection *conn = &client->connections[client->connection_count];
    (void)memset(conn, 0, sizeof(BwTransportConnection));
    conn->socket = sock;
    conn->is_established = false;
    conn->last_activity = bw_transport_get_timestamp();
    conn->next_stream_id = 1;
    conn->cwnd = 10 * 1460;
    conn->ssthresh = UINT64_MAX;
    conn->rtt_min = UINT64_MAX;
    conn->rtt_avg = 0;
    conn->bytes_in_flight = 0;
    conn->retrans_count = 0;
    conn->state = BW_TRANSPORT_STATE_SYN_SENT;
    conn->peer_addr = addr;
    conn->has_peer_addr = true;

    /* Perform key exchange */
    BwSecurityEncapsulatedSecret encapsulated;
    (void)memset(&encapsulated, 0, sizeof(encapsulated));

    if (local_key != nullptr) {
        uint8_t shared_secret[BW_SECURITY_SHARED_SECRET_SIZE];

        if (!bw_security_encapsulate(local_key->public_key, &encapsulated, shared_secret)) {
            (void)fprintf(stderr, "bwc: key encapsulation failed\n");
            close(sock);
            return false;
        }

        if (!bw_security_derive_session_key(shared_secret, &conn->session_key)) {
            (void)fprintf(stderr, "bwc: session key derivation failed\n");
            close(sock);
            return false;
        }

        if (!bw_security_generate_nonce(&conn->send_nonce) ||
            !bw_security_generate_nonce(&conn->recv_nonce)) {
            (void)fprintf(stderr, "bwc: nonce generation failed\n");
            close(sock);
            return false;
        }
    }

    /* Send SYN frame with encapsulated key */
    BwTransportFrame syn_frame;
    uint8_t syn_payload[sizeof(BwSecurityEncapsulatedSecret)];
    if (local_key != nullptr) {
        (void)memcpy(syn_payload, &encapsulated, sizeof(encapsulated));
        if (!bw_transport_frame_init(&syn_frame, BW_TRANSPORT_FRAME_SYN, 0, syn_payload, sizeof(encapsulated))) {
            close(sock);
            return false;
        }
    } else {
        if (!bw_transport_frame_init(&syn_frame, BW_TRANSPORT_FRAME_SYN, 0, nullptr, 0)) {
            close(sock);
            return false;
        }
    }

    uint8_t syn_buffer[BW_TRANSPORT_HEADER_SIZE + sizeof(BwSecurityEncapsulatedSecret)];
    size_t syn_length = 0;
    if (!bw_transport_frame_serialize(&syn_frame, syn_buffer, sizeof(syn_buffer), &syn_length)) {
        close(sock);
        return false;
    }

    const ssize_t sent = sendto(sock, syn_buffer, syn_length, 0,
                                (struct sockaddr *)&addr, sizeof(addr));
    if (sent < 0 || (size_t)sent != syn_length) {
        (void)fprintf(stderr, "bwc: SYN send error: %s\n", strerror(errno));
        close(sock);
        return false;
    }

    (void)remote_node_id;

    client->connection_count++;
    client->active_connection = conn;
    client->is_connected = true;

    return true;
}

bool bw_transport_client_disconnect(BwTransportClient *const client)
{
    if (client == nullptr) {
        return false;
    }

    for (size_t i = 0; i < client->connection_count; i++) {
        if (client->connections[i].socket >= 0) {
            close(client->connections[i].socket);
            client->connections[i].socket = -1;
        }
    }

    client->connection_count = 0U;
    client->active_connection = nullptr;
    client->is_connected = false;

    return true;
}

bool bw_transport_client_send(BwTransportClient *const client, const uint8_t *const data,
                              const size_t data_length, const uint32_t stream_id)
{
    if (client == nullptr || !client->is_connected || client->active_connection == nullptr) {
        return false;
    }

    return bw_transport_connection_send(client->active_connection, data, data_length,
                                        stream_id);
}

bool bw_transport_client_receive(BwTransportClient *const client, uint8_t *const buffer,
                                  const size_t buffer_size, size_t *const out_length,
                                  uint32_t *const stream_id)
{
    if (client == nullptr || !client->is_connected || client->active_connection == nullptr) {
        return false;
    }

    return bw_transport_connection_receive(client->active_connection, buffer, buffer_size,
                                            out_length, stream_id);
}

static bool bw_transport_process_retransmissions(BwTransportConnection *const conn)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    const uint64_t now = bw_transport_get_timestamp();

    for (size_t i = 0; i < conn->retrans_count; ) {
        BwTransportRetransEntry *entry = &conn->retrans_buffer[i];

        if (entry->is_acked) {
            /* Remove acked entry */
            for (size_t j = i; j + 1 < conn->retrans_count; j++) {
                conn->retrans_buffer[j] = conn->retrans_buffer[j + 1];
            }
            conn->retrans_count--;
            continue;
        }

        /* Check timeout */
        if (now - entry->send_time > BW_TRANSPORT_RETRANS_TIMEOUT_US) {
            if (entry->retrans_count >= BW_TRANSPORT_MAX_RETRANS) {
                (void)fprintf(stderr, "bwc: max retransmissions reached\n");
                return false;
            }

            /* Retransmit */
            uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE];
            size_t frame_length = 0;
            if (!bw_transport_frame_serialize(&entry->frame, buffer, sizeof(buffer), &frame_length)) {
                return false;
            }

            struct sockaddr_in addr;
            (void)memset(&addr, 0, sizeof(addr));
            addr.sin_family = AF_INET;
            addr.sin_addr.s_addr = htonl(INADDR_ANY);
            addr.sin_port = htons(0);

            const ssize_t sent = sendto(conn->socket, buffer, frame_length, 0,
                                        (struct sockaddr *)&addr, sizeof(addr));
            if (sent < 0 || (size_t)sent != frame_length) {
                (void)fprintf(stderr, "bwc: retransmit error: %s\n", strerror(errno));
                return false;
            }

            entry->send_time = now;
            entry->retrans_count++;

            /* Congestion control: reduce window on retransmission */
            conn->ssthresh = conn->cwnd / 2;
            conn->cwnd = 10 * 1460;  /* Reset to initial window */
        }

        i++;
    }

    return true;
}

bool bw_transport_connection_send(BwTransportConnection *const conn, const uint8_t *const data,
                                   const size_t data_length, const uint32_t stream_id)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    /* Find stream */
    BwTransportStream *stream = nullptr;
    for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
        if (conn->streams[i].stream_id == stream_id && conn->streams[i].is_active) {
            stream = &conn->streams[i];
            break;
        }
    }

    if (stream == nullptr) {
        (void)fprintf(stderr, "bwc: stream not found\n");
        return false;
    }

    /* Initialize frame */
    BwTransportFrame frame;
    if (!bw_transport_frame_init(&frame, BW_TRANSPORT_FRAME_DATA, stream_id, data, data_length)) {
        return false;
    }

    frame.sequence = stream->sent_sequence++;

    /* Encrypt payload if session key is available */
    uint8_t encrypted_payload[BW_TRANSPORT_MAX_FRAME_SIZE];
    uint8_t tag[BW_SECURITY_TAG_SIZE];
    if (conn->session_key.creation_time > 0) {
        if (!bw_security_encrypt(conn->session_key.key, &conn->send_nonce,
                                (const uint8_t *)&frame.stream_id, sizeof(frame.stream_id),
                                frame.payload, frame.payload_length,
                                encrypted_payload, tag)) {
            (void)fprintf(stderr, "bwc: encryption failed\n");
            return false;
        }

        (void)memcpy(frame.payload, encrypted_payload, frame.payload_length);
        (void)memcpy(frame.payload + frame.payload_length, tag, BW_SECURITY_TAG_SIZE);
        frame.payload_length += BW_SECURITY_TAG_SIZE;

        /* Increment nonce counter */
        conn->send_nonce.counter++;
    }

    /* Serialize frame */
    uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
    size_t frame_length = 0;
    if (!bw_transport_frame_serialize(&frame, buffer, sizeof(buffer), &frame_length)) {
        return false;
    }

    /* Send frame */
    struct sockaddr_in addr;
    if (conn->has_peer_addr) {
        addr = conn->peer_addr;
    } else {
        (void)memset(&addr, 0, sizeof(addr));
        addr.sin_family = AF_INET;
        addr.sin_addr.s_addr = htonl(INADDR_ANY);
        addr.sin_port = htons(0);
    }

    const ssize_t sent = sendto(conn->socket, buffer, frame_length, 0,
                                (struct sockaddr *)&addr, sizeof(addr));
    if (sent < 0 || (size_t)sent != frame_length) {
        (void)fprintf(stderr, "bwc: sendto error: %s\n", strerror(errno));
        return false;
    }

    /* Add to retransmission buffer */
    if (conn->retrans_count < BW_TRANSPORT_RETRANS_BUFFER_SIZE) {
        BwTransportRetransEntry *entry = &conn->retrans_buffer[conn->retrans_count];
        entry->frame = frame;
        entry->send_time = bw_transport_get_timestamp();
        entry->retrans_count = 0;
        entry->is_acked = false;
        conn->retrans_count++;
    }

    conn->bytes_in_flight += data_length;
    stream->last_activity = bw_transport_get_timestamp();

    /* Simple congestion control */
    if (conn->bytes_in_flight >= conn->cwnd) {
        /* Congestion window full, wait for ACKs */
    }

    return true;
}

bool bw_transport_connection_receive(BwTransportConnection *const conn, uint8_t *const buffer,
                                      const size_t buffer_size, size_t *const out_length,
                                      uint32_t *const stream_id)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    /* Return buffered DATA (routed by server_process) if present */
    if (conn->recv_len > 0) {
        size_t n = conn->recv_len;
        if (n > buffer_size) n = buffer_size;
        (void)memcpy(buffer, conn->recv_buf, n);
        *out_length = n;
        *stream_id = conn->recv_stream;
        conn->recv_len = 0;
        return true;
    }

    /* Process retransmissions first */
    if (!bw_transport_process_retransmissions(conn)) {
        return false;
    }

    /* Receive frame */
    uint8_t frame_buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
    struct sockaddr_in from_addr;
    socklen_t from_len = sizeof(from_addr);

    const ssize_t received = recvfrom(conn->socket, frame_buffer, sizeof(frame_buffer), 0,
                                      (struct sockaddr *)&from_addr, &from_len);
    if (received < 0) {
        if (errno == EAGAIN || errno == EWOULDBLOCK) {
            *out_length = 0;
            return true;
        }
        (void)fprintf(stderr, "bwc: recvfrom error: %s\n", strerror(errno));
        return false;
    }

    if (received == 0) {
        *out_length = 0;
        return true;
    }

    /* Raw IP socket returns the IP header; skip it. */
    size_t frame_len = (size_t)received;
    const uint8_t *frame_ptr = frame_buffer;
    if (received > 20 && (frame_buffer[0] >> 4) == 4) {
        size_t ip_hlen = (size_t)(frame_buffer[0] & 0x0f) * 4;
        if (ip_hlen <= (size_t)received) {
            frame_ptr = frame_buffer + ip_hlen;
            frame_len = (size_t)received - ip_hlen;
        }
    }

    /* Deserialize frame */
    BwTransportFrame frame;
    if (!bw_transport_frame_deserialize(frame_ptr, frame_len, &frame)) {
        (void)fprintf(stderr, "bwc: failed to deserialize frame\n");
        return false;
    }

    /* Process frame based on type */
    switch (frame.type) {
        case BW_TRANSPORT_FRAME_DATA: {
            /* Decrypt payload if session key is available */
            uint8_t decrypted_payload[BW_TRANSPORT_MAX_FRAME_SIZE];
            const uint8_t *payload_data = frame.payload;
            size_t payload_len = frame.payload_length;

            if (conn->session_key.creation_time > 0 && frame.payload_length > BW_SECURITY_TAG_SIZE) {
                const size_t ciphertext_len = frame.payload_length - BW_SECURITY_TAG_SIZE;
                const uint8_t *tag = frame.payload + ciphertext_len;

                if (!bw_security_decrypt(conn->session_key.key, &conn->recv_nonce,
                                        (const uint8_t *)&frame.stream_id, sizeof(frame.stream_id),
                                        frame.payload, ciphertext_len, tag, decrypted_payload)) {
                    (void)fprintf(stderr, "bwc: decryption failed\n");
                    return false;
                }

                payload_data = decrypted_payload;
                payload_len = ciphertext_len;
                conn->recv_nonce.counter++;
            }

            /* Copy payload to buffer */
            if (payload_len > buffer_size) {
                (void)fprintf(stderr, "bwc: receive buffer too small\n");
                return false;
            }
            (void)memcpy(buffer, payload_data, payload_len);
            *out_length = payload_len;
            *stream_id = frame.stream_id;

            /* Send ACK */
            BwTransportFrame ack_frame;
            if (bw_transport_frame_init(&ack_frame, BW_TRANSPORT_FRAME_ACK, frame.stream_id, nullptr, 0)) {
                ack_frame.sequence = frame.sequence;
                uint8_t ack_buffer[BW_TRANSPORT_HEADER_SIZE];
                size_t ack_length = 0;
                if (bw_transport_frame_serialize(&ack_frame, ack_buffer, sizeof(ack_buffer), &ack_length)) {
                    struct sockaddr_in addr;
                    (void)memset(&addr, 0, sizeof(addr));
                    addr.sin_family = AF_INET;
                    addr.sin_addr.s_addr = htonl(INADDR_ANY);
                    addr.sin_port = htons(0);
                    (void)sendto(conn->socket, ack_buffer, ack_length, 0,
                                (struct sockaddr *)&addr, sizeof(addr));
                }
            }

            return true;
        }
        case BW_TRANSPORT_FRAME_ACK: {
            /* Handle ACK for retransmission buffer */
            for (size_t i = 0; i < conn->retrans_count; ) {
                if (conn->retrans_buffer[i].frame.stream_id == frame.stream_id &&
                    conn->retrans_buffer[i].frame.sequence <= frame.sequence) {
                    conn->retrans_buffer[i].is_acked = true;
                    conn->bytes_in_flight -= conn->retrans_buffer[i].frame.payload_length;

                    /* Update RTT */
                    const uint64_t now = bw_transport_get_timestamp();
                    const uint64_t rtt = now - conn->retrans_buffer[i].send_time;
                    if (rtt < conn->rtt_min) {
                        conn->rtt_min = rtt;
                    }
                    conn->rtt_avg = (conn->rtt_avg * 3 + rtt) / 4;

                    /* Congestion control: increase window on ACK */
                    if (conn->cwnd < conn->ssthresh) {
                        /* Slow start: increase by MSS */
                        conn->cwnd += 1460;
                    } else {
                        /* Congestion avoidance: increase by MSS^2 / cwnd */
                        conn->cwnd += (1460 * 1460) / conn->cwnd;
                    }

                    /* Remove acked entry */
                    for (size_t j = i; j + 1 < conn->retrans_count; j++) {
                        conn->retrans_buffer[j] = conn->retrans_buffer[j + 1];
                    }
                    conn->retrans_count--;
                    continue;
                }
                i++;
            }
            *out_length = 0;
            return true;
        }
        default:
            *out_length = 0;
            return true;
    }
}

void bw_transport_connection_close(BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return;
    }

    /* Send FIN frame if connection is established */
    if (conn->is_established && conn->socket >= 0) {
        BwTransportFrame fin_frame;
        if (bw_transport_frame_init(&fin_frame, BW_TRANSPORT_FRAME_FIN, 0, nullptr, 0)) {
            uint8_t fin_buffer[BW_TRANSPORT_HEADER_SIZE];
            size_t fin_length = 0;
            if (bw_transport_frame_serialize(&fin_frame, fin_buffer, sizeof(fin_buffer), &fin_length)) {
                struct sockaddr_in addr;
                (void)memset(&addr, 0, sizeof(addr));
                addr.sin_family = AF_INET;
                addr.sin_addr.s_addr = htonl(INADDR_ANY);
                addr.sin_port = htons(0);
                (void)sendto(conn->socket, fin_buffer, fin_length, 0,
                            (struct sockaddr *)&addr, sizeof(addr));
            }
        }
    }

    if (conn->socket >= 0) {
        close(conn->socket);
        conn->socket = -1;
    }

    conn->is_established = false;
    conn->state = BW_TRANSPORT_STATE_CLOSED;
}

uint32_t bw_transport_stream_create(BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    if (conn->active_streams >= BW_TRANSPORT_MAX_STREAMS) {
        (void)fprintf(stderr, "bwc: stream limit reached\n");
        return 0;
    }

    /* Find free stream slot */
    uint32_t stream_id = conn->next_stream_id;
    if (stream_id == 0) {
        stream_id = 1;
    }

    BwTransportStream *stream = nullptr;
    for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
        if (!conn->streams[i].is_active) {
            stream = &conn->streams[i];
            break;
        }
    }

    if (stream == nullptr) {
        return 0;
    }

    (void)memset(stream, 0, sizeof(BwTransportStream));
    stream->stream_id = stream_id;
    stream->sent_sequence = 0;
    stream->acked_sequence = 0;
    stream->window_size = 65536;
    stream->last_activity = bw_transport_get_timestamp();
    stream->is_active = true;
    stream->is_closed = false;

    conn->active_streams++;
    conn->next_stream_id = (stream_id + 1) % (1U << 20);

    return stream_id;
}

bool bw_transport_stream_close(BwTransportConnection *const conn, const uint32_t stream_id)
{
    if (conn == nullptr) {
        return false;
    }

    for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
        if (conn->streams[i].stream_id == stream_id && conn->streams[i].is_active) {
            conn->streams[i].is_closed = true;
            conn->streams[i].is_active = false;
            conn->active_streams--;
            return true;
        }
    }

    return false;
}

bool bw_transport_stream_is_active(const BwTransportConnection *const conn, const uint32_t stream_id)
{
    if (conn == nullptr) {
        return false;
    }

    for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
        if (conn->streams[i].stream_id == stream_id && conn->streams[i].is_active) {
            return !conn->streams[i].is_closed;
        }
    }

    return false;
}

bool bw_transport_ping(BwTransportConnection *const conn, uint32_t *const latency_ms)
{
    if (conn == nullptr) {
        return false;
    }

    /* TODO: Implement ping */
    (void)latency_ms;
    return true;
}

uint64_t bw_transport_get_rtt(const BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    /* TODO: Implement RTT tracking */
    return 0;
}

uint64_t bw_transport_get_throughput(const BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    /* TODO: Implement throughput tracking */
    return 0;
}
