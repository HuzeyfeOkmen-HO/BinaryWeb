# Vulkan renderer roadmap

The existing `bw-vulkan-probe` is a bring-up utility, not the browser renderer. The production renderer must add: swapchain recreation on resize/DPI changes; present-mode selection (FIFO baseline, MAILBOX/IMMEDIATE only when supported); frame pacing; frame-in-flight fences; render graph; GPU rounded-rectangle and clipping primitives; text shaping with HarfBuzz and rasterization with FreeType; image texture cache; layout and hit testing; accessibility metadata; device-loss recovery.

Refresh rate is not an FPS promise. The renderer should pace against the presentation engine and expose supported present modes. VRR requires support from the display, driver and compositor; Vulkan alone cannot force it. Idle pages should not continuously render.
