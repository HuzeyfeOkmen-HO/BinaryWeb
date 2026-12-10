# BinaryWeb 1.0.0 — Apply / Build Guide

This document describes how to build and run BinaryWeb 1.0.0 from the repository root.

## Prerequisites

- C23 compiler (GCC 13+ or Clang 16+)
- CMake 3.16+
- Rust toolchain (for `bw-browser` / `bwsc` / `bwurl` crates)
- `sudo` for `insmod` / `rmmod` (kernel module)

## Build

```sh
# C core + kernel module
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel

# Run C tests (kernel module must be loaded for full coverage)
ctest --test-dir build --output-on-failure

# Rust security / browser crates
cargo test --manifest-path rust/Cargo.toml
cargo build --manifest-path rust/Cargo.toml --release --bin bw-browser
```

## Kernel module

```sh
make -C kernel
sudo insmod kernel/bwkm.ko   # reload after any kernel/bwkm.c change
# verify
lsmod | grep bwkm
cat /sys/module/bwkm/version
```

## Compile a site and run streaming fileshare

```sh
# Compile example
./build/bwcc examples/binary-web.bw -o build/binary-web.bwsite

# Start server (shares bw-sites/ directory over bwkm NET transport)
./build/bw-server --port 8443 --directory bw-sites &

# Download over E2EE bw:// URI
./build/bw-client get bw://127.0.0.1:8443/profile_picture.jxl

# Verify byte-identical to source
sha256sum profile_picture.jxl /home/huzeyfe/İndirilenler/profile_picture.jxl
# 2bf454e143bdd5228cf9e757eb654bb930121d9799d78cdaeb6c3cdd1cd93930  profile_picture.jxl
```

## Browser (SDL3)

```sh
# Build via Cargo (SDL3 + ash Vulkan)
cargo build --manifest-path rust/Cargo.toml --release --bin bw-browser
./rust/target/release/bw-browser bw://127.0.0.1:8443/
```

## Cleanup

```sh
sudo rmmod bwkm
cmake --build build --target clean
cargo clean --manifest-path rust/Cargo.toml
```
