# Vulkan renderer roadmap

The existing `bw-vulkan-probe` is a bring-up utility, not the browser renderer. The production renderer must add: swapchain recreation on resize/DPI changes; present-mode selection (FIFO baseline, MAILBOX/IMMEDIATE only when supported); frame pacing; frame-in-flight fences; render graph; GPU rounded-rectangle and clipping primitives; text shaping with HarfBuzz and rasterization with FreeType; image texture cache; layout and hit testing; accessibility metadata; device-loss recovery.

Refresh rate is not an FPS promise. The renderer should pace against the presentation engine and expose supported present modes. VRR requires support from the display, driver and compositor; Vulkan alone cannot force it. Idle pages should not continuously render.

Transport note (1.0.0): content for the renderer arrives over the E2EE streaming fileshare (ML-KEM + AES-256-GCM) through the bwkm raw-IP transport. Text is rendered via the shared core's CPU path until a full GPU text pipeline lands.
