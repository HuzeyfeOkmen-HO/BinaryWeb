# Binary Web architecture 0.3

## Product scope
BW Browser is intentionally BW-only. It loads native `.bwsite` packages through `bw://` and does not parse HTML, CSS or JavaScript. The compiler, package validator, resolver, runtime, network backend and UI frontends are independent modules.

## Process boundaries
- `bwcc`: source compiler and BWSITE package producer.
- `bw-browser-core`: C23 package validation and browser state API.
- `bw-backend`: BW Protocol transport layer and decentralized P2P content retrieval.
- `bw-server`: BW Protocol server daemon with mDNS discovery and file sharing.
- `bw-client`: BW Protocol client for content discovery and retrieval.
- `bwresolve`: local development name registry.
- GTK4 and Qt6: replaceable frontends over the same C ABI.
- Vulkan: shared renderer backend; frontend owns the native surface and passes it to the renderer integration layer.
- GStreamer: media pipeline backend; decoded frames are imported/uploaded into renderer-owned textures.

## ABI rule
Public headers under `include/bw/` are C-compatible and use `extern "C"` when included from C++. Qt-specific code must not leak Qt types into the C core.

## Network independence
BW Protocol is completely independent of HTTP/HTTPS and TLS. It uses its own transport layer with UDP-based QUIC-like protocol, post-quantum cryptography, and decentralized P2P mesh networking. No OpenSSL or HTTP libraries are required.

## Rendering lifecycle
The final renderer needs device selection, swapchain creation/recreation, acquire/submit/present, per-frame synchronization, render graph, text shaping, glyph atlas, image decode/upload, clipping, layout, hit testing, scrolling, accessibility tree and GPU resource lifetime management. Current Vulkan probe is only a presentation bring-up and is not represented as a finished page renderer.
