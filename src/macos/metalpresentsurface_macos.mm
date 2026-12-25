// MetalPresentSurface (include/newui/metalpresentsurface.h): the IOSurface frames of iosurfacepresentsurface.h shown through a
// CAMetalLayer. Each IOSurface is also a MTLTexture, so Blend2D's CPU pixels reach the GPU without a copy; the GPU blits the newest frame
// into the layer's next drawable.
#include "newui/metalpresentsurface.h"

#include "iosurfacepresentsurface.h"

#import <AppKit/AppKit.h>
#import <Metal/Metal.h>
#import <QuartzCore/QuartzCore.h>

#include <atomic>
#include <utility>
#include <vector>

namespace newui {

    struct MetalPresentSurface::Impl final : public detail::IOSurfacePresentSurface {
        ~Impl() override {
            IOSurfacePresentSurface::release();   // while this class is still whole: it waits for the GPU through surfacesReleasing()
            detachLayer();
        }

        PresentBackend backend() const override { return gpuActive ? PresentBackend::Metal : PresentBackend::Memory; }

        // The layer and the device outlive a resize() (they do not depend on the size); only the surfaces and their textures go.

        IOSurfaceRef newest() const { return newestSurface(); }

        // ---- the GPU objects ----

        // Created the first time there is a window. False (with fallbackReason set) when Metal cannot be used, now or for good.
        bool ensureGpu(NSView* view) {
            if (gpuActive && hostLayer == view.layer) {
                return true;
            }
            if (gpuActive) {
                detachLayer();   // the window was given another view: the layer goes with it
            }
            if (!fallbackReason.empty()) {
                return false;
            }
            device = MTLCreateSystemDefaultDevice();
            if (device == nil) {
                fallBack("no Metal device");
                return false;
            }
            if (!device.hasUnifiedMemory) {
                // An IOSurface-backed texture on a discrete GPU would be Managed and need didModifyRange-style synchronisation.
                fallBack("the GPU has no unified memory");
                return false;
            }
            queue = [device newCommandQueue];
            if (queue == nil || view.layer == nil) {
                fallBack("no command queue or no layer to attach to");
                return false;
            }
            layer = [CAMetalLayer layer];
            layer.device = device;
            layer.pixelFormat = MTLPixelFormatBGRA8Unorm;   // the IOSurfaces' byte order
            layer.framebufferOnly = NO;                    // the drawable is a blit target, and the app's pass may sample it
            CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            layer.colorspace = space;
            CGColorSpaceRelease(space);
            layer.autoresizingMask = kCALayerWidthSizable | kCALayerHeightSizable;
            hostLayer = view.layer;
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            layer.frame = hostLayer.bounds;
            hostLayer.contents = nil;
            [hostLayer addSublayer:layer];
            [CATransaction commit];
            gpuActive = true;
            if (MetalPresentSurface::loggingEnabled()) {
                NSLog(@"newui: presenting with Metal (%@)", device.name);
            }
            return true;
        }

        void fallBack(const std::string& reason) {
            fallbackReason = reason;
            gpuActive = false;
            detachLayer();
            textures.clear();
            queue = nil;
            device = nil;
            if (MetalPresentSurface::loggingEnabled()) {
                NSLog(@"newui: Metal present unavailable (%s); presenting through the layer", reason.c_str());
            }
        }

        void detachLayer() {
            if (layer != nil) {
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                [layer removeFromSuperlayer];
                [CATransaction commit];
                layer = nil;
            }
            hostLayer = nil;
            gpuActive = false;
        }

        id<MTLTexture> textureFor(IOSurfaceRef surface) {
            for (auto& entry : textures) {
                if (entry.first == surface) {
                    return entry.second;
                }
            }
            MTLTextureDescriptor* descriptor = [MTLTextureDescriptor texture2DDescriptorWithPixelFormat:MTLPixelFormatBGRA8Unorm
                                                                                                    width:size_t(width())
                                                                                                   height:size_t(height())
                                                                                                mipmapped:NO];
            descriptor.usage = MTLTextureUsageShaderRead;
            descriptor.storageMode = MTLStorageModeShared;
            id<MTLTexture> texture = [device newTextureWithDescriptor:descriptor iosurface:surface plane:0];
            if (texture != nil) {
                textures.emplace_back(surface, texture);
            }
            return texture;
        }

        // ---- frames ----

        void show(IOSurfaceRef surface) override {
            NSView* view = (__bridge NSView*)window();
            if (ensureGpu(view) && encodeFrame(surface)) {
                return;
            }
            if (!gpuActive) {
                // Not (or no longer) on the GPU: the layer shows the surface itself, as PresentBackend::Memory does.
                [CATransaction begin];
                [CATransaction setDisableActions:YES];
                view.layer.opaque = format() == BL_FORMAT_XRGB32;
                view.layer.contents = (__bridge id)surface;
                [CATransaction commit];
            }
        }

