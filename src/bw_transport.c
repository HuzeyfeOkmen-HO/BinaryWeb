#define _POSIX_C_SOURCE 200809L
#define _DEFAULT_SOURCE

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
 */

#include "bwc/bw_transport.h"
#include "bwc/bw_security.h"
#include "bwc/bw_protocol.h"
#include "bwc/bwkm.h"

#include <arpa/inet.h>
#include <errno.h>
#include <fcntl.h>
#include <netdb.h>
#include <netinet/in.h>
#include <poll.h>
#include <sched.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/poll.h>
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

#define BW_TRANSPORT_HEADER_SIZE 1U + 3U + 4U + 8U + 2U + 2U
#define BW_TRANSPORT_RETRANS_TIMEOUT_US 500000
#define BW_TRANSPORT_MAX_RETRANS 12
#define BW_TRANSPORT_CONNECT_TIMEOUT_MS 5000
/* Plaintext bytes per DATA_FRAG chunk in NET mode: keeps each
 * raw-IP packet inside a single 1500-byte Ethernet frame
 * (header 18 + payload 1400 + tag 16 = 1434, no IP fragmentation). */
#define BW_TRANSPORT_NET_CHUNK_PAYLOAD 1400U

static uint64_t bw_transport_get_timestamp(void)
{
    struct timeval tv;
    (void)gettimeofday(&tv, nullptr);
    return (uint64_t)tv.tv_sec * 1000000ULL + (uint64_t)tv.tv_usec;
}

/* ===== Backend selection and low-level send ===== */

/* BW_TRANSPORT=net|socket selects device network mode: bwkm.ko
 * forwards frames over its raw-IP IPPROTO_BW sockets. Anything
 * else (incl. unset) is local bwkm ring mode. */
static BwTransportBackend bw_transport_backend(void)
{
    const char *env_val = getenv("BW_TRANSPORT");
    if (env_val != nullptr &&
        (strcmp(env_val, "net") == 0 || strcmp(env_val, "socket") == 0)) {
        return BW_TRANSPORT_BACKEND_NET;
    }
    return BW_TRANSPORT_BACKEND_BWKM;
}

/* Send one serialized BW frame through the bwkm device. In NET
 * mode the driver forwards it over the network; locally it lands
 * in the peer slot's ring. Userspace never opens sockets. */
static bool bw_conn_send(BwTransportConnection *const conn, const uint8_t *const buf,
                         const size_t len)
{
    if (conn == nullptr || conn->socket < 0 || buf == nullptr || len == 0U) {
        errno = EINVAL;
        return false;
    }
    return bwkm_send(conn->socket, buf, len);
}

/* Outgoing dst_port for a frame on this connection. Client-side
 * frames address the server's listen port. Server-side replies in
 * NET mode use dst_port 0: the kernel then routes by configured-
 * peer match, which (unlike a listen-port match) also works when
 * client and server share a host — a nonzero dst_port would be
 * captured exclusively by the server's own listen slot on loopback
 * and never reach the client. */
static uint16_t bw_transport_out_dst_port(const BwTransportConnection *const conn)
{
    if (conn->backend == BW_TRANSPORT_BACKEND_NET && conn->is_server_side) {
        return 0;
    }
    return conn->peer_port;
}

/* ===== Frame operations ===== */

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
    frame->sequence = 0;
    frame->payload_length = payload_length;

    if (payload != nullptr && payload_length > 0U) {
        (void)memcpy(frame->payload, payload, payload_length);
    }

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

    const uint32_t stream_id_be = htonl(frame->stream_id);
    (void)memcpy(buffer + offset, &stream_id_be, sizeof(stream_id_be));
    offset += sizeof(stream_id_be);

    const uint64_t sequence_be = htonll(frame->sequence);
    (void)memcpy(buffer + offset, &sequence_be, sizeof(sequence_be));
    offset += sizeof(sequence_be);

    const uint16_t dst_port_be = htons(frame->dst_port);
    (void)memcpy(buffer + offset, &dst_port_be, sizeof(dst_port_be));
    offset += sizeof(dst_port_be);

    const uint16_t src_port_be = htons(frame->src_port);
    (void)memcpy(buffer + offset, &src_port_be, sizeof(src_port_be));
    offset += sizeof(src_port_be);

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

    uint32_t stream_id_be;
    (void)memcpy(&stream_id_be, buffer + offset, sizeof(stream_id_be));
    frame->stream_id = ntohl(stream_id_be);
    offset += sizeof(stream_id_be);

    uint64_t sequence_be;
    (void)memcpy(&sequence_be, buffer + offset, sizeof(sequence_be));
    frame->sequence = ntohll(sequence_be);
    offset += sizeof(sequence_be);

    uint16_t dst_port_be;
    (void)memcpy(&dst_port_be, buffer + offset, sizeof(dst_port_be));
    frame->dst_port = ntohs(dst_port_be);
    offset += sizeof(dst_port_be);

    uint16_t src_port_be;
    (void)memcpy(&src_port_be, buffer + offset, sizeof(src_port_be));
    frame->src_port = ntohs(src_port_be);
    offset += sizeof(src_port_be);

    frame->payload_length = payload_length;
    if (payload_length > 0U) {
        (void)memcpy(frame->payload, buffer + offset, payload_length);
    }

    return true;
}

/* ===== Frame processing (common) ===== */

static bool bw_transport_send_ack(BwTransportConnection *const conn,
                                  const BwTransportFrame *const frame)
{
    BwTransportFrame ack_frame;
    if (!bw_transport_frame_init(&ack_frame, BW_TRANSPORT_FRAME_ACK, frame->stream_id, nullptr, 0)) {
        return false;
    }
    ack_frame.sequence = frame->sequence;
    ack_frame.dst_port = bw_transport_out_dst_port(conn);
    ack_frame.src_port = (conn->is_server_side) ? 0U : conn->local_port;
    uint8_t ack_buffer[BW_TRANSPORT_HEADER_SIZE];
    size_t ack_length = 0;
    if (!bw_transport_frame_serialize(&ack_frame, ack_buffer, sizeof(ack_buffer), &ack_length)) {
        return false;
    }
    return bw_conn_send(conn, ack_buffer, ack_length);
}

/*
 * Directional AES-GCM nonce bases derived from the ML-KEM shared
 * secret: SHA256(ss || "bw-send") / SHA256(ss || "bw-recv"), swapped
 * for the server. Both peers derive identical pairs, so no nonce
 * material crosses the wire after the handshake.
 */
