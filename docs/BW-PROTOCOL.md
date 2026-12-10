# BW Protocol - Binary Web Protocol v1.0

## Overview
BW Protocol is a next-generation, binary-native, decentralized network protocol designed specifically for Binary Web. It replaces HTTP/HTTPS with a more secure, faster, and P2P-capable architecture.

## Core Principles

### 1. Security-First
- **Post-Quantum Cryptography**: ML-KEM handshake (client-to-server encapsulation), AES-256-GCM session encryption.
- **Perfect Forward Secrecy**: Every session uses unique ephemeral keys derived from the ML-KEM shared secret.
- **BinaryWeb-owned crypto**: AES-NI + PCLMULQDQ assembly kernels; SHA-256; constant-time compare; secure zero/alloc/free; hardware CRC32C.
- No external TLS/OpenSSL/libsodium required for the protocol path.

### 2. Performance-Optimized
- **Binary Protocol**: No text parsing overhead.
- **Raw-IP transport**: BW frames carried directly over IP (protocol number 253), no TCP/UDP.
- **QUIC-inspired**: Multiplexed streams, ACK-based reliability with retransmit, RTT tracking, congestion control, pacing window (32 chunks).
- **Same-host transport**: `bwkm` kernel module (`/dev/bwkm`), 8 slots / 4 peer pairs, ring=64, directional rings.

### 3. Decentralized Mesh
- **P2P Architecture**: No central servers required.
- **Discovery**: mDNS/multicast on 224.0.0.1:5353 + DHT scaffold.
- Content and peer discovery are work in progress.

### 4. Privacy-Respecting
- **End-to-End Encryption**: Only endpoints can decrypt content (AES-256-GCM).
- **Metadata Protection**: stream_id is authenticated as big-endian AAD.
- No tracking / no fingerpinting hooks in the protocol path.

## Protocol Stack

```
┌─────────────────────────────────┐
│  BW Application Layer (.bwsite) │
├─────────────────────────────────┤
│  BW Security Layer (AES-256-GCM) │
├─────────────────────────────────┤
│  BW Transport (BWT over raw IP)  │
├─────────────────────────────────┤
│  BW Discovery (mDNS + DHT)       │
├─────────────────────────────────┤
│  IP Network (IPv4/IPv6)         │
└─────────────────────────────────┘
```

## BW URI Format

```
bw://[host]:[port]/[path]
```

Examples:
```
bw://127.0.0.1:8443/profile_picture.jxl
bw://bw.binaryweb.com/
bw://192.168.1.100:8443/binary-web.bwsite
```

## BW Security Layer

