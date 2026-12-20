// MetalPresentSurface (include/newui/metalpresentsurface.h): the frame reaches a CAMetalLayer drawable by a GPU blit, an app's GPU pass draws on
// top, and it falls back to the plain layer contents where Metal cannot be used. The Windows counterpart is test_dxgipresentsurface.cpp.
//
// The drawable cannot be read once it is presented, so each test reads it back from inside the GPU pass: a blit of the drawable's texture into
// a shared buffer, encoded on the same command buffer, which is complete when the buffer's completion handler has run.
#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include "newui/metalpresentsurface.h"

#include <gtest/gtest.h>

#include <atomic>
#include <cstdint>
#include <cstring>
#include <functional>
#include <memory>
#include <vector>

namespace {

    constexpr int kWidth = 64;
    constexpr int kHeight = 48;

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

    NSView* newView(bool layer = true) {
        NSView* view = [[NSView alloc] initWithFrame:NSMakeRect(0, 0, kWidth, kHeight)];
        view.wantsLayer = layer;
        return view;
    }

    bool metalUsable() {
        id<MTLDevice> device = MTLCreateSystemDefaultDevice();
        return device != nil && device.hasUnifiedMemory;
    }

    // Reads the drawable back inside the GPU pass; after wait(), `pixels` is what the drawable held when the pass ran (after the UI was copied
    // in and after `inner`, if given, drew on it).
    struct ReadBack {
        std::vector<uint32_t> pixels;
        std::atomic<bool> done{false};
        int passes = 0;
        std::function<void(const newui::GpuFrame&)> inner;

        newui::MetalPresentSurface::GpuPass pass() {
            return [this](const newui::GpuFrame& frame) {
                ++passes;
                done = false;
                if (inner) {
                    inner(frame);
                }
                id<MTLDevice> device = (__bridge id<MTLDevice>)frame.device;
                id<MTLCommandBuffer> commands = (__bridge id<MTLCommandBuffer>)frame.commandBuffer;
                id<MTLTexture> texture = (__bridge id<MTLTexture>)frame.drawableTexture;
                const size_t count = size_t(frame.width) * size_t(frame.height);   // copied: `frame` is gone when the handler runs
                const NSUInteger rowBytes = NSUInteger(frame.width) * 4;
                id<MTLBuffer> buffer = [device newBufferWithLength:rowBytes * NSUInteger(frame.height) options:MTLResourceStorageModeShared];
                id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
                [blit copyFromTexture:texture
                          sourceSlice:0
                          sourceLevel:0
                         sourceOrigin:MTLOriginMake(0, 0, 0)
                           sourceSize:MTLSizeMake(NSUInteger(frame.width), NSUInteger(frame.height), 1)
                             toBuffer:buffer
                    destinationOffset:0
               destinationBytesPerRow:rowBytes
             destinationBytesPerImage:rowBytes * NSUInteger(frame.height)];
                [blit endEncoding];
                [commands addCompletedHandler:^(id<MTLCommandBuffer>) {
                    pixels.assign(static_cast<const uint32_t*>(buffer.contents), static_cast<const uint32_t*>(buffer.contents) + count);
                    done = true;
                }];
            };
        }

        bool wait() {
            for (int i = 0; i < 500 && !done; ++i) {
                [[NSRunLoop currentRunLoop] runUntilDate:[NSDate dateWithTimeIntervalSinceNow:0.01]];
            }
            return done;
        }
    };

}

TEST(MacMetalPresentSurface, TheFactoryMakesOneThatSaysMemoryUntilItHasPresented) {
    auto surface = newui::createPresentSurface(newui::PresentBackend::Metal);
    ASSERT_NE(dynamic_cast<newui::MetalPresentSurface*>(surface.get()), nullptr);
    EXPECT_EQ(surface->backend(), newui::PresentBackend::Memory);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    EXPECT_TRUE(surface->isValid());
}

