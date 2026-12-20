// The macOS PresentSurface: Blend2D draws into IOSurface memory and present() hands the surface to the view's layer
// (src/macos/presentsurface_macos.mm). The Windows counterparts are test_gdipresentsurface.cpp / test_dxgipresentsurface.cpp.
#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>

#include "newui/presentsurface.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstring>
#include <vector>

namespace {

    constexpr int kWidth = 64;
    constexpr int kHeight = 48;

    // What a frame should look like, kept next to the surface: the pixels as 0xAARRGGBB.
    struct Model {
        std::vector<uint32_t> pixels = std::vector<uint32_t>(size_t(kWidth) * kHeight, 0);

        void fill(int x, int y, int w, int h, uint32_t argb) {
            for (int row = y; row < y + h; ++row) {
                for (int column = x; column < x + w; ++column) {
                    pixels[size_t(row) * kWidth + size_t(column)] = argb;
                }
            }
        }
    };

    // Draws a rectangle into the surface's image the way RootView does (a BLContext over image(), only the dirty part touched).
    void draw(newui::PresentSurface& surface, Model& model, int x, int y, int w, int h, uint32_t argb) {
        BLContext ctx(surface.image());
        ctx.set_comp_op(BL_COMP_OP_SRC_COPY);
        ctx.fill_rect(BLRect(x, y, w, h), BLRgba32(argb));
        ctx.end();
        model.fill(x, y, w, h, argb);
    }

    std::vector<uint32_t> pixelsOf(BLImage& image) {
        BLImageData data;
        EXPECT_EQ(image.get_data(&data), BL_SUCCESS);
        std::vector<uint32_t> out(size_t(data.size.w) * size_t(data.size.h));
        for (int row = 0; row < data.size.h; ++row) {
            std::memcpy(&out[size_t(row) * size_t(data.size.w)], static_cast<const uint8_t*>(data.pixel_data) + size_t(row) * size_t(data.stride),
                        size_t(data.size.w) * 4);
        }
        return out;
    }

    // The pixels of the surface a layer currently shows.
    std::vector<uint32_t> pixelsOfLayer(NSView* view) {
        id contents = view.layer.contents;
        EXPECT_NE(contents, nil);
        EXPECT_EQ(CFGetTypeID((__bridge CFTypeRef)contents), IOSurfaceGetTypeID());
        IOSurfaceRef surface = (__bridge IOSurfaceRef)contents;
        std::vector<uint32_t> out(size_t(kWidth) * kHeight);
        EXPECT_EQ(IOSurfaceLock(surface, kIOSurfaceLockReadOnly, nullptr), kIOReturnSuccess);
        const auto* base = static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(surface));
        const size_t stride = IOSurfaceGetBytesPerRow(surface);
        for (int row = 0; row < kHeight; ++row) {
            std::memcpy(&out[size_t(row) * kWidth], base + size_t(row) * stride, size_t(kWidth) * 4);
        }
        IOSurfaceUnlock(surface, kIOSurfaceLockReadOnly, nullptr);
        return out;
    }

    NSView* newView() {
        NSView* view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kWidth, kHeight)];
        view.wantsLayer = YES;
        return view;
    }

}

TEST(MacPresentSurface, ResizeGivesATransparentImageOfTheRequestedSize) {
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    EXPECT_FALSE(surface->isValid());
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    EXPECT_TRUE(surface->isValid());
    EXPECT_EQ(surface->image().width(), kWidth);
    EXPECT_EQ(surface->image().height(), kHeight);
    for (uint32_t pixel : pixelsOf(surface->image())) {
        ASSERT_EQ(pixel, 0u);
    }
}

TEST(MacPresentSurface, ANonPositiveSizeReleasesAndFails) {
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    EXPECT_FALSE(surface->resize(0, 10, BL_FORMAT_PRGB32));
    EXPECT_FALSE(surface->isValid());
    EXPECT_TRUE(surface->image().is_empty());
    surface->release();   // already released: fine
    EXPECT_FALSE(surface->isValid());
}

TEST(MacPresentSurface, PresentingHandsTheLayerAnIOSurfaceWithTheFrame) {
    NSView* view = newView();
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF336699);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));

    EXPECT_EQ(pixelsOfLayer(view), model.pixels);
    EXPECT_FALSE(view.layer.opaque);   // PRGB32: the alpha channel counts
}

TEST(MacPresentSurface, AnOpaqueFormatMakesTheLayerOpaque) {
    NSView* view = newView();
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_XRGB32));
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    EXPECT_TRUE(view.layer.opaque);
}

TEST(MacPresentSurface, NothingHappensWithoutAWindow) {
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    surface->present(newui::Rect(0, 0, kWidth, kHeight));   // no crash, and still drawable
    EXPECT_TRUE(surface->isValid());
}

// RootView paints only the dirty rectangle and relies on the rest of image() being the last frame. The surfaces take turns, so each one
// has to be brought up to date before it is drawn into again: many small, scattered repaints must keep showing the sum of them all.
TEST(MacPresentSurface, SmallRepaintsKeepEveryOtherPixelOfTheLastFrame) {
    NSView* view = newView();
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF202020);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    ASSERT_EQ(pixelsOfLayer(view), model.pixels);

    for (int frame = 0; frame < 24; ++frame) {
        // Before drawing, the surface to draw into is the previous frame again, apart from what is about to be repainted.
        ASSERT_EQ(pixelsOf(surface->image()), model.pixels) << "before frame " << frame;

        const int x = (frame * 13) % (kWidth - 10);
        const int y = (frame * 7) % (kHeight - 8);
        const uint32_t color = 0xFF000000u | uint32_t(40 + frame * 9) << 16 | uint32_t(200 - frame * 5) << 8 | uint32_t(frame * 10);
        draw(*surface, model, x, y, 10, 8, color);
        surface->present(newui::Rect(x, y, 10, 8));

        ASSERT_EQ(pixelsOfLayer(view), model.pixels) << "frame " << frame;
    }
}

TEST(MacPresentSurface, ResizingStartsAgainFromTransparentBlack) {
    NSView* view = newView();
    auto surface = newui::createPresentSurface(newui::PresentBackend::Memory);
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFFFFFFFF);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));

    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    for (uint32_t pixel : pixelsOf(surface->image())) {
        ASSERT_EQ(pixel, 0u);
    }
}
