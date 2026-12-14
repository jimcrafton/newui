// D3D12PresentSurface (Blend2D's Direct3D 12 backend). Only built when newui is configured with
// NEWUI_BLEND2D_DIR pointing at a Blend2D that has the backend (NEWUI_HAS_D3D12, see the root CMakeLists.txt).

#include "newui/d3d12presentsurface.h"
#include "newui/popuptool.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <gtest/gtest.h>

#include <cstdint>

#include "presentsurface_test_helpers.h"

using presenttest::ScopedPlainWindow;

namespace {

    // The D3D12 tests need a hardware adapter with Shader Model 6.0 and wave operations. Without one the
    // surface falls back to DXGI (or further to GDI) by design - nothing to test then, so skip.
#define SKIP_WITHOUT_D3D12(surface) \
    if ((surface).backend() != newui::PresentBackend::D3D12) { \
        GTEST_SKIP() << "no usable D3D12 device here - fell back: " << (surface).fallbackReason(); \
    }

    std::uint32_t pixelAt(BLImage& image, int x, int y) {
        BLImageData data;
        image.get_data(&data);
        const auto* row = static_cast<const std::uint8_t*>(data.pixel_data) + intptr_t(y) * data.stride;
        return reinterpret_cast<const std::uint32_t*>(row)[x];
    }

    void drawBlueWithRedSquare(newui::PresentSurface& surface) {
        BLContext ctx;
        ASSERT_EQ(surface.beginContext(ctx), BL_SUCCESS);
        ctx.set_fill_style(BLRgba32(0xFF0000FF));
        ctx.fill_all();
        ctx.set_fill_style(BLRgba32(0xFFFF0000));
        ctx.fill_rect(BLRect(10, 10, 20, 20));
        ctx.end();
    }

    struct DefaultBackendGuard {
        newui::PresentBackend saved = newui::defaultPresentBackend();
        ~DefaultBackendGuard() {
            newui::setDefaultPresentBackend(saved);
        }
    };

    // Same as test_dxgipresentsurface.cpp's: a small visible window DWM composes, to see what reached the screen.
    struct ScopedVisibleWindow {
        static constexpr int kSize = 64;
        HWND hwnd = ::CreateWindowExW(WS_EX_TOOLWINDOW | WS_EX_NOACTIVATE, L"STATIC", L"", WS_POPUP,
            0, 0, kSize, kSize, nullptr, nullptr, ::GetModuleHandleW(nullptr), nullptr);

        ScopedVisibleWindow() {
            if (hwnd) {
                ::ShowWindow(hwnd, SW_SHOWNOACTIVATE);
            }
        }

        ~ScopedVisibleWindow() {
            if (hwnd) {
                ::DestroyWindow(hwnd);
            }
        }
    };

    COLORREF composedPixel(HWND hwnd, int x, int y) {
        HDC screen = ::GetDC(nullptr);
        HDC mem = ::CreateCompatibleDC(screen);
        HBITMAP bmp = ::CreateCompatibleBitmap(screen, ScopedVisibleWindow::kSize, ScopedVisibleWindow::kSize);
        HGDIOBJ old = ::SelectObject(mem, bmp);
        const BOOL ok = ::PrintWindow(hwnd, mem, 2 /* PW_RENDERFULLCONTENT */);
        const COLORREF color = ok ? ::GetPixel(mem, x, y) : CLR_INVALID;
        ::SelectObject(mem, old);
        ::DeleteObject(bmp);
        ::DeleteDC(mem);
        ::ReleaseDC(nullptr, screen);
        return color;
    }

    COLORREF composedPixelEventually(HWND hwnd, int x, int y, COLORREF expected) {
        COLORREF color = CLR_INVALID;
        for (int attempt = 0; attempt < 40; ++attempt) {
            color = composedPixel(hwnd, x, y);
            if (color == expected) {
                break;
            }
            ::Sleep(25);
        }
        return color;
    }

    const HWND kBogusWindow = reinterpret_cast<HWND>(static_cast<std::uintptr_t>(0x1));

