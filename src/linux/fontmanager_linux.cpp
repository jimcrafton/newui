// The Linux half of FontManager: installed fonts through fontconfig, loaded from their files by Blend2D
// (docs/linux-wayland-port-plan.md 7.9).
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "../fontmanager_platform.h"
#include "textshaping_linux.h"
#include "appearance_linux.h"

#include <fontconfig/fontconfig.h>

#include <algorithm>
#include <cstdio>
#include <cstring>
#include <map>
#include <memory>
#include <string>
#include <tuple>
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

    namespace {

        // Windows and Mac fonts that documents name (.newui files, drawings) and Linux seldom has, with the generic
        // family to fall back to.
        struct Substitute {
            const char* name;
            const char* generic;
        };
        const Substitute kSubstitutes[] = {
            { "Consolas", "monospace" }, { "Cascadia Mono", "monospace" }, { "Cascadia Code", "monospace" },
            { "Courier New", "monospace" }, { "Lucida Console", "monospace" }, { "Menlo", "monospace" },
            { "Monaco", "monospace" }, { "SF Mono", "monospace" },
            { "Arial", "sans-serif" }, { "Helvetica", "sans-serif" }, { "Helvetica Neue", "sans-serif" },
            { "Calibri", "sans-serif" }, { "Tahoma", "sans-serif" }, { "Verdana", "sans-serif" },
            { "SF Pro", "sans-serif" },
            { "Times New Roman", "serif" }, { "Georgia", "serif" }, { "Cambria", "serif" },
        };

        // The face fontconfig picks for name in a style (as other Linux apps get it), else the generic family's.
        bool matchSubstitute(const Substitute& substitute, int weight, int slant, SystemFontInfo& out) {
            FcPattern* pattern = FcPatternCreate();
            if (pattern == nullptr) {
                return false;
            }
            FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(substitute.name));
            FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(substitute.generic));
            FcPatternAddInteger(pattern, FC_WEIGHT, weight);
            FcPatternAddInteger(pattern, FC_SLANT, slant);
            FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
            FcDefaultSubstitute(pattern);
            FcResult result = FcResultNoMatch;
            FcPattern* match = FcFontMatch(nullptr, pattern, &result);
            FcPatternDestroy(pattern);
            if (match == nullptr) {
                return false;
            }
            bool found = false;
            FcChar8* file = nullptr;
            FcChar8* format = nullptr;
            if (FcPatternGetString(match, FC_FILE, 0, &file) == FcResultMatch &&
                FcPatternGetString(match, FC_FONTFORMAT, 0, &format) == FcResultMatch) {
                const std::string kind = reinterpret_cast<const char*>(format);
                if (kind == "TrueType" || kind == "CFF") {
                    out.filePath = reinterpret_cast<const char*>(file);
                    out.faceIndex = static_cast<unsigned>(integer(match, FC_INDEX, 0) & 0xFFFF);  // a variable font's default
                    found = true;
                }
            }
            FcPatternDestroy(match);
            return found;
        }

        // Hidden entries after the installed fonts, so an installed font of the same name wins (the first of a name is
        // kept). "Segoe UI" is the bundled Selawik, made to its metrics; the others are what fontconfig substitutes.
        void addSubstitutes(std::vector<SystemFontCandidate>& candidates) {
            const std::size_t installed = candidates.size();
            for (std::size_t i = 0; i < installed; ++i) {
                const SystemFontInfo& info = candidates[i].info;
                if (info.bundled && info.name.compare(0, 7, "Selawik") == 0) {
                    SystemFontCandidate candidate;
                    candidate.info = info;
                    candidate.info.name = "Segoe UI" + info.name.substr(7);
                    candidate.hidden = true;
                    candidates.push_back(std::move(candidate));
                }
            }
            static const struct { const char* suffix; int weight; int slant; } kStyles[] = {
                { "", FC_WEIGHT_REGULAR, FC_SLANT_ROMAN }, { " Bold", FC_WEIGHT_BOLD, FC_SLANT_ROMAN },
                { " Italic", FC_WEIGHT_REGULAR, FC_SLANT_ITALIC }, { " Bold Italic", FC_WEIGHT_BOLD, FC_SLANT_ITALIC },
            };
            for (const Substitute& substitute : kSubstitutes) {
                for (const auto& style : kStyles) {
                    SystemFontCandidate candidate;
                    if (matchSubstitute(substitute, style.weight, style.slant, candidate.info)) {
                        candidate.info.name = std::string(substitute.name) + style.suffix;
                        candidate.hidden = true;
                        candidates.push_back(std::move(candidate));
                    }
                }
            }
        }

    }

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
        addSubstitutes(candidates);
    }

    namespace {

        // The fonts fontconfig would try for a family and style, best first, without those that add no characters.
        FcFontSet* sortedFonts(const std::string& family, bool bold, bool italic) {
            static std::map<std::tuple<std::string, bool, bool>, FcFontSet*> sorted;   // kept, as the fonts are
            const auto key = std::make_tuple(family, bold, italic);
            const auto known = sorted.find(key);
            if (known != sorted.end()) {
                return known->second;
            }
            FcFontSet* fonts = nullptr;
            if (FcPattern* pattern = FcInit() ? FcPatternCreate() : nullptr; pattern != nullptr) {
                if (!family.empty()) {
                    FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>(family.c_str()));
                }
                FcPatternAddInteger(pattern, FC_WEIGHT, bold ? FC_WEIGHT_BOLD : FC_WEIGHT_REGULAR);
                FcPatternAddInteger(pattern, FC_SLANT, italic ? FC_SLANT_ITALIC : FC_SLANT_ROMAN);
                FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
                FcDefaultSubstitute(pattern);
                FcResult result = FcResultNoMatch;
                fonts = FcFontSort(nullptr, pattern, FcTrue, nullptr, &result);
                FcPatternDestroy(pattern);
            }
            sorted.emplace(key, fonts);
            return fonts;
        }

        // The face a pattern names, loaded once; empty if it can't be drawn (bitmap and Type 1 fonts).
        const BLFontFace& patternFace(FcPattern* pattern) {
            static std::map<std::pair<std::string, int>, BLFontFace> faces;
            static const BLFontFace none;
            FcChar8* file = nullptr;
            if (FcPatternGetString(pattern, FC_FILE, 0, &file) != FcResultMatch) {
                return none;
            }
            FcChar8* format = nullptr;
            FcPatternGetString(pattern, FC_FONTFORMAT, 0, &format);
            const std::string kind = format != nullptr ? reinterpret_cast<const char*>(format) : "";
            if (kind != "TrueType" && kind != "CFF") {
                return none;
            }
            const std::string path = reinterpret_cast<const char*>(file);
            // The upper bits name a variable font's instance: Blend2D draws its default one.
            const int index = integer(pattern, FC_INDEX, 0) & 0xFFFF;
            const auto [entry, added] = faces.try_emplace({ path, index });
            if (added && !loadFontFace(path, std::uint32_t(index), entry->second)) {
                entry->second.reset();
            }
            return entry->second;
        }

        const BLFont* sizedFont(const BLFontFace& face, float size) {
            static std::map<std::pair<std::uint64_t, float>, std::unique_ptr<BLFont>> sized;
            std::unique_ptr<BLFont>& font = sized[{ face.unique_id(), size }];
            if (font == nullptr) {
                font = std::make_unique<BLFont>();
                if (font->create_from_face(face, size) != BL_SUCCESS) {
                    font.reset();
                }
            }
            return font.get();
        }

        bool hasOutlines(const std::vector<std::uint8_t>& bytes) {
            if (bytes.size() < 12) {
                return true;
            }
            const auto u16 = [&](std::size_t at) { return std::uint32_t(bytes[at] << 8 | bytes[at + 1]); };
            const std::size_t tables = u16(4);
            for (std::size_t i = 0; i < tables && 12 + 16 * i + 16 <= bytes.size(); ++i) {
                const char* tag = reinterpret_cast<const char*>(&bytes[12 + 16 * i]);
                if (std::memcmp(tag, "glyf", 4) == 0 || std::memcmp(tag, "CFF ", 4) == 0 || std::memcmp(tag, "CFF2", 4) == 0) {
                    return true;
                }
            }
            return false;
        }

        // bytes (one font, not a collection) with an empty glyf and a loca table that says every glyph is empty.
        bool withEmptyOutlines(const std::vector<std::uint8_t>& bytes, BLArray<std::uint8_t>& out) {
            const auto u16 = [&](std::size_t at) { return std::uint32_t(bytes[at] << 8 | bytes[at + 1]); };
            const auto u32 = [&](std::size_t at) { return u16(at) << 16 | u16(at + 2); };
            struct Table { std::string tag; std::size_t offset, length; };
            std::vector<Table> tables;
            const std::size_t count = u16(4);
            std::uint32_t glyphs = 0;
            int locaFormat = 0;
            for (std::size_t i = 0; i < count; ++i) {
                const std::size_t at = 12 + 16 * i;
                if (at + 16 > bytes.size()) {
                    return false;
                }
                Table table{ std::string(reinterpret_cast<const char*>(&bytes[at]), 4), u32(at + 8), u32(at + 12) };
                if (table.offset + table.length > bytes.size()) {
                    return false;
                }
                if (table.tag == "maxp" && table.length >= 6) {
                    glyphs = u16(table.offset + 4);
                } else if (table.tag == "head" && table.length >= 54) {
                    locaFormat = int(u16(table.offset + 50));
                } else if (table.tag == "loca" || table.tag == "glyf") {
                    continue;
                }
                tables.push_back(table);
            }
            if (glyphs == 0) {
                return false;
            }
            std::vector<std::vector<std::uint8_t>> added;
            added.emplace_back(4, 0);                                                    // glyf
            added.emplace_back(std::size_t(glyphs + 1) * (locaFormat == 0 ? 2 : 4), 0);  // loca
            tables.push_back({ "glyf", 0, 4 });
            tables.push_back({ "loca", 0, added[1].size() });
            std::sort(tables.begin(), tables.end(), [](const Table& a, const Table& b) { return a.tag < b.tag; });
            std::vector<std::uint8_t> font(12 + 16 * tables.size(), 0);
            std::memcpy(font.data(), bytes.data(), 4);
            font[4] = std::uint8_t(tables.size() >> 8);
            font[5] = std::uint8_t(tables.size());
            const auto put32 = [&](std::size_t at, std::size_t value) {
                for (int b = 0; b < 4; ++b) { font[at + std::size_t(b)] = std::uint8_t(value >> (24 - 8 * b)); }
            };
            for (std::size_t i = 0; i < tables.size(); ++i) {
                const Table& table = tables[i];
                const std::uint8_t* data = table.tag == "glyf" ? added[0].data()
                                         : table.tag == "loca" ? added[1].data() : &bytes[table.offset];
                const std::size_t at = 12 + 16 * i;
                std::memcpy(&font[at], table.tag.data(), 4);
                put32(at + 8, font.size());
                put32(at + 12, table.length);
                font.insert(font.end(), data, data + table.length);
                font.resize((font.size() + 3) & ~std::size_t(3), 0);
            }
            out.reset();
            return out.append_data(font.data(), font.size()) == BL_SUCCESS;
        }

    }

    bool loadFontFace(const std::string& path, std::uint32_t index, BLFontFace& face) {
        BLFontData data;
        if (data.create_from_file(path.c_str(), BL_FILE_READ_MMAP_ENABLED) != BL_SUCCESS) {
            return false;
        }
        if (face.create_from_data(data, index) == BL_SUCCESS) {
            return true;
        }
        // Bitmap-only colour fonts (Noto Color Emoji): Blend2D wants outlines. Not for collections.
        std::FILE* file = std::fopen(path.c_str(), "rb");
        if (file == nullptr) {
            return false;
        }
        std::vector<std::uint8_t> bytes;
        std::uint8_t buffer[65536];
        for (std::size_t got; (got = std::fread(buffer, 1, sizeof buffer, file)) > 0;) {
            bytes.insert(bytes.end(), buffer, buffer + got);
        }
        std::fclose(file);
        BLArray<std::uint8_t> patched;
        if (index != 0 || bytes.size() < 12 || std::memcmp(bytes.data(), "ttcf", 4) == 0 || hasOutlines(bytes) ||
            !withEmptyOutlines(bytes, patched)) {
            return false;
        }
        BLFontData patchedData;
        return patchedData.create_from_data(patched) == BL_SUCCESS && face.create_from_data(patchedData, 0) == BL_SUCCESS;
    }

    const BLFont* emojiFont(float size) {
        static const BLFontFace* const face = []() -> const BLFontFace* {
            if (!FcInit()) {
                return nullptr;
            }
            FcPattern* pattern = FcPatternCreate();
            FcPatternAddString(pattern, FC_FAMILY, reinterpret_cast<const FcChar8*>("emoji"));
            FcPatternAddBool(pattern, FC_COLOR, FcTrue);
            FcConfigSubstitute(nullptr, pattern, FcMatchPattern);
            FcDefaultSubstitute(pattern);
            FcResult result = FcResultNoMatch;
            FcPattern* match = FcFontMatch(nullptr, pattern, &result);
            FcPatternDestroy(pattern);
            const BLFontFace* found = nullptr;
            FcBool color = FcFalse;
            if (match != nullptr && FcPatternGetBool(match, FC_COLOR, 0, &color) == FcResultMatch && color) {
                const BLFontFace& loaded = patternFace(match);
                found = loaded.is_valid() ? &loaded : nullptr;
            }
            if (match != nullptr) {
                FcPatternDestroy(match);
            }
            return found;
        }();
        return face != nullptr ? sizedFont(*face, size) : nullptr;
    }

    FallbackFont fallbackFont(char32_t character, const std::string& family, float size, bool bold, bool italic) {
        // Which of the sorted fonts has the character (-1: none), then that font at the size.
        static std::map<std::tuple<std::string, bool, bool, char32_t>, int> chosen;
        FcFontSet* fonts = sortedFonts(family, bold, italic);
        if (fonts == nullptr) {
            return {};
        }
        const auto [choice, added] = chosen.try_emplace(std::make_tuple(family, bold, italic, character), -1);
        if (added) {
            for (int i = 0; i < fonts->nfont; ++i) {
                FcCharSet* characters = nullptr;
                if (FcPatternGetCharSet(fonts->fonts[i], FC_CHARSET, 0, &characters) == FcResultMatch &&
                    FcCharSetHasChar(characters, FcChar32(character)) && patternFace(fonts->fonts[i]).is_valid()) {
                    choice->second = i;
                    break;
                }
            }
        }
        if (choice->second < 0) {
            return {};
        }
        FcPattern* pattern = fonts->fonts[choice->second];
        const BLFont* font = sizedFont(patternFace(pattern), size);
        if (font == nullptr) {
            return {};
        }
        return { font, integer(pattern, FC_SLANT, FC_SLANT_ROMAN) != FC_SLANT_ROMAN };
    }

}  // namespace detail

    // Selawik, bundled (3rdparty/selawik): Segoe UI's metrics, so the Fluent look comes out the size it is on Windows.
    // Sizes are pixels, as on Windows: 12px is Windows' 9pt message font at 100%. The desktop's sans-serif only if the
    // bundled copy couldn't be loaded. GNOME's text scaling (Accessibility > Large Text, or Tweaks' scaling factor) on
    // top, through the settings portal (appearance_linux.h), as GTK applies it.
    Font FontManager::getSystemFont(SystemUIFont) {
        static const std::string family = FontManager::isAvailable("Selawik") ? std::string("Selawik") : uiFontFamily();
        return Font(family, float(12.0 * detail::desktopTextScaling()));
    }

}