TEST(MacMetalPresentSurface, TheBackendIsParsedFromItsName) {
    newui::PresentBackend backend = newui::PresentBackend::Gdi;
    EXPECT_TRUE(newui::parsePresentBackend("Metal", backend));
    EXPECT_EQ(backend, newui::PresentBackend::Metal);
}

TEST(MacMetalPresentSurface, PresentingPutsAMetalLayerOverTheViewAndTheFrameInItsDrawable) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    ReadBack back;
    surface->setGpuPass(back.pass());

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF336699);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));

    EXPECT_EQ(surface->backend(), newui::PresentBackend::Metal) << surface->fallbackReason();
    EXPECT_NE(surface->device(), nullptr);
    EXPECT_NE(surface->commandQueue(), nullptr);
    CAMetalLayer* layer = (__bridge CAMetalLayer*)surface->metalLayer();
    ASSERT_NE(layer, nil);
    EXPECT_EQ(layer.superlayer, view.layer);
    EXPECT_EQ(layer.drawableSize.width, kWidth);
    EXPECT_EQ(layer.drawableSize.height, kHeight);
    EXPECT_EQ(view.layer.contents, nil);   // the GPU layer shows the frame, not the host layer

    ASSERT_TRUE(back.wait());
    EXPECT_EQ(back.pixels, model.pixels);
}

// The same dirty-rectangle test as for the plain surface, with the GPU in between: every frame the drawable has to be the whole picture.
TEST(MacMetalPresentSurface, SmallRepaintsKeepEveryOtherPixelOfTheLastFrame) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    ReadBack back;
    surface->setGpuPass(back.pass());

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF202020);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    ASSERT_TRUE(back.wait());
    ASSERT_EQ(back.pixels, model.pixels);

    for (int frame = 0; frame < 24; ++frame) {
        ASSERT_EQ(pixelsOf(surface->image()), model.pixels) << "before frame " << frame;
        const int x = (frame * 13) % (kWidth - 10);
        const int y = (frame * 7) % (kHeight - 8);
        const uint32_t color = 0xFF000000u | uint32_t(40 + frame * 9) << 16 | uint32_t(200 - frame * 5) << 8 | uint32_t(frame * 10);
        draw(*surface, model, x, y, 10, 8, color);
        surface->present(newui::Rect(x, y, 10, 8));
        ASSERT_TRUE(back.wait()) << "frame " << frame;
        ASSERT_EQ(back.pixels, model.pixels) << "frame " << frame;
    }
    EXPECT_EQ(surface->backend(), newui::PresentBackend::Metal);
}

TEST(MacMetalPresentSurface, TheAppsGpuPassDrawsOnTopOfTheUi) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));

    ReadBack back;
    // First a render pass that loads and stores the drawable and draws nothing: the UI must come through untouched, which also shows the
    // drawable can be a render target.
    back.inner = [](const newui::GpuFrame& frame) {
        id<MTLCommandBuffer> commands = (__bridge id<MTLCommandBuffer>)frame.commandBuffer;
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = (__bridge id<MTLTexture>)frame.drawableTexture;
        pass.colorAttachments[0].loadAction = MTLLoadActionLoad;
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        [[commands renderCommandEncoderWithDescriptor:pass] endEncoding];
    };
    surface->setGpuPass(back.pass());

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF336699);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    ASSERT_TRUE(back.wait());
    EXPECT_EQ(back.pixels, model.pixels) << "a load/store pass must leave the UI intact";
    EXPECT_EQ(back.passes, 1);

    // Now a pass that really draws: clear the whole drawable to green.
    back.inner = [](const newui::GpuFrame& frame) {
        id<MTLCommandBuffer> commands = (__bridge id<MTLCommandBuffer>)frame.commandBuffer;
        MTLRenderPassDescriptor* pass = [MTLRenderPassDescriptor renderPassDescriptor];
        pass.colorAttachments[0].texture = (__bridge id<MTLTexture>)frame.drawableTexture;
        pass.colorAttachments[0].loadAction = MTLLoadActionClear;
        pass.colorAttachments[0].clearColor = MTLClearColorMake(0, 1, 0, 1);
        pass.colorAttachments[0].storeAction = MTLStoreActionStore;
        [[commands renderCommandEncoderWithDescriptor:pass] endEncoding];
    };
    draw(*surface, model, 0, 0, 8, 8, 0xFFFF0000);
    surface->present(newui::Rect(0, 0, 8, 8));
    ASSERT_TRUE(back.wait());
    EXPECT_EQ(back.passes, 2);
    for (uint32_t pixel : back.pixels) {
        ASSERT_EQ(pixel, 0xFF00FF00u);
    }
}

