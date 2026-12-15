// The macOS PresentSurface: Blend2D renders into a plain buffer, and present() hands the view's layer a CGImage copy of it.
// TODO(macport): IOSurface-backed double buffering (macos-ios-port-plan.md 4.2) instead of a full copy per frame.
#include "newui/presentsurface.h"

#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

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

        class LayerPresentSurface : public PresentSurface {
        public:
            PresentBackend backend() const override { return PresentBackend::Memory; }

            bool resize(int width, int height, BLFormat format) override {
                image_.reset();
                if (width <= 0 || height <= 0 || image_.create(width, height, format) != BL_SUCCESS) {
                    return false;
                }
                // create() leaves the pixels undefined; resize() promises transparent black.
                BLImageData data;
                image_.make_mutable(&data);
                std::memset(data.pixel_data, 0, size_t(data.stride) * size_t(height));
                return true;
            }

            void release() override { image_.reset(); }
            bool isValid() const override { return !image_.is_empty(); }
            BLImage& image() override { return image_; }

            // The whole buffer whatever the dirty rect: a layer's contents are replaced, not patched.
            void present(const newui::Rect&) override {
                if (window() == nullptr || !isValid()) {
                    return;
                }
                detail::setLayerImage((__bridge NSView*)window(), image_);
            }

            void paint(NativeDeviceContextHandle, const newui::Rect&) override {}

        private:
            BLImage image_;
        };

    }

    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend) {
        return std::make_unique<LayerPresentSurface>();
    }

}
