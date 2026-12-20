// The macOS PresentSurface. Blend2D renders straight into the memory of an IOSurface, and present() hands that surface to the view's
// layer as its contents: no copy per frame (macos-ios-port-plan.md 4.2).
//
// Three surfaces take turns. The window server may still be reading the one it was last given while the next frame is drawn, so a frame
// is never drawn into the surface just presented, nor into one that IOSurfaceIsInUse(). RootView repaints only a dirty rectangle and
// relies on the rest of image() being the last frame, so each surface remembers the part of it that is out of date (the union of the
// dirty rectangles presented since it was last drawn into) and that part alone is copied from the newest frame when the surface
// becomes the drawing target again.
//
// The old way (a CGImage over a copy of the buffer) is still here as detail::setLayerImage(), which popup windows use.
#include "newui/presentsurface.h"

#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <IOSurface/IOSurface.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace newui {

    namespace detail {

        CGImageRef createCGImage(const BLImage& image) {
            BLImageData data;
            if (image.get_data(&data) != BL_SUCCESS || data.stride <= 0) {
                return nullptr;
            }
            CFDataRef pixels = CFDataCreate(kCFAllocatorDefault, static_cast<const UInt8*>(data.pixel_data),
                                            CFIndex(data.stride) * data.size.h);
            CGDataProviderRef provider = CGDataProviderCreateWithCFData(pixels);
            CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
            const CGBitmapInfo info = kCGBitmapByteOrder32Little |
                (data.format == BL_FORMAT_PRGB32 ? kCGImageAlphaPremultipliedFirst : kCGImageAlphaNoneSkipFirst);
            CGImageRef result = CGImageCreate(size_t(data.size.w), size_t(data.size.h), 8, 32, size_t(data.stride),
                                              space, info, provider, nullptr, false, kCGRenderingIntentDefault);
            CGColorSpaceRelease(space);
            CGDataProviderRelease(provider);
            CFRelease(pixels);
            return result;
        }

        void setLayerImage(NSView* view, const BLImage& image) {
            CGImageRef frame = createCGImage(image);
            if (frame == nullptr) {
                return;
            }

            [CATransaction begin];
            [CATransaction setDisableActions:YES];  // no cross-fade between frames
            view.layer.contents = (__bridge id)frame;
            [CATransaction commit];

            CGImageRelease(frame);
        }

    }

    namespace {

        // kCVPixelFormatType_32BGRA ('BGRA') without pulling in CoreVideo: bytes B, G, R, A, which as a little-endian 32-bit word is Blend2D's
        // PRGB32 / XRGB32.
        constexpr uint32_t kPixelFormatBGRA = 0x42475241;

        // A pixel box [left, right) x [top, bottom); empty when right <= left or bottom <= top.
        struct Box {
            int left = 0, top = 0, right = 0, bottom = 0;
            bool empty() const { return right <= left || bottom <= top; }
            void unite(const Box& other) {
                if (other.empty()) {
                    return;
                }
                if (empty()) {
                    *this = other;
                    return;
                }
                left = std::min(left, other.left);
                top = std::min(top, other.top);
                right = std::max(right, other.right);
                bottom = std::max(bottom, other.bottom);
            }
        };

        class IOSurfacePresentSurface : public PresentSurface {
        public:
            ~IOSurfacePresentSurface() override { release(); }

            PresentBackend backend() const override { return PresentBackend::Memory; }

            bool resize(int width, int height, BLFormat format) override {
                release();
                if (width <= 0 || height <= 0) {
                    return false;
                }
                for (Buffer& buffer : buffers_) {
                    if (!create(buffer, width, height)) {
                        release();
                        return false;
                    }
                }
                width_ = width;
                height_ = height;
                format_ = format;
                back_ = 0;
                front_ = -1;
                if (!lockBack()) {
                    release();
                    return false;
                }
                return true;
            }

            void release() override {
                image_.reset();   // before the memory it points into goes away
                for (Buffer& buffer : buffers_) {
                    if (buffer.locked) {
                        IOSurfaceUnlock(buffer.surface, 0, nullptr);
                    }
                    if (buffer.surface != nullptr) {
                        CFRelease(buffer.surface);
                    }
                    buffer = Buffer();
                }
                back_ = front_ = -1;
                width_ = height_ = 0;
            }

            bool isValid() const override { return back_ >= 0 && !image_.is_empty(); }
            BLImage& image() override { return image_; }

            void present(const newui::Rect& dirty) override {
                if (!isValid() || window() == nullptr) {
                    return;
                }
                Buffer& drawn = buffers_[back_];

                // Done writing: the contents must be flushed before anyone else reads them.
                image_.reset();
                IOSurfaceUnlock(drawn.surface, 0, nullptr);
                drawn.locked = false;

                NSView* view = (__bridge NSView*)window();
                [CATransaction begin];
                [CATransaction setDisableActions:YES];  // no cross-fade between frames
                view.layer.opaque = format_ == BL_FORMAT_XRGB32;   // the X byte is not alpha
                view.layer.contents = (__bridge id)drawn.surface;
                [CATransaction commit];

                // Every other surface is now behind by this frame's dirty rectangle; this one is current.
                Box box;
                box.left = std::max(0, int(std::floor(dirty.left())));
                box.top = std::max(0, int(std::floor(dirty.top())));
                box.right = std::min(width_, int(std::ceil(dirty.left() + dirty.width())));
                box.bottom = std::min(height_, int(std::ceil(dirty.top() + dirty.height())));
                for (Buffer& other : buffers_) {
                    if (&other != &drawn) {
                        other.stale.unite(box);
                    }
                }
                drawn.stale = Box();
                drawn.presentedAt = ++presentCount_;
                front_ = back_;

                // The next surface to draw into: not the one just shown; of the rest one the window server is done with, the longest idle first.
                int next = -1;
                for (int i = 0; i < kBuffers; ++i) {
                    if (i == front_) {
                        continue;
                    }
                    const bool busy = IOSurfaceIsInUse(buffers_[i].surface);
                    const bool nextBusy = next >= 0 && IOSurfaceIsInUse(buffers_[next].surface);
                    if (next < 0 || (nextBusy && !busy) || (nextBusy == busy && buffers_[i].presentedAt < buffers_[next].presentedAt)) {
                        next = i;
                    }
                }
                back_ = next;
                if (!lockBack()) {
                    release();
                    return;
                }
                catchUp(buffers_[back_], buffers_[front_]);
            }

            void paint(NativeDeviceContextHandle, const newui::Rect&) override {}

        private:
            static constexpr int kBuffers = 3;

            struct Buffer {
                IOSurfaceRef surface = nullptr;
                void* base = nullptr;        // only valid while locked
                size_t stride = 0;
                bool locked = false;
                Box stale;                   // what differs from the newest frame
                uint64_t presentedAt = 0;    // 0: never shown
            };

            bool create(Buffer& buffer, int width, int height) {
                NSDictionary* properties = @{
                    (__bridge NSString*)kIOSurfaceWidth: @(width),
                    (__bridge NSString*)kIOSurfaceHeight: @(height),
                    (__bridge NSString*)kIOSurfaceBytesPerElement: @4,
                    (__bridge NSString*)kIOSurfacePixelFormat: @(kPixelFormatBGRA),
                };
                buffer.surface = IOSurfaceCreate((__bridge CFDictionaryRef)properties);
                if (buffer.surface == nullptr) {
                    return false;
                }
                buffer.stride = IOSurfaceGetBytesPerRow(buffer.surface);
                // Tagged sRGB, as the CGImage path was, so colors are not reinterpreted in the display's space.
                CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                if (space != nullptr) {
                    if (CFPropertyListRef list = CGColorSpaceCopyPropertyList(space)) {
                        IOSurfaceSetValue(buffer.surface, kIOSurfaceColorSpace, list);
                        CFRelease(list);
                    }
                    CGColorSpaceRelease(space);
                }
                // A new surface is transparent black (resize() promises it), whatever the system hands out.
                if (IOSurfaceLock(buffer.surface, 0, nullptr) != kIOReturnSuccess) {
                    return false;
                }
                std::memset(IOSurfaceGetBaseAddress(buffer.surface), 0, buffer.stride * size_t(height));
                IOSurfaceUnlock(buffer.surface, 0, nullptr);
                return true;
            }

            // Locks the back surface for writing and wraps its memory in image_.
            bool lockBack() {
                Buffer& buffer = buffers_[back_];
                if (IOSurfaceLock(buffer.surface, 0, nullptr) != kIOReturnSuccess) {
                    return false;
                }
                buffer.locked = true;
                buffer.base = IOSurfaceGetBaseAddress(buffer.surface);
                return image_.create_from_data(width_, height_, format_, buffer.base, intptr_t(buffer.stride), BL_DATA_ACCESS_RW) == BL_SUCCESS;
            }

            // Copies what `target` is behind by from the newest frame, so the whole surface is that frame again.
            void catchUp(Buffer& target, const Buffer& newest) {
                if (target.stale.empty() || !target.locked) {
                    target.stale = Box();
                    return;
                }
                if (IOSurfaceLock(newest.surface, kIOSurfaceLockReadOnly, nullptr) == kIOReturnSuccess) {
                    const auto* from = static_cast<const uint8_t*>(IOSurfaceGetBaseAddress(newest.surface));
                    auto* to = static_cast<uint8_t*>(target.base);
                    const size_t bytes = size_t(target.stale.right - target.stale.left) * 4;
                    for (int y = target.stale.top; y < target.stale.bottom; ++y) {
                        std::memcpy(to + size_t(y) * target.stride + size_t(target.stale.left) * 4,
                                    from + size_t(y) * newest.stride + size_t(target.stale.left) * 4, bytes);
                    }
                    IOSurfaceUnlock(newest.surface, kIOSurfaceLockReadOnly, nullptr);
                }
                target.stale = Box();
            }

            Buffer buffers_[kBuffers];
            int back_ = -1;    // being drawn into (locked, wrapped by image_)
            int front_ = -1;   // the newest frame, last handed to the layer
            int width_ = 0;
            int height_ = 0;
            BLFormat format_ = BL_FORMAT_PRGB32;
            uint64_t presentCount_ = 0;
            BLImage image_;
        };

    }

    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend) {
        return std::make_unique<IOSurfacePresentSurface>();
    }

}
