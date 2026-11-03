# Vulkan renderer status

## Implemented in the C bring-up target

- SDL3-created Vulkan window and required instance extensions
- Vulkan 1.1 instance and window surface
- physical-device selection with graphics + present support; discrete GPUs are preferred, integrated GPUs remain eligible
- logical device and swapchain extension
- surface format, extent, FIFO/mailbox present mode selection
- swapchain images and image views
- render pass, framebuffers, pipeline layout and graphics pipeline
- GLSL shaders compiled to SPIR-V with `glslc`
- per-swapchain-image command buffers and a resettable command pool
- two frames in flight, acquire/render semaphores and signalled fences
- queue submission and presentation
- centralized cleanup for initialized Vulkan resources

## Not implemented yet

- reliable swapchain rebuild on resize, minimization, or surface loss
- debug-utils messenger and validation-layer configuration
- allocator abstraction / VMA integration and GPU resource budgets
- texture upload, descriptor/resource binding system, and image cache
- text shaping, font rasterization, glyph atlas and fallback fonts
- BW package decoding into a retained scene tree and Vulkan draw lists
- clipping, scrolling, layout, hit testing and accessibility
- render graph, device-loss recovery, performance telemetry and GPU tests

The target is deliberately named `bw-vulkan-probe`: the initialized path is real Vulkan, but the complete BW browser renderer is not done until the missing items are implemented and tested on supported hardware.
