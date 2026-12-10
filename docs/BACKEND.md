# Binary Web backend

## Client
`bw-client` uses the BW Protocol for decentralized, secure content retrieval. It supports `bw://` URIs and uses mDNS discovery for local network peers and DHT for global content discovery. It does not use HTTP/HTTPS or TLS.

The downloader accepts BW Protocol DATA frames with bounded payloads. It writes to a temporary sibling file, atomically renames it, then validates the BWSITE header, length and CRC.

Client connects with a fresh ephemeral keypair and completes the two-legged ML-KEM handshake before any application data. FIN is sent on disconnect (`bw_transport_connection_close`).

## Server side
A production BW backend is a separate service (`bw-server`) with: BW Protocol transport layer, mDNS discovery, E2EE streaming fileshare for `.bwsite` packages, P2P mesh networking support, authenticated publisher records, package digest/signature verification, IPv4/IPv6 listeners, access logs, rate limits, quotas, cache headers and graceful updates.

## Domain/IP mapping
A public domain needs DNS A/AAAA records that point to the server. `bw://name/` may use the BW Resolver; direct IP access must preserve an explicit host identity or use a certificate valid for that IP. A local `.bwreg` file is development-only and is not public DNS.

bw-server flags:
- `--port` (listen port, default 8443 from `BW_PORT` env)
- `--directory` (shared fileshare directory)
- `--no-fileshare` (disable fileshare)
- Env: `BW_HOST`, `BW_PORT`, `BW_BIND_ADDR`, `BW_BOOTSTRAP`

Directory traversal (`..`) in request paths is rejected.
