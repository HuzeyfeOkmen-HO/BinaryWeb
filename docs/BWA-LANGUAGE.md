# BWA — Binary Web Assembly

BWA (Binary Web Assembly) is the renamed Binary Web language, rewritten in Rust. It replaces the old `.bw` source format. Critical hot paths (rendering, parsing inner loops, and the site package CRC) are hand-written in x86_64 and ARM64 assembly for maximum performance.

## Overview

- **Name**: BWA (Binary Web Assembly)
- **Implementation**: Rust
- **Assembly**: x86_64 and ARM64 for critical sections
- **Source extension**: `.bwa`
- **Package extension**: `.bwsite` (unchanged)

## Why the rename

The language is no longer just a markup/site DSL; it compiles to a compact binary instruction stream (hence "Assembly"). The Rust rewrite gives memory safety and speed, while targeted assembly keeps the hottest paths (frame compositing, inner-loop parsing, CRC32) as fast as possible.

## Critical assembly paths

- Frame compositing and rounded-rect rasterization inner loops
- Instruction-stream parsing inner loop
- CRC32 package checksum

Both `x86_64` and `arm64` variants are provided and selected at build time.