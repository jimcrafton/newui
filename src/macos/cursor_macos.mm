// The macOS half of Cursor: handle() is an NSCursor. A custom one is retained by the Cursor that built it; the system
// shapes are kept for the life of the process.
#include "newui/cursor.h"
#include "newui/bundle.h"
#include "newui/svgimage.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace {

    // macOS offers applications no wait, app-starting or help pointer (the spinning one is the system's), so those stay
    // the arrow.
    NSCursor* systemCursor(newui::CursorKind kind) {
        switch (kind) {
            case newui::CursorKind::IBeam: return NSCursor.IBeamCursor;
            case newui::CursorKind::Cross: return NSCursor.crosshairCursor;
            case newui::CursorKind::Hand: return NSCursor.pointingHandCursor;
            case newui::CursorKind::SizeNS: return NSCursor.resizeUpDownCursor;
            case newui::CursorKind::SizeWE: return NSCursor.resizeLeftRightCursor;
            case newui::CursorKind::SizeAll: return NSCursor.openHandCursor;
            case newui::CursorKind::No: return NSCursor.operationNotAllowedCursor;
            case newui::CursorKind::SizeNWSE:
            case newui::CursorKind::SizeNESW:
                if (@available(macOS 15.0, *)) {
                    const NSCursorFrameResizePosition corner = kind == newui::CursorKind::SizeNWSE
                        ? NSCursorFrameResizePositionTopLeft : NSCursorFrameResizePositionTopRight;
                    return [NSCursor frameResizeCursorFromPosition:corner inDirections:NSCursorFrameResizeDirectionsAll];
                }
                return NSCursor.arrowCursor;
            default: return NSCursor.arrowCursor;
        }
    }

    // As on Windows, an image of up to maxSize pixels each way; it is that many points on screen, the size it has there at
    // 100% scaling. points is for art rasterized at more than one pixel per point. Returns a retained NSCursor.
    newui::NativeCursorHandle createCursor(const BLImage& source, int hotspotX, int hotspotY, int maxSize, int pixelsPerPoint = 1) {
        BLImage image = source;
        if (image.format() != BL_FORMAT_PRGB32 && image.convert(BL_FORMAT_PRGB32) != BL_SUCCESS) {
            return nullptr;
        }
        const int width = image.width() / pixelsPerPoint;
        const int height = image.height() / pixelsPerPoint;
        if (width <= 0 || height <= 0 || width > maxSize || height > maxSize) {
            return nullptr;
        }
        @autoreleasepool {
            CGImageRef pixels = newui::detail::createCGImage(image);
            if (pixels == nullptr) {
                return nullptr;
            }
            NSImage* art = [[NSImage alloc] initWithCGImage:pixels size:NSMakeSize(width, height)];
            CGImageRelease(pixels);
            NSCursor* cursor = [[NSCursor alloc] initWithImage:art hotSpot:NSMakePoint(hotspotX, hotspotY)];
            return (void*)CFBridgingRetain(cursor);
        }
    }

    // The literal path if it exists, else the Bundle's Resources/Cursors/ one.
    newui::NativeCursorHandle loadCursor(const std::string& path, int hotspotX, int hotspotY, int maxSize) {
        std::string resolved = path;
        if (!std::filesystem::exists(resolved)) {
            resolved = newui::Bundle::instance().resourcePath("Cursors/" + path);
            if (resolved.empty() || !std::filesystem::exists(resolved)) {
                return nullptr;
            }
        }

        BLImage image;
        std::string extension = std::filesystem::path(resolved).extension().string();
        std::transform(extension.begin(), extension.end(), extension.begin(),
                       [](unsigned char c) { return char(std::tolower(c)); });
        if (extension == ".svg") {
            // Vector art: twice the pixels, for a sharp pointer on a Retina screen.
            if (!newui::renderSvgFile(resolved, maxSize * 2, maxSize * 2, image)) {
                return nullptr;
            }
            return createCursor(image, hotspotX, hotspotY, maxSize, 2);
        }
        if (image.read_from_file(resolved.c_str()) != BL_SUCCESS) {
            return nullptr;
        }
        return createCursor(image, hotspotX, hotspotY, maxSize);
    }

}

namespace newui {

    bool Cursor::loadPath(const std::string& path, int hotspotX, int hotspotY, int maxSize) {
        if (maxSize > Cursor::MaxCursorSize) {
            return false;
        }

        NativeCursorHandle loaded = loadCursor(path, hotspotX, hotspotY, maxSize);
        if (loaded == nullptr) {
            return false;
        }

        releaseOwnedHandle();
        if (kind_ != CursorKind::Custom) {
            fallbackKind_ = kind_;
        }
        kind_ = CursorKind::Custom;
        path_ = path;
        handle_ = loaded;
        return true;
    }

    bool Cursor::setImage(const BLImage& image, int hotspotX, int hotspotY, int maxSize) {
        NativeCursorHandle loaded = createCursor(image, hotspotX, hotspotY, maxSize);
        if (loaded == nullptr) {
            return false;
        }

        releaseOwnedHandle();
        if (kind_ != CursorKind::Custom) {
            fallbackKind_ = kind_;
        }
        kind_ = CursorKind::Custom;
        path_.clear();
        handle_ = loaded;
        return true;
    }

    NativeCursorHandle Cursor::handle() const {
        if (kind_ != CursorKind::Custom && handle_ == nullptr) {
            static NSMutableDictionary<NSNumber*, NSCursor*>* shapes = [NSMutableDictionary dictionary];
            NSCursor* shape = shapes[@(int(kind_))];
            if (shape == nil) {
                shape = systemCursor(kind_);
                shapes[@(int(kind_))] = shape;
            }
            handle_ = (__bridge void*)shape;
        }
        return handle_;
    }

    void Cursor::releaseOwnedHandle() {
        if (ownsHandle()) {
            CFRelease(handle_);
        }
        handle_ = nullptr;
    }

}
