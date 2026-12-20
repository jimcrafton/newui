// Vulkan content in a newui window on Linux (docs/linux-wayland-port-plan.md 7.18, G1): the Linux counterpart of the
// Windows swapchain2 spike. A SurfaceView (include/newui/linux/surfaceview.h) gives a Wayland surface of its own over
// its place in the window; this program makes a Vulkan swapchain on it and animates it, drawing each frame with
// Blend2D into a host-visible buffer that is copied into the swapchain image (as swapchain2 copies a staging texture:
// no shaders). Vulkan is loaded at run time through volk: without it the window says so and runs on.
//
// The renderer runs on the main thread: a frame every 16 ms from the run loop, and one straight away in
// onSurfaceResized, so a new size lands in the same commit as the window's own new frame (newui synchronizes the
// subsurface for it). Present mode MAILBOX (else IMMEDIATE, else FIFO), so presenting never waits on the main thread.
//
// Resize the window: the yellow ball's circle stays centred and the red border stays on the view's edges, with no
// gaps or stretched frames.
#include "newui/application.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/layout.h"
#include "newui/linux/surfaceview.h"
#include "newui/rootview.h"
#include "newui/runloop.h"

#include "volk.h"   // newui_vulkan: VK_USE_PLATFORM_WAYLAND_KHR is defined for it

#include <blend2d/blend2d.h>

#include <algorithm>
#include <chrono>
#include <cmath>
#include <cstdio>
#include <cstring>
#include <string>
#include <vector>

namespace {

    bool check(VkResult result, const char* what) {
        if (result != VK_SUCCESS) {
            std::printf("vulkanview1: %s failed (%d)\n", what, int(result));
            return false;
        }
        return true;
    }

    class Renderer {
    public:
        // Loads Vulkan and makes an instance with the Wayland surface extension. False: no Vulkan here.
        bool start() {
            if (volkInitialize() != VK_SUCCESS) {
                status_ = "no Vulkan loader (libvulkan.so.1)";
                return false;
            }
            const char* extensions[] = { VK_KHR_SURFACE_EXTENSION_NAME, VK_KHR_WAYLAND_SURFACE_EXTENSION_NAME };
            VkApplicationInfo appInfo{ VK_STRUCTURE_TYPE_APPLICATION_INFO };
            appInfo.pApplicationName = "vulkanview1";
            appInfo.apiVersion = VK_API_VERSION_1_1;
            VkInstanceCreateInfo info{ VK_STRUCTURE_TYPE_INSTANCE_CREATE_INFO };
            info.pApplicationInfo = &appInfo;
            info.enabledExtensionCount = 2;
            info.ppEnabledExtensionNames = extensions;
            if (!check(vkCreateInstance(&info, nullptr, &instance_), "vkCreateInstance")) {
                status_ = "no Vulkan instance with VK_KHR_wayland_surface";
                return false;
            }
            volkLoadInstance(instance_);
            status_ = "waiting for the surface";
            return true;
        }

        void stop() {
            surfaceGone();
            if (device_ != VK_NULL_HANDLE) {
                vkDestroyCommandPool(device_, pool_, nullptr);
                vkDestroySemaphore(device_, acquired_, nullptr);
                vkDestroyFence(device_, fence_, nullptr);
                vkDestroyDevice(device_, nullptr);
                device_ = VK_NULL_HANDLE;
            }
            if (instance_ != VK_NULL_HANDLE) {
                vkDestroyInstance(instance_, nullptr);
                instance_ = VK_NULL_HANDLE;
            }
        }

        // The view's surface came: a VkSurfaceKHR on it, and the device the first time.
        void surfaceCreated(newui::SurfaceView& view) {
            if (instance_ == VK_NULL_HANDLE) {
                return;
            }
            VkWaylandSurfaceCreateInfoKHR info{ VK_STRUCTURE_TYPE_WAYLAND_SURFACE_CREATE_INFO_KHR };
            info.display = static_cast<wl_display*>(view.nativeDisplay());
            info.surface = static_cast<wl_surface*>(view.nativeSurface());
            if (!check(vkCreateWaylandSurfaceKHR(instance_, &info, nullptr, &surface_), "vkCreateWaylandSurfaceKHR")) {
                return;
            }
            if (device_ == VK_NULL_HANDLE && !makeDevice()) {
                surfaceGone();
            }
        }

