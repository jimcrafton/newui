#pragma once

#include <memory>
#include <string>

#include <newui/presentsurface.h>

namespace newui {

    // Renders on the GPU and presents straight from it, through Blend2D's Direct3D 12 backend (only built
    // when newui is configured with NEWUI_BLEND2D_DIR pointing at a Blend2D with that backend - see the root
    // CMakeLists.txt; NEWUI_HAS_D3D12 is defined then). Chosen with NEWUI_PRESENT=d3d12 /
    // PresentBackend::D3D12, and only for a Frame's RootView: a hosted RootView gets DXGI instead, a
    // PopupTool GDI (RootView's constructors).
    //
    // Unlike the other two, the pixels never exist on the CPU. RootView draws through beginContext(), which
    // begins the BLContext on a BLD3D12Surface (render target in video memory, persistent between paints,
    // so dirty-rect repaints work as before). present() copies the whole target into the swap chain's back
    // buffer (BLD3D12Surface::copy_to_resource) and presents - a FLIP_DISCARD chain on the surface's own
    // queue, so the copy is ordered before the present without any waiting.
    //
    // image() is a read-only *snapshot*: every call reads the target back from the GPU (slow - it waits).
    // That keeps screenshots, automation and anything else that reads getImageBuffer() working, but drawing
    // into it changes nothing on screen.
    //
    // The target is always premultiplied ARGB (BL_FORMAT_PRGB32), whatever format resize() asks for (a
    // RootView asks for XRGB32). The swap chain ignores alpha, so source-over drawing looks the same; the
    // snapshot keeps the alpha.
    //
    // Falls back to a DxgiPresentSurface (which can fall back to GDI in turn) when there's no D3D12 hardware
    // device, only a software adapter, the Blend2D surface can't be created (no Shader Model 6.0 / wave
    // operations), or the swap chain can't be made. A lost device (driver update, TDR) is rebuilt once;
    // a second loss before a frame gets through falls back. Either way the pixels are gone - takeContentLost()
    // tells RootView to repaint everything.
    //
    // @reflect ignore=true
    class D3D12PresentSurface : public PresentSurface {
    public:
        D3D12PresentSurface();
        ~D3D12PresentSurface() override;

        D3D12PresentSurface(const D3D12PresentSurface&) = delete;
        D3D12PresentSurface& operator=(const D3D12PresentSurface&) = delete;

        PresentBackend backend() const override;

        bool resize(int width, int height, BLFormat format) override;
        void release() override;
        bool isValid() const override;
        BLImage& image() override;
        BLSizeI size() override;
        BLResult beginContext(BLContext& ctx) override;
        bool rendersOnGpu() const override;
        void waitForGpu() override;
        bool takeGpuFrameStats(GpuFrameStats& out) override;
        bool takeContentLost() override;
        void present(const newui::Rect& dirty) override;
        void paint(HDC hdc, const newui::Rect& paintRect) override;

        // Why this surface gave up on D3D12 - empty while it hasn't.
        const std::string& fallbackReason() const {
            return fallbackReason_;
        }

    private:
        struct Gpu;  // device, queue, BLD3D12Surface, swap chain - keeps d3d12.h out of this header

        bool ensureGpu();
        bool ensureSwapChain();
        void releaseGpu();
        void fallBack(const std::string& reason);
        bool recoverFromDeviceLoss(const std::string& what);

        std::unique_ptr<Gpu> gpu_;
        // Non-null once this surface has given up on D3D12 - every operation then forwards to it.
        std::unique_ptr<PresentSurface> fallback_;
        // What image() hands out - refreshed from the GPU on every call.
        BLImage snapshot_;
        int width_ = 0;
        int height_ = 0;
        BLFormat format_ = BL_FORMAT_XRGB32;
        // The target's pixels were lost (device rebuilt, or fell back): RootView must repaint in full.
        bool contentLost_ = false;
        // Set when a device has been rebuilt after a loss and no frame got through since.
        bool recoveringFromLoss_ = false;
        std::string fallbackReason_;
    };

}
