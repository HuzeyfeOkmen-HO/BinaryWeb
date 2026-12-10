# Binary Web Package (BWPkg) — format draft 1.0

This is the initial prototype format used by `bwc --package`. It is a custom container, **not a ZIP-compatible archive**. The payload is compressed losslessly with a zlib-wrapped DEFLATE stream. Crypto is BinaryWeb-owned (x86_64 Assembly).

## Outer package header

All integer fields are little-endian. The fixed header is 48 bytes.

| Offset | Size | Field | Value / meaning |
|---:|---:|---|---|
| 0 | 8 | Magic | `BWPKG\r\n\x1A` |
| 8 | 2 | Header size | `48` |
| 10 | 2 | Package major | `1` |
| 12 | 2 | Package minor | `0` |
| 14 | 2 | BWIR major | `1` |
| 16 | 2 | BWIR minor | `0` |
| 18 | 2 | Compression | `1` = zlib-wrapped DEFLATE |
| 20 | 4 | Flags | bit 0 means debug instructions are included |
| 24 | 8 | Uncompressed size | Number of bytes in the BWIR payload |
| 32 | 8 | Compressed size | Number of bytes following the header |
| 40 | 4 | CRC32C | CRC32C (Castagnoli) of the uncompressed BWIR payload |
| 44 | 4 | Reserved | Must be zero in version 1.0 |

A reader rejects unknown major versions, unsupported compression methods, inconsistent sizes, non-zero reserved fields, invalid CRC32C, and malformed instruction streams. The current implementation caps package and decompressed payload sizes at 64 MiB.

CRC32C detects accidental corruption; it is **not** a cryptographic signature and does not prove who created the package.

## Decompressed BWIR payload

The payload begins with an 8-byte header:

- Bytes 0–3: ASCII `BWIR`.
- Bytes 4–5: BWIR major version (`1`).
- Bytes 6–7: BWIR minor version (`0`).

Instructions follow sequentially:

| Opcode | Instruction | Payload |
|---:|---|---|
| `0x01` | `InitBW()` | None |
| `0x02` | `Console.Print(text)` | UTF-8 byte length as `u32` little-endian, followed by that many bytes |
| `0x03` | `Console.Debug(text)` | Same string encoding as `Console.Print`; emitted only when `--debug` is selected |
| `0x04` | `FinishBW()` | None |

Strings are length-prefixed and are not NUL-terminated. The current source compiler rejects embedded NUL bytes. `InitBW()` must be first, and `FinishBW()` must appear once; debug messages may follow `FinishBW()`.

## Creating a package

```sh
bwc --package main.bw
# creates main.bwpkg

bwc --package --debug main.bw -o main-debug.bwpkg
```

## Running a package

A local package can be validated, AOT-compiled through GCC, and run with:

```sh
bwc run ./main.bwpkg
```

A remote package can be fetched over HTTPS, run, and removed from the local temporary directory after a successful run:

```sh
bwc run https://example.org/bw/main.bwpkg
```

HTTPS is required for remote URLs by default. For trusted local-network testing only, unencrypted HTTP can be explicitly enabled:

```sh
bwc run --allow-http http://192.168.1.20:8000/main.bwpkg
```

The HTTP URL above is an example; the server must actually publish the file at that path. `curl`, GCC, and zlib are runtime/build dependencies. The downloaded package is held temporarily with restrictive permissions. On success, the temporary package, generated C source, and generated executable are removed. If validation or execution fails, the downloaded package is retained under `/tmp` and its path is printed for inspection. A local package supplied by path is not deleted.

## Hosting and security status

`bwc run` is a client; it does **not** turn the modem into a web server. The host must provide a real HTTP/HTTPS URL for the package. A router's USB file-sharing feature does not automatically imply HTTP/HTTPS file hosting; confirm that capability in the router interface before assuming a URL path exists. Avoid exposing router administration, SMB, or plain FTP to the public internet.

CRC32C detects accidental corruption; it is **not** a cryptographic signature and does not prove who created the package. HTTPS protects the transfer to the requested hostname, but signed packages and author identity verification are not implemented yet. BWPkg 1.0 supports only a tiny BWIR instruction set (`InitBW`, output/debug text, and `FinishBW`) and cannot currently request arbitrary shell commands or filesystem/network operations.

Version 1.0 is an experimental prototype format. It does not yet include signatures, asset sections, remote package metadata, or a general device runtime.