        void surfaceResized(newui::SurfaceView& view) {
            const newui::Size size = view.pixelSize();
            width_ = std::uint32_t(size.width);
            height_ = std::uint32_t(size.height);
            if (surface_ != VK_NULL_HANDLE && device_ != VK_NULL_HANDLE && makeSwapchain()) {
                render();   // now: it shows with the window's frame at the new size
            }
        }

        void surfaceGone() {
            if (device_ != VK_NULL_HANDLE) {
                vkDeviceWaitIdle(device_);
            }
            destroySwapchain(swapchain_);
            swapchain_ = VK_NULL_HANDLE;
            if (surface_ != VK_NULL_HANDLE) {
                vkDestroySurfaceKHR(instance_, surface_, nullptr);
                surface_ = VK_NULL_HANDLE;
            }
        }

        void render() {
            if (swapchain_ == VK_NULL_HANDLE) {
                return;
            }
            vkWaitForFences(device_, 1, &fence_, VK_TRUE, UINT64_MAX);   // the buffer and command buffer are free
            std::uint32_t index = 0;
            VkResult result = vkAcquireNextImageKHR(device_, swapchain_, UINT64_MAX, acquired_, VK_NULL_HANDLE, &index);
            if (result == VK_ERROR_OUT_OF_DATE_KHR) {
                makeSwapchain();
                return;
            }
            if (result != VK_SUCCESS && result != VK_SUBOPTIMAL_KHR) {
                check(result, "vkAcquireNextImageKHR");
                return;
            }
            vkResetFences(device_, 1, &fence_);
            draw();

            VkCommandBufferBeginInfo begin{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_BEGIN_INFO };
            begin.flags = VK_COMMAND_BUFFER_USAGE_ONE_TIME_SUBMIT_BIT;
            vkResetCommandBuffer(commands_, 0);
            vkBeginCommandBuffer(commands_, &begin);
            VkImageMemoryBarrier toCopy{ VK_STRUCTURE_TYPE_IMAGE_MEMORY_BARRIER };
            toCopy.srcAccessMask = 0;
            toCopy.dstAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toCopy.oldLayout = VK_IMAGE_LAYOUT_UNDEFINED;
            toCopy.newLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toCopy.srcQueueFamilyIndex = toCopy.dstQueueFamilyIndex = VK_QUEUE_FAMILY_IGNORED;
            toCopy.image = images_[index];
            toCopy.subresourceRange = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 1, 0, 1 };
            vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TOP_OF_PIPE_BIT, VK_PIPELINE_STAGE_TRANSFER_BIT, 0, 0, nullptr,
                                 0, nullptr, 1, &toCopy);
            VkBufferImageCopy region{};
            region.imageSubresource = { VK_IMAGE_ASPECT_COLOR_BIT, 0, 0, 1 };
            region.imageExtent = { extent_.width, extent_.height, 1 };
            vkCmdCopyBufferToImage(commands_, staging_, images_[index], VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL, 1, &region);
            VkImageMemoryBarrier toPresent = toCopy;
            toPresent.srcAccessMask = VK_ACCESS_TRANSFER_WRITE_BIT;
            toPresent.dstAccessMask = 0;
            toPresent.oldLayout = VK_IMAGE_LAYOUT_TRANSFER_DST_OPTIMAL;
            toPresent.newLayout = VK_IMAGE_LAYOUT_PRESENT_SRC_KHR;
            vkCmdPipelineBarrier(commands_, VK_PIPELINE_STAGE_TRANSFER_BIT, VK_PIPELINE_STAGE_BOTTOM_OF_PIPE_BIT, 0, 0, nullptr,
                                 0, nullptr, 1, &toPresent);
            vkEndCommandBuffer(commands_);

