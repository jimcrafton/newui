// The Mac and iOS half of decodeImage: ImageIO reads the file, and drawing it into an sRGB bitmap converts its colours.
#include "../imagedecode_platform.h"

#include <CoreGraphics/CoreGraphics.h>
#include <ImageIO/ImageIO.h>

namespace newui::detail {

    bool decodeImageNative(const void* data, std::size_t size, BLImage& out, int& orientation) {
        CFDataRef bytes = CFDataCreateWithBytesNoCopy(nullptr, static_cast<const UInt8*>(data), CFIndex(size), kCFAllocatorNull);
        CGImageSourceRef source = bytes != nullptr ? CGImageSourceCreateWithData(bytes, nullptr) : nullptr;
        CGImageRef picture = source != nullptr ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
        bool done = false;
        if (picture != nullptr) {
            const std::size_t width = CGImageGetWidth(picture), height = CGImageGetHeight(picture);
            BLImageData pixels;
            if (width > 0 && height > 0 && width <= BL_RUNTIME_MAX_IMAGE_SIZE && height <= BL_RUNTIME_MAX_IMAGE_SIZE &&
                out.create(int(width), int(height), BL_FORMAT_PRGB32) == BL_SUCCESS && out.make_mutable(&pixels) == BL_SUCCESS) {
                CGColorSpaceRef space = CGColorSpaceCreateWithName(kCGColorSpaceSRGB);
                CGContextRef context = CGBitmapContextCreate(pixels.pixel_data, width, height, 8, std::size_t(pixels.stride), space,
                                                             CGBitmapInfo(kCGImageAlphaPremultipliedFirst) | CGBitmapInfo(kCGBitmapByteOrder32Little));
                if (context != nullptr) {
                    const CGRect all = CGRectMake(0.0, 0.0, CGFloat(width), CGFloat(height));
                    CGContextClearRect(context, all);
                    CGContextSetBlendMode(context, kCGBlendModeCopy);
                    CGContextDrawImage(context, all, picture);
                    CGContextRelease(context);
                    done = true;
                }
                CGColorSpaceRelease(space);
            }
            if (CFDictionaryRef facts = CGImageSourceCopyPropertiesAtIndex(source, 0, nullptr)) {
                const auto* turned = static_cast<CFNumberRef>(CFDictionaryGetValue(facts, kCGImagePropertyOrientation));
                int value = 1;
                if (turned != nullptr && CFNumberGetValue(turned, kCFNumberIntType, &value)) {
                    orientation = value;
                }
                CFRelease(facts);
            }
            CGImageRelease(picture);
        }
        if (source != nullptr) {
            CFRelease(source);
        }
        if (bytes != nullptr) {
            CFRelease(bytes);
        }
        return done;
    }

    bool decodeInksNative(const void* data, std::size_t size, std::vector<std::uint8_t>& inks, int& width, int& height) {
        CFDataRef bytes = CFDataCreateWithBytesNoCopy(nullptr, static_cast<const UInt8*>(data), CFIndex(size), kCFAllocatorNull);
        CGImageSourceRef source = bytes != nullptr ? CGImageSourceCreateWithData(bytes, nullptr) : nullptr;
        CGImageRef picture = source != nullptr ? CGImageSourceCreateImageAtIndex(source, 0, nullptr) : nullptr;
        bool done = false;
        if (picture != nullptr) {
            CGColorSpaceRef space = CGImageGetColorSpace(picture);
            const std::size_t w = CGImageGetWidth(picture), h = CGImageGetHeight(picture);
            if (space != nullptr && CGColorSpaceGetModel(space) == kCGColorSpaceModelCMYK && w > 0 && h > 0 && w <= BL_RUNTIME_MAX_IMAGE_SIZE &&
                h <= BL_RUNTIME_MAX_IMAGE_SIZE) {
                inks.assign(w * h * 4, 0);
                // Into the picture's own colour space, so nothing is converted.
                CGContextRef context = CGBitmapContextCreate(inks.data(), w, h, 8, w * 4, space, CGBitmapInfo(kCGImageAlphaNone));
                if (context != nullptr) {
                    CGContextDrawImage(context, CGRectMake(0.0, 0.0, CGFloat(w), CGFloat(h)), picture);
                    CGContextRelease(context);
                    width = int(w);
                    height = int(h);
                    done = true;
                }
            }
            CGImageRelease(picture);
        }
        if (source != nullptr) {
            CFRelease(source);
        }
        if (bytes != nullptr) {
            CFRelease(bytes);
        }
        return done;
    }

}
