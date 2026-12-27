#pragma once

// Internal (not installed): HarfBuzz's view of a font Blend2D loaded.

#include <blend2d/blend2d.h>

struct hb_font_t;

namespace newui {
namespace detail {

    // HarfBuzz's font for font's face, in font units. One per face and thread, kept for the life of the thread.
    hb_font_t* harfBuzzFont(const BLFont& font);
    // How many of its units are one em.
    float harfBuzzUnitsPerEm(hb_font_t* font);

}  // namespace detail
}  // namespace newui
