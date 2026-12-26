// The Linux half of the font fallback (fontfallback_platform.h): the font the text engine would take (fontconfig's order), and its
// colour glyphs.
#include "../fontfallback_platform.h"
#include "textshaping_linux.h"

#include <vector>

namespace newui {
namespace detail {

    FallbackFace systemFallbackFace(const std::string&, char32_t missing, const BLFont& base, const FaceLook& look) {
        FallbackFace result;
        const FallbackFont found = fallbackFont(missing, base.face().family_name().data(), base.size(), look.weight >= 600, look.italic);
        if (found.font != nullptr) {
            result.face = found.font->face();
        }
        return result;
    }

    bool fillColorGlyphs(BLContext& ctx, const BLPoint& origin, const BLFont& font, const BLGlyphRun& run) {
        if (!isColorFont(font) || run.placement_type != BL_GLYPH_PLACEMENT_TYPE_ADVANCE_OFFSET) {
            return false;
        }
        std::vector<std::uint32_t> glyphs;
        std::vector<BLPoint> at;
        const BLFontMatrix& matrix = font.matrix();   // font units to user units, y down
        BLPoint pen(0.0, 0.0);
        BLGlyphRunIterator it(run);
        while (!it.at_end()) {
            const BLGlyphPlacement& placement = it.placement<BLGlyphPlacement>();
            glyphs.push_back(it.glyph_id());
            at.emplace_back(pen.x + placement.placement.x * matrix.m00, pen.y + placement.placement.y * matrix.m11);
            pen.x += placement.advance.x * matrix.m00;
            pen.y += placement.advance.y * matrix.m11;
            it.advance();
        }
        BLRgba32 color(0xFF000000);
        BLVar fill;
        if (ctx.get_fill_style(fill) == BL_SUCCESS) {
            fill.to_rgba32(&color);
        }
        drawColorGlyphs(ctx, font, glyphs.data(), at.data(), glyphs.size(), origin, color);
        return true;
    }

}  // namespace detail
}  // namespace newui