### Key Exchange (ML-KEM handshake)
1. Client connects with a fresh ephemeral keypair; sends SYN (leg 1) carrying its ML-KEM public key.
2. Server stores the SYN_RECEIVED entry keyed by the client's ephemeral `src_port`.
3. Client sends leg 2: an `EncapsulatedSecret` (ML-KEM encapsulation to the server's public key).
4. Server decapsulates to the shared secret, derives the AES-256-GCM session key, transitions the connection to ESTABLISHED.
5. Stream encryption uses nonce base 8 bytes; stream_id is big-endian AAD.

### Encryption
- **AES-256-GCM** AEAD encryption with authenticated data.
- 256-bit keys, 96-bit nonces (8-byte base + 4-byte counter).
- Nonce base widened 4→8 bytes to reduce cross-direction collision surface.

## BW Transport Layer

### Reliability Features
- Stream multiplexing (multiple streams per connection).
- Loss recovery: ACK-based with retransmission (max 12 retries, 500 ms timeout).
- Congestion control: pacing window (6→32 chunks), `sched_yield` send drain.
- Client receive: brief poll instead of 20 ms sleep.
- Connection state machine: SYN_SENT → SYN_RECEIVED → ESTABLISHED → FIN_RECEIVED → CLOSED.

### Binary Frame Format (20-byte header)
```
┌──────────┬──────────┬──────────┬──────────┬──────────┬──────────┐
│ Type (1) │ Length(3)│ StreamID (4)│ Sequence(8)│ dst_port(2)│ src_port(2)│
└──────────┴──────────┴──────────┴──────────┴──────────┴──────────┘
```
20 bytes total.

Frame Types:
- `0x01`: DATA
- `0x02`: ACK
- `0x03`: SYN
- `0x04`: FIN
- `0x05`: PING
- `0x06`: DISCOVERY

### Transport security guards
- stream_id as big-endian AAD in AES-256-GCM.
- Leg-2 replay downgrade prevented: encapsulated-secret SYN without a matching pending entry is dropped.
- SYN on an established `src_port` is dropped (never tears down an ESTABLISHED encrypted session).
- SYN_RECEIVED timeout sweep (30 s); ESTABLISHED idle cleanup (5 s on new SYN, 60 s periodic).
- Client sends FIN on disconnect (`bw_transport_connection_close`).
- Tiny-frame decrypt bypass guard (undersized encrypted frame drops).
- Client ACK `bytes_in_flight` underflow guard.
- Directory traversal (`..`) rejection in fileshare server.
- `CAP_NET_RAW` required for NET_PEER/NET_LISTEN ioctls.

## BW Discovery Protocol

### Local Network (mDNS + Multicast)
- UDP multicast on 224.0.0.1:5353.
- Announce node presence; discover peers automatically; service advertisement.

### Global Network (DHT scaffold)
- Node ID = SHA-256(signing public key).
- Kademlia-style DHT for content routing (work in progress).

## BW Server Implementation

### Directory Sharing
```c
// Start server on port 8443 sharing ./bw-sites
./build/bw-server --port 8443 --directory bw-sites
```

### Security features
- Rate limits per slot.
- Connection timeouts.
- Directory traversal rejection (`..` path components refused).
- `CAP_NET_RAW` guard on NET_PEER/NET_LISTEN ioctls.

## BW Client Implementation

### Connection Establishment
```c
// Download over bw://
./build/bw-client get bw://127.0.0.1:8443/profile_picture.jxl
```

- Fresh ephemeral keypair per connection.
- Two-legged ML-KEM handshake completed before any application data.
- FIN sent on disconnect.

## Comparison with HTTP/HTTPS

| Feature | HTTP/HTTPS | BW Protocol |
|---------|-----------|-------------|
| Format | Text-based | Binary |
| Encryption | TLS 1.3 | AES-256-GCM over ML-KEM session |
| Key Exchange | ECDHE | ML-KEM (post-quantum) |
| Transport | TCP/UDP | Raw IP proto 253 (+ bwkm kernel module) |
| Discovery | DNS | mDNS + DHT scaffold |
| Architecture | Client-Server | P2P-capable |

## Implementation Status

### Phase 1: Core Protocol ✅
- [x] Security layer (ML-KEM handshake + AES-256-GCM session encryption)
- [x] Transport layer (raw IP proto 253 + bwkm kernel module, stream multiplexing)
- [x] Discovery protocol (mDNS/multicast)
- [x] Connection state machine (SYN/SYN-ACK/FIN handshake)
- [x] ACK/retransmission mechanism with RTT tracking
- [x] Congestion control (pacing window 32 chunks)
- [x] Frame encryption/decryption with big-endian stream_id AAD
- [x] Server daemon (bw-server)
- [x] Client library (bw-client)
- [x] E2EE streaming fileshare (byte-identical downloads verified)

### Phase 2: Mesh Network (In Progress)
- [ ] DHT implementation (Kademlia)
- [ ] Content replication
- [ ] Caching
- [ ] Content addressing (IPFS-style)

### Phase 3: Advanced Features
- [ ] Anonymous routing layer
- [ ] Smart contract integration
- [ ] Resource economy (BW tokens)

### Phase 4: Ecosystem
- [ ] Integration with bw-browser-core
- [ ] Mobile apps
- [ ] IoT support
- [ ] Global deployment
- [ ] Security audit

## Current Capabilities

### Security
- **Key Exchange**: ML-KEM handshake with encapsulation/decapsulation.
- **Signatures**: ML-DSA-65 scaffold.
- **Encryption**: AES-256-GCM AEAD.
- **Session Management**: Shared-secret key derivation with nonce base 8 bytes.
- **Perfect Forward Secrecy**: Ephemeral keys per session.

### Transport
- **Protocol**: Raw IP (proto 253) with QUIC-like framing.
- **Stream Multiplexing**: Multiple streams per connection.
- **Reliability**: ACK-based with retransmission (max 12 retries).
- **Congestion Control**: Pacing window 32 chunks.
- **Connection State**: SYN/SYN-ACK/FIN handshake.
- **Frame Types**: DATA, ACK, SYN, FIN, PING, DISCOVERY.

### Discovery
- **Local Network**: mDNS/multicast on 224.0.0.1:5353.
- **Node Identity**: SHA-256 derived from public key.
- **Peer Management**: Per-slot connection tracking (8 slots).

### Server/Client
- **Server**: Raw-IP socket with connection tracking (8 slots), bwkm-backed.
- **Client**: Connection management with automatic SYN sending.
- **Key Exchange**: Integrated into connection establishment (two legs).
- **Frame Processing**: Automated ACK handling and retransmission.
