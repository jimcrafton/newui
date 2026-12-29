#pragma once

#include <blend2d/blend2d.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace newui {

    // The pixels of an image file's bytes (its first frame), ready to draw as sRGB: a colour profile in the file is converted, and the picture is
    // turned as its EXIF orientation says. `out` is BL_FORMAT_PRGB32. False, with `error` said when given, for bytes that are no picture this
    // system can read. May be called on any thread.
    // Windows reads what WIC has codecs for (PNG, JPEG, WebP, TIFF, BMP, GIF ...), the Mac what ImageIO has; Linux reads what Blend2D does (PNG,
    // JPEG, BMP, QOI) and leaves colour profiles unconverted.
    bool decodeImage(const void* data, std::size_t size, BLImage& out, std::string* error = nullptr);

    // The inks of a CMYK picture's bytes (a JPEG or TIFF for print), 4 bytes a pixel: cyan, magenta, yellow, black, from 0 for none to 255. Not
    // turned and not converted. False for a picture in other colours, and always on Linux. May be called on any thread.
    bool decodeInks(const void* data, std::size_t size, std::vector<std::uint8_t>& inks, int& width, int& height);

    // The EXIF orientation (1 to 8) in a JPEG's bytes; 1 when there is none.
    int jpegOrientation(const void* data, std::size_t size);

    // `image` (32 bits a pixel) turned and mirrored so that a picture stored with this EXIF orientation is upright; the same image for 1 or
    // a number that is no orientation.
    BLImage uprightImage(const BLImage& image, int orientation);

}