static void bw_transport_derive_nonces(BwTransportConnection *const conn,
                                       const uint8_t *const shared_secret,
                                       const bool is_client)
{
    const char *const send_label = is_client ? "bw-send" : "bw-recv";
    const char *const recv_label = is_client ? "bw-recv" : "bw-send";
    uint8_t input[BW_SECURITY_SHARED_SECRET_SIZE + 8U];
    uint8_t hash[32];

    (void)memcpy(input, shared_secret, BW_SECURITY_SHARED_SECRET_SIZE);
    (void)memcpy(input + BW_SECURITY_SHARED_SECRET_SIZE, send_label, strlen(send_label));
    bwsc_sha256(hash, input, BW_SECURITY_SHARED_SECRET_SIZE + strlen(send_label));
    (void)memcpy(conn->send_nonce.nonce, hash, sizeof(conn->send_nonce.nonce));
    conn->send_nonce.counter = 0;

    (void)memset(input + BW_SECURITY_SHARED_SECRET_SIZE, 0, 8U);
    (void)memcpy(input + BW_SECURITY_SHARED_SECRET_SIZE, recv_label, strlen(recv_label));
    bwsc_sha256(hash, input, BW_SECURITY_SHARED_SECRET_SIZE + strlen(recv_label));
    (void)memcpy(conn->recv_nonce.nonce, hash, sizeof(conn->recv_nonce.nonce));
    conn->recv_nonce.counter = 0;

    bwsc_secure_zero(input, sizeof(input));
    bwsc_secure_zero(hash, sizeof(hash));

    /* The Rust derive_session_key zeroes creation_time, which the
     * transport uses as the "session key is active" flag. Stamp it
     * here so encryption is never silently skipped (v1.0.0). */
    if (conn->session_key.creation_time == 0U) {
        conn->session_key.creation_time = bw_transport_get_timestamp();
    }
}

/* Build the per-message AES-GCM nonce: 4-byte base from the
 * directional nonce, followed by the big-endian message counter.
 * The counter MUST be mixed in; reusing a static nonce with
 * AES-GCM would be catastrophic. */
static void bw_transport_build_aes_nonce(const BwSecurityNonce *const nonce,
                                         uint8_t out_nonce[12])
{
    /* 8-byte directional base + 4-byte big-endian counter. The old
       4-byte base made a cross-direction nonce collision (same
       session key, both directions) a 2^-32 event; 8 bytes drops
       it to 2^-64. Counter wraps after 2^32 chunks (~5.8 TB at
       1400 B/chunk) — far beyond any single session. */
    (void)memcpy(out_nonce, nonce->nonce, 8U);
    const uint32_t counter_be32 = htonl((uint32_t)nonce->counter);
    (void)memcpy(out_nonce + 8U, &counter_be32, sizeof(counter_be32));
}

/*
 * Feed one DATA/DATA_FRAG frame into the connection: decrypt the
 * chunk, append it to the reassembly buffer (sequence-checked) and
 * ACK it. When the final DATA chunk completes a message, the whole
 * message is copied to out_buf (or conn->recv_buf when out_buf is
 * NULL, the server-side path) and the out_len/out_stream values are set.
 * Returns 1 when a complete message was delivered, 0 when the
 * chunk was accepted/pending (or dropped), -1 on error.
 */
static int bw_transport_ingest_data(BwTransportConnection *const conn,
                                    const BwTransportFrame *const frame,
                                    uint8_t *const out_buf, const size_t out_cap,
                                    size_t *const out_len, uint32_t *const out_stream)
{
    uint8_t decrypted_payload[BW_TRANSPORT_MAX_FRAME_SIZE];
    const uint8_t *payload_data = frame->payload;
    size_t payload_len = frame->payload_length;

    /* In-order gate BEFORE decryption. The sender encrypts chunks
       strictly in sequence order (per-connection nonce counter), so
       decrypting only in-order chunks keeps our nonce counter in
       sync regardless of wire loss, reordering or retransmission:
       duplicates are re-ACKed and future chunks dropped — neither
       touches the nonce. frag_next_seq persists across messages so
       a retransmitted tail chunk of the previous message is seen
       as a duplicate rather than starting a phantom message. */
    if (!conn->frag_active) {
        conn->frag_active = true;
        conn->frag_len = 0;
        if (!conn->frag_seq_init || frame->stream_id != conn->frag_stream) {
            conn->frag_next_seq = frame->sequence;
            conn->frag_seq_init = true;
        }
        conn->frag_stream = frame->stream_id;
    }

    if (frame->stream_id != conn->frag_stream) {
        return 0;
    }
    if (frame->sequence < conn->frag_next_seq) {
        /* Duplicate of an already-consumed chunk: re-ACK so the
         * sender stops retransmitting it. */
        (void)bw_transport_send_ack(conn, frame);
        return 0;
    }
    if (frame->sequence > conn->frag_next_seq) {
        /* Future chunk whose predecessors were lost: drop silently
         * (retransmission will refill the gap in order). */
        return 0;
    }

    if (conn->session_key.creation_time > 0) {
        /* Encrypted session: a frame too small to even carry a tag
           must never fall through to the plaintext path — that
           would let an unauthenticated peer inject raw bytes into
           the reassembly buffer without AEAD verification. */
        if (frame->payload_length <= BW_SECURITY_TAG_SIZE) {
            (void)fprintf(stderr, "bwc: undersized frame on encrypted session, dropping\n");
            return 0;
        }
        const size_t ciphertext_len = frame->payload_length - BW_SECURITY_TAG_SIZE;
        const uint8_t *tag = frame->payload + ciphertext_len;

        uint8_t aes_nonce[12];
        bw_transport_build_aes_nonce(&conn->recv_nonce, aes_nonce);
        const uint32_t aad_stream_be = htonl(frame->stream_id);
        if (!bw_security_decrypt_aes256gcm(conn->session_key.key, aes_nonce,
                                (const uint8_t *)&aad_stream_be, sizeof(aad_stream_be),
                                frame->payload, ciphertext_len, tag, decrypted_payload)) {
            (void)fprintf(stderr, "bwc: decryption failed\n");
            return -1;
        }

        payload_data = decrypted_payload;
        payload_len = ciphertext_len;
        conn->recv_nonce.counter++;
    }

    if (payload_len > sizeof(conn->frag_buf) - conn->frag_len) {
        conn->frag_active = false;
        conn->frag_len = 0;
        conn->frag_next_seq = 0;
        conn->frag_seq_init = false;
        conn->frag_stream = 0;
        return 0;
    }
    (void)memcpy(conn->frag_buf + conn->frag_len, payload_data, payload_len);
    conn->frag_len += payload_len;
    conn->frag_next_seq++;

    (void)bw_transport_send_ack(conn, frame);

    if (frame->type != BW_TRANSPORT_FRAME_DATA) {
        return 0; /* more fragments to come */
    }

    uint8_t *const target = (out_buf != nullptr) ? out_buf : conn->recv_buf;
    const size_t target_cap = (out_buf != nullptr) ? out_cap : sizeof(conn->recv_buf);
    if (conn->frag_len > target_cap) {
        (void)fprintf(stderr, "bwc: receive buffer too small\n");
        conn->frag_active = false;
        conn->frag_len = 0;
        conn->frag_next_seq = 0;
        conn->frag_seq_init = false;
        conn->frag_stream = 0;
        return -1;
    }
    (void)memcpy(target, conn->frag_buf, conn->frag_len);
    if (out_len != nullptr) {
        *out_len = conn->frag_len;
    }
    if (out_stream != nullptr) {
        *out_stream = conn->frag_stream;
    }
    if (out_buf == nullptr) {
        conn->recv_len = conn->frag_len;
        conn->recv_stream = conn->frag_stream;
    }
    conn->frag_active = false;
    conn->frag_len = 0;
    conn->frag_next_seq = 0;
    conn->frag_seq_init = false;
    conn->frag_stream = 0;
    return 1;
}