            const VkPipelineStageFlags waitStage = VK_PIPELINE_STAGE_TRANSFER_BIT;
            VkSubmitInfo submit{ VK_STRUCTURE_TYPE_SUBMIT_INFO };
            submit.waitSemaphoreCount = 1;
            submit.pWaitSemaphores = &acquired_;
            submit.pWaitDstStageMask = &waitStage;
            submit.commandBufferCount = 1;
            submit.pCommandBuffers = &commands_;
            submit.signalSemaphoreCount = 1;
            submit.pSignalSemaphores = &copied_[index];   // one per image: reused only once that image comes back
            if (!check(vkQueueSubmit(queue_, 1, &submit, fence_), "vkQueueSubmit")) {
                return;
            }
            VkPresentInfoKHR present{ VK_STRUCTURE_TYPE_PRESENT_INFO_KHR };
            present.waitSemaphoreCount = 1;
            present.pWaitSemaphores = &copied_[index];
            present.swapchainCount = 1;
            present.pSwapchains = &swapchain_;
            present.pImageIndices = &index;
            result = vkQueuePresentKHR(queue_, &present);
            if (result == VK_ERROR_OUT_OF_DATE_KHR || result == VK_SUBOPTIMAL_KHR) {
                makeSwapchain();
            } else {
                check(result, "vkQueuePresentKHR");
            }
            countFrame();
        }

        const std::string& status() const { return status_; }

    private:
        bool makeDevice() {
            std::uint32_t count = 0;
            vkEnumeratePhysicalDevices(instance_, &count, nullptr);
            std::vector<VkPhysicalDevice> devices(count);
            vkEnumeratePhysicalDevices(instance_, &count, devices.data());
            // A queue family that can present to the surface (copies work on any queue). A real GPU before a CPU one.
            int bestScore = -1;
            for (VkPhysicalDevice device : devices) {
                VkPhysicalDeviceProperties props;
                vkGetPhysicalDeviceProperties(device, &props);
                std::uint32_t families = 0;
                vkGetPhysicalDeviceQueueFamilyProperties(device, &families, nullptr);
                for (std::uint32_t f = 0; f < families; ++f) {
                    VkBool32 presents = VK_FALSE;
                    vkGetPhysicalDeviceSurfaceSupportKHR(device, f, surface_, &presents);
                    if (!presents) {
                        continue;
                    }
                    const int score = props.deviceType == VK_PHYSICAL_DEVICE_TYPE_DISCRETE_GPU ? 3
                                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_INTEGRATED_GPU ? 2
                                    : props.deviceType == VK_PHYSICAL_DEVICE_TYPE_CPU ? 0 : 1;
                    if (score > bestScore) {
                        bestScore = score;
                        physical_ = device;
                        family_ = f;
                        deviceName_ = props.deviceName;
                    }
                    break;
                }
            }
            if (physical_ == VK_NULL_HANDLE) {
                status_ = "no Vulkan device can present to this surface";
                return false;
            }
            const float priority = 1.0f;
            VkDeviceQueueCreateInfo queueInfo{ VK_STRUCTURE_TYPE_DEVICE_QUEUE_CREATE_INFO };
            queueInfo.queueFamilyIndex = family_;
            queueInfo.queueCount = 1;
            queueInfo.pQueuePriorities = &priority;
            const char* extensions[] = { VK_KHR_SWAPCHAIN_EXTENSION_NAME };
            VkDeviceCreateInfo info{ VK_STRUCTURE_TYPE_DEVICE_CREATE_INFO };
            info.queueCreateInfoCount = 1;
            info.pQueueCreateInfos = &queueInfo;
            info.enabledExtensionCount = 1;
            info.ppEnabledExtensionNames = extensions;
            if (!check(vkCreateDevice(physical_, &info, nullptr, &device_), "vkCreateDevice")) {
                status_ = "no Vulkan device";
                return false;
            }
            volkLoadDevice(device_);
            vkGetDeviceQueue(device_, family_, 0, &queue_);
            VkCommandPoolCreateInfo poolInfo{ VK_STRUCTURE_TYPE_COMMAND_POOL_CREATE_INFO };
            poolInfo.flags = VK_COMMAND_POOL_CREATE_RESET_COMMAND_BUFFER_BIT;
            poolInfo.queueFamilyIndex = family_;
            vkCreateCommandPool(device_, &poolInfo, nullptr, &pool_);
            VkCommandBufferAllocateInfo allocate{ VK_STRUCTURE_TYPE_COMMAND_BUFFER_ALLOCATE_INFO };
            allocate.commandPool = pool_;
            allocate.level = VK_COMMAND_BUFFER_LEVEL_PRIMARY;
            allocate.commandBufferCount = 1;
            vkAllocateCommandBuffers(device_, &allocate, &commands_);
            VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            vkCreateSemaphore(device_, &semaphore, nullptr, &acquired_);
            VkFenceCreateInfo fence{ VK_STRUCTURE_TYPE_FENCE_CREATE_INFO };
            fence.flags = VK_FENCE_CREATE_SIGNALED_BIT;
            vkCreateFence(device_, &fence, nullptr, &fence_);
            return true;
        }

        // A swapchain of width_ x height_ (made again on a resize, from the old one), and the buffer to draw in.
        bool makeSwapchain() {
            vkDeviceWaitIdle(device_);
            VkSurfaceCapabilitiesKHR caps;
            if (!check(vkGetPhysicalDeviceSurfaceCapabilitiesKHR(physical_, surface_, &caps), "surface capabilities")) {
                return false;
            }
            std::uint32_t count = 0;
            vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, nullptr);
            std::vector<VkSurfaceFormatKHR> formats(count);
            vkGetPhysicalDeviceSurfaceFormatsKHR(physical_, surface_, &count, formats.data());
            // Blend2D's PRGB32 is B, G, R, A bytes: the swapchain's pixels as they are.
            auto format = std::find_if(formats.begin(), formats.end(), [](const VkSurfaceFormatKHR& f) {
                return f.format == VK_FORMAT_B8G8R8A8_UNORM;
            });
            if (format == formats.end()) {
                status_ = "the surface has no B8G8R8A8_UNORM format";
                return false;
            }
            vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, nullptr);
            std::vector<VkPresentModeKHR> modes(count);
            vkGetPhysicalDeviceSurfacePresentModesKHR(physical_, surface_, &count, modes.data());
            const auto has = [&](VkPresentModeKHR m) { return std::find(modes.begin(), modes.end(), m) != modes.end(); };
            const VkPresentModeKHR mode = has(VK_PRESENT_MODE_MAILBOX_KHR) ? VK_PRESENT_MODE_MAILBOX_KHR
                                        : has(VK_PRESENT_MODE_IMMEDIATE_KHR) ? VK_PRESENT_MODE_IMMEDIATE_KHR
                                        : VK_PRESENT_MODE_FIFO_KHR;
            // Wayland leaves the size to the client (currentExtent 0xFFFFFFFF): the view's.
            VkExtent2D extent = caps.currentExtent;
            if (extent.width == 0xFFFFFFFFu) {
                extent.width = std::clamp(width_, caps.minImageExtent.width, caps.maxImageExtent.width);
                extent.height = std::clamp(height_, caps.minImageExtent.height, caps.maxImageExtent.height);
            }
            std::uint32_t images = std::max(caps.minImageCount, 3u);
            if (caps.maxImageCount != 0) {
                images = std::min(images, caps.maxImageCount);
            }
            VkSwapchainCreateInfoKHR info{ VK_STRUCTURE_TYPE_SWAPCHAIN_CREATE_INFO_KHR };
            info.surface = surface_;
            info.minImageCount = images;
            info.imageFormat = format->format;
            info.imageColorSpace = format->colorSpace;
            info.imageExtent = extent;
            info.imageArrayLayers = 1;
            info.imageUsage = VK_IMAGE_USAGE_TRANSFER_DST_BIT;
            info.imageSharingMode = VK_SHARING_MODE_EXCLUSIVE;
            info.preTransform = caps.currentTransform;
            info.compositeAlpha = (caps.supportedCompositeAlpha & VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR) != 0
                ? VK_COMPOSITE_ALPHA_OPAQUE_BIT_KHR : VK_COMPOSITE_ALPHA_INHERIT_BIT_KHR;
            info.presentMode = mode;
            info.clipped = VK_TRUE;
            info.oldSwapchain = swapchain_;
            VkSwapchainKHR swapchain = VK_NULL_HANDLE;
            const bool made = check(vkCreateSwapchainKHR(device_, &info, nullptr, &swapchain), "vkCreateSwapchainKHR");
            destroySwapchain(swapchain_);
            swapchain_ = swapchain;
            if (!made) {
                return false;
            }
            extent_ = extent;
            vkGetSwapchainImagesKHR(device_, swapchain_, &count, nullptr);
            images_.resize(count);
            vkGetSwapchainImagesKHR(device_, swapchain_, &count, images_.data());
            VkSemaphoreCreateInfo semaphore{ VK_STRUCTURE_TYPE_SEMAPHORE_CREATE_INFO };
            copied_.resize(count);
            for (VkSemaphore& s : copied_) {
                vkCreateSemaphore(device_, &semaphore, nullptr, &s);
            }
            presentMode_ = mode == VK_PRESENT_MODE_MAILBOX_KHR ? "mailbox" : mode == VK_PRESENT_MODE_IMMEDIATE_KHR ? "immediate" : "fifo";
            return makeStaging();
        }

        void destroySwapchain(VkSwapchainKHR swapchain) {
            if (device_ == VK_NULL_HANDLE) {
                return;
            }
            for (VkSemaphore s : copied_) {
                vkDestroySemaphore(device_, s, nullptr);
            }
            copied_.clear();
            images_.clear();
            if (swapchain != VK_NULL_HANDLE) {
                vkDestroySwapchainKHR(device_, swapchain, nullptr);
            }
            if (staging_ != VK_NULL_HANDLE) {
                vkUnmapMemory(device_, stagingMemory_);
                vkDestroyBuffer(device_, staging_, nullptr);
                vkFreeMemory(device_, stagingMemory_, nullptr);
                staging_ = VK_NULL_HANDLE;
                stagingMemory_ = VK_NULL_HANDLE;
                mapped_ = nullptr;
            }
        }

        bool makeStaging() {
            const VkDeviceSize bytes = VkDeviceSize(extent_.width) * extent_.height * 4;
            VkBufferCreateInfo info{ VK_STRUCTURE_TYPE_BUFFER_CREATE_INFO };
            info.size = bytes;
            info.usage = VK_BUFFER_USAGE_TRANSFER_SRC_BIT;
            info.sharingMode = VK_SHARING_MODE_EXCLUSIVE;
            if (!check(vkCreateBuffer(device_, &info, nullptr, &staging_), "vkCreateBuffer")) {
                return false;
            }
            VkMemoryRequirements needs;
            vkGetBufferMemoryRequirements(device_, staging_, &needs);
            VkPhysicalDeviceMemoryProperties memory;
            vkGetPhysicalDeviceMemoryProperties(physical_, &memory);
            const VkMemoryPropertyFlags wanted = VK_MEMORY_PROPERTY_HOST_VISIBLE_BIT | VK_MEMORY_PROPERTY_HOST_COHERENT_BIT;
            std::uint32_t type = UINT32_MAX;
            for (std::uint32_t i = 0; i < memory.memoryTypeCount; ++i) {
                if ((needs.memoryTypeBits & (1u << i)) != 0 && (memory.memoryTypes[i].propertyFlags & wanted) == wanted) {
                    type = i;
                    break;
                }
            }
            VkMemoryAllocateInfo allocate{ VK_STRUCTURE_TYPE_MEMORY_ALLOCATE_INFO };
            allocate.allocationSize = needs.size;
            allocate.memoryTypeIndex = type;
            if (type == UINT32_MAX || !check(vkAllocateMemory(device_, &allocate, nullptr, &stagingMemory_), "vkAllocateMemory")) {
                return false;
            }
            vkBindBufferMemory(device_, staging_, stagingMemory_, 0);
            return check(vkMapMemory(device_, stagingMemory_, 0, bytes, 0, &mapped_), "vkMapMemory");
        }

        // The picture: swapchain2's, a ball circling on a dark green gradient inside a red border on the view's edges.
        void draw() {
            BLImage image;
            image.create_from_data(int(extent_.width), int(extent_.height), BL_FORMAT_PRGB32, mapped_,
                                   intptr_t(extent_.width) * 4);
            BLContext ctx(image);
            const double w = double(extent_.width), h = double(extent_.height);
            BLGradient bg(BLLinearGradientValues(0, 0, 0, h));
            bg.add_stop(0.0, BLRgba32(0xFF14532D));
            bg.add_stop(1.0, BLRgba32(0xFF052E16));
            ctx.set_fill_style(bg);
            ctx.fill_all();
            const double t = std::chrono::duration<double>(std::chrono::steady_clock::now() - start_).count();
            const double r = std::min(w, h) * 0.3;
            ctx.set_fill_style(BLRgba32(0xFFFACC15));
            ctx.fill_circle(BLCircle(w * 0.5 + r * std::cos(t * 2.0), h * 0.5 + r * std::sin(t * 2.0), 18.0));
            ctx.set_fill_style(BLRgba32(0xFFEF4444));
            const double e = 4.0;
            ctx.fill_rect(BLRect(0, 0, w, e));
            ctx.fill_rect(BLRect(0, h - e, w, e));
            ctx.fill_rect(BLRect(0, 0, e, h));
            ctx.fill_rect(BLRect(w - e, 0, e, h));
            ctx.end();
        }

        void countFrame() {
            ++frames_;
            const auto now = std::chrono::steady_clock::now();
            if (now - lastReport_ >= std::chrono::seconds(1)) {
                char text[256];
                std::snprintf(text, sizeof text, "%s, %ux%u, %s, %u frames/s", deviceName_.c_str(), extent_.width,
                              extent_.height, presentMode_, frames_);
                status_ = text;
                frames_ = 0;
                lastReport_ = now;
            }
        }

        VkInstance instance_ = VK_NULL_HANDLE;
        VkSurfaceKHR surface_ = VK_NULL_HANDLE;
        VkPhysicalDevice physical_ = VK_NULL_HANDLE;
        std::uint32_t family_ = 0;
        VkDevice device_ = VK_NULL_HANDLE;
        VkQueue queue_ = VK_NULL_HANDLE;
        VkCommandPool pool_ = VK_NULL_HANDLE;
        VkCommandBuffer commands_ = VK_NULL_HANDLE;
        VkSemaphore acquired_ = VK_NULL_HANDLE;
        VkFence fence_ = VK_NULL_HANDLE;
        VkSwapchainKHR swapchain_ = VK_NULL_HANDLE;
        VkExtent2D extent_{};
        std::vector<VkImage> images_;
        std::vector<VkSemaphore> copied_;
        VkBuffer staging_ = VK_NULL_HANDLE;
        VkDeviceMemory stagingMemory_ = VK_NULL_HANDLE;
        void* mapped_ = nullptr;
        std::uint32_t width_ = 1, height_ = 1;
        std::string deviceName_;
        const char* presentMode_ = "";
        std::string status_;
        unsigned frames_ = 0;
        std::chrono::steady_clock::time_point start_ = std::chrono::steady_clock::now();
        std::chrono::steady_clock::time_point lastReport_ = std::chrono::steady_clock::now();
    };

}

