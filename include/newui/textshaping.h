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

    // One axis of a variable font ("wght" weight, "wdth" width in percent, "slnt" slant in degrees, "opsz" optical size in points, "ital", or
    // one of the font's own, in capitals).
    // @reflect ignore=true
    struct FontAxis {
        std::string tag;
        std::string name;      // as the font calls it
        double lowest = 0.0;
        double standard = 0.0;
        double highest = 0.0;
        bool hidden = false;   // the font asks not to show it
    };

    // @reflect ignore=true
    struct FontAxisValue {
        std::string tag;
        double value = 0.0;

        bool operator==(const FontAxisValue& other) const { return tag == other.tag && value == other.value; }
    };

    // The axes of a variable font, in its order; empty for any other font.
    std::vector<FontAxis> fontAxes(const BLFontFace& face);

    // @reflect ignore=true
    struct ShapingOptions {
        bool kerning = true;     // the font's own pair kerning
        bool ligatures = true;   // the font's standard ligatures (fi, fl)
        // Values for the axes of the font asked for (not of those that stand in), kept in their ranges.
        std::vector<FontAxisValue> axes;
    };

    // Shapes one line of UTF-8 with HarfBuzz on every platform: kerning, ligatures and accents as the font has them, at its unhinted
    // sizes. This is for text in documents. Controls draw with fillText() and textWidth() (font.h), which Blend2D shapes: the two do not
    // measure the same. Parts written right to left are shaped as such, but stay in the order of the string. Any thread may call it.
    ShapedLine shapeLine(const BLFont& font, const std::string& text, const ShapingOptions& options = {});

    // Adds a glyph's outline to path for text of this size, its origin at (0, 0), y down. Blend2D draws every variable font at its standard
    // values; this one has the axis values.
    void addGlyphOutline(BLPath& path, const BLFontFace& face, std::uint32_t glyph, double size, const std::vector<FontAxisValue>& axes = {});

    // The code points of UTF-8 text, as shapeLine() counts them.
    std::vector<std::uint32_t> textCharacters(const std::string& text);

    // Where a line of these characters may be wrapped, as Unicode has it (UAX #14): result[i] is whether a new row may start at
    // character i. result[0] is false; there is one entry per character.
    std::vector<bool> lineBreaks(const std::vector<std::uint32_t>& characters);

}