        // The GPU blits `surface` into the next drawable, the app's pass draws on top, and the drawable is presented. False if there is no
        // drawable to be had (the frame is dropped; the next present() starts from the same newest frame).
        bool encodeFrame(IOSurfaceRef surface) {
            id<MTLTexture> source = textureFor(surface);
            if (source == nil) {
                fallBack("a texture could not be made over an IOSurface");
                return false;
            }
            [CATransaction begin];
            [CATransaction setDisableActions:YES];
            const CGSize pixels = CGSizeMake(width(), height());
            if (!CGSizeEqualToSize(layer.drawableSize, pixels)) {
                layer.drawableSize = pixels;
            }
            layer.opaque = format() == BL_FORMAT_XRGB32;
            layer.contentsScale = hostLayer.contentsScale;
            [CATransaction commit];

            id<CAMetalDrawable> drawable = [layer nextDrawable];
            if (drawable == nil) {
                return false;
            }
            id<MTLCommandBuffer> commands = [queue commandBuffer];
            id<MTLBlitCommandEncoder> blit = [commands blitCommandEncoder];
            [blit copyFromTexture:source
                      sourceSlice:0
                      sourceLevel:0
                     sourceOrigin:MTLOriginMake(0, 0, 0)
                       sourceSize:MTLSizeMake(size_t(width()), size_t(height()), 1)
                        toTexture:drawable.texture
                 destinationSlice:0
                 destinationLevel:0
                destinationOrigin:MTLOriginMake(0, 0, 0)];
            [blit endEncoding];

            if (pass) {
                GpuFrame frame;
                frame.device = (__bridge void*)device;
                frame.commandBuffer = (__bridge void*)commands;
                frame.drawableTexture = (__bridge void*)drawable.texture;
                frame.width = width();
                frame.height = height();
                pass(frame);
            }
            [commands presentDrawable:drawable];
            [commands commit];
            pending.emplace_back(surface, commands);
            return true;
        }

        // The GPU may still be reading `surface` (a command buffer that blits it); it can be written again only when that is done.
        void waitUntilUnused(IOSurfaceRef surface) override {
            for (auto it = pending.begin(); it != pending.end();) {
                if (it->first == surface) {
                    [it->second waitUntilCompleted];
                    it = pending.erase(it);
                } else if (it->second.status >= MTLCommandBufferStatusCompleted) {
                    it = pending.erase(it);
                } else {
                    ++it;
                }
            }
        }

        void surfacesReleasing() override {
            for (auto& entry : pending) {
                [entry.second waitUntilCompleted];   // nothing may read the surfaces once they are freed
            }
            pending.clear();
            textures.clear();
        }

        bool gpuActive = false;
        std::string fallbackReason;
        id<MTLDevice> device = nil;
        id<MTLCommandQueue> queue = nil;
        CAMetalLayer* layer = nil;
        CALayer* hostLayer = nil;
        std::vector<std::pair<IOSurfaceRef, id<MTLTexture>>> textures;
        std::vector<std::pair<IOSurfaceRef, id<MTLCommandBuffer>>> pending;
        GpuPass pass;
    };

    namespace {
        std::atomic<bool> g_metalLogging{ true };
    }

    void MetalPresentSurface::setLoggingEnabled(bool enabled) { g_metalLogging = enabled; }
    bool MetalPresentSurface::loggingEnabled() { return g_metalLogging; }

    MetalPresentSurface::MetalPresentSurface() : impl_(std::make_unique<Impl>()) {}
    MetalPresentSurface::~MetalPresentSurface() = default;

    PresentBackend MetalPresentSurface::backend() const { return impl_->backend(); }

    bool MetalPresentSurface::resize(int width, int height, BLFormat format) { return impl_->resize(width, height, format); }
    void MetalPresentSurface::release() { impl_->release(); }
    bool MetalPresentSurface::isValid() const { return impl_->isValid(); }
    BLImage& MetalPresentSurface::image() { return impl_->image(); }

    void MetalPresentSurface::present(const newui::Rect& dirty) {
        impl_->setWindow(window());   // the base class keeps the window; this wrapper's own copy is the one RootView sets
        impl_->present(dirty);
    }

    void MetalPresentSurface::paint(NativeDeviceContextHandle hdc, const newui::Rect& paintRect) { impl_->paint(hdc, paintRect); }

    const std::string& MetalPresentSurface::fallbackReason() const { return impl_->fallbackReason; }

    void MetalPresentSurface::setGpuPass(GpuPass pass) { impl_->pass = std::move(pass); }

    bool MetalPresentSurface::presentAgain() {
        IOSurfaceRef newest = impl_->newest();
        if (newest == nullptr || !impl_->gpuActive) {
            return false;
        }
        return impl_->encodeFrame(newest);
    }

    void* MetalPresentSurface::device() const { return (__bridge void*)impl_->device; }
    void* MetalPresentSurface::commandQueue() const { return (__bridge void*)impl_->queue; }
    void* MetalPresentSurface::metalLayer() const { return (__bridge void*)impl_->layer; }

}
