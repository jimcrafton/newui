// The shared half of the macOS PresentSurfaces: the three IOSurfaces Blend2D draws into. See iosurfacepresentsurface.h.
#include "iosurfacepresentsurface.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <cmath>
#include <cstring>

namespace newui::detail {

    namespace {
        // kCVPixelFormatType_32BGRA ('BGRA') without pulling in CoreVideo: bytes B, G, R, A, which as a little-endian 32-bit word is
        // Blend2D's PRGB32 / XRGB32.
        constexpr uint32_t kPixelFormatBGRA = 0x42475241;
    }

    void IOSurfacePresentSurface::Box::unite(const Box& other) {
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

    IOSurfacePresentSurface::~IOSurfacePresentSurface() {
        IOSurfacePresentSurface::release();
    }

    bool IOSurfacePresentSurface::resize(int width, int height, BLFormat format) {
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

    void IOSurfacePresentSurface::release() {
        surfacesReleasing();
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

    bool IOSurfacePresentSurface::isValid() const {
        return back_ >= 0 && !image_.is_empty();
    }

    IOSurfaceRef IOSurfacePresentSurface::newestSurface() const {
        return front_ >= 0 ? buffers_[front_].surface : nullptr;
    }

    void IOSurfacePresentSurface::present(const newui::Rect& dirty) {
        if (!isValid() || window() == nullptr) {
            return;
        }
        Buffer& drawn = buffers_[back_];

        // Done writing: the contents must be flushed before anyone else reads them.
        image_.reset();
        IOSurfaceUnlock(drawn.surface, 0, nullptr);
        drawn.locked = false;

        show(drawn.surface);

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
        waitUntilUnused(buffers_[back_].surface);
        if (!lockBack()) {
            release();
            return;
        }
        catchUp(buffers_[back_], buffers_[front_]);
    }

    bool IOSurfacePresentSurface::create(Buffer& buffer, int width, int height) {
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
    bool IOSurfacePresentSurface::lockBack() {
        Buffer& buffer = buffers_[back_];
        if (IOSurfaceLock(buffer.surface, 0, nullptr) != kIOReturnSuccess) {
            return false;
        }
        buffer.locked = true;
        buffer.base = IOSurfaceGetBaseAddress(buffer.surface);
        return image_.create_from_data(width_, height_, format_, buffer.base, intptr_t(buffer.stride), BL_DATA_ACCESS_RW) == BL_SUCCESS;
    }

    // Copies what `target` is behind by from the newest frame, so the whole surface is that frame again.
    void IOSurfacePresentSurface::catchUp(Buffer& target, const Buffer& newest) {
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

}
