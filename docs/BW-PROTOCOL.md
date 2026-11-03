# BW Protocol - Binary Web Protocol v1.0

## Overview
BW Protocol is a next-generation, binary-native, decentralized network protocol designed specifically for Binary Web. It replaces HTTP/HTTPS with a more secure, faster, and P2P-capable architecture.

## Core Principles

### 1. Security-First
- **Post-Quantum Cryptography**: Kyber1024 key exchange, Dilithium3 signatures
- **Perfect Forward Secrecy**: Every session uses unique ephemeral keys
- **Zero-Knowledge Proofs**: Node identity verification without exposing private data
- **Hardware-backed Security**: TPM/TEE integration optional but supported

### 2. Performance-Optimized
- **Binary Protocol**: No text parsing overhead
- **UDP-based Transport**: 0-RTT connection establishment
- **QUIC-inspired**: Multiplexed streams, congestion control
- **Protocol Buffers**: Efficient serialization
- **Connection Pooling**: Reuse connections across requests

### 3. Decentralized Mesh
- **P2P Architecture**: No central servers required
- **DHT-based Discovery**: Kademlia-style distributed hash table
- **Content Addressing**: IPFS-style content addressing
- **Redundancy**: Automatic replication across nodes
- **Self-Healing**: Network adapts to node failures

### 4. Privacy-Respecting
- **End-to-End Encryption**: Only endpoints can decrypt content
- **Metadata Protection**: Minimized observable metadata
- **Anonymous Routing**: Optional onion routing layer
- **No Tracking**: Built-in anti-fingerprinting

## Protocol Stack

```
┌─────────────────────────────────┐
│  BW Application Layer (.bwsite) │
├─────────────────────────────────┤
│  BW Security Layer (Post-Quantum)│
├─────────────────────────────────┤
│  BW Transport (QUIC-like UDP)   │
├─────────────────────────────────┤
│  BW Discovery (DHT/Multicast)   │
├─────────────────────────────────┤
│  IP Network (IPv4/IPv6)         │
└─────────────────────────────────┘
```

## BW URI Format

```
bw://[node-id]/[content-hash]
bw://[node-id]/[route-path]
bw://[multicast-group]/[service-name]
bw://[private]/[encrypted-session]
```

Examples:
```
bw://k1a2b3c4d5e6f7g8h9i0j1k2l3m4n5o6p7q8r9s0t1u2v3w4x5y6z7/content/QmHash
bw://local-node/binary-web.bwsite
bw://mesh/discovery
bw://private/session-a1b2c3d4
```

## BW Security Layer

### Key Exchange (Kyber1024)
```
Client                      Server
  |                           |
  |--- Kyber Public Key ----->|
  |                           |
  |<-- Kyber Public Key ------|
  |                           |
  |--- Encrypted Shared Key ->|
  |                           |
  |<-- Session Confirmation --|
  |                           |
```

### Authentication (Dilithium3)
- Each node has a long-term identity key pair
- Session keys are signed with identity keys
- Certificate-less operation possible
- Web of Trust for node reputation

### Encryption (XChaCha20-Poly1305)
- AEAD encryption with authenticated data
- 256-bit keys, 96-bit nonces
- Key rotation every 1GB of data
- Replay attack prevention

## BW Transport Layer

### QUIC-like Features
- Stream multiplexing
- Connection migration
- Loss recovery
- Congestion control (BBR)
- 0-RTT data for repeated connections

### Binary Frame Format
```
┌──────────┬──────────┬──────────┬──────────┐
│ Type (1) │ Length(3) │ StreamID │ Payload  │
└──────────┴──────────┴──────────┴──────────┘
```

Frame Types:
- `0x01`: DATA
- `0x02`: ACK
- `0x03`: SYN
- `0x04`: FIN
- `0x05`: PING
- `0x06`: DISCOVERY

## BW Discovery Protocol

### Local Network (mDNS + Multicast)
- UDP multicast on 224.0.0.1:5353
- Announce node presence
- Discover peers automatically
- Service advertisement

### Global Network (DHT)
- Kademlia DHT for content routing
- Node ID = SHA-256(public_key)
- Content ID = SHA-256(content)
- k-bucket routing table

### Bootstrap Nodes
- Hardcoded seed nodes
- DNS TXT records for bootstrap
- Manual peer list configuration

## BW Mesh Network

### Content Replication
- Automatic replication to k closest nodes
- Configurable replication factor (default: 3)
- Geographic distribution
- Bandwidth-aware selection

### Content Addressing
- IPFS-style: content_hash = SHA-256(content)
- Immutable addressing
- Deduplication
- Version pinning with Merkle DAG

### Caching Strategy
- LRU cache with size limits
- TTL-based invalidation
- Prefetch for linked content
- Cache hit optimization

## BW Server Implementation

