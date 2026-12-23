// The Wayland half of Cursor (docs/linux-wayland-port-plan.md, Cursors): a system kind has no handle (the connection
// shows it by shape or from the theme, connection_wayland.cpp); a custom one's handle is a WaylandCursorImage the
// Cursor owns. Loading follows the Mac (src/macos/cursor_macos.mm): the path as given, else the Bundle's
// Resources/Cursors/; SVG art rendered at twice the size, for a sharp pointer on a high-DPI screen.
#include "wayland.h"
#include "newui/bundle.h"
#include "newui/cursor.h"
#include "newui/svgimage.h"

#include <sys/mman.h>

#include <algorithm>
#include <cctype>
#include <filesystem>

namespace newui {

    namespace detail {

        WaylandCursorImage::~WaylandCursorImage() {
            if (WaylandConnection* connection = WaylandConnection::existing()) {
                connection->forgetCursorImage(this);
            }
            if (buffer != nullptr) {
                wl_buffer_destroy(buffer);
            }
            if (data != nullptr) {
                munmap(data, bytes);
            }
        }

    }

    namespace {

        // As on Windows and the Mac: an image of up to maxSize logical units each way. pixelsPerUnit is for art
        // rasterized at more than one pixel per unit. Null if it is empty, too big, or won't convert.
        detail::WaylandCursorImage* createCursor(const BLImage& source, int hotspotX, int hotspotY, int maxSize,
                                                 int pixelsPerUnit = 1) {
            BLImage image = source;
            if (image.is_empty() || (image.format() != BL_FORMAT_PRGB32 && image.convert(BL_FORMAT_PRGB32) != BL_SUCCESS)) {
                return nullptr;
            }
            const int width = image.width() / pixelsPerUnit;
            const int height = image.height() / pixelsPerUnit;
            if (width <= 0 || height <= 0 || width > maxSize || height > maxSize ||
                image.width() % pixelsPerUnit != 0 || image.height() % pixelsPerUnit != 0) {
                return nullptr;
            }
            auto* cursor = new detail::WaylandCursorImage();
            cursor->image = image;
            cursor->hotspotX = std::clamp(hotspotX, 0, width - 1);
            cursor->hotspotY = std::clamp(hotspotY, 0, height - 1);
            cursor->bufferScale = pixelsPerUnit;
            return cursor;
        }

        detail::WaylandCursorImage* loadCursor(const std::string& path, int hotspotX, int hotspotY, int maxSize) {
            std::error_code ec;
            std::string resolved = path;
            if (!std::filesystem::exists(resolved, ec)) {
                resolved = Bundle::instance().resourcePath("Cursors/" + path);
                if (resolved.empty() || !std::filesystem::exists(resolved, ec)) {
                    return nullptr;
                }
            }
            std::string extension = std::filesystem::path(resolved).extension().string();
            std::transform(extension.begin(), extension.end(), extension.begin(),
                           [](unsigned char c) { return char(std::tolower(c)); });
            BLImage image;
            if (extension == ".svg") {
                if (!renderSvgFile(resolved, maxSize * 2, maxSize * 2, image)) {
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

    bool Cursor::loadPath(const std::string& path, int hotspotX, int hotspotY, int maxSize) {
        if (maxSize > Cursor::MaxCursorSize) {
            return false;
        }
        detail::WaylandCursorImage* loaded = loadCursor(path, hotspotX, hotspotY, maxSize);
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
        if (maxSize > Cursor::MaxCursorSize) {
            return false;
        }
        detail::WaylandCursorImage* loaded = createCursor(image, hotspotX, hotspotY, maxSize);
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

    // System kinds have no handle: the connection shows them by kind.
    NativeCursorHandle Cursor::handle() const {
        return handle_;
    }

    void Cursor::releaseOwnedHandle() {
        if (ownsHandle()) {
            delete static_cast<detail::WaylandCursorImage*>(handle_);
        }
        handle_ = nullptr;
    }

}
