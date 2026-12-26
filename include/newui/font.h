#pragma once

#include <cmath>
#include <string>
#include <vector>

#include <blend2d/blend2d.h>

#include "newui/fontmanager.h"

namespace newui {

    // Shaped-text measurements from Font::measureText() below - width is
    // the shaped advance (how wide the text renders); ascent/descent come
    // from the font itself (not the specific text), for vertical centering
    // independent of which glyphs happen to be present.
    struct TextMetrics {
        float width = 0.0f;
        float ascent = 0.0f;
        float descent = 0.0f;
    };

    // ---- Text drawn with Blend2D ----
    // A BLFont draws a box for each character it doesn't have. These set such characters in the font the system has for them (Chinese,
    // Arabic, emoji: as outlines in the text colour, in colour on Linux) and the rest in font. Measure and draw text with them, never
    // with BLContext::fill_utf8_text() or a BLGlyphBuffer, so that what is measured is what is drawn. Text is one line of UTF-8. A
    // string font has every character of costs no more than Blend2D's own call.

    // How wide the text is.
    double textWidth(const BLFont& font, const std::string& text);

    // Fills the text in ctx's fill style; origin is its baseline's start.
    void fillText(BLContext& ctx, const BLPoint& origin, const BLFont& font, const std::string& text);

    // Adds the text's outlines to path, its baseline starting at transform's origin, and returns how wide it is.
    double addTextOutlines(BLPath& path, const BLMatrix2D& transform, const BLFont& font, const std::string& text);

    // Part of a text that is set in one font.
    // @reflect ignore=true
    struct FontRun {
        BLFont font;
        std::string text;
    };

    // The parts the functions above split text into, in its order. A cluster (a letter with its accents, an emoji sequence) is never
    // split; a character no font has stays in font, which draws one box for it.
    std::vector<FontRun> fontRuns(const BLFont& font, const std::string& text);

    // A font description (name, size, and style flags) that resolves to an
    // actual BLFont lazily, through FontManager, only when blFont() is
    // called. Font itself owns none of the BLFont data - the pointer
    // returned by blFont() is owned by FontManager's cache and stays valid
    // for the rest of the process's lifetime; Font just remembers which
    // cached instance it last resolved to and re-resolves when name/size/
    // bold/italic change.
    //
    // strikeThrough/underlined aren't resolved into the BLFont at all -
    // blend2d has no such concept on BLFont itself, so these are plain
    // storage for whoever paints this font's text to act on (e.g. stroking
    // an extra line through/under the drawn glyphs).
    class Font {
    public:
        Font() = default;
        Font(const std::string& name, float size) : name_(name), size_(size) {}

        const std::string& name() const { return name_; }
        void setName(const std::string& name) {
            if (name_ != name) {
                name_ = name;
                dirty_ = true;
            }
        }

        float size() const { return size_; }
        void setSize(float size) {
            if (size_ != size) {
                size_ = size;
                dirty_ = true;
            }
        }

        bool bold() const { return bold_; }
        void setBold(bool bold) {
            if (bold_ != bold) {
                bold_ = bold;
                dirty_ = true;
            }
        }

        bool italic() const { return italic_; }
        void setItalic(bool italic) {
            if (italic_ != italic) {
                italic_ = italic;
                dirty_ = true;
            }
        }

        bool strikeThrough() const { return strikeThrough_; }
        void setStrikeThrough(bool strikeThrough) { strikeThrough_ = strikeThrough; }

        bool underlined() const { return underlined_; }
        void setUnderlined(bool underlined) { underlined_ = underlined; }

