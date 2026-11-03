# Binary Web Platform — C23 foundation

Binary Web is a BW-only native web platform. It loads `.bwsite` packages and `bw://` addresses; it does not embed an HTML/CSS/JavaScript engine.

## Build the portable core

Requirements: C23 compiler, CMake 3.20+, libsodium development package, zlib is not required by this site-profile compiler.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

The compiler and local resolver are always built. GTK4, Qt6, Vulkan and GStreamer targets are enabled when their development packages are found. Optional frontends are separate executables and share the C23 browser core.

## Compile and inspect a site

```sh
./build/bwcc examples/binary-web.bw -o build/binary-web.bwsite
./build/bw-backend fetch bw://node-id/binary-web.bwsite build/remote.bwsite
```

`bw-site-check` validates a package header, payload length and CRC32.

`bw-backend fetch` uses the BW Protocol for decentralized, secure content retrieval. It supports `bw://` URIs and uses mDNS discovery for local network peers and DHT for global content discovery.

## Optional native frontends

```sh
./build/bw-browser-gtk build/binary-web.bwsite
./build/bw-browser-qt build/binary-web.bwsite
```

These are frontend integration shells in this foundation release. They prove the GTK/Qt-to-C-core boundary; they are not yet the finished page renderer.

## Backend integration

The backend consists of BW Protocol transport layer, mDNS discovery, decentralized P2P content retrieval, local BW name resolution, and secure post-quantum cryptography. The `bw-server` daemon provides .bwsite file sharing over the BW Protocol mesh network.

## Current security status

- Post-quantum cryptography (X25519 key exchange, Ed25519 signatures, XChaCha20-Poly1305 encryption) is enabled.
- Perfect forward secrecy with ephemeral keys per session.
- HTTP/HTTPS is not supported; only BW Protocol is accepted.
- `.bwsite` CRC32 validates accidental corruption only; it is not authenticity.
- The current runtime must not execute arbitrary native code from downloaded packages.
- Package signatures, capability sandboxing, resource quotas and a production BW name service remain future work.

See `docs/` for architecture, backend, renderer, media and security status.
