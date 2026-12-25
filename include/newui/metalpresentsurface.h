#pragma once

#include <newui/platform.h>
#include <newui/presentsurface.h>

#include <functional>
#include <memory>
#include <string>

namespace newui {

    // What an app's own GPU code is handed once per presented frame (MetalPresentSurface::setGpuPass()). The handles are Objective-C
    // objects, passed as void* so this header stays plain C++: bridge them back with (__bridge id<MTLDevice>) and so on. All are valid
    // only during the call.
    struct GpuFrame {
        void* device = nullptr;           // id<MTLDevice>
        void* commandBuffer = nullptr;    // id<MTLCommandBuffer>: encode on it, newui commits it (and presents the drawable) afterwards
        void* drawableTexture = nullptr;  // id<MTLTexture>: the window's drawable, the UI already copied into it; width x height pixels
        int width = 0;
        int height = 0;
    };

    // The macOS counterpart of DxgiPresentSurface (dxgipresentsurface.h): presents through a CAMetalLayer instead of handing the layer
    // pixels. Blend2D still renders on the CPU, into a plain image() exactly like the other surfaces; only the way to the screen
    // differs. That image is the memory of an IOSurface, which is also a MTLTexture (no copy), so present() just has the GPU blit the
    // frame into the layer's next drawable and presents it. Like the Windows surface the CPU buffer stays the render target, because RootView
    // repaints only a dirty rectangle into a buffer that has to keep the rest (the surface behind this is the shared
    // one in src/macos/iosurfacepresentsurface.h, with its dirty-rectangle bookkeeping).
    //
    // What it is for is an app that draws on the GPU too (a graphics app, a 3D or video view): setGpuPass() gives it the command buffer and
    // the drawable's texture after the UI was copied in, so its own Metal rendering goes on top of the UI in the same frame, and
    // presentAgain() redraws the GPU part without any CPU repaint. device(), commandQueue() and metalLayer() are there for creating
    // pipelines, textures and a second queue on the same device.
    //
    // Degrades on its own, transparently, and never throws: no Metal device, a GPU without unified memory (not supported yet: a managed
    // texture over an IOSurface would need explicit synchronisation), or a layer that cannot be attached. The frame goes to the layer as
    // plain contents instead, exactly as PresentBackend::Memory does, and backend() reports Memory from then on. The GPU objects
    // are created lazily, the first time there is both a buffer and a window.
    //
    // Use it by asking for PresentBackend::Metal: NEWUI_PRESENT=metal, setDefaultPresentBackend(), or RootView::setPresentBackend() (from a
    // subclass constructor), then dynamic_cast<MetalPresentSurface*>(rootView.presentSurface()).
    //
    // @reflect ignore=true
    class MetalPresentSurface : public PresentSurface {
    public:
        MetalPresentSurface();
        ~MetalPresentSurface() override;

        MetalPresentSurface(const MetalPresentSurface&) = delete;
        MetalPresentSurface& operator=(const MetalPresentSurface&) = delete;

        // Metal while the GPU path works, Memory once it has fallen back (or before the first present, when it is not known yet).
        PresentBackend backend() const override;

        bool resize(int width, int height, BLFormat format) override;
        void release() override;
        bool isValid() const override;
        BLImage& image() override;
        void present(const newui::Rect& dirty) override;
        void paint(NativeDeviceContextHandle hdc, const newui::Rect& paintRect) override;

        // The "newui: presenting with Metal" / "Metal present unavailable" lines on stderr (NSLog). On by default; set it
        // before the window first presents to silence the first line. Applies to every MetalPresentSurface.
        static void setLoggingEnabled(bool enabled);
        static bool loggingEnabled();

        // Why this surface gave up on Metal - empty while it hasn't.
        const std::string& fallbackReason() const;

        // Called once per presented frame, on the thread that presents (the main thread), after the UI was copied into the drawable and
        // before the command buffer is committed. Pass an empty function to remove it. It runs inside present(), so it must not call
        // back into this surface.
        using GpuPass = std::function<void(const GpuFrame&)>;
        void setGpuPass(GpuPass pass);

        // Shows the newest frame again, running the GPU pass again, with no CPU repaint: for GPU content that changes by itself
        // (an animation, a video frame). False when there is no frame yet, or the GPU path is not active.
        bool presentAgain();

        // The Metal objects, or null before the first present() / after a fallback: id<MTLDevice>, id<MTLCommandQueue>, CAMetalLayer*.
        // The layer is a sublayer of the view's own, sized to it, so it can be asked for its drawableSize, colorspace and the like.
        void* device() const;
        void* commandQueue() const;
        void* metalLayer() const;

    private:
        struct Impl;
        std::unique_ptr<Impl> impl_;
    };

}
