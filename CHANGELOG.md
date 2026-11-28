# Changelog

All notable changes to BinaryWeb are documented here.

## [0.2.0] — 2026-11-28

### Language
- Renamed BW → **BWA (Binary Web Assembly)**, rewritten in Rust.
- New C-style syntax: `site Name(void) { ... }`, `page("/", { ... })`, `button("x","y")`.
- Added statements: `anim("slide")`, `rss("url")`, `video("path")`, `card("name", {})`.

### Transport (BWT — BinaryWeb Transport)
- Replaced raw sockets with an independent L4 protocol over a loadable kernel module (`bwkm.ko`, `/dev/bwkm`).
- Directional ring buffer (server↔client), deterministic slots (server=0, client=1) via ioctl.
- Non-blocking I/O, IPv4 encapsulation (proto 253) fallback to TUN for real networks.
- Reliability: ACK + retransmit + RTT + congestion control. No TCP/UDP.
- 1-bit connection check (`bw_tun_ping`).
- Dual-stack (IPv4 + IPv6).

### Security (Rust, opt-disabled)
- Removed C `bw_security.c`; rewrote in Rust (`bwsc.rs` / libbwsc) with `#[inline(never)]`.
- XChaCha20-Poly1305 AEAD, SHA-256, constant-time compare, secure zero/alloc/free.
- Hardware-accelerated CRC32C (x86_64/ARM64 assembly) for package verification.
- Package format now uses CRC32C (Castagnoli).

### Browser
- Removed Qt/GTK frontends; new SDL3 browser (`bw-browser`) in Rust.
- Vulkan renderer (ash) with OpenGL fallback; FFmpeg (ffmpeg-next) decode.
- Multi-tab, YouTube-style video layout, rounded anti-aliased UI, themes.
- libbwurl (bw:// resolution) + DHT scaffold.

### Kernel
- `bwkm.ko` loadable module (C): `/dev/bwkm` char device for same-host BW transport.

### Sandbox & DDoS
- Landlock-based filesystem sandbox (`sandbox.rs`).
- Token-bucket rate limiter (`protector.rs`).

### Fixes
- Fixed same-host raw-socket loopback (replaced by kernel char device).
- Fixed duplicate-IP (deterministic slots).
- Fixed stream auto-creation on server.
- Reduced RAM (ring 256→64, buffers 64K→2K).