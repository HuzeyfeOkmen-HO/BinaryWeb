# Implementation order

1. Stabilize package format and validator; add fuzzing and version negotiation.
2. Finish Browser Core: tabs, navigation, history, resource model and `bw://` resolver API.
3. Build a real Vulkan renderer: swapchain lifecycle, frame pacing, text, geometry, image resources and layout.
4. Integrate the native surface with the shared renderer (the SDL3 Rust browser is the current frontend; the old GTK4/Qt6 shells were removed in 0.2.0).
5. Implement media pipelines and browser controls.
6. Finish backend protocol: chunked responses, redirects with downgrade prevention, timeouts, cancellation, proxy policy, connection pooling and robust tests.
7. Implement production BW hosting and authenticated domain service.
8. Add package signatures, sandbox, capabilities and quotas before opening the network to untrusted packages.

A stage is complete only when its tests pass on a real target system. A successful CMake configure is not evidence that a GUI or GPU path works.

## Done in 1.0.0
- E2EE streaming fileshare over bwkm raw-IP transport (ML-KEM handshake + AES-256-GCM).
- src_port demultiplexing for repeated connections; FIN-cleanup + ESTABLISHED idle sweep.
- stream_id big-endian AAD; leg-2 replay downgrade guard; SYN_RECEIVED 30 s sweep.
- Kernel module CRC32C hw (SSE4.2) + SSE4.1 movdqu memcpy + pcmpeqb/ptest ct-memcmp + CAP_NET_RAW ioctl guard.
- Test suites green: Rust 36, C ctest 7 (5 live, 2 skip without module).
