#pragma once

#include "newui/newui.h"

#include <blend2d/blend2d.h>

#include <newui/geometry.h>

#include <memory>
#include <string>

namespace newui {

    // Which PresentSurface implementation a RootView uses. Dxgi means "DXGI
    // if this machine can actually do it, otherwise GDI" - DxgiPresentSurface
    // falls back on its own (no D3D11 device, only a software adapter, a
    // swap-chain failure, an unrecoverable device loss), so there's no
    // separate "auto" mode: it would behave identically. What a RootView
    // ended up with is PresentSurface::backend() / RootView::presentBackend().
    //
    // D3D12 renders on the GPU through Blend2D's Direct3D 12 backend and presents from there
    // (D3D12PresentSurface). It's only for a Frame's RootView (others get Dxgi), and only exists when newui
    // was built against a Blend2D with that backend (NEWUI_HAS_D3D12); without it, D3D12 means Dxgi. It falls
    // back to Dxgi (and that to GDI) on its own, like Dxgi does.
    //
    // @reflect ignore=true
    enum class PresentBackend {
        Gdi,
        Dxgi,
        D3D12
    };

    // The one place a RootView's "CPU-rendered pixels -> the screen" step
    // lives, so how those pixels actually reach the window (GDI BitBlt
    // today - GdiPresentSurface; a DXGI swap chain later) can be swapped
    // per RootView without touching anything that draws. Blend2D always
    // renders into image() on the CPU, whichever implementation this is -
    // this only owns that buffer's allocation and its final transfer.
    //
    // The interface is exactly what RootView's own call sites need, nothing
    // more: resize()/release() are its old resizeImageBuffer()/
    // releaseImageBuffer(), present() is presentRepaintedBuffer()'s default
    // "hand the dirty region to the screen", paint() is its WM_PAINT
    // handler.
    //
    // @reflect ignore=true
    class PresentSurface {
    public:
        virtual ~PresentSurface() = default;

        // The RootView's real HWND - set as soon as it exists, cleared
        // (nullptr) when it's destroyed. present()/paint() no-op sensibly
        // without one.
        void setWindow(HWND hwnd) {
            hwnd_ = hwnd;
        }

        HWND window() const {
            return hwnd_;
        }

        // What this surface is actually presenting through right now - a
        // DxgiPresentSurface that fell back to GDI reports Gdi.
        virtual PresentBackend backend() const = 0;

        // (Re)allocates image() at width x height in `format`, fully zeroed
        // (transparent black - see RootView::imageBufferFormat()), dropping
        // whatever was there before. A non-positive width/height just
        // releases and returns false, like any other failure - isValid() is
        // false afterward either way.
        virtual bool resize(int width, int height, BLFormat format) = 0;

        // Frees everything resize() allocated; image() is empty afterward.
        // Safe to call when already released.
        virtual void release() = 0;

        virtual bool isValid() const = 0;

        // The Blend2D render target. Empty when !isValid(). For a surface that renders on the GPU
        // (rendersOnGpu()) this is a read-only snapshot, read back from the GPU on every call - slow, and
        // drawing into it shows nothing; draw through beginContext() instead.
        virtual BLImage& image() = 0;

        // Size of the render target, without reading anything back. (0, 0) when !isValid().
        virtual BLSizeI size() {
            return image().size();
        }

        // Begins `ctx` on the render target - the image for CPU surfaces, the GPU target otherwise. What
        // RootView paints through; the caller end()s the context.
        virtual BLResult beginContext(BLContext& ctx) {
            return ctx.begin(image());
        }

        // True while the pixels live on the GPU (image() is then a snapshot).
        virtual bool rendersOnGpu() const {
            return false;
        }

        // Profiling only (NEWUI_PROFILE_REPAINT): returns once the GPU has finished everything this surface
        // submitted, so a measured frame includes the GPU's share. Nothing to wait for on the CPU surfaces.
        virtual void waitForGpu() {}

        // Profiling only (NEWUI_PROFILE_REPAINT): what the GPU did since the previous call, from Blend2D's D3D12
        // debug profile. False when this surface has nothing to report (the CPU surfaces); the first call on a GPU
        // surface turns profiling on and reports nothing either.
        struct GpuFrameStats {
            unsigned long long draws = 0;
            unsigned long long batches = 0;
            unsigned long long uploadBytes = 0;      // everything taken from the upload ring
            unsigned long long imageHits = 0;        // image draws found in the image cache
            unsigned long long imageMisses = 0;      // image draws that uploaded their pixels
            unsigned long long glyphHits = 0;
            unsigned long long glyphMisses = 0;
            unsigned long long groups = 0;           // groups of merged draws
            unsigned long long outOfMemorySubmits = 0;
            double gpuBatchMs = 0.0;
            double gpuFlattenMs = 0.0;
            double gpuBinMs = 0.0;
            double gpuRasterMs = 0.0;
            // The bin time's steps, and the sizes of the passes (see Blend2D's d3d12profile_p.h).
            double gpuBinCountMs = 0.0;
            double gpuBinScanMs = 0.0;
            double gpuBinFillMs = 0.0;
            unsigned long long segmentsReserved = 0;
            unsigned long long segmentsUsed = 0;
            unsigned long long entriesReserved = 0;
            unsigned long long entriesUsed = 0;
            unsigned long long drawTiles = 0;
            unsigned long long fineTiles = 0;
            unsigned long long segmentThreads = 0;
        };
        virtual bool takeGpuFrameStats(GpuFrameStats& out) {
            (void)out;
            return false;
        }

        // True once after the surface lost its pixels on its own (a GPU device that was lost and rebuilt, a
        // fallback to another backend) - the RootView must repaint everything. CPU surfaces never do.
        virtual bool takeContentLost() {
            return false;
        }

        // Called once repaint() has finished writing `dirty` (root-local,
        // pixel-snapped) into image() - hands that region to the screen,
        // either directly or by scheduling a WM_PAINT for it.
        virtual void present(const newui::Rect& dirty) = 0;

        // WM_PAINT: transfer paintRect of image() onto hdc, if this
        // implementation presents that way. An implementation that presents
        // outside WM_PAINT does nothing here.
        virtual void paint(HDC hdc, const newui::Rect& paintRect) = 0;

    private:
        HWND hwnd_ = nullptr;
    };

    // Case-insensitive "gdi" / "dxgi". False (out untouched) for anything else.
    bool parsePresentBackend(const std::string& text, PresentBackend& out);

    // What a newly constructed RootView uses: whatever setDefaultPresentBackend()
    // last set, otherwise the NEWUI_PRESENT environment variable ("gdi" or
    // "dxgi", read once, first use), otherwise Gdi. Only affects RootViews
    // constructed afterward - the one place this gets consulted is RootView's
    // constructors.
    PresentBackend defaultPresentBackend();
    void setDefaultPresentBackend(PresentBackend backend);

    // A fresh, unattached surface of the requested kind. Never null: Dxgi
    // returns a DxgiPresentSurface, which handles its own GDI fallback.
    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend backend);

}
