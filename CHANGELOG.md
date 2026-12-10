# Changelog

All notable changes to BinaryWeb are documented here.

## [1.0.0] — 2026-12-10

### Security (x86_64 Assembly only)
- Removed all ARM64/aarch64 code (Rust asm, security arch).
- AES-NI / PCLMULQDQ assembly kernels kept; CRC32C hardware path simplified to a
  single 32-bit accumulator (crc32l/crc32b; crc32q removed).
- Kernel `bwkm.ko`: added SSE4.1 fast `memcpy` (16B `movdqu`) and constant-time
  `memcmp` (`pcmpeqb` + `ptest`) as x86_64 inline assembly; added CPU feature
  detection for SSE4.1/AVX alongside CRC32.

### Kernel module (`kernel/bwkm.c`, `bwkm.ko`)
- `bw_write_net` now returns the actual `kernel_sendmsg` result instead of always
  returning `n`.
- `BWKM_NET_PEER` / `BWKM_NET_LISTEN` ioctls require `CAP_NET_RAW`.

### Transport (src/bw_transport.c)
- stream_id is now used as big-endian AAD in AES-256-GCM (both encrypt and
  decrypt paths).
- Leg-2 replay downgrade fixed: an encapsulated-secret SYN with no matching
  pending handshake entry is dropped instead of creating a plaintext connection.
- SYN from an established src_port is dropped (never tears down an ESTABLISHED
  encrypted session).
- SYN_RECEIVED connections expire after 30 s; ESTABLISHED connections idle
  for >5 s are recycled when a new SYN arrives, and an ESTABLISHED idle sweep
  closes them after 60 s.
- Client disconnect now sends a FIN frame (via `bw_transport_connection_close`)
  before closing, so the server cleanly closes the connection.
- Client saves downloads under their original server-side filename
  (e.g. `profile_picture.jxl` instead of `downloaded-*.bwsite`).

### Security fixes applied (audits)
- Directory traversal (`..`) rejection in the fileshare server.
- Tiny-frame decrypt bypass guard (undersized encrypted frame drops).
- Client ACK `bytes_in_flight` underflow guard.
- Nonce base changed from 4 to 8 bytes.

### Tests
- Rust: 36 passed (x86_64 assembly vector tests).
- C ctest: 7 entries, 100% pass (5 live with module, 2 skip without).
- NET e2e: 3 consecutive downloads, byte-identical (SHA-256 verified).

## [0.2.0] — 2026-11-28

See previous changelog (language rename, BWT over kernel module, Rust security,
SDL3 browser, Vulkan probe, sandbox/DDoS).