    // Something to paint: an opaque square and an antialiased translucent circle (local coordinates). The fine
    // flatten tolerance is what Blend2D's own CPU-vs-D3D12 tests use: at the default (0.2) the two backends
    // flatten curves differently and their edges differ by up to ~20 levels - real, but not what this measures.
    struct ShapesView : newui::SubView {
        void paint(BLContext& ctx) override {
            ctx.set_flatten_tolerance(0.01);
            ctx.set_fill_style(BLRgba32(0xFF2060C0));
            ctx.fill_rect(BLRect(2, 2, 30, 30));
            ctx.set_fill_style(BLRgba32(0xC0E04010));
            ctx.fill_circle(BLCircle(30, 30, 17.5));
        }
    };

    // Curves at whatever flatten tolerance the context has - the GPU frame check sets 0.01 on both sides.
    struct CurvesView : newui::SubView {
        void paint(BLContext& ctx) override {
            ctx.set_fill_style(BLRgba32(0xC020A040));
            ctx.fill_circle(BLCircle(20, 20, 13.3));
            ctx.set_stroke_style(BLRgba32(0xFF303030));
            ctx.set_stroke_width(1.5);
            ctx.stroke_round_rect(BLRoundRect(4.5, 4.5, 40, 30, 7, 7));
        }
    };

    // Paints differently on the GPU than on the CPU - what the frame check exists to notice.
    struct DivergingView : newui::SubView {
        void paint(BLContext& ctx) override {
            ctx.fill_rect(BLRect(0, 0, 10, 10), ctx.context_type() == BL_CONTEXT_TYPE_D3D12 ? BLRgba32(0xFFFF0000) : BLRgba32(0xFF0000FF));
        }
    };

    // Asks for a draw the D3D12 context refuses (a scaled mask - the CPU refuses it too).
    struct RefusedDrawView : newui::SubView {
        void paint(BLContext& ctx) override {
            BLImage mask;
            mask.create(4, 4, BL_FORMAT_A8);
            ctx.save();
            ctx.scale(2.0);
            ctx.fill_mask(BLPointI(1, 1), mask, BLRgba32(0xFFFFFFFF));
            ctx.restore();
        }
    };

    struct DefaultVerifyGpuGuard {
        bool saved = newui::defaultVerifyGpu();
        ~DefaultVerifyGpuGuard() {
            newui::setDefaultVerifyGpu(saved);
        }
    };

    template<typename ViewT>
    ViewT* addView(newui::RootView* root, const newui::Rect& bounds) {
        auto* view = new ViewT();
        view->setBounds(bounds);
        view->setVisible(true);
        root->addChild(view);
        return view;
    }

    // A windowless RootView (as test_rootview.cpp's fixtures make them) on the backend the test picks, full
    // repaints only (setPresentBackend() and setRepaintMode() are protected).
    struct BackendRootView : newui::RootView {
        BackendRootView(const std::string& name, newui::PresentBackend backend)
            : newui::RootView(nullptr, newui::Rect(0, 0, 10, 10), name) {
            setPresentBackend(backend);
            setRepaintMode(newui::RepaintMode::Full);
        }
    };

}

// ---- the target, before any window exists -----------------------------------------------------

TEST(D3D12PresentSurfaceResize, StartsInvalid) {
    newui::D3D12PresentSurface surface;
    EXPECT_FALSE(surface.isValid());
    EXPECT_EQ(surface.size().w, 0);
}

TEST(D3D12PresentSurfaceResize, WithNoWindowYetCreatesAZeroedGpuTarget) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(64, 48, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);

    EXPECT_TRUE(surface.isValid());
    EXPECT_TRUE(surface.rendersOnGpu());
    EXPECT_EQ(surface.size().w, 64);
    EXPECT_EQ(surface.size().h, 48);

    // The snapshot: always premultiplied ARGB, all transparent black after a resize.
    BLImage& snapshot = surface.image();
    ASSERT_EQ(snapshot.size().w, 64);
    EXPECT_EQ(snapshot.format(), BL_FORMAT_PRGB32);
    EXPECT_EQ(pixelAt(snapshot, 0, 0), 0u);
    EXPECT_EQ(pixelAt(snapshot, 63, 47), 0u);
}

TEST(D3D12PresentSurfaceResize, BeginContextDrawsIntoTheGpuTargetAndTheSnapshotShowsIt) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(64, 48, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);

    drawBlueWithRedSquare(surface);
    BLImage& snapshot = surface.image();
    EXPECT_EQ(pixelAt(snapshot, 20, 20), 0xFFFF0000u);
    EXPECT_EQ(pixelAt(snapshot, 50, 40), 0xFF0000FFu);

    // Drawing into the snapshot changes nothing: the next snapshot is read from the GPU again.
    {
        BLContext ctx(snapshot);
        ctx.set_fill_style(BLRgba32(0xFF00FF00));
        ctx.fill_all();
        ctx.end();
    }
    EXPECT_EQ(pixelAt(surface.image(), 20, 20), 0xFFFF0000u);
}