        // Resolves (if name/size/bold/italic changed since the last call)
        // and returns the underlying BLFont via FontManager, which owns
        // it. Returns nullptr if name doesn't resolve to a loadable font -
        // see FontManager::createFont(). bold/italic are folded into the
        // name FontManager is asked to resolve (e.g. "Arial" -> "Arial
        // Bold"), matching how Windows registers style-specific font
        // faces under their own names. A family without the styled face
        // (Selawik, the Linux UI font, has no italic) gets the nearest one
        // it has: Bold Italic, then Bold, then the plain face - as text
        // drawing does, rather than no font at all.
        BLFont* blFont() const {
            if (dirty_) {
                FontManager& fonts = FontManager::instance();
                blFont_ = nullptr;
                if (bold_ && italic_) {
                    blFont_ = fonts.getFont(name_ + " Bold Italic", size_);
                }
                if (blFont_ == nullptr && bold_) {
                    blFont_ = fonts.getFont(name_ + " Bold", size_);
                }
                if (blFont_ == nullptr && italic_ && !bold_) {
                    blFont_ = fonts.getFont(name_ + " Italic", size_);
                }
                if (blFont_ == nullptr) {
                    blFont_ = fonts.getFont(name_, size_);
                }
                dirty_ = false;
            }
            return blFont_;
        }

        // A font with no name is not a face: it stands for "the UI font" at the control's size, which is what a control's style
        // starts with. Its size is relative to 12 (FontManager::resolveAutomatic()): 12 is the size's own text, 16 a third larger.
        // ViewStyle::resolvedFont() turns it into a real font.
        bool isAutomatic() const { return name_.empty(); }

        // Vertical space around the text of a button, a field or a list row: every control's height is this font's line plus it on both
        // sides, so heights follow the font and the controls of one font are all the same size. Small and Mini controls are tighter.
        static constexpr float kControlPadding = 4.0f;
        static float controlPadding(ControlSize size) {
            if (size == ControlSize::Small) {
                return 3.0f;
            }
            if (size == ControlSize::Mini) {
                return 2.0f;
            }
            return kControlPadding;
        }

        // ascent + descent of the resolved font, rounded up to whole pixels; 0 if the font does not resolve.
        float lineHeight() const {
            const BLFont* font = blFont();
            if (font == nullptr) {
                return 0.0f;
            }
            const BLFontMetrics& fm = font->metrics();
            return float(std::ceil(fm.ascent + fm.descent));
        }

        // The height of a button, a text field or a list row of this size set in this font.
        float controlHeight(ControlSize size = ControlSize::Regular) const {
            return lineHeight() + 2.0f * controlPadding(size);
        }

        // Shapes text against blFont() (textWidth() above) and returns its
        // advance width plus this font's own ascent/descent - a
        // default-constructed (all-zero) TextMetrics if blFont() can't
        // resolve. Used for centering/sizing a drawn label (see
        // newui::MenuBar's button labels, menus.cpp).
        TextMetrics measureText(const std::string& text) const {
            TextMetrics result;

            BLFont* font = blFont();
            if (font == nullptr) {
                return result;
            }

            result.width = float(textWidth(*font, text));

            const BLFontMetrics& fm = font->metrics();
            result.ascent = fm.ascent;
            result.descent = fm.descent;
            return result;
        }

    private:
        std::string name_;
        float size_ = 12.0f;
        bool bold_ = false;
        bool italic_ = false;
        bool strikeThrough_ = false;
        bool underlined_ = false;

        mutable BLFont* blFont_ = nullptr;
        mutable bool dirty_ = true;
    };

    // The origin of a run of text (its baseline start, as BLContext::fill_utf8_text() takes it) moved to the nearest whole device
    // pixel. Blend2D draws glyphs from unhinted outlines, so a baseline that falls between two pixel rows smears every horizontal
    // stroke over both; centred text almost always lands there. Measured in device pixels through the context's whole transform,
    // because views are painted at their (often fractional) bounds. Left as it is when the context scales or rotates.
    inline BLPoint pixelSnappedText(const BLContext& ctx, const BLPoint& origin) {
        const BLMatrix2D& transform = ctx.final_transform();
        if (transform.type() > BL_TRANSFORM_TYPE_TRANSLATE) {
            return origin;
        }
        return BLPoint(std::round(origin.x + transform.m20) - transform.m20, std::round(origin.y + transform.m21) - transform.m21);
    }

}