### Multi-Server Support
```c
// Start server on multiple interfaces
bw_server_config_t config = {
    .interfaces = { "eth0", "wlan0", "lo" },
    .port = 8443,
    .max_connections = 1000,
    .enable_discovery = true,
    .enable_replication = true,
    .replication_factor = 3
};

bw_server_t *server = bw_server_create(&config);
bw_server_start(server);
```

### Directory Sharing
```c
// Share a directory with .bwsite files
bw_share_directory(server, "/home/user/bw-sites", "/public");
```

### Security Features
- Rate limiting per IP
- Connection timeouts
- IP whitelist/blacklist
- Resource quotas per node

## BW Client Implementation

### Connection Establishment
```c
bw_client_t *client = bw_client_create();

// Connect to a specific node
bw_connection_t *conn = bw_connect(client, "bw://node-id/content-hash");

// Or discover automatically
bw_connection_t *conn = bw_discover_and_connect(client, "content-hash");

// Request content
bw_content_t *content = bw_request(conn, "/binary-web.bwsite");
```

### Caching
- Local cache of requested content
- Automatic validation
- Preload on navigation
- Background refresh

## Comparison with HTTP/HTTPS

| Feature | HTTP/HTTPS | BW Protocol |
|---------|-----------|------------|
| Format | Text-based | Binary |
| Encryption | TLS 1.3 | Post-Quantum |
| Key Exchange | ECDHE | Kyber1024 |
| Transport | TCP | UDP (QUIC-like) |
| RTT | 1-2 RTT | 0-1 RTT |
| Architecture | Client-Server | P2P Mesh |
| Discovery | DNS | DHT + mDNS |
| Caching | CDN-only | Distributed |
| Centralization | High | Low |
| Privacy | Limited | Strong |

## Performance Targets

- **Connection Setup**: <10ms (0-RTT)
- **Throughput**: >1 Gbps on local network
- **Latency**: <5ms LAN, <50ms WAN
- **CPU Overhead**: <5% per connection
- **Memory**: <1MB per active connection

## Security Guarantees

- **Confidentiality**: End-to-end encryption
- **Integrity**: Authenticated encryption
- **Authentication**: Node identity verification
- **Forward Secrecy**: Perfect forward secrecy
- **Replay Protection**: Nonce-based
- **DOS Resistance**: Rate limiting, proof-of-work

## Future Extensions

- Anonymous routing layer
- Smart contract integration
- Resource economy (BW tokens)
- Mobile optimization
- IoT device support
- Satellite/Starlink integration

## Migration Path

### Phase 1: Core Protocol
- Implement basic security layer
- UDP transport
- Simple discovery

### Phase 2: Mesh Network
- DHT implementation
- Content replication
- Caching

### Phase 3: Advanced Features
- Anonymous routing
- Smart contracts
- Economy

### Phase 4: Ecosystem
- Mobile apps
- IoT support
- Global deployment

## Implementation Status

### Phase 1: Core Protocol ✅
- [x] Security layer (X25519 key exchange + Ed25519 signatures + XChaCha20-Poly1305 encryption)
- [x] Transport layer (QUIC-like UDP with stream multiplexing)
- [x] Discovery protocol (mDNS/multicast with keypair integration)
- [x] Connection state machine (SYN/SYN-ACK/FIN handshake)
- [x] ACK/retransmission mechanism with RTT tracking
- [x] Congestion control (slow start + congestion avoidance)
- [x] Frame encryption/decryption integration
- [x] Server daemon (bw-server)
- [x] Client library (bw-client)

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
- [ ] Benchmarking
- [ ] Security audit

## Current Capabilities

### Security
- **Key Exchange**: X25519 (ECDH) with encapsulation/decapsulation
- **Signatures**: Ed25519 for node identity
- **Encryption**: XChaCha20-Poly1305 AEAD
- **Session Management**: HKDF-like key derivation with rotation
- **Perfect Forward Secrecy**: Ephemeral keys per session

### Transport
- **Protocol**: UDP with QUIC-like framing
- **Stream Multiplexing**: Up to 256 concurrent streams per connection
- **Reliability**: ACK-based with retransmission (max 3 retries)
- **Congestion Control**: Slow start + congestion avoidance
- **Connection State**: SYN/SYN-ACK/FIN handshake
- **Frame Types**: DATA, ACK, SYN, FIN, PING, DISCOVERY

### Discovery
- **Local Network**: mDNS/multicast on 224.0.0.1:5353
- **Node Identity**: SHA-256 derived from public key
- **Peer Management**: Up to 256 peers with timeout tracking
- **Service Advertisement**: Up to 16 advertised services
- **Key Integration**: Announce messages use real node IDs

### Server/Client
- **Server**: UDP socket with connection tracking (max 1000)
- **Client**: Connection management with automatic SYN sending
- **Key Exchange**: Integrated into connection establishment
- **Frame Processing**: Automated ACK handling and retransmission
