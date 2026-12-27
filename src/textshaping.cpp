// Lines of text for documents, shaped with HarfBuzz (textshaping.h).
#include "newui/textshaping.h"
#include "fontfallback_platform.h"
#include "harfbuzzfont.h"

#include <SheenBidi/SheenBidi.h>
#include <hb.h>
#include <linebreak.h>

#include <algorithm>

namespace newui {

    namespace {

        struct ScriptRange {
            std::size_t from = 0;
            std::size_t to = 0;
            hb_script_t script = HB_SCRIPT_LATIN;
        };

        std::vector<ScriptRange> scriptRanges(const std::vector<std::uint32_t>& characters) {
            std::vector<ScriptRange> ranges;
            if (std::all_of(characters.begin(), characters.end(), [](std::uint32_t c) { return c < 0x300; })) {
                ranges.push_back({ 0, characters.size(), HB_SCRIPT_LATIN });
                return ranges;
            }
            const SBCodepointSequence sequence{ SBStringEncodingUTF32, characters.data(), characters.size() };
            SBScriptLocatorRef locator = SBScriptLocatorCreate();
            SBScriptLocatorLoadCodepoints(locator, &sequence);
            while (SBScriptLocatorMoveNext(locator)) {
                const SBScriptAgent* agent = SBScriptLocatorGetAgent(locator);
                ranges.push_back({ std::size_t(agent->offset), std::size_t(agent->offset + agent->length),
                                   hb_script_from_iso15924_tag(SBScriptGetUnicodeTag(agent->script)) });
            }
            SBScriptLocatorRelease(locator);
            return ranges;
        }

        struct Buffer {
            hb_buffer_t* buffer = hb_buffer_create();
            Buffer() = default;
            ~Buffer() { hb_buffer_destroy(buffer); }
            Buffer(const Buffer&) = delete;
            Buffer& operator=(const Buffer&) = delete;
        };

    }

    std::vector<std::uint32_t> textCharacters(const std::string& text) {
        BLGlyphBuffer decoded;
        if (text.empty() || decoded.set_utf8_text(text.c_str(), text.size()) != BL_SUCCESS) {
            return {};
        }
        return std::vector<std::uint32_t>(decoded.content(), decoded.content() + decoded.size());
    }

    std::vector<bool> lineBreaks(const std::vector<std::uint32_t>& characters) {
        std::vector<bool> starts(characters.size(), false);
        if (characters.empty()) {
            return starts;
        }
        std::vector<char> found(characters.size());
        set_linebreaks_utf32(reinterpret_cast<const utf32_t*>(characters.data()), characters.size(), "", found.data());
        for (std::size_t i = 0; i + 1 < characters.size(); ++i) {
            starts[i + 1] = found[i] == LINEBREAK_ALLOWBREAK || found[i] == LINEBREAK_MUSTBREAK;
        }
        return starts;
    }

    ShapedLine shapeLine(const BLFont& font,const std::string& text, const ShapingOptions& options) {
        ShapedLine line;
        const std::vector<std::uint32_t> characters = textCharacters(text);
        line.characters = characters.size();
        if (characters.empty() || !font.is_valid()) {
            return line;
        }

        std::vector<hb_feature_t> features;
        const auto off = [&features](hb_tag_t tag) { features.push_back({ tag, 0, HB_FEATURE_GLOBAL_START, HB_FEATURE_GLOBAL_END }); };
        if (!options.kerning) {
            off(HB_TAG('k', 'e', 'r', 'n'));
        }
        if (!options.ligatures) {
            off(HB_TAG('l', 'i', 'g', 'a'));
            off(HB_TAG('c', 'l', 'i', 'g'));
        }

        const std::vector<ScriptRange> scripts = scriptRanges(characters);
        thread_local Buffer owned;
        hb_buffer_t* buffer = owned.buffer;
        for (const detail::FontRange& range : detail::fontRanges(font, characters)) {
            auto known = std::find_if(line.fonts.begin(), line.fonts.end(), [&range](const BLFont& f) { return f.face().unique_id() == range.font.face().unique_id(); });
            if (known == line.fonts.end()) {
                known = line.fonts.insert(line.fonts.end(), range.font);
            }
            const std::size_t fontIndex = std::size_t(known - line.fonts.begin());
            hb_font_t* shaping = detail::harfBuzzFont(range.font);
            const double scale = double(range.font.size()) / double(detail::harfBuzzUnitsPerEm(shaping));

            for (const ScriptRange& script : scripts) {
                const std::size_t from = std::max(range.from, script.from);
                const std::size_t to = std::min(range.to, script.to);
                if (from >= to) {
                    continue;
                }
                hb_buffer_reset(buffer);
                hb_buffer_add_utf32(buffer, characters.data(), int(characters.size()), unsigned(from), int(to - from));
                hb_buffer_set_script(buffer, script.script);
                hb_buffer_set_direction(buffer, hb_script_get_horizontal_direction(script.script) == HB_DIRECTION_RTL ? HB_DIRECTION_RTL : HB_DIRECTION_LTR);
                hb_buffer_set_language(buffer, hb_language_get_default());
                hb_shape(shaping, buffer, features.data(), unsigned(features.size()));

                unsigned count = 0;
                const hb_glyph_info_t* info = hb_buffer_get_glyph_infos(buffer, &count);
                const hb_glyph_position_t* place = hb_buffer_get_glyph_positions(buffer, &count);
                for (unsigned i = 0; i < count; ++i) {
                    TextGlyph glyph;
                    glyph.id = info[i].codepoint;
                    glyph.font = fontIndex;
                    glyph.character = std::clamp<std::size_t>(info[i].cluster, from, to - 1);
                    glyph.x = line.width;
                    glyph.advance = double(place[i].x_advance) * scale;
                    glyph.dx = double(place[i].x_offset) * scale;
                    glyph.dy = -double(place[i].y_offset) * scale;
                    line.width += glyph.advance;
                    line.glyphs.push_back(glyph);
                }
            }
        }
        return line;
    }

}
