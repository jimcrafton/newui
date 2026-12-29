#include "newui/imagedecode.h"

#include "imagedecode_platform.h"

#include <cstring>

namespace newui {

    int jpegOrientation(const void* data, std::size_t size) {
        const auto* bytes = static_cast<const std::uint8_t*>(data);
        if (bytes == nullptr || size < 4 || bytes[0] != 0xFF || bytes[1] != 0xD8) {
            return 1;
        }
        std::size_t at = 2;
        while (at + 4 <= size && bytes[at] == 0xFF) {
            const std::uint8_t marker = bytes[at + 1];
            if (marker == 0xFF) {
                ++at;
                continue;
            }
            if (marker == 0xDA || marker == 0xD9) {
                break;   // the pixels, or the end
            }
            const std::size_t length = (std::size_t(bytes[at + 2]) << 8) | bytes[at + 3];
            if (length < 2 || at + 2 + length > size) {
                break;
            }
            const std::uint8_t* part = bytes + at + 4;
            const std::size_t count = length - 2;
            at += 2 + length;
            if (marker != 0xE1 || count < 14 || std::memcmp(part, "Exif\0\0", 6) != 0) {
                continue;
            }
            const std::uint8_t* tiff = part + 6;
            const std::size_t room = count - 6;
            const bool little = tiff[0] == 'I';
            const auto two = [&](std::size_t i) { return little ? std::uint32_t(tiff[i] | (tiff[i + 1] << 8)) : std::uint32_t((tiff[i] << 8) | tiff[i + 1]); };
            const auto four = [&](std::size_t i) { return little ? two(i) | (two(i + 2) << 16) : (two(i) << 16) | two(i + 2); };
            const std::size_t first = four(4);
            if (two(2) != 42 || first > room - 2) {
                return 1;
            }
            const std::size_t entries = two(first);
            for (std::size_t i = 0; i < entries && first + 2 + (i + 1) * 12 <= room; ++i) {
                const std::size_t entry = first + 2 + i * 12;
                if (two(entry) == 0x0112) {
                    const std::uint32_t value = two(entry + 8);
                    return value >= 1 && value <= 8 ? int(value) : 1;
                }
            }
            return 1;
        }
        return 1;
    }

    BLImage uprightImage(const BLImage& image, int orientation) {
        BLImageData from;
        if (orientation <= 1 || orientation > 8 || image.depth() != 32 || image.get_data(&from) != BL_SUCCESS) {
            return image;
        }
        const int w = from.size.w, h = from.size.h;
        const bool swapped = orientation >= 5;
        BLImage turned(swapped ? h : w, swapped ? w : h, image.format());
        BLImageData to;
        if (turned.make_mutable(&to) != BL_SUCCESS) {
            return image;
        }
        for (int y = 0; y < h; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(from.pixel_data) + std::intptr_t(y) * from.stride);
            for (int x = 0; x < w; ++x) {
                int tx = x, ty = y;
                switch (orientation) {
                    case 2: tx = w - 1 - x; break;
                    case 3: tx = w - 1 - x; ty = h - 1 - y; break;
                    case 4: ty = h - 1 - y; break;
                    case 5: tx = y; ty = x; break;
                    case 6: tx = h - 1 - y; ty = x; break;
                    case 7: tx = h - 1 - y; ty = w - 1 - x; break;
                    default: tx = y; ty = w - 1 - x; break;
                }
                reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(to.pixel_data) + std::intptr_t(ty) * to.stride)[tx] = row[x];
            }
        }
        return turned;
    }

    bool decodeImage(const void* data, std::size_t size, BLImage& out, std::string* error) {
        const auto fail = [error](const char* why) {
            if (error != nullptr) {
                *error = why;
            }
            return false;
        };
        if (data == nullptr || size == 0) {
            return fail("the file is empty");
        }
        int orientation = 1;
        BLImage image;
        if (!detail::decodeImageNative(data, size, image, orientation)) {
            image.reset();
            orientation = jpegOrientation(data, size);
            if (image.read_from_data(data, size) != BL_SUCCESS) {
                return fail("the file is not an image this system can read");
            }
        }
        if (image.width() <= 0 || image.height() <= 0) {
            return fail("the image is empty");
        }
        if (image.format() != BL_FORMAT_PRGB32 && image.convert(BL_FORMAT_PRGB32) != BL_SUCCESS) {
            return fail("the image could not be converted");
        }
        out = uprightImage(image, orientation);
        return true;
    }

    bool decodeInks(const void* data, std::size_t size, std::vector<std::uint8_t>& inks, int& width, int& height) {
        return data != nullptr && size > 0 && detail::decodeInksNative(data, size, inks, width, height);
    }

}
