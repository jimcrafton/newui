// HarfBuzz, SheenBidi and libunibreak for the Linux text engine (textshaping_linux.h).
#include "textshaping_linux.h"

#include <SheenBidi/SheenBidi.h>
#include <graphemebreak.h>
#include <hb.h>
#include <linebreak.h>

#include <algorithm>
#include <memory>
#include <unordered_map>

namespace newui {

    namespace detail {

        namespace {

            bool isHighSurrogate(char16_t c) { return c >= 0xD800 && c <= 0xDBFF; }
            bool isLowSurrogate(char16_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

            char32_t characterAt(const std::u16string& text, std::size_t at, std::size_t to, std::size_t& length) {
                const char16_t c = text[at];
                if (isHighSurrogate(c) && at + 1 < to && isLowSurrogate(text[at + 1])) {
                    length = 2;
                    return 0x10000 + ((char32_t(c) - 0xD800) << 10) + (char32_t(text[at + 1]) - 0xDC00);
                }
                length = 1;
                return c;
            }

            // HarfBuzz's view of a face Blend2D loaded: the same font file, table by table. In font units; sizes are
            // applied to what comes out.
            struct ShapingFont {
                BLFontFace face;   // keeps the data the tables point into
                hb_font_t* font = nullptr;
                float unitsPerEm = 1000.0f;

                static hb_blob_t* table(hb_face_t*, hb_tag_t tag, void* data) {
                    const auto* face = static_cast<const BLFontFace*>(data);
                    BLFontTable found{};
                    if (face->data().get_table(face->face_index(), &found, tag) != 1 || found.size == 0) {
                        return hb_blob_get_empty();
                    }
                    return hb_blob_create(reinterpret_cast<const char*>(found.data), unsigned(found.size),
                                          HB_MEMORY_MODE_READONLY, nullptr, nullptr);
                }

                explicit ShapingFont(const BLFontFace& from) : face(from) {
                    hb_face_t* hbFace = hb_face_create_for_tables(&table, &face, nullptr);
                    unitsPerEm = float(std::max(1u, hb_face_get_upem(hbFace)));
                    font = hb_font_create(hbFace);   // scale: font units
                    hb_face_destroy(hbFace);
                }
                ~ShapingFont() { hb_font_destroy(font); }
                ShapingFont(const ShapingFont&) = delete;
                ShapingFont& operator=(const ShapingFont&) = delete;
            };

            // One per face and thread; faces live as long as the process (FontManager).
            ShapingFont& shapingFont(const BLFont& font) {
                thread_local std::unordered_map<std::uint64_t, std::unique_ptr<ShapingFont>> fonts;
                std::unique_ptr<ShapingFont>& entry = fonts[font.face().unique_id()];
                if (entry == nullptr) {
                    entry = std::make_unique<ShapingFont>(font.face());
                }
                return *entry;
            }

            hb_buffer_t* shapingBuffer() {
                struct Owned {
                    hb_buffer_t* buffer = hb_buffer_create();
                    ~Owned() { hb_buffer_destroy(buffer); }
                };
                thread_local Owned owned;
                hb_buffer_reset(owned.buffer);
                return owned.buffer;
            }

            // Drawn as nothing: joiners, variation selectors, direction marks, other controls.
            bool isInvisible(char32_t c) {
                return c < 0x20 || (c >= 0x7F && c < 0xA0) || c == 0xAD || c == 0x34F || c == 0x61C ||
                       (c >= 0x200B && c <= 0x200F) || (c >= 0x2028 && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
                       (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || (c >= 0xE0000 && c <= 0xE0FFF);
            }

            const utf16_t* units(const std::u16string& text) { return reinterpret_cast<const utf16_t*>(text.data()); }

            SBCodepointSequence sequence(const std::u16string& text) {
                return SBCodepointSequence{ SBStringEncodingUTF16, text.data(), text.size() };
            }

        }

        hb_font_t* harfBuzzFont(const BLFont& font) { return shapingFont(font).font; }

        void shapeText(const BLFont& font, const std::u16string& text, std::size_t from, std::size_t to, bool rightToLeft,
                       std::uint32_t script, std::vector<ShapedGlyph>& out) {
            out.clear();
            if (to <= from) {
                return;
            }
            ShapingFont& shaping = shapingFont(font);
            hb_buffer_t* buffer = shapingBuffer();
            hb_buffer_add_utf16(buffer, reinterpret_cast<const std::uint16_t*>(text.data()), int(text.size()), unsigned(from),
                                int(to - from));
            hb_buffer_set_direction(buffer, rightToLeft ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
            hb_buffer_set_script(buffer, hb_script_from_iso15924_tag(script));
            hb_buffer_set_language(buffer, hb_language_get_default());
            hb_shape(shaping.font, buffer, nullptr, 0);

            unsigned count = 0;
            const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
            const hb_glyph_position_t* place = hb_buffer_get_glyph_positions(buffer, &count);
            const float scale = font.size() / shaping.unitsPerEm;
            out.reserve(count);
            for (unsigned i = 0; i < count; ++i) {
                ShapedGlyph glyph;
                glyph.id = info[i].codepoint;
                glyph.cluster = std::clamp<std::size_t>(info[i].cluster, from, to - 1);
                glyph.advance = float(place[i].x_advance) * scale;
                glyph.x = float(place[i].x_offset) * scale;
                glyph.y = -float(place[i].y_offset) * scale;
                out.push_back(glyph);
            }
        }

        bool fontCovers(const BLFont& font, const std::u16string& text, std::size_t from, std::size_t to) {
            hb_font_t* shaping = shapingFont(font).font;
            char32_t base = 0;
            for (std::size_t at = from, length = 1; at < to; at += length) {
                const char32_t c = characterAt(text, at, to, length);
                if (isInvisible(c)) {
                    continue;
                }
                hb_codepoint_t glyph = 0;
                if (!hb_font_get_nominal_glyph(shaping, c, &glyph)) {
                    // A mark the font has only together with its base (é, but no combining acute): shaping finds it.
                    hb_codepoint_t composed = 0;
                    if (base == 0 || !hb_unicode_compose(hb_unicode_funcs_get_default(), base, c, &composed) ||
                        !hb_font_get_nominal_glyph(shaping, composed, &glyph)) {
                        return false;
                    }
                    base = composed;
                    continue;
                }
                if (base == 0) {
                    base = c;
                }
            }
            return true;
        }

        bool isSimpleText(const std::u16string& text) {
            return std::all_of(text.begin(), text.end(), [](char16_t c) { return c < 0x300; });
        }

        void graphemeStops(const std::u16string& text, std::vector<std::uint8_t>& stops) {
            const std::size_t n = text.size();
            stops.assign(n + 1, 1);
            if (n == 0) {
                return;
            }
            std::string breaks(n, '\0');
            set_graphemebreaks_utf16(units(text), n, "", breaks.data());
            for (std::size_t i = 0; i + 1 < n; ++i) {
                stops[i + 1] = breaks[i] == GRAPHEMEBREAK_BREAK;
            }
        }

        void lineBreaks(const std::u16string& text, std::vector<std::uint8_t>& breaks) {
            const std::size_t n = text.size();
            breaks.assign(n + 1, 0);
            breaks[n] = 1;
            if (n == 0) {
                return;
            }
            std::string found(n, '\0');
            set_linebreaks_utf16(units(text), n, "", found.data());
            for (std::size_t i = 0; i + 1 < n; ++i) {
                breaks[i + 1] = found[i] == LINEBREAK_ALLOWBREAK || found[i] == LINEBREAK_MUSTBREAK;
            }
        }

        std::vector<ScriptRun> scriptRuns(const std::u16string& text) {
            std::vector<ScriptRun> runs;
            if (text.empty()) {
                return runs;
            }
            if (isSimpleText(text)) {
                runs.push_back({ 0, text.size(), HB_TAG('L', 'a', 't', 'n') });
                return runs;
            }
            const SBCodepointSequence codepoints = sequence(text);
            SBScriptLocatorRef locator = SBScriptLocatorCreate();
            SBScriptLocatorLoadCodepoints(locator, &codepoints);
            while (SBScriptLocatorMoveNext(locator)) {
                const SBScriptAgent* agent = SBScriptLocatorGetAgent(locator);
                runs.push_back({ std::size_t(agent->offset), std::size_t(agent->offset + agent->length),
                                 SBScriptGetUnicodeTag(agent->script) });
            }
            SBScriptLocatorRelease(locator);
            return runs;
        }

        BidiText::BidiText(const std::u16string& text) : text_(text) {
            for (char16_t& c : text_) {
                if (c == u'\n' || c == u'\r' || (c >= 0x1C && c <= 0x1E) || c == 0x85 || c == 0x2029) {
                    c = u' ';
                }
            }
            if (text_.empty()) {
                return;
            }
            const SBCodepointSequence codepoints = sequence(text_);
            SBAlgorithmRef algorithm = SBAlgorithmCreate(&codepoints);
            if (algorithm == nullptr) {
                return;
            }
            SBParagraphRef paragraph = SBAlgorithmCreateParagraph(algorithm, 0, text_.size(), SBLevelDefaultLTR);
            SBAlgorithmRelease(algorithm);
            if (paragraph == nullptr) {
                return;
            }
            paragraph_ = paragraph;
            baseLevel_ = SBParagraphGetBaseLevel(paragraph);
            const SBLevel* levels = SBParagraphGetLevelsPtr(paragraph);
            levels_.assign(levels, levels + std::min<std::size_t>(SBParagraphGetLength(paragraph), text_.size()));
            any_ = std::any_of(levels_.begin(), levels_.end(), [](std::uint8_t level) { return level != 0; });
        }

        BidiText::~BidiText() {
            if (paragraph_ != nullptr) {
                SBParagraphRelease(static_cast<SBParagraphRef>(paragraph_));
            }
        }

        std::vector<VisualRun> BidiText::row(std::size_t from, std::size_t to) const {
            std::vector<VisualRun> runs;
            if (to <= from) {
                return runs;
            }
            SBLineRef line = any_ && paragraph_ != nullptr
                ? SBParagraphCreateLine(static_cast<SBParagraphRef>(paragraph_), from, to - from) : nullptr;
            if (line == nullptr) {
                runs.push_back({ from, to, false });
                return runs;
            }
            const SBRun* found = SBLineGetRunsPtr(line);
            for (SBUInteger i = 0; i < SBLineGetRunCount(line); ++i) {
                runs.push_back({ std::size_t(found[i].offset), std::size_t(found[i].offset + found[i].length),
                                 (found[i].level & 1) != 0 });
            }
            SBLineRelease(line);
            return runs;
        }

    }

}
