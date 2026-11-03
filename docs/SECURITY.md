# Security requirements

BWSITE CRC32 detects accidental corruption, not authenticity. Before arbitrary remote sites are enabled:
1. Define a signed package manifest and publisher key format.
2. Verify signatures and package digests before parsing resources.
3. Define a capability model for network, storage, clipboard and external actions.
4. Execute BWIR in a bounded runtime; never run generated native executables from untrusted packages.
5. Apply memory, CPU, file-size, image-dimension and decompression limits.
6. Fuzz URI, package, language and media parsers.
7. Add permission UX, revocation, key rotation and audit logs.
