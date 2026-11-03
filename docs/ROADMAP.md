# Implementation order

1. Stabilize package format and validator; add fuzzing and version negotiation.
2. Finish Browser Core: tabs, navigation, history, resource model and `bw://` resolver API.
3. Build a real Vulkan renderer: swapchain lifecycle, frame pacing, text, geometry, image resources and layout.
4. Connect GTK4 and Qt6 native surfaces to the shared renderer without duplicating browser state.
5. Implement media pipelines and browser controls.
6. Finish backend protocol: chunked responses, redirects with downgrade prevention, timeouts, cancellation, proxy policy, connection pooling and robust tests.
7. Implement production BW hosting and authenticated domain service.
8. Add package signatures, sandbox, capabilities and quotas before opening the network to untrusted packages.

A stage is complete only when its tests pass on a real target system. A successful CMake configure is not evidence that a GUI or GPU path works.
