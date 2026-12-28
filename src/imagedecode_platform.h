#pragma once

#include <blend2d/blend2d.h>

#include <cstddef>

namespace newui::detail {

    // The system's own codecs: the first frame as sRGB in BL_FORMAT_PRGB32, not turned; `orientation` is what its EXIF says. False when
    // they cannot read it (always on Linux), and then Blend2D's codecs try.
    bool decodeImageNative(const void* data, std::size_t size, BLImage& out, int& orientation);

}
