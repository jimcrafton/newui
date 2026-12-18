#pragma once
// What the Linux text engine (text_linux.cpp) builds on (docs/linux-wayland-port-plan.md 7.8): shaping (HarfBuzz),
// visual order and script runs (SheenBidi), grapheme clusters and line break opportunities (libunibreak), and fallback
// fonts (fontconfig). Text is UTF-16 throughout, positions are code units. Internal: not installed with the public
// headers.
#include <blend2d/blend2d.h>

#include <cstddef>
#include <cstdint>
#include <string>
#include <vector>

struct hb_font_t;

namespace newui {

    namespace detail {

        // ---- Shaping ----

        struct ShapedGlyph {
            std::uint32_t id = 0;
            std::size_t cluster = 0;   // where in the text its cluster starts
            float advance = 0.0f;
            float x = 0.0f, y = 0.0f;  // offset from the pen, y down
        };

        // Shapes text[from, to), which is all one font, direction and script (an ISO 15924 tag, as scriptRuns() gives);
        // the text around it decides how its ends join. The glyphs come left to right whichever the direction. Sizes are
        // font's, unhinted.
        void shapeText(const BLFont& font, const std::u16string& text, std::size_t from, std::size_t to, bool rightToLeft,
                       std::uint32_t script, std::vector<ShapedGlyph>& out);

        // Whether font has the glyphs for text[from, to) (one grapheme cluster): what it would draw without a missing-glyph
        // box. Characters that are never drawn (joiners, variation selectors) don't count.
        bool fontCovers(const BLFont& font, const std::u16string& text, std::size_t from, std::size_t to);

        // ---- Fallback fonts (fontmanager_linux.cpp) ----

        struct FallbackFont {
            const BLFont* font = nullptr;   // null: no font on the system has it
            bool italic = false;            // whether the face itself is slanted
        };

        // The font the desktop would draw character with where family doesn't have it, at size pixels. Kept for the life
        // of the process, as FontManager's are.
        FallbackFont fallbackFont(char32_t character, const std::string& family, float size, bool bold, bool italic);

        // Loads a font file's face as patternFace does: a colour font with only bitmaps (CBDT, sbix; no glyf or CFF
        // table, which Blend2D needs) gets empty outlines added in memory, so its metrics and tables can be read and
        // HarfBuzz can paint it.
        bool loadFontFace(const std::string& path, std::uint32_t index, BLFontFace& face);

        // The colour emoji font the desktop has (fontconfig's "emoji" family) at size pixels, if any.
        const BLFont* emojiFont(float size);

        // ---- Colour glyphs (colorglyphs_linux.cpp) ----

        // Whether font draws in colour (COLR, CBDT or sbix): its glyphs go through drawColorGlyphs, not fill_glyph_run.
        bool isColorFont(const BLFont& font);

        // Draws count glyphs of a colour font at placements (user units from origin, y down), as ctx's fill_glyph_run
        // would place them. foreground: the colour a COLR glyph's "text colour" layers take.
        void drawColorGlyphs(BLContext& ctx, const BLFont& font, const std::uint32_t* glyphs, const BLPoint* placements,
                             std::size_t count, BLPoint origin, BLRgba32 foreground);

        // Whether the grapheme cluster text[from, to) is shown as an emoji: a character shown so by default, or one
        // asked for with U+FE0F, a keycap, skin tone, flag; U+FE0E asks for text instead.
        bool wantsEmoji(const std::u16string& text, std::size_t from, std::size_t to);

        // HarfBuzz's font for font's face (font units), as shapeText uses.
        hb_font_t* harfBuzzFont(const BLFont& font);

        // ---- Analysis ----

        // Text with nothing beyond Latin (no combining marks, one script, left to right): none of the rest is needed.
        bool isSimpleText(const std::u16string& text);

        // stops[i]: whether a grapheme cluster starts at i, for 0 to text.size() (both ends are stops).
        void graphemeStops(const std::u16string& text, std::vector<std::uint8_t>& stops);

        // breaks[i]: whether a line may be broken before i, for 0 to text.size() (UAX 14; not at 0, always at the end).
        void lineBreaks(const std::u16string& text, std::vector<std::uint8_t>& breaks);

        struct ScriptRun {
            std::size_t from = 0, to = 0;
            std::uint32_t script = 0;   // ISO 15924 tag
        };
        std::vector<ScriptRun> scriptRuns(const std::u16string& text);

        struct VisualRun {
            std::size_t from = 0, to = 0;
            bool rightToLeft = false;
        };

        // The bidirectional algorithm over one line of text. Its base direction is its first strong character's, left to
        // right if it has none.
        class BidiText {
        public:
            explicit BidiText(const std::u16string& text);
            ~BidiText();
            BidiText(const BidiText&) = delete;
            BidiText& operator=(const BidiText&) = delete;

            bool baseRightToLeft() const { return (baseLevel_ & 1) != 0; }
            // Whether anything in it runs right to left; if not, everything is one left-to-right run.
            bool anyRightToLeft() const { return any_; }
            std::uint8_t level(std::size_t at) const { return at < levels_.size() ? levels_[at] : 0; }
            // text[from, to) as a row of its own: its runs, left to right.
            std::vector<VisualRun> row(std::size_t from, std::size_t to) const;

        private:
            std::u16string text_;   // with paragraph separators blanked: the caller's line is one paragraph
            std::vector<std::uint8_t> levels_;
            std::uint8_t baseLevel_ = 0;
            bool any_ = false;
            const void* paragraph_ = nullptr;
        };

    }

}
