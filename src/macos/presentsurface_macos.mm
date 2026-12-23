// The macOS PresentSurface factory, and the plain kind: the newest frame becomes the view's layer contents (LayerPresentSurface). The IOSurfaces
// Blend2D draws into and the dirty-rectangle bookkeeping are shared with the Metal kind: iosurfacepresentsurface.h.
//
// The old way (a CGImage over a copy of the buffer) is still here as detail::setLayerImage(), which popup windows use.
#include "newui/presentsurface.h"

#include "iosurfacepresentsurface.h"
#include "macaccess.h"
#include "newui/metalpresentsurface.h"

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

        // Hands the newest frame to the view's layer as its contents: the window server composites the IOSurface itself.
        class LayerPresentSurface : public detail::IOSurfacePresentSurface {
        public:
            ~LayerPresentSurface() override = default;

        protected:
            void show(IOSurfaceRef surface) override {
                NSView* view = (__bridge NSView*)window();
                [CATransaction begin];
                [CATransaction setDisableActions:YES];  // no cross-fade between frames
                view.layer.opaque = format() == BL_FORMAT_XRGB32;   // the X byte is not alpha
                view.layer.contents = (__bridge id)surface;
                [CATransaction commit];
            }
        };

    }

    std::unique_ptr<PresentSurface> createPresentSurface(PresentBackend backend) {
        if (backend == PresentBackend::Metal) {
            return std::make_unique<MetalPresentSurface>();   // falls back to the layer contents by itself
        }
        return std::make_unique<LayerPresentSurface>();
    }

}
