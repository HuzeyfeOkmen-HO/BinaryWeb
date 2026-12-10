# Security requirements

BinaryWeb crypto is owned by the project (x86_64 Assembly):
- AES-256-GCM session encryption (AES-NI + PCLMULQDQ assembly kernels)
- ML-KEM handshake (post-quantum key agreement)
- stream_id authenticated as big-endian AAD
- hardware CRC32C (Castagnoli) for ring-slot integrity; corrupted slots silently dropped
- SHA-256, constant-time compare, secure zero/alloc/free

Package integrity: BWSITE `.bwsite` CRC32C detects accidental corruption, not
authenticity. Before arbitrary remote sites are enabled:
1. Define a signed package manifest and publisher key format.
2. Verify signatures and package digests before parsing resources.
3. Define a capability model for network, storage, clipboard and external actions.
4. Execute BWIR in a bounded runtime; never run generated native executables from untrusted packages.
5. Apply memory, CPU, file-size, image-dimension and decompression limits.
6. Fuzz URI, package, language and media parsers.
7. Add permission UX, revocation, key rotation and audit logs.

## Transport security guards (v1.0.0)
- Leg-2 replay downgrade prevented: encapsulated-secret SYN without a matching pending entry is dropped.
- SYN on an established `src_port` is dropped; never tears down an ESTABLISHED encrypted session.
- SYN_RECEIVED timeout sweep (30 s); ESTABLISHED idle cleanup (5 s on new SYN, 60 s periodic).
- Client sends FIN on disconnect.
- Tiny-frame decrypt bypass guarded; client ACK `bytes_in_flight` underflow guarded.
- stream_id as big-endian AAD in AES-256-GCM.
- Nonce base 4→8 bytes.
- Directory traversal rejected (`..` path components refused).
- `CAP_NET_RAW` guard on NET_PEER/NET_LISTEN ioctls.
