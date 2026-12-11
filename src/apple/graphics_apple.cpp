// gfx::Image's Apple backing: Blend2D owns the pixels, and there is no device context.
// TODO(macport): back it with a CGBitmapContext if a CoreGraphics caller needs one.
#include "newui/graphics.h"

#include <cstring>

namespace newui::gfx {

    bool Image::createDibBackedImage(int width, int height, const void* copySrc, intptr_t copySrcStride) {
        if (width <= 0 || height <= 0 || image_.create(width, height, BL_FORMAT_PRGB32) != BL_SUCCESS) {
            return false;
        }
        BLImageData data;
        if (image_.make_mutable(&data) != BL_SUCCESS) {
            image_.reset();
            return false;
        }

        const size_t rowBytes = size_t(width) * 4;
        for (int y = 0; y < height; ++y) {
            uint8_t* dst = static_cast<uint8_t*>(data.pixel_data) + intptr_t(y) * data.stride;
            if (copySrc != nullptr) {
                std::memcpy(dst, static_cast<const uint8_t*>(copySrc) + intptr_t(y) * copySrcStride, rowBytes);
            } else {
                std::memset(dst, 0, rowBytes);
            }
        }
        return true;
    }

    void Image::releaseGdiResources() {
        image_.reset();
    }

    NativeDeviceContextHandle Image::memDC() {
        return nullptr;
    }

}
