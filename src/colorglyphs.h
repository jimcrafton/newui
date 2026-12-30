#pragma once

// Internal (not installed): glyphs of colour fonts (emoji), which Blend2D can't draw itself.

#include <blend2d/blend2d.h>

#include <cstddef>
#include <cstdint>
#include <string>

namespace newui {
namespace detail {

    // Whether font draws in colour (COLR, CBDT or sbix): its glyphs go through drawColorGlyphs, not fill_glyph_run.
    bool isColorFont(const BLFont& font);

    // Draws count glyphs of a colour font at placements (user units from origin, y down), as ctx's fill_glyph_run
    // would place them. foreground: the colour a COLR glyph's "text colour" layers take.
    void drawColorGlyphs(BLContext& ctx, const BLFont& font, const std::uint32_t* glyphs, const BLPoint* placements,
                         std::size_t count, BLPoint origin, BLRgba32 foreground);

    // The same for a run placed by advances and offsets, in ctx's fill colour; its alpha fades the whole glyph.
    void fillColorGlyphs(BLContext& ctx, const BLPoint& origin, const BLFont& font, const BLGlyphRun& run);

    // Whether the grapheme cluster text[from, to) is shown as an emoji: a character shown so by default, or one
    // asked for with U+FE0F, a keycap, skin tone, flag; U+FE0E asks for text instead.
    bool wantsEmoji(const std::u16string& text, std::size_t from, std::size_t to);

}  // namespace detail
}  // namespace newui