TEST(D3D12PresentSurfaceResize, ContentPersistsBetweenContexts) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(64, 48, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);

    drawBlueWithRedSquare(surface);
    {
        // A second paint touching only a corner, like a dirty-rect repaint.
        BLContext ctx;
        ASSERT_EQ(surface.beginContext(ctx), BL_SUCCESS);
        ctx.clip_to_rect(BLRectI(0, 0, 8, 8));
        ctx.set_fill_style(BLRgba32(0xFF00FF00));
        ctx.fill_all();
        ctx.end();
    }
    BLImage& snapshot = surface.image();
    EXPECT_EQ(pixelAt(snapshot, 2, 2), 0xFF00FF00u);
    EXPECT_EQ(pixelAt(snapshot, 20, 20), 0xFFFF0000u);
    EXPECT_EQ(pixelAt(snapshot, 50, 40), 0xFF0000FFu);
}

TEST(D3D12PresentSurfaceResize, NonPositiveSizeReleasesAndReturnsFalse) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(32, 32, BL_FORMAT_XRGB32));
    EXPECT_FALSE(surface.resize(0, 32, BL_FORMAT_XRGB32));
    EXPECT_FALSE(surface.isValid());
    EXPECT_FALSE(surface.resize(32, -1, BL_FORMAT_XRGB32));
    EXPECT_FALSE(surface.isValid());
}

TEST(D3D12PresentSurfaceResize, ReleaseIsSafeToCallTwiceAndTheSurfaceIsReusableAfterward) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(32, 32, BL_FORMAT_XRGB32));
    surface.release();
    surface.release();
    EXPECT_FALSE(surface.isValid());
    ASSERT_TRUE(surface.resize(40, 30, BL_FORMAT_XRGB32));
    EXPECT_TRUE(surface.isValid());
    EXPECT_EQ(surface.size().w, 40);
}

TEST(D3D12PresentSurfaceResize, ResizingKeepsTheSurfaceOnD3D12AndClearsIt) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(64, 48, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);
    drawBlueWithRedSquare(surface);

    ASSERT_TRUE(surface.resize(80, 60, BL_FORMAT_XRGB32));
    EXPECT_EQ(surface.backend(), newui::PresentBackend::D3D12) << surface.fallbackReason();
    BLImage& snapshot = surface.image();
    ASSERT_EQ(snapshot.size().w, 80);
    EXPECT_EQ(pixelAt(snapshot, 20, 20), 0u);
    EXPECT_FALSE(surface.takeContentLost()) << "a resize isn't a loss - the caller repaints after resizing anyway";
}

// ---- presenting ----------------------------------------------------------------------------------

