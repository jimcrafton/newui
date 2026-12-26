// The Apple half of the font fallback (fontfallback_platform.h): Core Text says which installed font draws a character, and Blend2D
// loads that font's file. TODO(macport): Apple Color Emoji holds only bitmaps, which Blend2D can't load, so emoji draw as boxes.
#include "../fontfallback_platform.h"
#include "../fontmanager_platform.h"

#include <CoreText/CoreText.h>

#include <map>
#include <string>

namespace newui {
namespace detail {

    namespace {

        // The face of a font file with this PostScript name.
        BLFontFace faceNamed(const std::string& path, const std::string& name) {
            BLFontData data;
            if (data.create_from_file(path.c_str(), BL_FILE_READ_MMAP_ENABLED) == BL_SUCCESS) {
                for (std::uint32_t i = 0; i < data.face_count(); ++i) {
                    BLFontFace face;
                    if (face.create_from_data(data, i) == BL_SUCCESS && (data.face_count() == 1 || name == face.post_script_name().data())) {
                        return face;
                    }
                }
            }
            return BLFontFace();
        }

    }

    FallbackFace systemFallbackFace(const std::string& text, char32_t, const BLFont& base, const FaceLook&) {
        FallbackFace result;
        CFStringRef string = CFStringCreateWithBytes(nullptr, reinterpret_cast<const UInt8*>(text.data()), CFIndex(text.size()), kCFStringEncodingUTF8, false);
        CFStringRef baseName = CFStringCreateWithCString(nullptr, base.face().post_script_name().data(), kCFStringEncodingUTF8);
        CTFontRef baseFont = baseName != nullptr ? CTFontCreateWithName(baseName, CGFloat(base.size()), nullptr) : nullptr;
        CTFontRef font = string != nullptr && baseFont != nullptr ? CTFontCreateForString(baseFont, string, CFRangeMake(0, CFStringGetLength(string))) : nullptr;
        if (font != nullptr) {
            CFURLRef url = static_cast<CFURLRef>(CTFontCopyAttribute(font, kCTFontURLAttribute));
            CFStringRef name = CTFontCopyPostScriptName(font);
            char path[4096];
            char faceName[256];
            if (url != nullptr && name != nullptr && CFURLGetFileSystemRepresentation(url, true, reinterpret_cast<UInt8*>(path), sizeof(path)) &&
                CFStringGetCString(name, faceName, sizeof(faceName), kCFStringEncodingUTF8)) {
                static std::map<std::string, BLFontFace> loaded;   // by PostScript name
                const auto [entry, added] = loaded.try_emplace(faceName);
                if (added) {
                    entry->second = faceNamed(path, faceName);
                }
                result.face = entry->second;
            }
            for (CFTypeRef used : { CFTypeRef(url), CFTypeRef(name) }) {
                if (used != nullptr) {
                    CFRelease(used);
                }
            }
        }
        for (CFTypeRef used : { CFTypeRef(font), CFTypeRef(baseFont), CFTypeRef(baseName), CFTypeRef(string) }) {
            if (used != nullptr) {
                CFRelease(used);
            }
        }
        return result;
    }

    bool fillColorGlyphs(BLContext&, const BLPoint&, const BLFont&, const BLGlyphRun&) { return false; }

}  // namespace detail
}  // namespace newui
