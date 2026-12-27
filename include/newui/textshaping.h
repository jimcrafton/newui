#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

#include <blend2d/blend2d.h>

namespace newui {

    // One glyph of a line shapeLine() laid out. Its outline is ShapedLine::fonts[font]'s for id, placed at x + dx, dy.
    // @reflect ignore=true
    struct TextGlyph {
        std::uint32_t id = 0;
        std::size_t font = 0;        // in ShapedLine::fonts
        std::size_t character = 0;   // the first character (code point, counted from the start of the line) it stands for
        double x = 0.0;              // where the pen is before it
        double advance = 0.0;
        double dx = 0.0;             // how far the outline is moved from the pen (an accent over its letter), y down
        double dy = 0.0;
    };

    // @reflect ignore=true
    struct ShapedLine {
        std::vector<BLFont> fonts;       // the font asked for, if used, and those that stand in for what it lacks (font.h)
        std::vector<TextGlyph> glyphs;   // left to right
        double width = 0.0;
        std::size_t characters = 0;      // code points in the line
    };

    // @reflect ignore=true
    struct ShapingOptions {
        bool kerning = true;     // the font's own pair kerning
        bool ligatures = true;   // the font's standard ligatures (fi, fl)
    };

    // Shapes one line of UTF-8 with HarfBuzz on every platform: kerning, ligatures and accents as the font has them, at its unhinted
    // sizes. This is for text in documents. Controls draw with fillText() and textWidth() (font.h), which Blend2D shapes: the two do not
    // measure the same. Parts written right to left are shaped as such, but stay in the order of the string. Any thread may call it.
    ShapedLine shapeLine(const BLFont& font, const std::string& text, const ShapingOptions& options = {});

    // The code points of UTF-8 text, as shapeLine() counts them.
    std::vector<std::uint32_t> textCharacters(const std::string& text);

    // Where a line of these characters may be wrapped, as Unicode has it (UAX #14): result[i] is whether a new row may start at
    // character i. result[0] is false; there is one entry per character.
    std::vector<bool> lineBreaks(const std::vector<std::uint32_t>& characters);

}
