# Binary Web Platform

# ﷽

Binary Web is a BW-only native web platform. It loads native `.bwsite` packages
through `bw://` addresses and does **not** embed an HTML/CSS/JavaScript engine.
The current release is **1.0.0** (see `CHANGELOG.md`).

## What is in this release

- **BinaryWeb-owned crypto (x86_64 Assembly)** — AES-256-GCM session encryption,
  AES-NI + PCLMULQDQ assembly kernels, hardware CRC32C (Castagnoli `crc32l`/`crc32b`),
  portable fallback for non-SSE machines. ARM64/aarch64 code removed.
- **Two-legged ML-KEM handshake** — post-quantum key agreement over raw-IP transport,
  client-to-server encapsulation to server ML-KEM public key, derived AES-256-GCM
  session key with 8-byte nonce base.
- **bwkm kernel module (`/dev/bwkm`)** — 8 slots / 4 peer pairs, ring=64, inline
  SSE4.2 CRC32C slot integrity + silent-drop on corruption, `CAP_NET_RAW` guard on
  NET_PEER/NET_LISTEN ioctls, partial-write return fix on `bw_write_net`.
- **BinaryWeb Transport (BWT)** — independent L4 protocol over raw IP (proto 253),
  no TCP/UDP/TLS. Frame header = 20 bytes (type 1 + length 3 + stream_id 4 +
  sequence 8 + dst_port 2 + src_port 2). `src_port` demuxes multiple clients on one
  server listen socket. Per-slot directional rings, ACK + retransmit, RTT + pacing
  (32-chunk window), congestion control.
- **Streaming fileshare (E2EE)** — `bw-server` serves `.bwsite` files over bwkm NET,
  `bw-client` downloads over `bw://` URI, AES-256-GCM encrypted, stream_id as big-endian
  AAD, leg-2 replay downgrade guard, SYN_RECEIVED 30s sweep, ESTABLISHED idle cleanup,
  client FIN on disconnect, directory-traversal rejection, tiny-frame decrypt bypass
  guard, client ACK underflow guard.
- **Browser** — SDL3 browser frontend (`src/bw_browser_sdl3.c`) over the shared core.
- **Tests** — 36 Rust tests (x86_64 asm vectors), 7 C ctest (5 pass live, 2 skip without
  module). 3 consecutive NET e2e downloads verified byte-identical (SHA-256
  `2bf454e143bdd5228cf9e757eb654bb930121d9799d78cdaeb6c3cdd1cd93930`).

## Islamic note (Arabic ayah)

> مَنْ عَمِلَ صَالِحًا مِّن ذَكَرٍ أَوْ أُنثَىٰ وَهُوَ مُؤْمِنٌ فَلَنُحْيِيَنَّهُ حَيَوَةً طَيِّبَةً وَلَنَجْزِيَنَّهُمْ أَجْرَهُم بِأَحْسَنِ مَا كَانُوا يَعْمَلُونَ ۝
> **Surah An-Nahl (16:97)** — "Whoever does righteousness, whether male or female, while he is a believer - We will surely cause him to live a good life, and We will surely give them their reward according to the best of what they used to do."

## Build

C23 compiler + CMake 3.16+, Rust toolchain for the browser/security crates.
No libsodium/OpenSSL required for the protocol path — crypto is BinaryWeb-owned.

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
cargo test --manifest-path rust/Cargo.toml
```

Kernel module (requires root / insmod):
```sh
make -C kernel
sudo insmod kernel/bwkm.ko   # reload after any kernel/bwkm.c change
```

## Compile and open a site

```sh
./build/bwcc examples/binary-web.bw -o build/binary-web.bwsite
./build/bw-server --port 8443 --directory bw-sites
./build/bw-client get bw://127.0.0.1:8443/profile_picture.jxl
```

## Repository layout

- `kernel/` — `bwkm.ko` char-device transport module (x86_64 inline asm: crc32, crc32l/crc32b, SSE4.1 movdqu memcpy, pcmpeqb/ptest ct-memcmp).
- `src/` — C core (bw-server, bw-client, bw_transport, browser SDL3 frontend, tests).
- `rust/` — browser frontend crate, bwsc security library (x86_64 AES-NI/PCLMULQDQ/CRC32C),
  bwurl, bwsc handshake; ARM64 removed.
- `include/bwc/` — public C headers (bw_transport, bw_security, bw_protocol, etc.).
- `docs/` — architecture, protocol, language, security, renderer status.
- `WORKLOGS/` — dated development handoff logs.

## Security status

- E2EE: two-legged ML-KEM handshake + AES-256-GCM session encryption; stream_id as big-endian AAD;
  leg-2 replay downgrade prevented (encapsulated SYN without pending entry is dropped);
  SYN never tears down an ESTABLISHED encrypted session.
- CRC32C ring-slot integrity (hw on x86_64 SSE4.2, sw fallback); corrupted slots silently dropped.
- Directory traversal rejected (`..` path components refused).
- Tiny-frame decrypt bypass guarded; client ACK `bytes_in_flight` underflow guarded.
- Nonce base 4→8 bytes to reduce cross-direction collision surface.
- `CAP_NET_RAW` required for NET_PEER/NET_LISTEN ioctls (kernel firewall).
- Package signatures, capability sandboxing and a production name service remain future work.

## A prayer for this project

O Allah, bless the work of our hands and the striving of our minds. Guide this project to what is beneficial and protect it from what is harmful. Let its purpose be sincere, its effort rewarded, and its benefit reach many people. Grant safety to its users, integrity to its codes, and success to those who build upon it — and make every good deed done through it a lasting charity. Ameen.

بِسْمِ اللَّهِ الرَّحْمَنِ الرَّحِيمِ

