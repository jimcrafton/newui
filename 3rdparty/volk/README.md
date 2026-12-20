# volk (vendored)

volk, tag `vulkan-sdk-1.4.370.0` (https://github.com/zeux/volk, MIT, `LICENSE.md`): loads the Vulkan loader
(`libvulkan.so.1`) at run time and fetches its functions, so a program runs, and falls back, on a machine without
Vulkan (docs/linux-wayland-port-plan.md 5.3). Built on Linux as `newui_vulkan` (top-level `CMakeLists.txt`) with the
headers in `3rdparty/vulkan-headers` (the same SDK tag).

From the tag's source archive (sha256 `95a1baa6c87a59da748f16a8aa96e44e6b2a5ae37d5e4969d6a00f39a0024292`): `volk.c`, `volk.h`, `LICENSE.md`. Unmodified.
