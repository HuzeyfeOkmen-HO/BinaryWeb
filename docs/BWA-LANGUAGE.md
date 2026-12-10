# BWA — Binary Web Assembly

BWA (Binary Web Assembly) is the renamed Binary Web language, rewritten in Rust. It replaces the old `.bw` source format. Critical hot paths (rendering, parsing inner loops, and the site package CRC) are hand-written in x86_64 Assembly for maximum performance.

## Overview

- **Name**: BWA (Binary Web Assembly)
- **Implementation**: Rust
- **Assembly**: x86_64 only for critical sections (ARM64 removed)
- **Source extension**: `.bwa`
- **Package extension**: `.bwsite` (unchanged)

## Why the rename

The language is no longer just a markup/site DSL; it compiles to a compact binary instruction stream (hence "Assembly"). The Rust rewrite gives memory safety and speed, while targeted x86_64 assembly keeps the hottest paths (frame compositing, inner-loop parsing, CRC32) as fast as possible.

## Critical assembly paths (x86_64 only)

- Frame compositing and rounded-rect rasterization inner loops
- Instruction-stream parsing inner loop
- CRC32 package checksum (Castagnoli, SSE4.2 `crc32l`/`crc32b`)

ARM64/aarch64 variants removed in 1.0.0.

## Package format

The package is a `.bwsite` container with a zlib-wrapped DEFLATE payload and CRC32C (Castagnoli) integrity check. The payload is a BWIR byte stream (versioned, length-prefixed instructions). No external crypto libraries required — crypto is BinaryWeb-owned.
