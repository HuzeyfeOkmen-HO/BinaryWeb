# Binary Web architecture 1.0

## Product scope
BW Browser is intentionally BW-only. It loads native `.bwsite` packages through `bw://` and does not parse HTML, CSS or JavaScript. The compiler, package validator, resolver, runtime, network backend and UI frontends are independent modules.

## Process boundaries
- `bwcc`: source compiler and BWSITE package producer.
- `bw-browser-core`: C23 package validation and browser state API.
- `bw-backend`: BW Protocol transport layer and decentralized P2P content retrieval.
- `bw-server`: BW Protocol server daemon with mDNS discovery and file sharing.
- `bw-client`: BW Protocol client for content discovery and retrieval.
- `bwresolve`: local development name registry.
- SDL3 (Rust `bw-browser`): the current browser frontend over the shared core.
- Vulkan: shared renderer backend; frontend owns the native surface and passes it to the renderer integration layer.
- GStreamer: media pipeline backend; decoded frames are imported/uploaded into renderer-owned textures.

## ABI rule
Public headers under `include/bwc/` are C-compatible and use `extern "C"` when included from C++. Qt-specific code must not leak Qt types into the C core.

## Network independence
BW Protocol is completely independent of HTTP/HTTPS and TLS. It uses its own L4 transport (BWT) with a custom service-port field and no TCP/UDP, post-quantum cryptography (ML-KEM handshake), and decentralized P2P mesh networking. No OpenSSL or HTTP libraries are required for the protocol path.

## Crypto ownership
All E2EE crypto is BinaryWeb-owned: ML-KEM handshake (post-quantum key agreement), AES-256-GCM session encryption (AES-NI + PCLMULQDQ assembly), SHA-256, constant-time compare, secure zero/alloc/free, hardware CRC32C (x86_64 `crc32l`/`crc32b` inline asm). ARM64/aarch64 assembly removed.

## Transport
- `bwkm` kernel module: `/dev/bwkm` char device, 8 slots / 4 peer pairs, ring=64, inline SSE4.2 CRC32C slot integrity + silent-drop on corruption.
- `CAP_NET_RAW` guard on NET_PEER/NET_LISTEN ioctls.
- Frame header = 20 bytes (type 1 + length 3 + stream_id 4 + sequence 8 + dst_port 2 + src_port 2).
- `src_port` demuxes multiple clients on one server listen socket.
- Per-slot directional rings, ACK + retransmit, RTT + pacing (32-chunk window), congestion control.
- Network path: raw IP proto 253 (BWKM_IPPROTO_BW) over driver-owned sockets; loopback single-delivery rule: server replies use `dst_port=0` so kernel routes by configured-peer match.

## Rendering lifecycle
The final renderer needs device selection, swapchain creation/recreation, acquire/submit/present, per-frame synchronization, render graph, text shaping, glyph atlas, image decode/upload, clipping, layout, hit testing, scrolling, accessibility tree and GPU resource lifetime management. Current Vulkan probe is only a presentation bring-up and is not represented as a finished page renderer.