int main() {
    newui::Application& app = newui::Application::instance();
    app.setName("vulkanview1");
    // Before the frame: the view's onSurfaceDestroyed can come as the frame goes.
    Renderer renderer;
    newui::Frame frame;
    app.setFrame(&frame);
    frame.setTitle("Vulkan in a newui window");
    frame.setBounds(newui::Rect(10, 10, 720, 520));

    newui::RootView& root = frame.rootView();
    auto layout = std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical);
    layout->setSpacing(8.0f);
    layout->setPadding(12.0f);
    root.setLayout(std::move(layout));

    // newui draws the band above; Vulkan the view below.
    auto* status = new newui::Label();
    status->setText("Starting Vulkan...");
    status->setVisible(true);
    status->setBounds(newui::Rect(0, 0, 0, 28));
    root.addChild(status);

    auto* view = new newui::SurfaceView();
    view->setVisible(true);
    view->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
    view->style().setBackgroundColor(newui::Color::fromName("black"));
    root.addChild(view);

    const bool vulkan = renderer.start();
    view->onSurfaceCreated.add([&](newui::SurfaceView& v) { renderer.surfaceCreated(v); return newui::SyncReturn::Ignored; });
    view->onSurfaceResized.add([&](newui::SurfaceView& v) { renderer.surfaceResized(v); return newui::SyncReturn::Ignored; });
    view->onSurfaceDestroyed.add([&](newui::SurfaceView&) { renderer.surfaceGone(); return newui::SyncReturn::Ignored; });

    std::string shown;
    app.runLoop().postIdle([&]() {
        app.runLoop().postDelayed(std::chrono::milliseconds(16), [&]() {
            if (vulkan) {
                renderer.render();
            }
            if (renderer.status() != shown) {
                shown = renderer.status();
                status->setText(vulkan ? "Vulkan: " + shown : "Vulkan unavailable: " + shown);
                std::printf("vulkanview1: %s\n", shown.c_str());
                std::fflush(stdout);
            }
            return false;   // again in 16 ms
        });
        return true;
    });
    app.run();
    renderer.stop();
    return 0;
}
