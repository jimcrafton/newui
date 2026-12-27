#pragma once

// Internal (not installed): HarfBuzz's view of a font Blend2D loaded.

#include "newui/textshaping.h"

#include <blend2d/blend2d.h>

#include <vector>

struct hb_font_t;

namespace newui {
namespace detail {

    // HarfBuzz's font for a face, in font units, at these axis values (the font's own for the axes not named). One per face and thread, kept for
    // the life of the thread: the next call for the face may change its axis values.
    hb_font_t* harfBuzzFont(const BLFontFace& face, const std::vector<FontAxisValue>& axes = {});
    // How many of its units are one em.
    float harfBuzzUnitsPerEm(hb_font_t* font);

}  // namespace detail
}  // namespace newui