TEST(D3D12PresentSurfacePresent, APresentedFrameShowsUpInTheWindow) {
    ScopedVisibleWindow window;
    ASSERT_NE(window.hwnd, nullptr);
    newui::D3D12PresentSurface surface;
    surface.setWindow(window.hwnd);
    ASSERT_TRUE(surface.resize(ScopedVisibleWindow::kSize, ScopedVisibleWindow::kSize, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);
    drawBlueWithRedSquare(surface);

    surface.present(newui::Rect(0, 0, ScopedVisibleWindow::kSize, ScopedVisibleWindow::kSize));

    EXPECT_EQ(composedPixelEventually(window.hwnd, 20, 20, RGB(255, 0, 0)), RGB(255, 0, 0)) << "inside the red square";
    EXPECT_EQ(composedPixelEventually(window.hwnd, 50, 50, RGB(0, 0, 255)), RGB(0, 0, 255)) << "the blue background";
    EXPECT_EQ(surface.backend(), newui::PresentBackend::D3D12) << surface.fallbackReason();
}

TEST(D3D12PresentSurfacePresent, ManyFramesKeepPresentingTheLatestContent) {
    ScopedVisibleWindow window;
    ASSERT_NE(window.hwnd, nullptr);
    newui::D3D12PresentSurface surface;
    surface.setWindow(window.hwnd);
    ASSERT_TRUE(surface.resize(ScopedVisibleWindow::kSize, ScopedVisibleWindow::kSize, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);

    // More frames than back buffers: each present must show its own frame, not a stale buffer.
    const std::uint32_t colors[] = { 0xFFFF0000u, 0xFF00FF00u, 0xFF0000FFu, 0xFFFFFF00u, 0xFF00FFFFu };
    for (std::uint32_t color : colors) {
        BLContext ctx;
        ASSERT_EQ(surface.beginContext(ctx), BL_SUCCESS);
        ctx.set_fill_style(BLRgba32(color));
        ctx.fill_all();
        ctx.end();
        surface.present(newui::Rect(0, 0, ScopedVisibleWindow::kSize, ScopedVisibleWindow::kSize));

        const COLORREF expected = RGB((color >> 16) & 0xFF, (color >> 8) & 0xFF, color & 0xFF);
        EXPECT_EQ(composedPixelEventually(window.hwnd, 30, 30, expected), expected);
    }
    EXPECT_EQ(surface.backend(), newui::PresentBackend::D3D12) << surface.fallbackReason();
}

TEST(D3D12PresentSurfacePresent, SurvivesAResizeSequence) {
    ScopedPlainWindow window;
    ASSERT_NE(window.hwnd, nullptr);
    newui::D3D12PresentSurface surface;
    surface.setWindow(window.hwnd);
    ASSERT_TRUE(surface.resize(64, 64, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);

    const int sizes[][2] = { { 100, 80 }, { 10, 10 }, { 300, 200 }, { 1, 1 }, { 64, 64 } };
    for (const auto& size : sizes) {
        ASSERT_TRUE(surface.resize(size[0], size[1], BL_FORMAT_XRGB32));
        drawBlueWithRedSquare(surface);
        surface.present(newui::Rect(0, 0, float(size[0]), float(size[1])));
        EXPECT_EQ(surface.backend(), newui::PresentBackend::D3D12) << "after resizing to " << size[0] << "x" << size[1]
            << ": " << surface.fallbackReason();
    }
}

TEST(D3D12PresentSurfacePresent, MovingToADifferentWindowRebuildsTheSwapChain) {
    ScopedPlainWindow first, second;
    ASSERT_NE(first.hwnd, nullptr);
    ASSERT_NE(second.hwnd, nullptr);
    newui::D3D12PresentSurface surface;
    surface.setWindow(first.hwnd);
    ASSERT_TRUE(surface.resize(64, 64, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);
    drawBlueWithRedSquare(surface);
    surface.present(newui::Rect(0, 0, 64, 64));

    surface.setWindow(second.hwnd);
    surface.present(newui::Rect(0, 0, 64, 64));
    EXPECT_EQ(surface.backend(), newui::PresentBackend::D3D12) << surface.fallbackReason();
}

// ---- fallback -------------------------------------------------------------------------------------

TEST(D3D12PresentSurfaceFallback, AWindowNoSwapChainCanBeMadeForFallsBackAndReportsTheContentLost) {
    newui::D3D12PresentSurface surface;
    ASSERT_TRUE(surface.resize(64, 64, BL_FORMAT_XRGB32));
    SKIP_WITHOUT_D3D12(surface);
    drawBlueWithRedSquare(surface);

    surface.setWindow(kBogusWindow);
    surface.present(newui::Rect(0, 0, 64, 64));

    EXPECT_NE(surface.backend(), newui::PresentBackend::D3D12);
    EXPECT_FALSE(surface.fallbackReason().empty());
    EXPECT_FALSE(surface.rendersOnGpu());
    EXPECT_TRUE(surface.takeContentLost()) << "the GPU pixels don't carry over - the RootView must repaint";
    EXPECT_FALSE(surface.takeContentLost()) << "reported once";

    // Still a working surface, through the same interface, on the CPU now.
    EXPECT_TRUE(surface.isValid());
    drawBlueWithRedSquare(surface);
    EXPECT_EQ(pixelAt(surface.image(), 20, 20) & 0x00FFFFFFu, 0x00FF0000u);
    surface.present(newui::Rect(0, 0, 64, 64));
    EXPECT_NE(surface.backend(), newui::PresentBackend::D3D12) << "a surface that gave up on D3D12 must not retry";
}

// ---- selection --------------------------------------------------------------------------------------

TEST(D3D12PresentBackendSelection, ParsesD3d12CaseInsensitively) {
    newui::PresentBackend backend = newui::PresentBackend::Gdi;
    EXPECT_TRUE(newui::parsePresentBackend("d3d12", backend));
    EXPECT_EQ(backend, newui::PresentBackend::D3D12);
    backend = newui::PresentBackend::Gdi;
    EXPECT_TRUE(newui::parsePresentBackend("D3D12", backend));
    EXPECT_EQ(backend, newui::PresentBackend::D3D12);
}

TEST(D3D12PresentBackendSelection, OnlyAFramesRootViewGetsD3D12) {
    DefaultBackendGuard guard;
    newui::setDefaultPresentBackend(newui::PresentBackend::D3D12);

    auto* frameRoot = new newui::RootView(nullptr, newui::Rect(0, 0, 100, 100), "frameRoot");
    ScopedPlainWindow parent;
    auto* hostedRoot = new newui::RootView(parent.hwnd, ::GetModuleHandleW(nullptr), newui::Rect(0, 0, 100, 100), "hostedRoot");
    auto* popup = new newui::PopupTool(nullptr, nullptr, newui::Rect(0, 0, 100, 100), "popup");

    EXPECT_EQ(frameRoot->presentBackend(), newui::PresentBackend::D3D12);
    EXPECT_EQ(hostedRoot->presentBackend(), newui::PresentBackend::Dxgi) << "hosted RootViews stay on the CPU";
    EXPECT_EQ(popup->presentBackend(), newui::PresentBackend::Gdi);

    frameRoot->destroy();
    delete frameRoot;
    hostedRoot->destroy();
    delete hostedRoot;
    popup->destroy();
    delete popup;
}

// ---- a RootView on D3D12 ------------------------------------------------------------------------------

TEST(RootViewOnD3D12, RepaintsIntoTheGpuTargetAndMatchesTheSameTreeOnTheCpu) {
    auto* gpuRoot = new BackendRootView("gpuRoot", newui::PresentBackend::D3D12);
    auto* cpuRoot = new BackendRootView("cpuRoot", newui::PresentBackend::Gdi);
    for (newui::RootView* root : { static_cast<newui::RootView*>(gpuRoot), static_cast<newui::RootView*>(cpuRoot) }) {
        auto* shapes = new ShapesView();
        shapes->setBounds(newui::Rect(4, 4, 56, 56));
        shapes->setVisible(true);
        root->addChild(shapes);
        root->setBounds(newui::Rect(0, 0, 64, 64));  // sizes the buffer
    }
    if (gpuRoot->presentBackend() != newui::PresentBackend::D3D12) {
        gpuRoot->destroy();
        delete gpuRoot;
        cpuRoot->destroy();
        delete cpuRoot;
        GTEST_SKIP() << "no usable D3D12 device here";
    }

    gpuRoot->repaintNow();
    cpuRoot->repaintNow();

    BLImage& gpu = gpuRoot->getImageBuffer();
    BLImage& cpu = cpuRoot->getImageBuffer();
    ASSERT_EQ(gpu.size().w, cpu.size().w);
    ASSERT_EQ(gpu.size().h, cpu.size().h);
    ASSERT_GT(gpu.size().w, 0);

    // Colour channels only: the CPU buffer is XRGB32, the GPU target PRGB32.
    int worst = 0;
    for (int y = 0; y < gpu.size().h; ++y) {
        for (int x = 0; x < gpu.size().w; ++x) {
            const std::uint32_t a = pixelAt(gpu, x, y), b = pixelAt(cpu, x, y);
            for (int shift = 0; shift < 24; shift += 8) {
                const int d = int((a >> shift) & 0xFF) - int((b >> shift) & 0xFF);
                worst = d < 0 ? (-d > worst ? -d : worst) : (d > worst ? d : worst);
            }
        }
    }
    EXPECT_LE(worst, 2);
    EXPECT_EQ(pixelAt(gpu, 10, 10), 0xFF2060C0u) << "the tree was painted into the GPU target";

    gpuRoot->destroy();
    delete gpuRoot;
    cpuRoot->destroy();
    delete cpuRoot;
}

// ---- the GPU frame check (NEWUI_VERIFY_GPU) --------------------------------------------------------------

namespace {

    // A D3D12 RootView with the GPU frame check on, 64x64, or nullptr (and the test skips) without a usable device.
    BackendRootView* makeCheckedGpuRoot() {
        newui::setDefaultVerifyGpu(true);
        auto* root = new BackendRootView("checked", newui::PresentBackend::D3D12);
        root->setBounds(newui::Rect(0, 0, 64, 64));
        if (root->presentBackend() != newui::PresentBackend::D3D12) {
            root->destroy();
            delete root;
            return nullptr;
        }
        return root;
    }

    void destroyRoot(newui::RootView* root) {
        root->destroy();
        delete root;
    }

}

TEST(RootViewGpuFrameCheck, AFrameThatMatchesTheCpuPassesEvenWithCurvesAtTheDefaultTolerance) {
    DefaultVerifyGpuGuard guard;
    BackendRootView* root = makeCheckedGpuRoot();
    if (root == nullptr) {
        GTEST_SKIP() << "no usable D3D12 device here";
    }
    addView<ShapesView>(root, newui::Rect(2, 2, 40, 40));
    addView<CurvesView>(root, newui::Rect(10, 14, 50, 46));

    const std::size_t framesBefore = root->gpuVerifiedFrames();  // setBounds() already repainted once
    root->repaintNow();

    EXPECT_EQ(root->gpuVerifiedFrames(), framesBefore + 1);
    EXPECT_EQ(root->gpuVerifyMismatches(), 0u) << "max diff " << root->lastGpuVerifyMaxDiff();
    EXPECT_LE(root->lastGpuVerifyMaxDiff(), newui::RootView::kGpuVerifyTolerance);
    EXPECT_EQ(root->lastPaintErrorFlags(), 0u);
    destroyRoot(root);
}

TEST(RootViewGpuFrameCheck, AViewThatPaintsDifferentlyOnTheGpuIsReported) {
    DefaultVerifyGpuGuard guard;
    BackendRootView* root = makeCheckedGpuRoot();
    if (root == nullptr) {
        GTEST_SKIP() << "no usable D3D12 device here";
    }
    addView<DivergingView>(root, newui::Rect(20, 20, 10, 10));

    const std::size_t framesBefore = root->gpuVerifiedFrames();  // setBounds() already repainted once
    ASSERT_EQ(root->gpuVerifyMismatches(), 0u);
    root->repaintNow();

    EXPECT_EQ(root->gpuVerifiedFrames(), framesBefore + 1);
    EXPECT_EQ(root->gpuVerifyMismatches(), 1u);
    EXPECT_EQ(root->lastGpuVerifyMaxDiff(), 255);
    EXPECT_EQ(root->repaintVerifyMismatches(), 0u) << "a full repaint isn't a pruned one";
    destroyRoot(root);
}

TEST(RootViewGpuFrameCheck, ARefusedDrawShowsInTheErrorFlags) {
    DefaultVerifyGpuGuard guard;
    BackendRootView* root = makeCheckedGpuRoot();
    if (root == nullptr) {
        GTEST_SKIP() << "no usable D3D12 device here";
    }
    addView<RefusedDrawView>(root, newui::Rect(0, 0, 20, 20));

    root->repaintNow();

    EXPECT_EQ(root->lastPaintErrorFlags(), std::uint32_t(BL_CONTEXT_ERROR_FLAG_UNKNOWN_ERROR));
    destroyRoot(root);
}

TEST(RootViewGpuFrameCheck, OffByDefaultAndNeverOnACpuSurface) {
    DefaultVerifyGpuGuard guard;
    newui::setDefaultVerifyGpu(false);
    auto* gpuRoot = new BackendRootView("unchecked", newui::PresentBackend::D3D12);
    gpuRoot->setBounds(newui::Rect(0, 0, 32, 32));
    gpuRoot->repaintNow();
    EXPECT_EQ(gpuRoot->gpuVerifiedFrames(), 0u);
    destroyRoot(gpuRoot);

    newui::setDefaultVerifyGpu(true);
    auto* cpuRoot = new BackendRootView("cpu", newui::PresentBackend::Gdi);
    cpuRoot->setBounds(newui::Rect(0, 0, 32, 32));
    cpuRoot->repaintNow();
    EXPECT_EQ(cpuRoot->gpuVerifiedFrames(), 0u);
    destroyRoot(cpuRoot);
}
