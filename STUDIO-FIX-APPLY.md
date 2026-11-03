# Binary Web Studio fix overlay

This overlay fixes three Studio problems in the current SDL3/Vulkan prototype:

- SOURCE paths are resolved to absolute paths. Launching `build/bw-studio` from the project root or by its absolute path no longer depends on the caller's working directory for the default example/compiler/output paths.
- The editor displays the absolute SOURCE path in its header and reports it in the status line at startup.
- Long source lines are clipped to the editor viewport and the horizontal view follows the caret instead of drawing over the preview panel.
- F5 runs the compiler with absolute source/output paths, captures both stdout and stderr, waits for the complete diagnostic stream, and reports compiler-not-found/build/preview-load errors distinctly.
- Ctrl+S closes the file even when writing fails.
- SDL3's renamed `SDLK_S` key constant is used for Ctrl+S.
- The Vulkan queue-family query is treated as the `void` function it is.

## Apply

From the root of the Binary Web repository, extract this ZIP with overwrite enabled. It contains only the updated `ui/bw_gui.c` and `renderer/vulkan/bw_vk_probe.c` plus this note.

Then run:

```sh
cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure
./build/bw-studio
```

To open a particular source file:

```sh
./build/bw-studio /absolute/path/to/site.bw
```

Or pass a custom compiler as the second argument:

```sh
./build/bw-studio /absolute/path/to/site.bw /absolute/path/to/bwcc
```

The default source is `examples/binary-web.bw`; the generated preview is `build/studio-preview.bwsite`.
