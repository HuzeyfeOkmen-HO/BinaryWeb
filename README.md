# Binary Web Compiler (BWC)

BWC is an experimental C implementation of the initial Binary Web Language prototype. The source compiler parses `.bw` into a compact BWIR instruction stream. It can either package that stream as `.bwpkg`, or generate C from the same validated IR and ask GCC to produce a native executable using ahead-of-time compilation (AOT).

> **Prototype status:** BWIR currently supports only `InitBW()`, `Console.Print("...")`, `Console.Debug("...")`, and `FinishBW()`. Package CRC32 detects accidental corruption; it is not a cryptographic signature. `bwc run` executes the compiled program with the current user's permissions. Only run packages you trust. A sandbox and signed-package verification are not yet implemented.

## Project layout

```text
include/bwc/       Public module interfaces
src/main.c         Process entry point
src/cli.c          Command-line parsing and help
src/parser.c       .bw lexer/parser and BWIR emission
src/ir.c           BWIR validation and generated-C backend
src/package.c      BWPkg 1.0 serialization, compression and validation
src/native.c       GCC standard probing, AOT build and process execution
src/net.c          HTTP(S) retrieval through curl
src/compiler.c     Compile/run orchestration and temp-file lifecycle
src/buffer.c       Shared dynamic byte buffer
src/util.c         File I/O, atomic writes, byte order and CRC32
examples/          Small .bw programs
docs/              Package and hosting notes
tests/             End-to-end smoke tests
```

Each `.c` module has a small public header in `include/bwc/`. The parser emits the architecture-neutral BWIR representation only once; both direct native compilation and `.bwpkg` execution use the same BWIR validator/code generator. Temporary and final outputs are handled separately so failed builds do not publish a partially written executable/package. Release builds enable LTO when the selected C compiler supports it.

## Requirements

- CMake 4.4.5 or newer, as required by this project's configured minimum
- A C compiler that supports C2y/C26-draft mode or C23 **and** the `nullptr` keyword
- GCC for generated C AOT compilation
- zlib development files
- `curl` for remote package downloads
- A POSIX host for this prototype (uses `fork`/`exec`, `waitpid`, and POSIX file APIs)

## Build

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
```

Install to `/usr/local/bin/bwc` (recommended):

```sh
sudo cmake --install build --prefix /usr/local
```

On Arch Linux, to install the command in `/usr/bin/bwc` (normally the same system path reached through `/bin`):

```sh
sudo cmake --install build --prefix /usr
```

The build does not automatically overwrite `/bin/bwc` with elevated privileges. Build as a normal user; use the explicit install step to update the system command.

## Usage

Compile a `.bw` source to a native executable:

```sh
bwc examples/hello.bw -o hello
./hello
```

Package source to `.bwpkg`:

```sh
bwc --package examples/hello.bw -o hello.bwpkg
```

Run a local package (validate → C backend → GCC AOT → execute):

```sh
bwc run ./hello.bwpkg
```

Fetch a package over HTTPS and run it:

```sh
bwc run https://example.org/bw/hello.bwpkg
```

Only after successful execution is the temporary downloaded package removed. A failed download removes its partial temporary file. If package validation, compilation or execution fails after a download completes, BWC leaves the complete downloaded package in `/tmp` and prints its path for inspection. A local package supplied by path is never removed.

Plain HTTP is refused by default. For temporary testing on a trusted home LAN:

```sh
bwc run --allow-http http://192.168.1.20:8000/hello.bwpkg
```

The IP and port above are illustrative; a real HTTP server must actually publish the package. BWC is a client, not a router web server. A modem's USB file sharing doesn't automatically expose HTTP/HTTPS. See [`docs/router-hosting.md`](docs/router-hosting.md).

## Initial language

```bw
// Source comments use double slashes
InitBW();
Console.Print("[content without the BW prefix]");
Console.Debug("diagnostic text"); // emitted only with --debug
FinishBW();
Console.Debug("debug messages can follow FinishBW()");
```

Normal output is prefixed with `[BW OUTPUT] ` and debug output with `[BW DEBUG] ` on `stderr`. Supported string escapes are `\\`, `\"`, `\n`, `\r`, and `\t`. A normal `Console.Print` after `FinishBW()` is rejected at compile time.

## Current boundaries

- BWPkg 1.0 is a project-specific container, not ZIP.
- The package contains BWIR with zlib-wrapped DEFLATE compression and a CRC32 integrity check.
- There is no package signature, author identity, runtime sandbox, package manager, name-resolution service, or P2P layer yet.
- HTTP transport is unencrypted and should only be used for trusted local testing.

## License

BWC is licensed under the **GNU General Public License, version 3 or (at your option) any later version** (`GPL-3.0-or-later`). The complete license text is included in [`LICENSE`](LICENSE).

When redistributing modified versions, retain the copyright and license notices and comply with the GPL's source-code and notice requirements. Third-party dependencies remain under their respective licenses.