TEST(MacMetalPresentSurface, PresentAgainRunsTheGpuPassOnTheNewestFrameWithoutARepaint) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    ReadBack back;
    surface->setGpuPass(back.pass());

    EXPECT_FALSE(surface->presentAgain());   // no frame yet

    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFFAA5500);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    ASSERT_TRUE(back.wait());
    ASSERT_EQ(back.passes, 1);

    ASSERT_TRUE(surface->presentAgain());
    ASSERT_TRUE(back.wait());
    EXPECT_EQ(back.passes, 2);
    EXPECT_EQ(back.pixels, model.pixels);
}

TEST(MacMetalPresentSurface, ResizingKeepsTheLayerAndShowsTheNewSize) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    surface->present(newui::Rect(0, 0, kWidth, kHeight));
    CAMetalLayer* first = (__bridge CAMetalLayer*)surface->metalLayer();
    ASSERT_NE(first, nil);

    ASSERT_TRUE(surface->resize(kWidth * 2, kHeight * 2, BL_FORMAT_PRGB32));
    surface->present(newui::Rect(0, 0, kWidth * 2, kHeight * 2));
    CAMetalLayer* second = (__bridge CAMetalLayer*)surface->metalLayer();
    EXPECT_EQ(first, second);
    EXPECT_EQ(second.drawableSize.width, kWidth * 2);
    EXPECT_EQ(second.drawableSize.height, kHeight * 2);
    EXPECT_EQ(surface->backend(), newui::PresentBackend::Metal);
}

TEST(MacMetalPresentSurface, DestroyingItTakesTheLayerOffTheView) {
    if (!metalUsable()) {
        GTEST_SKIP() << "no Metal device with unified memory";
    }
    NSView* view = newView();
    {
        auto surface = std::make_unique<newui::MetalPresentSurface>();
        surface->setWindow((__bridge void*)view);
        ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
        surface->present(newui::Rect(0, 0, kWidth, kHeight));
        ASSERT_EQ(view.layer.sublayers.count, 1u);
    }
    EXPECT_EQ(view.layer.sublayers.count, 0u);
}

TEST(MacMetalPresentSurface, WithoutALayerToAttachToItFallsBackAndKeepsWorking) {
    NSView* view = newView(false);   // not layer-backed: nothing to put a CAMetalLayer on
    auto surface = std::make_unique<newui::MetalPresentSurface>();
    surface->setWindow((__bridge void*)view);
    ASSERT_TRUE(surface->resize(kWidth, kHeight, BL_FORMAT_PRGB32));
    Model model;
    draw(*surface, model, 0, 0, kWidth, kHeight, 0xFF336699);
    surface->present(newui::Rect(0, 0, kWidth, kHeight));

    EXPECT_EQ(surface->backend(), newui::PresentBackend::Memory);
    EXPECT_FALSE(surface->fallbackReason().empty());
    EXPECT_EQ(surface->metalLayer(), nullptr);
    EXPECT_FALSE(surface->presentAgain());
    // Still a working surface: the next frame can be drawn and presented.
    ASSERT_TRUE(surface->isValid());
    draw(*surface, model, 4, 4, 8, 8, 0xFFFFFFFF);
    EXPECT_EQ(pixelsOf(surface->image()), model.pixels);
    surface->present(newui::Rect(4, 4, 8, 8));
}