static bool bw_transport_connection_process_frame(BwTransportConnection *const conn,
                                                   const BwTransportFrame *const frame,
                                                   uint8_t *const buffer, const size_t buffer_size,
                                                   size_t *const out_length, uint32_t *const stream_id)
{
    switch (frame->type) {
        case BW_TRANSPORT_FRAME_DATA:
        case BW_TRANSPORT_FRAME_DATA_FRAG: {
            BW_DEBUG("bwc[transport]: rx %s stream=%u seq=%llu payload=%zu\n",
                     (frame->type == BW_TRANSPORT_FRAME_DATA) ? "DATA" : "FRAG",
                     frame->stream_id, (unsigned long long)frame->sequence, frame->payload_length);
            const int delivered = bw_transport_ingest_data(conn, frame, buffer, buffer_size,
                                                           out_length, stream_id);
            if (delivered < 0) {
                return false;
            }
            if (delivered == 0) {
                *out_length = 0;
            }
            return true;
        }
        case BW_TRANSPORT_FRAME_ACK: {
            BW_DEBUG("bwc[transport]: ACK stream=%u seq=%llu\n",
                     frame->stream_id, (unsigned long long)frame->sequence);
            for (size_t i = 0; i < conn->retrans_count; ) {
                if (conn->retrans_buffer[i].frame.stream_id == frame->stream_id &&
                    conn->retrans_buffer[i].frame.sequence <= frame->sequence) {
                    conn->retrans_buffer[i].is_acked = true;
                    /* bytes_in_flight tracks plaintext bytes; the
                       stored frame length includes the GCM tag. */
                    const size_t plain_len = (conn->session_key.creation_time > 0 &&
                                              conn->retrans_buffer[i].frame.payload_length > BW_SECURITY_TAG_SIZE)
                        ? conn->retrans_buffer[i].frame.payload_length - BW_SECURITY_TAG_SIZE
                        : conn->retrans_buffer[i].frame.payload_length;
                    if (plain_len <= conn->bytes_in_flight) {
                        conn->bytes_in_flight -= plain_len;
                    }

                    const uint64_t now = bw_transport_get_timestamp();
                    const uint64_t rtt = now - conn->retrans_buffer[i].send_time;
                    if (rtt < conn->rtt_min) {
                        conn->rtt_min = rtt;
                    }
                    conn->rtt_avg = (conn->rtt_avg * 3 + rtt) / 4;

                    if (conn->cwnd < conn->ssthresh) {
                        conn->cwnd += 1460;
                    } else {
                        conn->cwnd += (1460 * 1460) / conn->cwnd;
                    }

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
        case BW_TRANSPORT_FRAME_FIN: {
            BW_DEBUG("bwc[transport]: FIN received\n");
            conn->state = BW_TRANSPORT_STATE_FIN_RECEIVED;
            bw_transport_connection_close(conn);
            *out_length = 0;
            return true;
        }
        default:
            *out_length = 0;
            return true;
    }
}

/* ===== Server ===== */

BwTransportServer *bw_transport_server_create(const uint16_t port)
{
    BwTransportServer *server = calloc(1, sizeof(BwTransportServer));
    if (server == nullptr) {
        (void)fprintf(stderr, "bwc: failed to allocate transport server\n");
        return nullptr;
    }

    server->port = port;
    server->listen_socket = -1;
    server->is_running = false;
    server->connection_count = 0U;
    server->backend = bw_transport_backend();
    server->key_pair = nullptr;

    return server;
}

bool bw_transport_server_set_keypair(BwTransportServer *const server,
                                     const BwSecurityKeyPair *const key_pair)
{
    if (server == nullptr) {
        return false;
    }
    server->key_pair = key_pair;
    return true;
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

    for (size_t i = 0; i < server->connection_count; i++) {
        if (server->connections[i].socket >= 0) {
            bw_transport_connection_close(&server->connections[i]);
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

    const int fd = bwkm_open(BWKM_SLOT_SERVER);
    if (fd < 0) {
        (void)fprintf(stderr, "bwc: failed to open /dev/bwkm (is bwkm.ko loaded?): %s\n",
                      strerror(errno));
        return false;
    }

    server->listen_socket = fd;
    server->is_running = true;
    if (server->backend == BW_TRANSPORT_BACKEND_NET) {
        if (!bwkm_net_set_listen(fd, server->port, true)) {
            (void)fprintf(stderr,
                          "bwc: bwkm NET listen failed (needs bwkm.ko >= 1.0.0): %s\n",
                          strerror(errno));
            close(fd);
            server->listen_socket = -1;
            server->is_running = false;
            return false;
        }
        (void)fprintf(stderr, "bwc: bwkm NET ready (slot %d, logical port %u, fd=%d)\n",
                      BWKM_SLOT_SERVER, (unsigned)server->port, fd);
        return true;
    }
    (void)fprintf(stderr, "bwc: bwkm ready (slot %d, fd=%d)\n", BWKM_SLOT_SERVER, fd);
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
    conn->cwnd = 10 * 1460;
    conn->ssthresh = UINT64_MAX;
    conn->rtt_min = UINT64_MAX;
    conn->rtt_avg = 0;
    conn->bytes_in_flight = 0;
    conn->retrans_count = 0;
    conn->state = BW_TRANSPORT_STATE_CLOSED;
    conn->backend = server->backend;
    conn->is_server_side = true;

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

    /* Expire stale half-open handshakes: a SYN_RECEIVED entry that
       never completed leg two (crashed client, SYN flood) would
       otherwise occupy a connection slot forever. last_activity is
       stamped at SYN accept; 30 s is generous for a LAN handshake. */
    {
        static uint64_t last_sweep_us = 0U;
        const uint64_t now_us = bw_transport_get_timestamp();
        if (now_us - last_sweep_us >= 5000000ULL) {
            last_sweep_us = now_us;
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *c = &server->connections[i];
                if (c->socket >= 0 && c->state == BW_TRANSPORT_STATE_SYN_RECEIVED &&
                    c->last_activity != 0U &&
                    now_us - c->last_activity > 30000000ULL) {
                    bw_transport_connection_close(c);
                    c->socket = -1;
                }
            }
        }
    }

    /* Idle timeout for established connections: a client that has
       silently disconnected (process kill, crash) without sending
       FIN will otherwise keep an ESTABLISHED slot alive forever. */
    {
        static uint64_t last_idle_sweep_us = 0U;
        const uint64_t now_us = bw_transport_get_timestamp();
        if (now_us - last_idle_sweep_us >= 5000000ULL) {
            last_idle_sweep_us = now_us;
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *c = &server->connections[i];
                if (c->socket >= 0 && c->state == BW_TRANSPORT_STATE_ESTABLISHED &&
                    c->last_activity != 0U &&
                    now_us - c->last_activity > 60000000ULL) {
                    bw_transport_connection_close(c);
                    c->socket = -1;
                }
            }
        }
    }

    struct pollfd pfd;
    pfd.fd = server->listen_socket;
    pfd.events = POLLIN;
    pfd.revents = 0;

    const int ready = poll(&pfd, 1, timeout_ms);
    if (ready < 0) {
        (void)fprintf(stderr, "bwc: poll error: %s\n", strerror(errno));
        return false;
    }

    if (ready == 0) {
        return true;
    }

    uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
    const ssize_t got = bwkm_recv(server->listen_socket, buffer, sizeof(buffer));
    if (got <= 0) {
        return true;
    }
    const size_t frame_len = (size_t)got;

    BwTransportFrame frame;
    if (!bw_transport_frame_deserialize(buffer, frame_len, &frame)) {
        return false;
    }

    if (frame.dst_port != 0 && frame.dst_port != server->port) {
        return true;
    }

    switch (frame.type) {
        case BW_TRANSPORT_FRAME_SYN: {
            if (frame.payload_length == BW_SECURITY_PUBLIC_KEY_SIZE) {
                /* Own SYN-ACK (public key) echoed back over a loopback
                   raw-IP socket. A legitimate client never sends a
                   bare public-key-sized SYN (leg two carries an
                   EncapsulatedSecret), so drop it instead of
                   accepting a phantom connection. */
                break;
            }
            if (frame.payload_length == sizeof(BwSecurityEncapsulatedSecret) &&
                server->key_pair != nullptr) {
                /* Second handshake leg: the client encapsulated a
                 * shared secret to our public key. Find the pending
                 * connection from the first leg and decapsulate. The
                 * pending entry is matched by the client's ephemeral
                 * src_port; with none recorded (legacy peer) fall
                 * back to the first SYN_RECEIVED entry. */
                BwTransportConnection *pending = nullptr;
                for (size_t i = 0; i < server->connection_count; i++) {
                    BwTransportConnection *c = &server->connections[i];
                    if (c->socket >= 0 && c->state == BW_TRANSPORT_STATE_SYN_RECEIVED &&
                        frame.src_port != 0U && c->peer_port == frame.src_port) {
                        pending = c;
                        break;
                    }
                }
                if (pending == nullptr) {
                    for (size_t i = 0; i < server->connection_count; i++) {
                        BwTransportConnection *c = &server->connections[i];
                        if (c->socket >= 0 && c->state == BW_TRANSPORT_STATE_SYN_RECEIVED &&
                            c->peer_port == 0U) {
                            pending = c;
                            break;
                        }
                    }
                }
                if (pending != nullptr) {
                    BwSecurityEncapsulatedSecret encapsulated;
                    (void)memcpy(&encapsulated, frame.payload, sizeof(encapsulated));
                    uint8_t shared_secret[BW_SECURITY_SHARED_SECRET_SIZE];
                    if (bw_security_decapsulate(server->key_pair->secret_key,
                                                &encapsulated, shared_secret) &&
                        bw_security_derive_session_key(shared_secret,
                                                       &pending->session_key)) {
                        bw_transport_derive_nonces(pending, shared_secret, false);
                        pending->state = BW_TRANSPORT_STATE_ESTABLISHED;
                        pending->is_established = true;
                        BW_DEBUG("bwc[transport]: handshake complete (encrypted session)\n");
                    } else {
                        (void)fprintf(stderr, "bwc: handshake decapsulation failed, dropping\n");
                    }
                    bwsc_secure_zero(shared_secret, sizeof(shared_secret));
                    break;
                }
                /* Encapsulated-secret SYN with no matching pending
                   entry: a replay or a blind injection attempt.
                   NEVER fall through to creating a fresh (plaintext)
                   connection from it — that is the leg-2 replay
                   downgrade vector. Drop it. */
                (void)fprintf(stderr, "bwc: leg-2 SYN without pending handshake, dropping\n");
                break;
            }

            /* A fresh SYN from the same ephemeral port supersedes
               any older SYN_RECEIVED entry (e.g. a previous client
               process that timed out before leg two): recycle its
               slot so stale pending handshakes can never capture
               new frames. An ESTABLISHED encrypted session is
               NEVER torn down by a SYN — that is the replay
               downgrade vector; drop the SYN instead. */
            if (frame.src_port != 0U) {
                bool established_conflict = false;
                for (size_t i = 0; i < server->connection_count; i++) {
                    BwTransportConnection *c = &server->connections[i];
                    if (c->socket >= 0 && c->peer_port == frame.src_port &&
                        c->state == BW_TRANSPORT_STATE_ESTABLISHED) {
                        established_conflict = true;
                        break;
                    }
                }
                if (established_conflict) {
                    (void)fprintf(stderr, "bwc: SYN on established src_port=%u, dropping\n",
                                  (unsigned)frame.src_port);
                    break;
                }
                for (size_t i = 0; i < server->connection_count; i++) {
                    BwTransportConnection *c = &server->connections[i];
                    if (c->socket >= 0 && c->peer_port == frame.src_port) {
                        bw_transport_connection_close(c);
                        c->socket = -1;
                    }
                }
            }

            /* Opportunistic cleanup: when a new SYN arrives, also
               recycle any ESTABLISHED connections that have been
               idle for >5 s. This handles the case where a client
               process exits without sending FIN and the server
               didn't yet run its periodic idle sweep. */
            {
                const uint64_t now_us = bw_transport_get_timestamp();
                for (size_t i = 0; i < server->connection_count; i++) {
                    BwTransportConnection *c = &server->connections[i];
                    if (c->socket >= 0 && c->state == BW_TRANSPORT_STATE_ESTABLISHED &&
                        c->last_activity != 0U &&
                        now_us - c->last_activity > 5000000ULL) {
                        bw_transport_connection_close(c);
                        c->socket = -1;
                    }
                }
            }

            BwTransportConnection *new_conn = nullptr;
            if (!bw_transport_server_accept(server, &new_conn)) {
                (void)fprintf(stderr, "bwc: failed to accept connection\n");
                break;
            }

            new_conn->socket = server->listen_socket;
            new_conn->owns_socket = false;
            new_conn->state = BW_TRANSPORT_STATE_SYN_RECEIVED;
            new_conn->last_activity = bw_transport_get_timestamp();
            new_conn->peer_port = frame.src_port;
            BW_DEBUG("bwc[transport]: SYN accepted conn=%zu dst_port=%u payload=%zu\n",
                     server->connection_count, (unsigned)frame.dst_port, frame.payload_length);

            if (server->key_pair != nullptr && frame.payload_length == 0U) {
                /* First leg with an encrypted server: SYN-ACK carries
                 * our ML-KEM public key; the client encapsulates to
                 * it and answers with the encapsulated secret. The
                 * connection stays SYN_RECEIVED until then. */
                BwTransportFrame syn_ack_frame;
                if (!bw_transport_frame_init(&syn_ack_frame, BW_TRANSPORT_FRAME_SYN, 0,
                                             server->key_pair->public_key,
                                             BW_SECURITY_PUBLIC_KEY_SIZE)) {
                    break;
                }
                syn_ack_frame.dst_port = bw_transport_out_dst_port(new_conn);
                syn_ack_frame.src_port = frame.src_port;

                uint8_t syn_ack_buffer[BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_PUBLIC_KEY_SIZE];
                size_t syn_ack_length = 0;
                if (!bw_transport_frame_serialize(&syn_ack_frame, syn_ack_buffer,
                                                  sizeof(syn_ack_buffer), &syn_ack_length)) {
                    break;
                }

                (void)bw_conn_send(new_conn, syn_ack_buffer, syn_ack_length);
                BW_DEBUG("bwc[transport]: SYN-ACK (public key, %zu bytes) sent\n", syn_ack_length);
                break;
            }

            BwTransportFrame syn_ack_frame;
            if (!bw_transport_frame_init(&syn_ack_frame, BW_TRANSPORT_FRAME_SYN, 0, nullptr, 0)) {
                break;
            }
            syn_ack_frame.dst_port = bw_transport_out_dst_port(new_conn);
            syn_ack_frame.src_port = frame.src_port;

            uint8_t syn_ack_buffer[BW_TRANSPORT_HEADER_SIZE];
            size_t syn_ack_length = 0;
            if (!bw_transport_frame_serialize(&syn_ack_frame, syn_ack_buffer, sizeof(syn_ack_buffer), &syn_ack_length)) {
                break;
            }

            (void)bw_conn_send(new_conn, syn_ack_buffer, syn_ack_length);
            BW_DEBUG("bwc[transport]: SYN-ACK sent (%zu bytes)\n", syn_ack_length);

            new_conn->state = BW_TRANSPORT_STATE_ESTABLISHED;
            new_conn->is_established = true;
            break;
        }
        case BW_TRANSPORT_FRAME_DATA:
        case BW_TRANSPORT_FRAME_DATA_FRAG: {
            (void)fprintf(stderr, "bwc: DATA frame received (len=%zu, src_port=%u, conns=%zu)\n",
                          frame.payload_length, (unsigned)frame.src_port,
                          server->connection_count);
            /* All server connections share one listen socket, so
             * demultiplex by the client's ephemeral src_port:
             * each connection has its own session key and nonce
             * state, and feeding a frame to the wrong entry is a
             * guaranteed decryption failure (the v1.0.0
             * repeated-connection bug). Frames with src_port 0
             * (local bwkm mode, legacy peers) go to the first
             * established entry, as before. */
            BwTransportConnection *target = nullptr;
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *c = &server->connections[i];
                if (c->socket >= 0 && c->peer_port == frame.src_port &&
                    (c->is_established ||
                     (c->state == BW_TRANSPORT_STATE_SYN_RECEIVED &&
                      c->session_key.creation_time == 0))) {
                    target = c;
                    break;
                }
            }
            if (target == nullptr && frame.src_port == 0U) {
                for (size_t i = 0; i < server->connection_count; i++) {
                    BwTransportConnection *c = &server->connections[i];
                    if (c->socket >= 0 &&
                        (c->is_established ||
                         (c->state == BW_TRANSPORT_STATE_SYN_RECEIVED &&
                          c->session_key.creation_time == 0))) {
                        target = c;
                        break;
                    }
                }
            }
            if (target != nullptr) {
                /* Reassemble chunked NET messages (or deliver a
                 * single local frame) into target->recv_buf and ACK.
                 * The SYN_RECEIVED fallback keeps legacy plaintext
                 * clients working against an encrypted server. */
                (void)bw_transport_ingest_data(target, &frame, nullptr, 0, nullptr, nullptr);
            } else {
                (void)fprintf(stderr, "bwc: DATA frame dropped (no connection for src_port=%u)\n",
                              (unsigned)frame.src_port);
            }
            break;
        }
        case BW_TRANSPORT_FRAME_ACK: {
            BW_DEBUG("bwc[transport]: ACK stream=%u seq=%llu src_port=%u conns=%zu\n",
                     frame.stream_id, (unsigned long long)frame.sequence,
                     (unsigned)frame.src_port, server->connection_count);
            for (size_t i = 0; i < server->connection_count; i++) {
                BwTransportConnection *c = &server->connections[i];
                if (c->socket < 0) {
                    continue;
                }
                if (frame.src_port != 0U && c->peer_port != frame.src_port) {
                    continue;
                }
                for (size_t j = 0; j < c->retrans_count; j++) {
                    if (c->retrans_buffer[j].frame.stream_id == frame.stream_id &&
                        c->retrans_buffer[j].frame.sequence <= frame.sequence) {
                        c->retrans_buffer[j].is_acked = true;
                        /* bytes_in_flight tracks plaintext bytes. */
                        const size_t plain_len = (c->session_key.creation_time > 0 &&
                                                  c->retrans_buffer[j].frame.payload_length > BW_SECURITY_TAG_SIZE)
                            ? c->retrans_buffer[j].frame.payload_length - BW_SECURITY_TAG_SIZE
                            : c->retrans_buffer[j].frame.payload_length;
                        if (plain_len <= c->bytes_in_flight) {
                            c->bytes_in_flight -= plain_len;
                        }
                    }
                }
                if (frame.src_port != 0U) {
                    break;
                }
            }
            break;
        }
        case BW_TRANSPORT_FRAME_FIN: {
            BW_DEBUG("bwc[transport]: FIN received (src_port=%u), closing connections=%zu\n",
                     (unsigned)frame.src_port, server->connection_count);
            for (size_t i = 0; i < server->connection_count; i++) {
                if (server->connections[i].socket >= 0 &&
                    (frame.src_port == 0U ||
                     server->connections[i].peer_port == frame.src_port)) {
                    server->connections[i].state = BW_TRANSPORT_STATE_FIN_RECEIVED;
                    bw_transport_connection_close(&server->connections[i]);
                    if (frame.src_port != 0U) {
                        break;
                    }
                }
            }
            break;
        }
        default:
            break;
    }
    return true;
}

/* ===== Client ===== */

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
    client->backend = bw_transport_backend();

    return client;
}

void bw_transport_client_destroy(BwTransportClient *const client)
{
    if (client == nullptr) {
        return;
    }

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
    (void)remote_node_id;

    if (client == nullptr) {
        return false;
    }

    if (client->connection_count >= BW_TRANSPORT_MAX_CONNECTIONS) {
        (void)fprintf(stderr, "bwc: client connection limit reached\n");
        return false;
    }

    int sock = bwkm_open(BWKM_SLOT_CLIENT);
    if (sock < 0) {
        (void)fprintf(stderr, "bwc: failed to open /dev/bwkm (is bwkm.ko loaded?): %s\n",
                      strerror(errno));
        return false;
    }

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
    conn->peer_port = port;
    if (client->backend == BW_TRANSPORT_BACKEND_NET) {
        /* Ephemeral source port for this connection: stamped into
         * every outgoing frame (frame.src_port) so the server can
         * demultiplex its shared listen socket by connection. The
         * kernel does not touch src_port; it is pure framing. Must
         * be unique per client PROCESS, not per connection counter:
         * every bw-client invocation restarts the counter, so seed
         * from pid+time or sequential clients collide on 49152 and
         * the server routes them to the dead first connection. */
        static uint16_t next_ephemeral_port = 0U;
        if (next_ephemeral_port == 0U) {
            const uint32_t seed = (uint32_t)getpid() * 2654435761U ^
                                  (uint32_t)bw_transport_get_timestamp();
            next_ephemeral_port = (uint16_t)(49152U + (seed % 16000U));
        }
        conn->local_port = next_ephemeral_port++;
        if (next_ephemeral_port < 49152U || next_ephemeral_port >= 65200U) {
            next_ephemeral_port = 49152U;
        }
    }
    conn->owns_socket = true;
    conn->backend = client->backend;

    if (client->backend == BW_TRANSPORT_BACKEND_NET) {
        if (address == nullptr) {
            close(sock);
            return false;
        }
        /* Address-only resolution: the port is meaningless for
         * raw-IP (the kernel ignores the peer port) and passing a
         * service with SOCK_RAW/IPPROTO_BW makes getaddrinfo fail
         * with EAI_SOCKTYPE. */
        struct addrinfo hints;
        (void)memset(&hints, 0, sizeof(hints));
        hints.ai_family = AF_UNSPEC;
        struct addrinfo *result = nullptr;
        const int gai = getaddrinfo(address, nullptr, &hints, &result);
        if (gai != 0 || result == nullptr) {
            (void)fprintf(stderr, "bwc: failed to resolve peer %s:%u: %s\n",
                          address, (unsigned)port, gai_strerror(gai));
            close(sock);
            return false;
        }
        struct sockaddr_storage peer_storage;
        (void)memset(&peer_storage, 0, sizeof(peer_storage));
        (void)memcpy(&peer_storage, result->ai_addr, result->ai_addrlen);
        const socklen_t peer_len = (socklen_t)result->ai_addrlen;
        freeaddrinfo(result);
        if (!bwkm_net_set_peer(sock, &peer_storage, (socklen_t)peer_len, true)) {
            (void)fprintf(stderr,
                          "bwc: bwkm NET peer failed (needs bwkm.ko >= 1.0.0): %s\n",
                          strerror(errno));
            close(sock);
            return false;
        }
    }

    /* Handshake. With a local keypair this is a two-leg ML-KEM
     * exchange: empty SYN -> SYN-ACK(server public key) ->
     * SYN(encapsulated secret). The server decapsulates with its
     * secret key; both sides derive the session key and directional
     * nonces from the shared secret. Without a keypair (explicit
     * legacy/demo callers) a single empty SYN is sent and traffic
     * stays plaintext. */
    if (local_key != nullptr) {
        BwTransportFrame syn_frame;
        if (!bw_transport_frame_init(&syn_frame, BW_TRANSPORT_FRAME_SYN, 0, nullptr, 0)) {
            close(sock);
            return false;
        }
        syn_frame.dst_port = port;
        syn_frame.src_port = conn->local_port;

        uint8_t syn_buffer[BW_TRANSPORT_HEADER_SIZE];
        size_t syn_length = 0;
        if (!bw_transport_frame_serialize(&syn_frame, syn_buffer, sizeof(syn_buffer), &syn_length) ||
            !bw_conn_send(conn, syn_buffer, syn_length)) {
            (void)fprintf(stderr, "bwc: SYN send error\n");
            close(sock);
            return false;
        }
        BW_DEBUG("bwc[transport]: client SYN sent (%zu bytes, dst_port=%u)\n",
                 syn_length, (unsigned)port);

        uint8_t reply_buffer[BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_PUBLIC_KEY_SIZE];
        BwTransportFrame reply;
        bool have_pubkey_reply = false;
        /* An empty SYN-ACK can be a stray echo (e.g. loopback NET):
           only accept the public-key leg as the encrypted reply, and
           fall back to legacy plaintext only if no public-key leg
           follows shortly after. */
        for (int attempt = 0; attempt < 3 && !have_pubkey_reply; attempt++) {
            const ssize_t reply_got = bwkm_recv_timeout(conn->socket, reply_buffer,
                                                        sizeof(reply_buffer),
                                                        attempt == 0 ? 3000 : 700);
            if (reply_got <= 0) {
                if (attempt == 0) {
                    (void)fprintf(stderr, "bwc: handshake timed out waiting for SYN-ACK\n");
                    close(sock);
                    return false;
                }
                break; /* no public-key leg: legacy plaintext below */
            }
            if (!bw_transport_frame_deserialize(reply_buffer, (size_t)reply_got, &reply) ||
                reply.type != BW_TRANSPORT_FRAME_SYN) {
                (void)fprintf(stderr, "bwc: unexpected handshake reply\n");
                close(sock);
                return false;
            }
            if (reply.src_port != 0U && conn->local_port != 0U &&
                reply.src_port != conn->local_port) {
                /* SYN-ACK for a different connection (loopback
                   echo of another client's handshake): ignore. */
                continue;
            }
            if (reply.payload_length == BW_SECURITY_PUBLIC_KEY_SIZE) {
                have_pubkey_reply = true;
            } else if (reply.payload_length != 0U) {
                (void)fprintf(stderr, "bwc: unexpected SYN-ACK payload (%zu bytes)\n",
                              reply.payload_length);
                close(sock);
                return false;
            }
            /* payload_length == 0: empty SYN-ACK, keep waiting */
        }

        if (!have_pubkey_reply) {
            /* Legacy server without a keypair: plaintext session. */
            conn->state = BW_TRANSPORT_STATE_ESTABLISHED;
            conn->is_established = true;
        } else if (have_pubkey_reply) {
            BwSecurityEncapsulatedSecret encapsulated;
            uint8_t shared_secret[BW_SECURITY_SHARED_SECRET_SIZE];
            if (!bw_security_encapsulate(reply.payload, &encapsulated, shared_secret)) {
                (void)fprintf(stderr, "bwc: key encapsulation failed\n");
                close(sock);
                return false;
            }
            if (!bw_security_derive_session_key(shared_secret, &conn->session_key)) {
                (void)fprintf(stderr, "bwc: session key derivation failed\n");
                bwsc_secure_zero(shared_secret, sizeof(shared_secret));
                close(sock);
                return false;
            }
            bw_transport_derive_nonces(conn, shared_secret, true);
            bwsc_secure_zero(shared_secret, sizeof(shared_secret));

            BwTransportFrame syn2_frame;
            if (!bw_transport_frame_init(&syn2_frame, BW_TRANSPORT_FRAME_SYN, 0,
                                         (const uint8_t *)&encapsulated,
                                         sizeof(encapsulated))) {
                close(sock);
                return false;
            }
            syn2_frame.dst_port = port;
            syn2_frame.src_port = conn->local_port;

            uint8_t syn2_buffer[BW_TRANSPORT_HEADER_SIZE + sizeof(BwSecurityEncapsulatedSecret)];
            size_t syn2_length = 0;
            if (!bw_transport_frame_serialize(&syn2_frame, syn2_buffer, sizeof(syn2_buffer),
                                             &syn2_length) ||
                !bw_conn_send(conn, syn2_buffer, syn2_length)) {
                (void)fprintf(stderr, "bwc: SYN (encapsulated) send error\n");
                close(sock);
                return false;
            }

            conn->state = BW_TRANSPORT_STATE_ESTABLISHED;
            conn->is_established = true;
            BW_DEBUG("bwc[transport]: encrypted handshake complete\n");
        }
    } else {
        BwTransportFrame syn_frame;
        if (!bw_transport_frame_init(&syn_frame, BW_TRANSPORT_FRAME_SYN, 0, nullptr, 0)) {
            close(sock);
            return false;
        }
        syn_frame.dst_port = port;
        syn_frame.src_port = conn->local_port;

        uint8_t syn_buffer[BW_TRANSPORT_HEADER_SIZE];
        size_t syn_length = 0;
        if (!bw_transport_frame_serialize(&syn_frame, syn_buffer, sizeof(syn_buffer), &syn_length) ||
            !bw_conn_send(conn, syn_buffer, syn_length)) {
            (void)fprintf(stderr, "bwc: SYN send error\n");
            close(sock);
            return false;
        }

        conn->state = BW_TRANSPORT_STATE_ESTABLISHED;
        conn->is_established = true;
    }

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
        BwTransportConnection *conn = &client->connections[i];
        if (conn->socket >= 0) {
            bw_transport_connection_close(conn);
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

    return bw_transport_connection_send(client->active_connection, data, data_length, stream_id);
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

/* ===== Retransmissions ===== */

static bool bw_transport_process_retransmissions(BwTransportConnection *const conn)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    const uint64_t now = bw_transport_get_timestamp();

    for (size_t i = 0; i < conn->retrans_count; ) {
        BwTransportRetransEntry *entry = &conn->retrans_buffer[i];

        if (entry->is_acked) {
            for (size_t j = i; j + 1 < conn->retrans_count; j++) {
                conn->retrans_buffer[j] = conn->retrans_buffer[j + 1];
            }
            conn->retrans_count--;
            continue;
        }

        if (now - entry->send_time > BW_TRANSPORT_RETRANS_TIMEOUT_US) {
            if (entry->retrans_count >= BW_TRANSPORT_MAX_RETRANS) {
                /* Give up on this entry (the peer is gone or the
                   message is unrecoverable) but keep the connection
                   usable instead of wedging every future receive. */
                (void)fprintf(stderr, "bwc: max retransmissions reached, dropping entry\n");
                for (size_t j = i; j + 1 < conn->retrans_count; j++) {
                    conn->retrans_buffer[j] = conn->retrans_buffer[j + 1];
                }
                conn->retrans_count--;
                continue;
            }

            uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE];
            size_t frame_length = 0;
            if (!bw_transport_frame_serialize(&entry->frame, buffer, sizeof(buffer), &frame_length)) {
                return false;
            }

            if (!bw_conn_send(conn, buffer, frame_length)) {
                (void)fprintf(stderr, "bwc: retransmit error\n");
                return false;
            }

            entry->send_time = now;
            entry->retrans_count++;

            conn->ssthresh = conn->cwnd / 2;
            conn->cwnd = 10 * 1460;
        }

        i++;
    }

    return true;
}

/* Drain pending ACK frames without blocking. Used by the NET
 * chunked-send loop so ACKs cannot overflow our kernel slot ring
 * while a long message is being transmitted. Non-ACK frames seen
 * mid-send are dropped: in BinaryWeb's request/response protocol
 * the peer only ACKs (or FINs) while we are sending. */
static void bw_transport_drain_acks(BwTransportConnection *const conn)
{
    uint8_t buf[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
    for (;;) {
        const ssize_t got = bwkm_recv(conn->socket, buf, sizeof(buf));
        if (got <= 0) {
            return;
        }
        BwTransportFrame frame;
        if (!bw_transport_frame_deserialize(buf, (size_t)got, &frame)) {
            continue;
        }
        if (frame.type == BW_TRANSPORT_FRAME_ACK || frame.type == BW_TRANSPORT_FRAME_FIN) {
            size_t dummy_len = 0;
            uint32_t dummy_stream = 0;
            (void)bw_transport_connection_process_frame(conn, &frame, nullptr, 0,
                                                        &dummy_len, &dummy_stream);
            if (conn->socket < 0) {
                return; /* FIN closed the connection */
            }
        }
    }
}

/* ===== Connection send ===== */

bool bw_transport_connection_send(BwTransportConnection *const conn, const uint8_t *const data,
                                   const size_t data_length, const uint32_t stream_id)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    BwTransportStream *stream = nullptr;
    for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
        if (conn->streams[i].stream_id == stream_id && conn->streams[i].is_active) {
            stream = &conn->streams[i];
            break;
        }
    }

    if (stream == nullptr) {
        for (size_t i = 0; i < BW_TRANSPORT_MAX_STREAMS; i++) {
            if (!conn->streams[i].is_active) {
                conn->streams[i].stream_id = stream_id;
                conn->streams[i].is_active = true;
                stream = &conn->streams[i];
                break;
            }
        }
    }
    if (stream == nullptr) {
        (void)fprintf(stderr, "bwc: stream not found\n");
        return false;
    }

    /* NET mode chunks the message into DATA_FRAG frames that fit
     * one IP packet each; local bwkm mode sends a single frame. */
    const size_t chunk_max = (conn->backend == BW_TRANSPORT_BACKEND_NET)
        ? (size_t)BW_TRANSPORT_NET_CHUNK_PAYLOAD
        : (size_t)BW_TRANSPORT_MAX_FRAME_SIZE;
    if (data_length > BW_TRANSPORT_MAX_FRAME_SIZE + BW_SECURITY_TAG_SIZE) {
        (void)fprintf(stderr, "bwc: message too large\n");
        return false;
    }

    size_t offset = 0U;
    bool last_chunk = false;
    do {
        const size_t remaining = data_length - offset;
        const size_t chunk_len = (remaining > chunk_max) ? chunk_max : remaining;
        last_chunk = (offset + chunk_len >= data_length);

        BwTransportFrame frame;
        const BwTransportFrameType frame_type = last_chunk
            ? BW_TRANSPORT_FRAME_DATA : BW_TRANSPORT_FRAME_DATA_FRAG;
        if (!bw_transport_frame_init(&frame, frame_type, stream_id,
                                     (data != nullptr) ? data + offset : nullptr, chunk_len)) {
            return false;
        }

        frame.sequence = stream->sent_sequence++;
        frame.dst_port = bw_transport_out_dst_port(conn);
        frame.src_port = (conn->is_server_side) ? 0U : conn->local_port;

        const size_t plaintext_len = frame.payload_length;
        uint8_t encrypted_payload[BW_TRANSPORT_MAX_FRAME_SIZE];
        uint8_t tag[BW_SECURITY_TAG_SIZE];
        if (conn->session_key.creation_time > 0) {
            uint8_t aes_nonce[12];
            bw_transport_build_aes_nonce(&conn->send_nonce, aes_nonce);
            const uint32_t aad_stream_be = htonl(frame.stream_id);
            if (!bw_security_encrypt_aes256gcm(conn->session_key.key, aes_nonce,
                                    (const uint8_t *)&aad_stream_be, sizeof(aad_stream_be),
                                    frame.payload, plaintext_len,
                                    encrypted_payload, tag)) {
                (void)fprintf(stderr, "bwc: encryption failed\n");
                return false;
            }

            (void)memcpy(frame.payload, encrypted_payload, plaintext_len);
            (void)memcpy(frame.payload + plaintext_len, tag, BW_SECURITY_TAG_SIZE);
            frame.payload_length += BW_SECURITY_TAG_SIZE;

            /* Keep the wire length field in sync: deserialize (and
             * the kernel firewall) read length[], not payload_length. */
            frame.length[0] = (uint8_t)(frame.payload_length & 0xFFU);
            frame.length[1] = (uint8_t)((frame.payload_length >> 8U) & 0xFFU);
            frame.length[2] = (uint8_t)((frame.payload_length >> 16U) & 0xFFU);

            conn->send_nonce.counter++;
        }

        uint8_t buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
        size_t frame_length = 0;
        if (!bw_transport_frame_serialize(&frame, buffer, sizeof(buffer), &frame_length)) {
            return false;
        }

        BW_DEBUG("bwc[transport]: tx stream=%u seq=%llu len=%zu (chunk %zu+%zu)\n",
                 stream_id, (unsigned long long)frame.sequence, frame_length, offset, chunk_len);
        if (!bw_conn_send(conn, buffer, frame_length)) {
            BW_DEBUG("bwc[transport]: send failed stream=%u len=%zu: %s\n",
                     stream_id, frame_length, strerror(errno));
            (void)fprintf(stderr, "bwc: socket send error\n");
            return false;
        }

        if (conn->retrans_count < BW_TRANSPORT_RETRANS_BUFFER_SIZE) {
            BwTransportRetransEntry *entry = &conn->retrans_buffer[conn->retrans_count];
            entry->frame = frame;
            entry->send_time = bw_transport_get_timestamp();
            entry->retrans_count = 0;
            entry->is_acked = false;
            conn->retrans_count++;
        }

        /* NET pacing: keep at most 32 chunks in flight. Kernel slot
           rings hold 64 entries, so a 32-frame window leaves room
           for ACKs and retransmissions without bursting either
           ring; the peer still needs scheduling time to drain.
           Drain ACKs while waiting; yield instead of sleeping so a
           ready peer on the same host runs immediately. */
        if (conn->backend == BW_TRANSPORT_BACKEND_NET && conn->socket >= 0 &&
            conn->retrans_count >= 32) {
            for (int waited = 0; waited < 2000 && conn->retrans_count >= 32 &&
                 conn->socket >= 0; waited++) {
                bw_transport_drain_acks(conn);
                if (conn->retrans_count >= 32 && conn->socket >= 0) {
                    (void)sched_yield();
                }
            }
        }

        offset += chunk_len;
    } while (!last_chunk);

    conn->bytes_in_flight += data_length;
    stream->last_activity = bw_transport_get_timestamp();

    if (conn->bytes_in_flight >= conn->cwnd) {
    }

    return true;
}

