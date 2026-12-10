# BWC architecture

## Compile source

```text
CLI
 └─ compiler.c
     ├─ util.c       bounded source-file read
     ├─ parser.c     .bw → BWIR byte stream
     │   └─ buffer.c dynamic buffer + little-endian scalar writes
     ├─ package.c    BWIR → compressed BWPkg (only for --package)
     └─ ir.c         validate BWIR → generated C
         └─ native.c probe GCC standard → GCC AOT compile → atomic publish
```

## Run a package

```text
CLI → compiler.c
      ├─ net.c (URL input only): curl download to a mode-0600 temporary file
      ├─ package.c: bounds/version/compression/CRC32/BWIR-header validation
      ├─ ir.c: opcode order and payload validation + generated C
      ├─ native.c: GCC AOT compile and execute
      └─ compiler.c: remove downloaded package only after a successful run
```

## Module contracts

- `buffer.c` owns allocation and capacity management for `BwcBuffer`.
- `parser.c` handles source locations, comments, escapes, and language ordering rules. It does not emit C or perform filesystem I/O.
- `ir.c` is the single BWIR validator and C backend. All strings are escaped into C string literals; package bytes are never copied as C source verbatim.
- `package.c` is responsible for BWPkg byte order, compression, size bounds, format versions, and CRC32C. CRC32C is corruption detection, not authentication.
- `native.c` is the sole process-spawning boundary for GCC and the generated executable; argument vectors are passed directly without a shell.
- `net.c` limits the downloader to HTTP(S), restricts redirect protocols, and sets a timeout and maximum transfer size.
- `util.c` centralizes bounded file reads, atomic file publication, temporary paths, endian operations, and CRC32C.
- `compiler.c` sequences those modules and cleans up resources on success and error paths.

## Security boundary

The current BWIR instruction set contains no process, filesystem, or networking instructions. Nevertheless, `bwc run` executes a native binary and does not create a sandbox. That must be revisited before adding instructions capable of side effects or before treating third-party packages as safe. Package signatures, author identity, and permission-based capabilities remain future work.

Crypto is BinaryWeb-owned (x86_64 Assembly): AES-256-GCM (AES-NI + PCLMULQDQ), SHA-256, hardware CRC32C. ARM64 assembly removed.
