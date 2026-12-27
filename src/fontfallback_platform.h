#pragma once

// Internal (not installed): what each platform supplies to the font fallback of font.h (src/fontfallback.cpp).

#include <blend2d/blend2d.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

namespace newui {
namespace detail {

    struct FallbackFace {
        BLFontFace face;      // invalid: the system has none that Blend2D can load
        float scale = 1.0f;   // times the size asked for
    };

    // A font's weight and slant from its OS/2 table; BLFont::weight() and style() are not filled in.
    struct FaceLook {
        unsigned weight = 400;
        bool italic = false;
    };

    // The face the system draws text (one grapheme cluster, UTF-8) with when base doesn't have missing, one of its characters, as near
    // to base's look as there is. Asked once per cluster: the caller keeps the answer.
    FallbackFace systemFallbackFace(const std::string& text, char32_t missing, const BLFont& base, const FaceLook& look);

    // Characters [from, to) of a text that are set in one font.
    struct FontRange {
        BLFont font;
        std::size_t from = 0;
        std::size_t to = 0;
    };

    // What fontRuns() (font.h) makes its runs from, in the order of the characters. Characters in no range are not drawn (marks on a
    // character no font has).
    std::vector<FontRange> fontRanges(const BLFont& font, const std::vector<std::uint32_t>& characters);

    // Draws a shaped run whose font Blend2D can't fill (bitmap or layered colour emoji), in ctx's fill colour where the font leaves it
    // open. False when the font is an ordinary one, or the platform draws colour fonts as their outlines.
    bool fillColorGlyphs(BLContext& ctx, const BLPoint& origin, const BLFont& font, const BLGlyphRun& run);

}  // namespace detail
}  // namespace newui
