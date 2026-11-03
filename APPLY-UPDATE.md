# Binary Web renderer + GUI + domain update

This overlay was prepared against the `Binary-Web-Platform-C-Vulkan.zip` source snapshot.

From the root of the matching `bwc-project` repository:

```sh
# Back up any local domain registrations first.
cp domain/domains.bwreg domain/domains.bwreg.backup 2>/dev/null || true

# Extract this archive into the repository root, preserving its folders.
unzip -o Binary-Web-Renderer-Update.zip

cmake -S . -B build -DCMAKE_BUILD_TYPE=Release
cmake --build build --parallel
ctest --test-dir build --output-on-failure

./build/bwcc examples/binary-web.bw -o build/binary-web.bwsite
./build/bwresolve --register build/binary-web.bwsite domain/domains.bwreg
./build/bwresolve --check domain/domains.bwreg
./build/bw-browser bw://bw.binaryweb.com/
./build/bw-studio examples/binary-web.bw ./build/bwcc
```

The default `domain/domains.bwreg` in this update is intentionally empty. Re-register local sites after applying. If your existing registry has important local records, restore/merge them after applying and run `bwresolve --check`.

The core compiler/resolver and automated tests were built here. SDL3/SDL3_ttf/Vulkan development packages were unavailable in the build container, so the actual GUI binaries could not be linked or run here. Both Browser and Studio translation units passed C syntax checks against SDL3 API stubs; verify the real SDL3 Vulkan backend on the target machine. They explicitly request SDL3's `vulkan` renderer and intentionally do not fall back to software/OpenGL.