/* ===== Connection receive ===== */

bool bw_transport_connection_receive(BwTransportConnection *const conn, uint8_t *const buffer,
                                      const size_t buffer_size, size_t *const out_length,
                                      uint32_t *const stream_id)
{
    if (conn == nullptr || conn->socket < 0) {
        return false;
    }

    if (conn->recv_len > 0) {
        size_t n = conn->recv_len;
        if (n > buffer_size) n = buffer_size;
        (void)memcpy(buffer, conn->recv_buf, n);
        *out_length = n;
        *stream_id = conn->recv_stream;
        conn->recv_len = 0;
        return true;
    }

    uint8_t frame_buffer[BW_TRANSPORT_MAX_FRAME_SIZE + BW_TRANSPORT_HEADER_SIZE + BW_SECURITY_TAG_SIZE];
    for (;;) {
        const ssize_t got = bwkm_recv(conn->socket, frame_buffer, sizeof(frame_buffer));
        if (got < 0) {
            /* Ring empty right now: wait briefly for the peer
               instead of returning empty and letting callers sleep
               (the old 20 ms client sleep throttled ACK generation
               and thus the sender's pacing window). Server-side
               connections share the listen socket with
               bw_transport_server_process, so polling here would
               race that reader for frames — client side only. */
            if (!conn->is_server_side) {
                struct pollfd pfd;
                pfd.fd = conn->socket;
                pfd.events = POLLIN;
                pfd.revents = 0;
                if (poll(&pfd, 1, 2) > 0 && (pfd.revents & POLLIN)) {
                    continue;
                }
            }
            /* Ring still drained: now judge retransmissions. Doing
               this before reading would deadlock on a full ring —
               pending ACKs/FINs must be consumed first. */
            (void)bw_transport_process_retransmissions(conn);
            *out_length = 0; /* no (complete) message yet */
            return true;
        }
        if (got == 0) {
            *out_length = 0; /* EOF */
            return true;
        }

        BwTransportFrame frame;
        if (!bw_transport_frame_deserialize(frame_buffer, (size_t)got, &frame)) {
            (void)fprintf(stderr, "bwc: failed to deserialize frame\n");
            return false;
        }

        if (frame.type == BW_TRANSPORT_FRAME_DATA ||
            frame.type == BW_TRANSPORT_FRAME_DATA_FRAG) {
            const int delivered = bw_transport_ingest_data(conn, &frame, buffer, buffer_size,
                                                           out_length, stream_id);
            if (delivered < 0) {
                return false;
            }
            if (delivered == 1) {
                return true;
            }
            continue; /* fragment accepted, more chunks pending */
        }

        size_t dummy_len = 0;
        uint32_t dummy_stream = 0;
        if (!bw_transport_connection_process_frame(conn, &frame, buffer, buffer_size,
                                                   &dummy_len, &dummy_stream)) {
            return false;
        }
        if (conn->socket < 0) {
            *out_length = 0; /* FIN closed the connection */
            return true;
        }
        /* ACK or other control frame processed; keep draining. */
    }
}

