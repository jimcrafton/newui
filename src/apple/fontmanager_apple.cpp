// The Apple half of FontManager: installed fonts through Core Text, loaded from their files by Blend2D.
// Lookup only - text layout with Core Text is Phase 2 of docs/macos-ios-port-plan.md.
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "../fontmanager_platform.h"

#include <CoreText/CoreText.h>

#include <unordered_map>

namespace newui {

namespace {

    // The UI font. TODO(macport): the real system font (San Francisco) is a variable font whose bold/italic are not
    // separate faces, which Font::blFont()'s "<name> Bold" lookup can't express yet.
    constexpr const char* kUIFontFamily = "Helvetica Neue";

    std::string toString(CFStringRef text) {
        if (text == nullptr) {
            return std::string();
        }
        const CFIndex capacity = CFStringGetMaximumSizeForEncoding(CFStringGetLength(text), kCFStringEncodingUTF8) + 1;
        std::string out(static_cast<std::size_t>(capacity), '\0');
        if (!CFStringGetCString(text, out.data(), capacity, kCFStringEncodingUTF8)) {
            return std::string();
        }
        out.resize(std::char_traits<char>::length(out.c_str()));
        return out;
    }

    std::string attribute(CTFontDescriptorRef descriptor, CFStringRef name) {
        CFTypeRef value = CTFontDescriptorCopyAttribute(descriptor, name);
        std::string out = toString(static_cast<CFStringRef>(value));
        if (value != nullptr) {
            CFRelease(value);
        }
        return out;
    }

    std::string filePath(CTFontDescriptorRef descriptor) {
        CFURLRef url = static_cast<CFURLRef>(CTFontDescriptorCopyAttribute(descriptor, kCTFontURLAttribute));
        if (url == nullptr) {
            return std::string();
        }
        char buffer[4096];
        std::string out;
        if (CFURLGetFileSystemRepresentation(url, true, reinterpret_cast<UInt8*>(buffer), sizeof(buffer))) {
            out = buffer;
        }
        CFRelease(url);
        return out;
    }

    // PostScript name -> face index for one font file, so a face inside a .ttc collection can be picked out.
    std::unordered_map<std::string, unsigned> facesIn(const std::string& path) {
        std::unordered_map<std::string, unsigned> faces;
        BLFontData data;
        if (data.create_from_file(path.c_str(), BL_FILE_READ_MMAP_ENABLED) != BL_SUCCESS) {
            return faces;
        }
        for (std::uint32_t i = 0; i < data.face_count(); ++i) {
            BLFontFace face;
            if (face.create_from_data(data, i) == BL_SUCCESS) {
                faces.emplace(face.post_script_name().data(), i);
            }
        }
        return faces;
    }

    std::string replaced(std::string text, const std::string& from, const std::string& to) {
        const std::size_t at = text.find(from);
        if (at != std::string::npos) {
            text.replace(at, from.size(), to);
        }
        return text;
    }

    float coreTextUiSize(CTFontUIFontType type) {
        CTFontRef font = CTFontCreateUIFontForLanguage(type, 0.0, nullptr);
        if (font == nullptr) {
            return 13.0f;
        }
        const float size = static_cast<float>(CTFontGetSize(font));
        CFRelease(font);
        return size;
    }

}  // namespace

namespace detail {

    void enumerateSystemFonts(std::vector<SystemFontCandidate>& candidates) {
        CTFontCollectionRef collection = CTFontCollectionCreateFromAvailableFonts(nullptr);
        if (collection == nullptr) {
            return;
        }
        CFArrayRef descriptors = CTFontCollectionCreateMatchingFontDescriptors(collection);
        CFRelease(collection);
        if (descriptors == nullptr) {
            return;
        }

        std::unordered_map<std::string, std::unordered_map<std::string, unsigned>> files;
        const CFIndex count = CFArrayGetCount(descriptors);
        for (CFIndex i = 0; i < count; ++i) {
            auto descriptor = static_cast<CTFontDescriptorRef>(CFArrayGetValueAtIndex(descriptors, i));
            const std::string path = filePath(descriptor);
            const std::string family = attribute(descriptor, kCTFontFamilyNameAttribute);
            const std::string style = attribute(descriptor, kCTFontStyleNameAttribute);
            const std::string postScript = attribute(descriptor, kCTFontNameAttribute);
            if (path.empty() || family.empty()) {
                continue;
            }

            auto file = files.find(path);
            if (file == files.end()) {
                file = files.emplace(path, facesIn(path)).first;
            }
            const auto face = file->second.find(postScript);
            if (face == file->second.end()) {
                continue;   // not a face Blend2D can see (e.g. a named instance of a variable font)
            }

            SystemFontCandidate candidate;
            const bool regular = style.empty() || style == "Regular";
            candidate.info.name = regular ? family : family + " " + style;
            candidate.info.filePath = path;
            candidate.info.faceIndex = face->second;
            candidate.hidden = family.front() == '.';
            if (regular) {
                candidate.aliases.push_back(family + " Regular");
            }
            // Font::blFont() asks for "Italic"; many Apple families call that style "Oblique".
            if (style.find("Oblique") != std::string::npos) {
                candidate.aliases.push_back(replaced(candidate.info.name, "Oblique", "Italic"));
            }
            candidates.push_back(std::move(candidate));
        }
        CFRelease(descriptors);
    }

}  // namespace detail

    Font FontManager::getSystemFont(SystemUIFont which) {
        CTFontUIFontType type = kCTFontUIFontSystem;
        switch (which) {
            case SystemUIFont::Caption:      type = kCTFontUIFontSystem; break;
            case SystemUIFont::SmallCaption: type = kCTFontUIFontSmallSystem; break;
            case SystemUIFont::Menu:         type = kCTFontUIFontMenuItem; break;
            case SystemUIFont::Status:       type = kCTFontUIFontSmallSystem; break;
            case SystemUIFont::Message:      break;
        }

        Font font(kUIFontFamily, coreTextUiSize(type));
        font.setBold(which == SystemUIFont::Caption);
        return font;
    }

}
