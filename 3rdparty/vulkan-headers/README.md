# Vulkan-Headers (vendored)

Vulkan-Headers, tag `vulkan-sdk-1.4.370.0` (header version 1.4.370; https://github.com/KhronosGroup/Vulkan-Headers,
Apache-2.0 OR MIT, `LICENSE.md`, `LICENSES/`): the Vulkan API's C headers, for GPU content on Linux
(docs/linux-wayland-port-plan.md 7.18). Only Linux builds use them, through volk (`3rdparty/volk`): nothing links to
`libvulkan`, which volk loads at run time.

From the tag's source archive (sha256 `e5c30210ffe513138552c12f5e3cc98224c9982df6ed93a4b7c76e7a8524ac1e`): only `include/vulkan/*.h` (the C headers; the C++ bindings are left
out) and `include/vk_video/*.h` (which `vulkan_core.h` includes). Unmodified. To update: take the same files from a
newer tag, with volk's matching tag.
