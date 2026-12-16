// The Linux half of FontManager: installed fonts through fontconfig, loaded from their files by Blend2D
// (docs/linux-wayland-port-plan.md 7.9).
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "../fontmanager_platform.h"

#include <fontconfig/fontconfig.h>

#include <string>
#include <vector>

namespace newui {

namespace {

    // Every string value of object in pattern, in order (a family or style can be named in several languages).
    std::vector<std::string> strings(FcPattern* pattern, const char* object) {
        std::vector<std::string> values;
        FcChar8* value = nullptr;
        for (int i = 0; FcPatternGetString(pattern, object, i, &value) == FcResultMatch; ++i) {
            values.emplace_back(reinterpret_cast<const char*>(value));
        }
        return values;
    }

    // The English name among a family's or style's names (langObject lists each name's language), else the first.
    std::string englishName(FcPattern* pattern, const char* object, const char* langObject) {
        const std::vector<std::string> names = strings(pattern, object);
        const std::vector<std::string> langs = strings(pattern, langObject);
        for (std::size_t i = 0; i < names.size() && i < langs.size(); ++i) {
            if (langs[i] == "en" || langs[i].compare(0, 3, "en-") == 0 || langs[i].compare(0, 3, "en_") == 0) {
                return names[i];
            }
        }
        return names.empty() ? std::string() : names.front();
    }

    int integer(FcPattern* pattern, const char* object, int fallback) {
        int value = fallback;
        return FcPatternGetInteger(pattern, object, 0, &value) == FcResultMatch ? value : fallback;
    }

    // What fontconfig calls the regular face of a family varies ("Regular", "Book", "Roman", ...); weight and slant don't.
    bool isRegular(int weight, int slant) {
        return (weight == FC_WEIGHT_REGULAR || weight == FC_WEIGHT_BOOK) && slant == FC_SLANT_ROMAN;
    }

    // The style Font::blFont() asks for ("Bold", "Italic", "Bold Italic"), when this face is one of those.
    std::string blFontStyle(int weight, int slant) {
        const bool bold = weight == FC_WEIGHT_BOLD;
        const bool italic = slant == FC_SLANT_ITALIC || slant == FC_SLANT_OBLIQUE;
        const bool plainWeight = weight == FC_WEIGHT_REGULAR || weight == FC_WEIGHT_BOOK;
        if (bold && italic) {
            return "Bold Italic";
        }
        if (bold && slant == FC_SLANT_ROMAN) {
            return "Bold";
        }
        if (italic && plainWeight) {
            return "Italic";
        }
        return std::string();
    }

    // The UI font's family: what fontconfig makes of "sans-serif" (on GNOME, Cantarell or Adwaita Sans).
    std::string uiFontFamily() {
        std::string family = "sans-serif";
        FcPattern* pattern = FcNameParse(reinterpret_cast<const FcChar8*>("sans-serif"));
        if (pattern == nullptr) {
            return family;
        }
        FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
        FcDefaultSubstitute(pattern);
        FcResult result = FcResultNoMatch;
        if (FcPattern* match = FcFontMatch(nullptr, pattern, &result); match != nullptr) {
            const std::string name = englishName(match, FC_FAMILY, FC_FAMILYLANG);
            if (!name.empty()) {
                family = name;
            }
            FcPatternDestroy(match);
        }
        FcPatternDestroy(pattern);
        return family;
    }

}  // namespace

namespace detail {

    // bundledfonts_linux.cpp: the fonts compiled into libnewui (Selawik).
    void enumerateBundledFonts(std::vector<SystemFontCandidate>& candidates);

    void enumerateSystemFonts(std::vector<SystemFontCandidate>& candidates) {
        enumerateBundledFonts(candidates);
        if (!FcInit()) {
            return;
        }
        FcPattern* all = FcPatternCreate();
        FcObjectSet* objects = FcObjectSetBuild(FC_FAMILY, FC_FAMILYLANG, FC_STYLE, FC_STYLELANG, FC_FILE, FC_INDEX,
                                                FC_WEIGHT, FC_SLANT, FC_FONTFORMAT, nullptr);
        FcFontSet* fonts = FcFontList(nullptr, all, objects);
        FcObjectSetDestroy(objects);
        FcPatternDestroy(all);
        if (fonts == nullptr) {
            return;
        }

        for (int i = 0; i < fonts->nfont; ++i) {
            FcPattern* font = fonts->fonts[i];
            FcChar8* file = nullptr;
            if (FcPatternGetString(font, FC_FILE, 0, &file) != FcResultMatch) {
                continue;
            }
            // Blend2D reads TrueType and OpenType (CFF) faces; fontconfig also lists bitmap and Type 1 fonts.
            FcChar8* format = nullptr;
            if (FcPatternGetString(font, FC_FONTFORMAT, 0, &format) == FcResultMatch) {
                const std::string kind = reinterpret_cast<const char*>(format);
                if (kind != "TrueType" && kind != "CFF") {
                    continue;
                }
            }
            // The upper 16 bits of the index name a variable font's named instance, which isn't a face of its own to
            // Blend2D (the Mac skips those too).
            const int index = integer(font, FC_INDEX, 0);
            if ((index >> 16) != 0) {
                continue;
            }
            const std::string family = englishName(font, FC_FAMILY, FC_FAMILYLANG);
            const std::string style = englishName(font, FC_STYLE, FC_STYLELANG);
            if (family.empty()) {
                continue;
            }
            const int weight = integer(font, FC_WEIGHT, FC_WEIGHT_REGULAR);
            const int slant = integer(font, FC_SLANT, FC_SLANT_ROMAN);

            SystemFontCandidate candidate;
            candidate.info.filePath = reinterpret_cast<const char*>(file);
            candidate.info.faceIndex = static_cast<unsigned>(index & 0xFFFF);
            const bool regular = isRegular(weight, slant);
            candidate.info.name = regular || style.empty() ? family : family + " " + style;
            if (regular && !style.empty()) {
                candidate.aliases.push_back(family + " " + style);
            }
            if (const std::string wanted = blFontStyle(weight, slant); !wanted.empty() && wanted != style) {
                candidate.aliases.push_back(family + " " + wanted);
            }
            candidates.push_back(std::move(candidate));
        }
        FcFontSetDestroy(fonts);
    }

}  // namespace detail

    // Selawik, bundled (3rdparty/selawik): Segoe UI's metrics, so the Fluent look comes out the size it is on Windows.
    // Sizes are pixels, as on Windows: 12px is Windows' 9pt message font at 100%. The desktop's sans-serif only if the
    // bundled copy couldn't be loaded.
    // TODO(linuxport): GNOME's text-scaling-factor (settings portal, Phase 2a) on top.
    Font FontManager::getSystemFont(SystemUIFont) {
        static const std::string family = FontManager::isAvailable("Selawik") ? std::string("Selawik") : uiFontFamily();
        return Font(family, 12.0f);
    }

}