void bw_transport_connection_close(BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return;
    }

    if (conn->is_established && conn->socket >= 0) {
        BwTransportFrame fin_frame;
        if (bw_transport_frame_init(&fin_frame, BW_TRANSPORT_FRAME_FIN, 0, nullptr, 0)) {
            fin_frame.dst_port = bw_transport_out_dst_port(conn);
            fin_frame.src_port = (conn->is_server_side) ? 0U : conn->local_port;
            uint8_t fin_buffer[BW_TRANSPORT_HEADER_SIZE];
            size_t fin_length = 0;
            if (bw_transport_frame_serialize(&fin_frame, fin_buffer, sizeof(fin_buffer), &fin_length)) {
                (void)bw_conn_send(conn, fin_buffer, fin_length);
            }
        }
    }

    if (conn->socket >= 0) {
        if (conn->owns_socket) {
            close(conn->socket);
        }
        conn->socket = -1;
    }

    conn->is_established = false;
    conn->state = BW_TRANSPORT_STATE_CLOSED;
}

/* ===== Stream operations ===== */

uint32_t bw_transport_stream_create(BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    if (conn->active_streams >= BW_TRANSPORT_MAX_STREAMS) {
        (void)fprintf(stderr, "bwc: stream limit reached\n");
        return 0;
    }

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

/* ===== Utility functions ===== */

bool bw_transport_ping(BwTransportConnection *const conn, uint32_t *const latency_ms)
{
    if (conn == nullptr) {
        return false;
    }

    (void)latency_ms;
    return true;
}

uint64_t bw_transport_get_rtt(const BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    return 0;
}

uint64_t bw_transport_get_throughput(const BwTransportConnection *const conn)
{
    if (conn == nullptr) {
        return 0;
    }

    return 0;
}
