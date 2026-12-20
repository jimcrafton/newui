#pragma once

// Internal to src/macos: the part of a macOS PresentSurface that every kind shares. Blend2D draws straight into the memory of an
// IOSurface (image() wraps it); three surfaces take turns, and each remembers which part of it is behind the newest frame so that only that
// part is copied when it becomes the drawing target again (RepaintMode::Dirty needs the rest of image() to be the last frame).
// What differs between kinds is how a finished frame gets to the screen: show().
//
// The including file must be Objective-C++.

#include "newui/presentsurface.h"

#import <IOSurface/IOSurface.h>

#include <cstdint>

namespace newui::detail {

    class IOSurfacePresentSurface : public PresentSurface {
    public:
        // A subclass releases what it holds in its own destructor, then calls release() here via ~IOSurfacePresentSurface().
        ~IOSurfacePresentSurface() override;

        PresentBackend backend() const override { return PresentBackend::Memory; }

        bool resize(int width, int height, BLFormat format) override;
        void release() override;
        bool isValid() const override;
        BLImage& image() override { return image_; }

        // Finishes the frame drawn into image(): unlocks its surface, show()s it, then makes another surface the drawing target
        // (waiting until nothing reads it, and bringing it up to date) and points image() at that.
        void present(const newui::Rect& dirty) override;

        void paint(NativeDeviceContextHandle, const newui::Rect&) override {}

    protected:
        // `surface` holds the newest frame and is no longer written to. It stays valid until it is the drawing target again,
        // after waitUntilUnused(surface). Called on the thread that called present().
        virtual void show(IOSurfaceRef surface) = 0;

        // `surface` is about to be drawn into again: block until nothing (the GPU, say) is still reading it. Default: nothing reads it.
        virtual void waitUntilUnused(IOSurfaceRef surface) { (void)surface; }

        // The surfaces are about to be freed (resize() or release()): drop everything that refers to them.
        virtual void surfacesReleasing() {}

        // The surface that holds the newest frame shown; null before the first present().
        IOSurfaceRef newestSurface() const;

        int width() const { return width_; }
        int height() const { return height_; }
        BLFormat format() const { return format_; }

    private:
        static constexpr int kBuffers = 3;

        struct Box {
            int left = 0, top = 0, right = 0, bottom = 0;
            bool empty() const { return right <= left || bottom <= top; }
            void unite(const Box& other);
        };

        struct Buffer {
            IOSurfaceRef surface = nullptr;
            void* base = nullptr;        // only valid while locked
            size_t stride = 0;
            bool locked = false;
            Box stale;                   // what differs from the newest frame
            uint64_t presentedAt = 0;    // 0: never shown
        };

        bool create(Buffer& buffer, int width, int height);
        bool lockBack();
        void catchUp(Buffer& target, const Buffer& newest);

        Buffer buffers_[kBuffers];
        int back_ = -1;    // being drawn into (locked, wrapped by image_)
        int front_ = -1;   // the newest frame, last shown
        int width_ = 0;
        int height_ = 0;
        BLFormat format_ = BL_FORMAT_PRGB32;
        uint64_t presentCount_ = 0;
        BLImage image_;
    };

}
