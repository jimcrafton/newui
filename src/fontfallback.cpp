// Text drawn with Blend2D in the fonts that have its characters (font.h): which font each part of a string takes. Which font the system
// has for a character is per platform (fontfallback_platform.h).
#include "newui/font.h"
#include "newui/textshaping.h"
#include "colorglyphs.h"
#include "fontfallback_platform.h"
#include "harfbuzzfont.h"

#include <graphemebreak.h>
#include <hb.h>

#include <algorithm>
#include <cstdint>
#include <map>
#include <mutex>
#include <utility>
#include <vector>

namespace newui {

    namespace {

        // Unicode's Default_Ignorable_Code_Point: never shown, so a font need not have them.
        bool isIgnorable(std::uint32_t c) {
            return c == 0xAD || c == 0x34F || c == 0x61C || (c >= 0x115F && c <= 0x1160) || (c >= 0x17B4 && c <= 0x17B5) ||
                (c >= 0x180B && c <= 0x180F) || (c >= 0x200B && c <= 0x200F) || (c >= 0x202A && c <= 0x202E) || (c >= 0x2060 && c <= 0x206F) ||
                c == 0x3164 || (c >= 0xFE00 && c <= 0xFE0F) || c == 0xFEFF || c == 0xFFA0 || (c >= 0xFFF0 && c <= 0xFFF8) ||
                (c >= 0x1BCA0 && c <= 0x1BCA3) || (c >= 0x1D173 && c <= 0x1D17A) || (c >= 0xE0000 && c <= 0xE0FFF);
        }

        bool hasGlyph(const BLFont& font, std::uint32_t c) {
            BLGlyphBuffer glyph;
            BLGlyphMappingState state{};
            return glyph.set_utf32_text(&c, 1) == BL_SUCCESS && font.map_text_to_glyphs(glyph, state) == BL_SUCCESS && state.undefined_count == 0;
        }

        void appendUtf8(std::string& out, std::uint32_t c) {
            if (c < 0x80) {
                out += char(c);
            } else if (c < 0x800) {
                out += char(0xC0 | (c >> 6));
                out += char(0x80 | (c & 0x3F));
            } else if (c < 0x10000) {
                out += char(0xE0 | (c >> 12));
                out += char(0x80 | ((c >> 6) & 0x3F));
                out += char(0x80 | (c & 0x3F));
            } else {
                out += char(0xF0 | (c >> 18));
                out += char(0x80 | ((c >> 12) & 0x3F));
                out += char(0x80 | ((c >> 6) & 0x3F));
                out += char(0x80 | (c & 0x3F));
            }
        }

        // The first character of a cluster font would draw a missing-glyph box for; 0 if there is none.
        std::uint32_t firstMissing(const BLFont& font, const std::uint32_t* cluster, std::size_t size) {
            const std::uint32_t* end = cluster + size;
            const std::uint32_t* found = std::find_if(cluster, end, [&font](std::uint32_t c) { return !isIgnorable(c) && !hasGlyph(font, c); });
            return found != end ? *found : 0;
        }

        detail::FaceLook lookOf(const BLFontFace& face) {
            detail::FaceLook look;
            BLFontTable table{};
            if (face.data().get_table(face.face_index(), &table, BL_MAKE_TAG('O', 'S', '/', '2')) == 1 && table.size >= 64) {
                const auto word = [&table](std::size_t at) { return unsigned(table.data[at] << 8 | table.data[at + 1]); };
                look.weight = std::clamp(word(4), 1u, 999u);   // usWeightClass
                look.italic = (word(62) & 1u) != 0;            // fsSelection
            }
            return look;
        }

        // systemFallbackFace(), asked once for each cluster and face.
        const detail::FallbackFace& fallbackFace(const std::string& cluster, char32_t missing, const BLFont& base) {
            static std::mutex mutex;
            static std::map<std::pair<BLUniqueId, std::string>, detail::FallbackFace> known;
            const std::lock_guard<std::mutex> lock(mutex);
            const auto [found, added] = known.try_emplace(std::make_pair(base.face().unique_id(), cluster));
            if (added) {
                found->second = detail::systemFallbackFace(cluster, missing, base, lookOf(base.face()));
            }
            return found->second;
        }

        bool hasMissingGlyph(const BLGlyphBuffer& shaped) {
            const std::uint32_t* glyphs = shaped.content();
            return std::find(glyphs, glyphs + shaped.size(), 0u) != glyphs + shaped.size();
        }

        // Text in a colour font shaped with HarfBuzz: Blend2D leaves the parts of an emoji sequence (a skin tone, a family) apart.
        struct ColorRun {
            std::vector<std::uint32_t> glyphs;
            std::vector<BLGlyphPlacement> placements;   // font units, y up
            double width = 0.0;

            ColorRun(const BLFont& font, const std::string& text) {
                hb_buffer_t* buffer = hb_buffer_create();
                hb_buffer_add_utf8(buffer, text.c_str(), int(text.size()), 0, int(text.size()));
                hb_buffer_guess_segment_properties(buffer);
                hb_shape(detail::harfBuzzFont(font.face()), buffer, nullptr, 0);
                unsigned count = 0;
                const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
                const hb_glyph_position_t* place = hb_buffer_get_glyph_positions(buffer, &count);
                for (unsigned i = 0; i < count; ++i) {
                    glyphs.push_back(info[i].codepoint);
                    BLGlyphPlacement placement{};
                    placement.placement = BLPointI(place[i].x_offset, place[i].y_offset);
                    placement.advance = BLPointI(place[i].x_advance, place[i].y_advance);
                    placements.push_back(placement);
                    width += double(place[i].x_advance) * font.matrix().m00;
                }
                hb_buffer_destroy(buffer);
            }

