# Community Websites

These are written by the community. Users create `.bw` files on their own machines, compile them to `.bwsite`, and run them inside BinaryWeb. They are sandboxed, cannot invoke native binaries, and are distributed via BW Protocol or local files.

In 1.0.0, community sites are compiled with `./build/bwcc` and downloaded via `./build/bw-client get bw://host:port/path`. All crypto is E2EE (ML-KEM handshake + AES-256-GCM); the browser frontend is SDL3-based. Sites cannot invoke native binaries or access the filesystem/network beyond the sandboxed BW Protocol path.
