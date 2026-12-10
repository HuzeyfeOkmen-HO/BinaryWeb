# Peer Trust Model and Wire Format (draft)

## Node identity
- Node ID = SHA-256(signing public key) (ML-DSA-65).
- Signing key authenticates discovery/DHT records.

## KEM key distribution
- Remote KEM public key (ML-KEM-768) obtained out-of-band or via signed record.
- Client encapsulates to remote KEM public key (leg 2 of the handshake).

## Handshake transcript
Fields (versioned):
- protocol version (u16)
- initiator node ID (32 bytes)
- responder node ID (32 bytes)
- initiator service port (u16)
- responder service port (u16)
- initiator ephemeral ML-KEM public key (from leg 1)
- responder ephemeral ML-KEM public key (from leg 1)
- ML-KEM ciphertext (from leg 2 encapsulation)
- nonces (2x 12 bytes; nonce base is 8 bytes)
Signed by both node signing keys (ML-DSA-65).

## Key derivation
- Concatenated KEM shared secret (32 bytes for ML-KEM) reduced to a 32-byte session key via HMAC-SHA256.
- Derive separate directional AES-256-GCM keys and nonce base (8 bytes + 4-byte counter) via HKDF.

## Session encryption
- All DATA frames on an established connection are AES-256-GCM encrypted.
- AAD = frame stream_id (big-endian 4 bytes) plus the BW frame header/sequence fields covered by the AEAD construction.
- Replay attack prevention: nonce base is derived from the handshake transcript; replayed frames fail authentication.

## Replay/rekey
- Include monotonic handshake counter and timestamp; reject replay.
- Rekey on counter overflow or explicit rekey message.

## Discovery/DHT records
- Signed by node signing key; verify key binding to node ID.
- Reject tampered/replayed/substituted records.