            BLGlyphRun run() const {
                BLGlyphRun made{};
                made.size = glyphs.size();
                made.placement_type = BL_GLYPH_PLACEMENT_TYPE_ADVANCE_OFFSET;
                made.set_glyph_data(glyphs.data());
                made.set_placement_data(placements.data());
                return made;
            }
        };

        // Calls draw(font, shaped glyphs, x of its start, whether font is a colour font) for each run of text, and returns the whole width.
        template<typename Draw>
        double shapeRuns(const BLFont& font, const std::string& text, const Draw& draw) {
            BLGlyphBuffer glyphs;
            BLTextMetrics metrics{};
            if (!font.is_valid()) {
                return 0.0;
            }
            if (!detail::isColorFont(font)) {
                if (glyphs.set_utf8_text(text.c_str(), text.size()) != BL_SUCCESS || font.shape(glyphs) != BL_SUCCESS) {
                    return 0.0;
                }
                if (!hasMissingGlyph(glyphs)) {
                    font.get_text_metrics(glyphs, metrics);
                    draw(font, glyphs.glyph_run(), 0.0, false);
                    return metrics.advance.x;
                }
            }
            double x = 0.0;
            for (const FontRun& run : fontRuns(font, text)) {
                if (detail::isColorFont(run.font)) {
                    const ColorRun shaped(run.font, run.text);
                    draw(run.font, shaped.run(), x, true);
                    x += shaped.width;
                    continue;
                }
                glyphs.set_utf8_text(run.text.c_str(), run.text.size());
                if (run.font.shape(glyphs) == BL_SUCCESS) {
                    run.font.get_text_metrics(glyphs, metrics);
                    draw(run.font, glyphs.glyph_run(), x, false);
                    x += metrics.advance.x;
                }
            }
            return x;
        }

    }

    std::vector<detail::FontRange> detail::fontRanges(const BLFont& font, const std::vector<std::uint32_t>& characters) {
        std::vector<FontRange> ranges;
        if (characters.empty()) {
            return ranges;
        }
        std::vector<char> breaks(characters.size());
        set_graphemebreaks_utf32(reinterpret_cast<const utf32_t*>(characters.data()), characters.size(), "", breaks.data());

        BLFont other;   // the last font that stood in: used again as long as it can, so that a word is not set in two
        for (std::size_t start = 0, end = 0; start < characters.size(); start = end) {
            while (end < characters.size() && breaks[end] != GRAPHEMEBREAK_BREAK) {
                ++end;
            }
            end = std::min(end + 1, characters.size());
            const std::uint32_t* cluster = characters.data() + start;
            std::size_t size = end - start;

            const BLFont* chosen = &font;
            const std::uint32_t missing = firstMissing(font, cluster, size);
            if (missing >= 0x20) {   // a control character has no glyph anywhere
                if (other.is_valid() && firstMissing(other, cluster, size) == 0) {
                    chosen = &other;
                } else {
                    std::string clusterText;
                    std::for_each(cluster, cluster + size, [&clusterText](std::uint32_t c) { appendUtf8(clusterText, c); });
                    const FallbackFace& found = fallbackFace(clusterText, missing, font);
                    BLFont sized;
                    if (found.face.is_valid() && sized.create_from_face(found.face, font.size() * found.scale) == BL_SUCCESS && hasGlyph(sized, missing)) {
                        other = sized;
                        chosen = &other;
                    } else if (missing == cluster[0]) {
                        size = 1;   // one box, whatever is combined with it
                    }
                }
            }

            if (!ranges.empty() && ranges.back().to == start && ranges.back().font.face().unique_id() == chosen->face().unique_id()) {
                ranges.back().to = start + size;
            } else {
                ranges.push_back(FontRange{ *chosen, start, start + size });
            }
        }
        return ranges;
    }

    std::vector<FontRun> fontRuns(const BLFont& font, const std::string& text) {
        std::vector<FontRun> runs;
        const std::vector<std::uint32_t> characters = textCharacters(text);
        for (const detail::FontRange& range : detail::fontRanges(font, characters)) {
            if (runs.empty() || runs.back().font.face().unique_id() != range.font.face().unique_id()) {
                runs.push_back(FontRun{ range.font, std::string() });
            }
            for (std::size_t i = range.from; i < range.to; ++i) {
                if (!isIgnorable(characters[i]) || hasGlyph(range.font, characters[i])) {
                    appendUtf8(runs.back().text, characters[i]);
                }
            }
        }
        runs.erase(std::remove_if(runs.begin(), runs.end(), [](const FontRun& run) { return run.text.empty(); }), runs.end());
        return runs;
    }

    double textWidth(const BLFont& font, const std::string& text) {
        return shapeRuns(font, text, [](const BLFont&, const BLGlyphRun&, double, bool) {});
    }

    void fillText(BLContext& ctx, const BLPoint& origin, const BLFont& font, const std::string& text) {
        shapeRuns(font, text, [&](const BLFont& runFont, const BLGlyphRun& glyphs, double x, bool colored) {
            const BLPoint at(origin.x + x, origin.y);
            if (colored) {
                detail::fillColorGlyphs(ctx, at, runFont, glyphs);
            } else {
                ctx.fill_glyph_run(at, runFont, glyphs);
            }
        });
    }

    double addTextOutlines(BLPath& path, const BLMatrix2D& transform, const BLFont& font, const std::string& text) {
        return shapeRuns(font, text, [&](const BLFont& runFont, const BLGlyphRun& glyphs, double x, bool) {
            BLMatrix2D placed = transform;
            placed.translate(x, 0.0);
            runFont.get_glyph_run_outlines(glyphs, placed, path);
        });
    }

}
