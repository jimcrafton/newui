// The Linux half of newui::text: TextRenderer and TextLayoutEngine on HarfBuzz, SheenBidi, libunibreak and fontconfig's
// fallback fonts (textshaping_linux.h), drawn with Blend2D (docs/linux-wayland-port-plan.md 7.8). The shared model
// classes (Caret, TextSelection, TextStorage, TextModel, drawTextDecoration) are in src/text.cpp.
//
// The line model is the Mac engine's (src/apple/text_apple.cpp): the text is laid out one line per layout, or where a
// collapsed TextFold hides text, the lines it joins (text before the fold, its placeholder, the text after); segments
// map layout columns back to text offsets.
//
// Each line is shaped once, in stretches of one font, direction and script. Columns are UTF-16 units; the advance of a
// grapheme cluster belongs to its first column, the others have none and no caret stands before them. Rows (word wrap)
// take columns in logical order, and each row puts its own in visual order: text running right to left goes leftwards
// from its right edge. A line's base direction is its first strong character's; lines start at the left either way.
// TODO(linuxport): a word broken inside (wider than a row) keeps the shapes it had whole.
#include "newui/text.h"
#include "../text_platform.h"
#include "../fontruns.h"
#include "textshaping_linux.h"
#include "appearance_linux.h"
#include "newui/font.h"
#include "newui/fontmanager.h"

#include <blend2d/blend2d.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <memory>
#include <string>

namespace newui::text {

    namespace {

        struct FontKey {
            std::string name;
            float size;
            bool bold, italic;
        };

        std::string keyString(const FontKey& k) {
            return k.name + "|" + std::to_string(k.size) + (k.bold ? "|b" : "|") + (k.italic ? "i" : "");
        }

        bool isHighSurrogate(char16_t c) { return c >= 0xD800 && c <= 0xDBFF; }
        bool isLowSurrogate(char16_t c) { return c >= 0xDC00 && c <= 0xDFFF; }
        bool isBreakingSpace(char16_t c) { return c == u' ' || c == u'\t'; }

        // What a column's text was asked to be set in, for finding a fallback font like it.
        struct FontStyle {
            std::string name;
            bool bold, italic;
        };

        // How far a synthesized oblique leans: x moves by this much per unit of height above the baseline (about 11
        // degrees), for an italic asked of a family with no italic face - DirectWrite and Core Text do the same.
        constexpr double kObliqueSlant = 0.2;

        // A resolved font: the face, and whether it's drawn slanted because italic was asked for and there's none.
        struct Face {
            const BLFont* font = nullptr;
            bool oblique = false;
            bool operator==(const Face& o) const { return font == o.font && oblique == o.oblique; }
            bool operator!=(const Face& o) const { return !(*this == o); }
        };
    }

    namespace detail {
        // GNOME's cursor-blink and cursor-blink-time, through the settings portal (appearance_linux.h); 530 elsewhere.
        unsigned caretBlinkMilliseconds() { return newui::detail::desktopCaretBlinkMs(); }
    }

    std::uint32_t Caret::systemCaretWidth() {
        return 1;
    }

    // ---- DirectWriteResources: Windows-only; nothing here. ----

    struct DirectWriteResources::Impl {};
    DirectWriteResources::DirectWriteResources() : impl_(std::make_unique<Impl>()) {}
    DirectWriteResources::~DirectWriteResources() = default;

    // ---- TextLayoutEngine ----

    struct TextLayoutEngine::Impl {
        struct Placeholder {
            std::size_t layoutStart = 0;
            std::size_t length = 0;
            std::size_t foldStart = 0;
            std::size_t foldEnd = 0;
            bool inlay = false;   // an inlay's stand-in: foldStart == foldEnd, its offset
            Color color;          // an inlay's text color
            Color background;     // an inlay's background
        };
        // One shaped run of a line: glyphs of one font, positioned relative to their cluster's column.
        struct GlyphRun {
            const BLFont* font = nullptr;
            bool oblique = false;
            std::vector<std::uint32_t> glyphs;
            std::vector<std::size_t> columns;   // the layout column each glyph's cluster starts at
            std::vector<std::size_t> ends;      // and the one after it
            std::vector<BLPoint> offsets;       // from the cluster's left edge: earlier glyphs of it plus placement
        };
        // One wrapped row: layout columns [start, start + length).
        struct Row {
            std::size_t start = 0;
            std::size_t length = 0;
            std::vector<float> lefts, widths;   // where each column is, from the row's left edge
            std::vector<newui::detail::VisualRun> runs;   // its columns in visual order
            float top = 0.0f;        // within the text line
            float height = 0.0f;
            float ascent = 0.0f;
            float width = 0.0f;      // without trailing whitespace

            // The edge a caret before column col stands at: its left, or in right-to-left text its right. After the last
            // column: the far edge of that one.
            float caretX(std::size_t col) const {
                if (lefts.empty()) { return 0.0f; }
                const std::size_t i = col <= start ? 0 : std::min(col - start, lefts.size());
                const bool after = i == lefts.size();
                const std::size_t at = after ? i - 1 : i;
                return rightToLeft(start + at) != after ? lefts[at] + widths[at] : lefts[at];
            }
            bool rightToLeft(std::size_t col) const {
                for (const auto& run : runs) {
                    if (col >= run.from && col < run.to) { return run.rightToLeft; }
                }
                return false;
            }
            // The edges of columns [from, to), all in one visual run.
            float leftOf(std::size_t from, std::size_t to) const {
                return std::min(lefts[from - start], lefts[to - 1 - start]);
            }
            float rightOf(std::size_t from, std::size_t to) const {
                const std::size_t a = from - start, b = to - 1 - start;
                return std::max(lefts[a] + widths[a], lefts[b] + widths[b]);
            }
        };
        // Underline / strikethrough over layout columns [from, to), metrics from the font it was set in.
        struct Decoration {
            std::size_t from = 0, to = 0;
            bool underline = false, strike = false;
            float underlinePos = 0.0f, thickness = 1.0f, strikePos = 0.0f;
        };
        struct Line {
            std::size_t start = 0;       // the text offset the line starts at
            std::size_t length = 0;      // its span of the text (hidden text included), not counting the line break
            std::size_t terminator = 0;  // the break's length: 0 (the last line), 1 or 2
            bool terminatorIsCr = false;
            std::size_t textLine = 0;    // the line of the text it starts on
            std::size_t textLines = 1;   // how many lines of the text it shows (a collapsed fold joins several)
            float top = 0.0f;
            float height = 0.0f;         // all rows
            std::u16string text;         // what's laid out: the visible text with placeholders
            std::vector<LayoutSegment> segments;
            std::vector<Placeholder> placeholders;
            std::vector<TextFontRun> fontRuns;   // in layout positions
            std::size_t layoutId = 0;    // another one each time its rows are laid out
            std::vector<Row> rows;       // never empty
            std::vector<Decoration> decorations;
            std::vector<GlyphRun> runs;
            std::vector<std::uint8_t> stops;   // graphemeStops(); empty: a caret can stand before every column

            // The grapheme cluster boundary after col, or before it; within [from, to].
            std::size_t nextStop(std::size_t col, std::size_t to) const {
                do { ++col; } while (col < to && !stops.empty() && !stops[col]);
                return std::min(col, to);
            }
            std::size_t previousStop(std::size_t col, std::size_t from) const {
                do { --col; } while (col > from && !stops.empty() && !stops[col]);
                return std::max(col, from);
            }

            std::size_t end() const { return start + length; }

            std::size_t toLayout(std::size_t offset) const {
                for (const LayoutSegment& segment : segments) {
                    if (offset >= segment.textStart && offset <= segment.textStart + segment.length) {
                        return segment.layoutStart + (offset - segment.textStart);
                    }
                }
                for (const Placeholder& placeholder : placeholders) {
                    if (offset > placeholder.foldStart && offset < placeholder.foldEnd) {
                        return placeholder.layoutStart;
                    }
                }
                return text.size();
            }
            std::size_t toText(std::size_t layoutOffset) const {
                for (const Placeholder& placeholder : placeholders) {
                    if (layoutOffset > placeholder.layoutStart && layoutOffset < placeholder.layoutStart + placeholder.length) {
                        return (layoutOffset - placeholder.layoutStart) * 2 <= placeholder.length ? placeholder.foldStart : placeholder.foldEnd;
                    }
                }
                for (const LayoutSegment& segment : segments) {
                    if (layoutOffset >= segment.layoutStart && layoutOffset <= segment.layoutStart + segment.length) {
                        return segment.textStart + (layoutOffset - segment.layoutStart);
                    }
                }
                return end();
            }
        };
        std::map<std::string, Font> fonts;   // Font owns nothing; FontManager keeps the BLFonts alive
        std::string lastFontKey;
        std::vector<Line> lines;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        std::size_t lastBuilt = 0;
        std::size_t fullLayouts = 0;
        std::size_t nextLayoutId = 1;

        // The face for k: an italic with no italic face to draw it is the upright face slanted.
        Face faceFor(const FontKey& k) {
            Face face{ fontFor(k), false };
            if (k.italic && face.font != nullptr) {
                face.oblique = face.font == fontFor(FontKey{ k.name, k.size, k.bold, false });
            }
            return face;
        }

        // The BLFont for k: the named face, else the UI font in the same style, else the plain UI font.
        const BLFont* fontFor(const FontKey& k) {
            const std::string key = keyString(k);
            auto it = fonts.find(key);
            if (it == fonts.end()) {
                Font font(k.name.empty() ? FontManager::getSystemFont().name() : k.name, k.size > 0.0f ? k.size : 12.0f);
                font.setBold(k.bold);
                font.setItalic(k.italic);
                it = fonts.emplace(key, font).first;
            }
            if (const BLFont* found = it->second.blFont(); found != nullptr) {
                return found;
            }
            if (!k.name.empty()) {
                return fontFor(FontKey{ std::string(), k.size, k.bold, k.italic });
            }
            if (k.bold || k.italic) {
                return fontFor(FontKey{ std::string(), k.size, false, false });
            }
            return nullptr;
        }

        std::size_t lineForOffset(std::size_t offset) const {
            std::size_t lo = 0, hi = lines.size();
            while (hi - lo > 1) {
                std::size_t mid = (lo + hi) / 2;
                if (lines[mid].start <= offset) { lo = mid; } else { hi = mid; }
            }
            return lo;
        }
        std::size_t lineForY(float y) const {
            std::size_t lo = 0, hi = lines.size();
            while (hi - lo > 1) {
                std::size_t mid = (lo + hi) / 2;
                if (lines[mid].top <= y) { lo = mid; } else { hi = mid; }
            }
            return lo;
        }
        static std::size_t rowForCol(const Line& line, std::size_t col) {
            for (std::size_t r = 0; r + 1 < line.rows.size(); ++r) {
                if (col < line.rows[r + 1].start) { return r; }
            }
            return line.rows.size() - 1;
        }
        static std::size_t rowForY(const Line& line, float y) {
            const float rel = y - line.top;
            for (std::size_t r = 0; r + 1 < line.rows.size(); ++r) {
                if (rel < line.rows[r + 1].top) { return r; }
            }
            return line.rows.size() - 1;
        }
        static std::size_t rowEnd(const Line& line, std::size_t r) {
            return r + 1 < line.rows.size() ? line.rows[r + 1].start : line.text.size();
        }
        // The rects the layout range [from, to) covers: one per row, or more where the row runs in both directions.
        static void appendRangeRects(const Line& line, std::size_t from, std::size_t to, std::vector<Rect>& out) {
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const Row& row = line.rows[r];
                bool open = false;   // the last rect of out is this row's, up to right
                float right = 0.0f;
                for (const auto& run : row.runs) {
                    const std::size_t a = std::max(from, run.from);
                    const std::size_t b = std::min(to, run.to);
                    if (b <= a) { continue; }
                    const float x0 = row.leftOf(a, b), x1 = row.rightOf(a, b);
                    if (x1 <= x0) { continue; }
                    if (open && std::fabs(x0 - right) < 0.01f) {
                        Rect& last = out.back();
                        last = Rect(last.left(), last.top(), x1 - last.left(), last.height());
                    } else {
                        out.emplace_back(x0, line.top + row.top, x1 - x0, row.height);
                    }
                    open = true;
                    right = x1;
                }
            }
        }
    };

    TextLayoutEngine::TextLayoutEngine() : impl_(std::make_unique<Impl>()) {}
    TextLayoutEngine::~TextLayoutEngine() = default;

    bool TextLayoutEngine::update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap,
            const std::vector<TextFontRun>& fontRuns, const std::vector<TextFold>& folds, std::size_t tabWidth,
            const std::vector<TextInlay>& inlays) {
        Impl& impl = *impl_;

        const PieceTree snapshot = storage.snapshot();
        const std::size_t textSize = snapshot.length();
        // Only collapsed folds matter, outermost first where they start together.
        std::vector<TextFold> collapsed;
        for (const TextFold& fold : folds) {
            if (fold.collapsed && fold.length > 0 && fold.start < textSize) { collapsed.push_back(fold); }
        }
        std::sort(collapsed.begin(), collapsed.end(), [](const TextFold& a, const TextFold& b) {
            return a.start != b.start ? a.start < b.start : a.length > b.length;
        });
        std::vector<TextInlay> sortedInlays;
        for (const TextInlay& inlay : inlays) {
            if (!inlay.text.empty() && inlay.offset <= textSize) { sortedInlays.push_back(inlay); }
        }
        std::stable_sort(sortedInlays.begin(), sortedInlays.end(),
            [](const TextInlay& a, const TextInlay& b) { return a.offset < b.offset; });

        const FontKey baseKey{ font.name(), font.size(), font.bold(), font.italic() };
        const std::string baseKeyString = keyString(baseKey);
        const bool sameShape = baseKeyString == impl.lastFontKey && lastMaxWidth_ == maxWidth && lastMaxHeight_ == maxHeight
            && lastWordWrap_ == wordWrap && lastTabWidth_ == tabWidth && !impl.lines.empty();
        const bool sameText = sameShape && snapshot.equals(lastText_);
        const bool sameStandIns = lastFolds_ == collapsed && lastInlays_ == sortedInlays;
        if (sameText && sameStandIns && lastFontRuns_ == fontRuns) {
            impl.lastBuilt = 0;   // nothing was laid out this time
            return true;
        }

        const Face baseFace = impl.faceFor(baseKey);
        const BLFont* baseFont = baseFace.font;
        if (baseFont == nullptr) {
            return false;   // not one font on the system Blend2D can read
        }
        const BLFontMetrics& baseMetrics = baseFont->metrics();

        // A tab advances to the next multiple of tabWidth digit widths.
        float tabStop = 0.0f;
        if (tabWidth > 0) {
            std::vector<newui::detail::ShapedGlyph> zero;
            newui::detail::shapeText(*baseFont, u"0", 0, 1, false, newui::detail::scriptRuns(u"0").front().script, zero);
            if (zero.size() == 1) { tabStop = zero[0].advance * static_cast<float>(tabWidth); }
        }
        if (tabStop <= 0.0f) { tabStop = 4.0f * (baseKey.size > 0.0f ? baseKey.size : 12.0f); }

        const detail::FontRunList sortedRuns = detail::sortedFontRuns(fontRuns);

        auto decorationFor = [](const BLFont* f, std::size_t from, std::size_t to, bool underline, bool strike) {
            Impl::Decoration d;
            d.from = from; d.to = to; d.underline = underline; d.strike = strike;
            const BLFontMetrics& m = f->metrics();
            d.underlinePos = -m.underline_position;   // Blend2D measures it downwards; stored as height above the baseline
            d.thickness = std::max(1.0f, m.underline_thickness);
            d.strikePos = m.x_height * 0.5f;
            return d;
        };

        // Lays out one line (segments / placeholders / text / font runs already filled in): its glyphs and rows.
        auto finish = [&](Impl::Line& line) {
            line.rows.clear();
            line.decorations.clear();
            line.runs.clear();
            line.stops.clear();
            line.layoutId = impl.nextLayoutId++;
            ++impl.lastBuilt;
            const std::size_t n = line.text.size();

            // The font of each column: the base font, or the run that sets it.
            std::vector<Face> fontOf(n, baseFace);
            std::vector<FontStyle> styles{ FontStyle{ font.name(), font.bold(), font.italic() } };
            std::vector<std::uint32_t> styleAt;   // which of styles each column has; empty: all the first
            const auto styleOf = [&](std::size_t c) -> const FontStyle& { return styles[styleAt.empty() ? 0 : styleAt[c]]; };
            if (n > 0) {
                if (font.underlined() || font.strikeThrough()) {
                    line.decorations.push_back(decorationFor(baseFont, 0, n, font.underlined(), font.strikeThrough()));
                }
                for (const TextFontRun& run : line.fontRuns) {
                    const std::size_t la = run.start;
                    const std::size_t lb = run.start + run.length;
                    const FontKey key{ run.fontName.empty() ? font.name() : run.fontName,
                        run.fontSize > 0.0f ? run.fontSize : font.size(), font.bold() || run.bold, font.italic() || run.italic };
                    Face runFace = impl.faceFor(key);
                    if (runFace.font == nullptr) { runFace = baseFace; }
                    const BLFont* runFont = runFace.font;
                    std::fill(fontOf.begin() + static_cast<std::ptrdiff_t>(la), fontOf.begin() + static_cast<std::ptrdiff_t>(lb), runFace);
                    if (styleAt.empty()) { styleAt.assign(n, 0); }
                    styles.push_back(FontStyle{ key.name, key.bold, key.italic });
                    std::fill(styleAt.begin() + static_cast<std::ptrdiff_t>(la), styleAt.begin() + static_cast<std::ptrdiff_t>(lb),
                              std::uint32_t(styles.size() - 1));
                    if (run.underline || run.strikethrough) {
                        line.decorations.push_back(decorationFor(runFont, la, lb, run.underline, run.strikethrough));
                    }
                }
            }

            // Where carets can stand, lines can break, and what runs right to left. Latin text needs none of it but breaks.
            const bool simple = newui::detail::isSimpleText(line.text);
            if (!simple) { newui::detail::graphemeStops(line.text, line.stops); }
            std::unique_ptr<newui::detail::BidiText> bidi;
            if (!simple) {
                bidi = std::make_unique<newui::detail::BidiText>(line.text);
                if (!bidi->anyRightToLeft()) { bidi.reset(); }
            }

            // Characters a font doesn't have come from the one the desktop would use instead, whole clusters at a time.
            // Emoji come from the colour emoji font when there is one, even where the font has a plain glyph for them.
            for (std::size_t c = 0; c < n;) {
                const std::size_t next = line.nextStop(c, n);
                if (!simple && line.text[c] != u'\t' && newui::detail::wantsEmoji(line.text, c, next)) {
                    const BLFont* emoji = newui::detail::emojiFont(fontOf[c].font->size());
                    if (emoji != nullptr && newui::detail::fontCovers(*emoji, line.text, c, next)) {
                        std::fill(fontOf.begin() + std::ptrdiff_t(c), fontOf.begin() + std::ptrdiff_t(next), Face{ emoji, false });
                        c = next;
                        continue;
                    }
                }
                if (line.text[c] != u'\t' && !newui::detail::fontCovers(*fontOf[c].font, line.text, c, next)) {
                    const bool pair = next > c + 1 && isHighSurrogate(line.text[c]) && isLowSurrogate(line.text[c + 1]);
                    const char32_t character = pair
                        ? 0x10000 + ((char32_t(line.text[c]) - 0xD800) << 10) + (char32_t(line.text[c + 1]) - 0xDC00) : char32_t(line.text[c]);
                    const FontStyle& style = styleOf(c);
                    const newui::detail::FallbackFont other = newui::detail::fallbackFont(character,
                        style.name, fontOf[c].font->size(), style.bold, style.italic);
                    if (other.font != nullptr) {
                        std::fill(fontOf.begin() + std::ptrdiff_t(c), fontOf.begin() + std::ptrdiff_t(next),
                                  Face{ other.font, style.italic && !other.italic });
                    }
                }
                c = next;
            }

            // Shape each stretch of one font, direction and script. A cluster of several characters (a ligature) is shared
            // out evenly among their columns, so a caret can stand inside it.
            std::vector<float> advance(n, 0.0f);
            std::vector<std::uint8_t> whole(n + 1, 1);   // whether a row can start at this column: not inside a cluster
            float ascent = baseMetrics.ascent, descent = baseMetrics.descent, gap = baseMetrics.line_gap;
            const std::vector<newui::detail::ScriptRun> scripts = newui::detail::scriptRuns(line.text);
            std::size_t scriptAt = 0;
            std::vector<newui::detail::ShapedGlyph> shaped;
            std::vector<std::size_t> clusters;
            for (std::size_t from = 0; from < n;) {
                while (scriptAt + 1 < scripts.size() && scripts[scriptAt].to <= from) { ++scriptAt; }
                const Face face = fontOf[from];
                const BLFont* f = face.font;
                const std::uint8_t level = bidi ? bidi->level(from) : 0;
                ascent = std::max(ascent, f->metrics().ascent);
                descent = std::max(descent, f->metrics().descent);
                gap = std::max(gap, f->metrics().line_gap);
                if (line.text[from] == u'\t') {   // nothing to draw; its width depends on where it lands: set per row
                    ++from;
                    continue;
                }
                const std::size_t limit = std::min(n, std::max(scripts[scriptAt].to, from + 1));
                std::size_t to = from + 1;
                while (to < limit && fontOf[to] == face && line.text[to] != u'\t' && (!bidi || bidi->level(to) == level)) { ++to; }

                newui::detail::shapeText(*f, line.text, from, to, (level & 1) != 0, scripts[scriptAt].script, shaped);
                clusters.clear();
                for (const auto& glyph : shaped) { clusters.push_back(glyph.cluster); }
                std::sort(clusters.begin(), clusters.end());
                clusters.erase(std::unique(clusters.begin(), clusters.end()), clusters.end());
                const auto clusterEnd = [&](std::size_t start) {
                    const auto next = std::upper_bound(clusters.begin(), clusters.end(), start);
                    return next != clusters.end() ? *next : to;
                };

                Impl::GlyphRun run;
                run.font = f;
                run.oblique = face.oblique;
                for (std::size_t g = 0; g < shaped.size();) {
                    const std::size_t start = shaped[g].cluster, end = clusterEnd(start);
                    float width = 0.0f;
                    for (; g < shaped.size() && shaped[g].cluster == start; ++g) {
                        run.glyphs.push_back(shaped[g].id);
                        run.columns.push_back(start);
                        run.ends.push_back(end);
                        run.offsets.emplace_back(width + shaped[g].x, shaped[g].y);
                        width += shaped[g].advance;
                    }
                    std::size_t characters = 0;
                    for (std::size_t c = start; c < end; c = line.nextStop(c, end)) { ++characters; }
                    for (std::size_t c = start; c < end; c = line.nextStop(c, end)) { advance[c] += width / float(characters); }
                    for (std::size_t c = start + 1; c < end; ++c) { whole[c] = 0; }
                }
                line.runs.push_back(std::move(run));
                from = to;
            }
            for (std::size_t c = 1; c < n && !line.stops.empty(); ++c) { whole[c] = whole[c] && line.stops[c]; }
            std::vector<std::uint8_t> breaks;
            if (wordWrap && maxWidth > 0.0f) { newui::detail::lineBreaks(line.text, breaks); }

            // Whole pixels, so baselines and row edges land on pixel boundaries (crisp lines, decorations).
            const float rowAscent = std::ceil(ascent);
            const float rowHeight = rowAscent + std::ceil(descent) + std::round(gap);

            const auto tabEnd = [tabStop](float x) { return (std::floor(x / tabStop + 1e-4f) + 1.0f) * tabStop; };

            // Puts a row's columns in visual order, left to right, tabs reaching to the tab stops.
            auto place = [&](Impl::Row& row) {
                const std::size_t end = row.start + row.length;
                if (bidi) {
                    row.runs = bidi->row(row.start, end);
                } else if (row.length > 0) {
                    row.runs.push_back({ row.start, end, false });
                }
                row.lefts.assign(row.length, 0.0f);
                row.widths.assign(row.length, 0.0f);
                float x = 0.0f;
                for (const auto& run : row.runs) {
                    for (std::size_t i = 0; i < run.to - run.from; ++i) {
                        const std::size_t c = run.rightToLeft ? run.to - 1 - i : run.from + i;
                        const float w = line.text[c] == u'\t' ? tabEnd(x) - x : advance[c];
                        row.lefts[c - row.start] = x;
                        row.widths[c - row.start] = w;
                        x += w;
                    }
                }
                std::size_t visible = row.length;
                while (visible > 0 && isBreakingSpace(line.text[row.start + visible - 1])) { --visible; }
                if (visible == 0) { return; }
                float left = row.lefts[0], right = 0.0f;
                for (std::size_t i = 0; i < visible; ++i) {
                    left = std::min(left, row.lefts[i]);
                    right = std::max(right, row.lefts[i] + row.widths[i]);
                }
                // The spaces a wrapped row ends with hang over its edge; in a right-to-left line that is the left one.
                if (end < n && left > 0.0f) {
                    for (float& l : row.lefts) { l -= left; }
                    right -= left;
                }
                row.width = right;
            };

            std::size_t at = 0;
            float rowTop = 0.0f;
            do {
                std::size_t count = n - at;
                if (wordWrap && maxWidth > 0.0f && count > 0) {
                    // The longest stretch whose text (trailing whitespace hangs) fits, ending where a line may break if one
                    // does; a word wider than the row breaks where it stops fitting, keeping at least one character.
                    float x = 0.0f;
                    std::size_t lastBreak = 0;   // columns after `at`, to the last place a line may break
                    std::size_t fit = 0;
                    std::size_t c = at;
                    for (; c < n; ++c) {
                        const char16_t ch = line.text[c];
                        const float next = ch == u'\t' ? tabEnd(x) : x + advance[c];
                        if (!isBreakingSpace(ch) && next > maxWidth && c > at) { break; }
                        x = next;
                        if (breaks[c + 1] && whole[c + 1]) { lastBreak = c + 1 - at; }
                        if (whole[c + 1]) { fit = c + 1 - at; }
                    }
                    if (c < n) {
                        count = lastBreak > 0 ? lastBreak : std::max<std::size_t>(fit, 1);
                        while (at + count < n && !whole[at + count]) { ++count; }   // don't split a cluster
                    }
                }
                Impl::Row row;
                row.start = at;
                row.length = count;
                place(row);
                row.ascent = rowAscent;
                row.height = rowHeight;
                row.top = rowTop;
                rowTop += row.height;
                line.rows.push_back(std::move(row));
                at += count;
            } while (at < n);
            line.height = rowTop;
        };

        // Lays out the lines from text offset from (a line's start) until one would start at stopAt or past it, or the text ends.
        auto build = [&](std::size_t from, std::size_t stopAt, std::vector<Impl::Line>& out) {
            std::size_t nextFold = static_cast<std::size_t>(std::lower_bound(collapsed.begin(), collapsed.end(), from,
                [](const TextFold& fold, std::size_t offset) { return fold.start < offset; }) - collapsed.begin());
            std::size_t nextInlay = static_cast<std::size_t>(std::lower_bound(sortedInlays.begin(), sortedInlays.end(), from,
                [](const TextInlay& inlay, std::size_t offset) { return inlay.offset < offset; }) - sortedInlays.begin());
            detail::FontRunSweep runSweep(sortedRuns);
            std::size_t pos = from;
            bool done = false;
            while (!done && pos < stopAt) {
                Impl::Line line;
                line.start = pos;
                while (true) {
                    std::size_t breakLength = 0;
                    const std::size_t lineBreak = storage.findLineBreak(pos, &breakLength);
                    const std::size_t end = lineBreak == TextStorage::npos ? textSize : lineBreak;
                    while (nextFold < collapsed.size() && collapsed[nextFold].start < pos) { ++nextFold; }   // inside hidden text
                    while (nextInlay < sortedInlays.size() && sortedInlays[nextInlay].offset < pos) { ++nextInlay; }   // likewise
                    const bool foldNext = nextFold < collapsed.size() && collapsed[nextFold].start <= end;
                    if (nextInlay < sortedInlays.size() && sortedInlays[nextInlay].offset <= end
                            && (!foldNext || sortedInlays[nextInlay].offset <= collapsed[nextFold].start)) {
                        const TextInlay& inlay = sortedInlays[nextInlay++];
                        line.segments.push_back({ pos, line.text.size(), inlay.offset - pos });
                        storage.appendTo(TextRange(pos, inlay.offset - pos), line.text);
                        Impl::Placeholder stand{ line.text.size(), inlay.text.size(), inlay.offset, inlay.offset };
                        stand.inlay = true;
                        stand.color = inlay.color;
                        stand.background = inlay.background;
                        line.placeholders.push_back(stand);
                        line.text += inlay.text;
                        pos = inlay.offset;
                        continue;
                    }
                    if (foldNext) {
                        const TextFold& fold = collapsed[nextFold++];
                        const std::size_t foldEnd = std::min(fold.start + fold.length, textSize);
                        line.segments.push_back({ pos, line.text.size(), fold.start - pos });
                        storage.appendTo(TextRange(pos, fold.start - pos), line.text);
                        line.placeholders.push_back({ line.text.size(), fold.placeholder.size(), fold.start, foldEnd });
                        line.text += fold.placeholder;
                        line.textLines += storage.countLineBreaks(TextRange(fold.start, foldEnd - fold.start));
                        pos = foldEnd;
                        continue;
                    }
                    line.segments.push_back({ pos, line.text.size(), end - pos });
                    storage.appendTo(TextRange(pos, end - pos), line.text);
                    line.length = end - line.start;
                    line.terminator = lineBreak == TextStorage::npos ? 0 : breakLength;
                    line.terminatorIsCr = lineBreak != TextStorage::npos && storage.at(lineBreak) == u'\r';
                    done = lineBreak == TextStorage::npos;
                    pos = done ? textSize : lineBreak + breakLength;
                    break;
                }
                runSweep.lineRuns(line.segments, line.fontRuns);
                finish(line);
                out.push_back(std::move(line));
            }
        };

        impl.lastBuilt = 0;
        std::vector<Impl::Line> lines = std::move(impl.lines);
        // Whether lines has the new text's lines, their font runs aside; and what the edit replaced (nothing: no edit).
        bool keptLines = sameText && sameStandIns;
        std::size_t editStart = textSize;
        std::size_t oldEditEnd = textSize;
        std::size_t newEditEnd = textSize;
        if (sameShape && !sameText && sameStandIns) {
            // An edit re-lays out only the lines it touched: the lines wholly before the changed span, and the ones after
            // it (moved by the edit's delta), are kept.
            std::vector<Impl::Line> old = std::move(lines);
            const std::size_t oldSize = lastText_.length();
            const std::size_t shorter = std::min(oldSize, textSize);
            const std::size_t prefix = snapshot.commonPrefixLength(lastText_);
            const std::size_t suffix = snapshot.commonSuffixLength(lastText_, shorter - std::min(prefix, shorter));
            const std::ptrdiff_t delta = static_cast<std::ptrdiff_t>(textSize) - static_cast<std::ptrdiff_t>(oldSize);
            // Lines ending (break included) strictly inside the unchanged prefix: a following char is unchanged too, so a
            // "\r" still can't have become half of a new "\r\n".
            std::size_t keepHead = 0;
            std::size_t keepTailFrom = old.size();
            while (keepHead < old.size() && old[keepHead].terminator > 0
                    && old[keepHead].end() + old[keepHead].terminator < prefix) {
                ++keepHead;
            }
            // Lines starting past the unchanged suffix's first char (so the break before them is unchanged as well). Their
            // text moves by delta, which folds or inlays reaching past the edit would not follow - so those block it.
            bool movable = true;
            if (delta != 0) {
                for (const TextFold& f : collapsed) { movable = movable && f.start + f.length <= prefix; }
                for (const TextInlay& i : sortedInlays) { movable = movable && i.offset <= prefix; }
            }
            if (movable) {
                while (keepTailFrom > keepHead && old[keepTailFrom - 1].start > oldSize - suffix) { --keepTailFrom; }
            }
            lines.clear();
            lines.reserve(old.size() + 4);
            for (std::size_t i = 0; i < keepHead; ++i) { lines.push_back(std::move(old[i])); }
            const std::size_t from = keepHead == 0 ? 0 : lines.back().end() + lines.back().terminator;
            const std::size_t stopAt = keepTailFrom < old.size()
                ? static_cast<std::size_t>(static_cast<std::ptrdiff_t>(old[keepTailFrom].start) + delta) : textSize + 1;
            build(from, stopAt, lines);
            for (std::size_t i = keepTailFrom; i < old.size(); ++i) {
                Impl::Line& line = old[i];
                line.start = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(line.start) + delta);
                for (LayoutSegment& seg : line.segments) { seg.textStart = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(seg.textStart) + delta); }
                for (Impl::Placeholder& p : line.placeholders) {
                    p.foldStart = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(p.foldStart) + delta);
                    p.foldEnd = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(p.foldEnd) + delta);
                }
                lines.push_back(std::move(line));
            }
            keptLines = true;
            editStart = prefix;
            oldEditEnd = oldSize - suffix;
            newEditEnd = textSize - suffix;
        }
        // Then the lines whose font runs are different now (after an edit: any but the rebuilt ones, which have theirs).
        if (keptLines) {
            const std::vector<detail::IndexSpan> changed = detail::changedFontRuns(
                detail::sortedFontRuns(lastFontRuns_), sortedRuns, editStart, oldEditEnd, newEditEnd);
            keptLines = detail::refreshFontRuns(lines, sortedRuns, changed, finish);
        }
        if (!keptLines) {
            ++impl.fullLayouts;
            impl.lastBuilt = 0;
            lines.clear();
            build(0, textSize + 1, lines);
        }

        // Tops, line numbers and the content's extent, over every line.
        float top = 0.0f;
        std::size_t textLine = 0;
        impl.contentWidth = 0.0f;
        for (Impl::Line& line : lines) {
            line.top = top;
            line.textLine = textLine;
            top += line.height;
            textLine += line.textLines;
            for (const Impl::Row& row : line.rows) { impl.contentWidth = std::max(impl.contentWidth, row.width); }
        }
        impl.lines = std::move(lines);
        impl.contentHeight = top;
        impl.lastFontKey = baseKeyString;

        lastText_ = snapshot;
        lastMaxWidth_ = maxWidth;
        lastMaxHeight_ = maxHeight;
        lastWordWrap_ = wordWrap;
        lastFontRuns_ = fontRuns;
        lastFolds_ = std::move(collapsed);
        lastInlays_ = std::move(sortedInlays);
        lastTabWidth_ = tabWidth;
        return true;
    }

    std::vector<Rect> TextLayoutEngine::hitTestRange(const TextRange& range) const {
        std::vector<Rect> result;
        const auto& lines = impl_->lines;
        if (lines.empty() || range.length() == 0) {
            return result;
        }
        for (std::size_t i = impl_->lineForOffset(range.start()); i < lines.size() && lines[i].start < range.end(); ++i) {
            const Impl::Line& line = lines[i];
            for (const LayoutSegment& segment : line.segments) {
                const std::size_t segEnd = segment.textStart + segment.length;
                const std::size_t from = std::max(range.start(), segment.textStart);
                const std::size_t to = std::min(range.end(), segEnd);
                if (to > from) {
                    const std::size_t la = segment.layoutStart + (from - segment.textStart);
                    Impl::appendRangeRects(line, la, la + (to - from), result);
                }
            }
            // A range reaching into hidden text covers its placeholder.
            for (const Impl::Placeholder& p : line.placeholders) {
                if (!p.inlay && range.start() < p.foldEnd && range.end() > p.foldStart && p.length > 0) {
                    Impl::appendRangeRects(line, p.layoutStart, p.layoutStart + p.length, result);
                }
            }
            // The line break itself, when the range runs through it: a sliver at the line's end.
            if (line.terminator > 0 && range.start() <= line.end() && range.end() > line.end()) {
                const Impl::Row& row = line.rows.back();
                result.emplace_back(row.caretX(line.text.size()), line.top + row.top, row.height * 0.3f, row.height);
            }
        }
        return result;
    }

    void TextLayoutEngine::hitTestPosition(const TextPosition& position, Point& outTopLeft, float& outHeight) const {
        outTopLeft = Point();
        outHeight = 0.0f;
        if (impl_->lines.empty() || !position.isValid()) {
            return;
        }
        const Impl::Line& line = impl_->lines[impl_->lineForOffset(position.offset())];
        const std::size_t col = line.toLayout(position.offset());
        const Impl::Row& row = line.rows[Impl::rowForCol(line, col)];
        outTopLeft = Point(row.caretX(col), line.top + row.top);
        outHeight = row.height;
    }

    TextPosition TextLayoutEngine::hitTestPoint(const Point& p) const {
        if (impl_->lines.empty()) {
            return TextPosition();
        }
        const Impl::Line& line = impl_->lines[impl_->lineForY(p.y)];
        const std::size_t r = Impl::rowForY(line, p.y);
        const Impl::Row& row = line.rows[r];
        const std::size_t end = Impl::rowEnd(line, r);
        // The nearer edge of the character under the point: past its midpoint means after it (before it, in right-to-left
        // text). Beyond the row's ends, the nearest character's outer edge.
        std::size_t col = row.start;
        bool first = true;
        for (const auto& run : row.runs) {
            bool found = false;
            for (std::size_t at = run.rightToLeft ? run.to : run.from; at != (run.rightToLeft ? run.from : run.to);) {
                const std::size_t next = run.rightToLeft ? line.previousStop(at, run.from) : line.nextStop(at, run.to);
                const std::size_t a = std::min(at, next), b = std::max(at, next);   // one character, at its left edge
                const float left = row.leftOf(a, b), right = row.rightOf(a, b);
                if (first || p.x >= left) { col = at; }
                first = false;
                if (p.x < (left + right) * 0.5f) { found = true; break; }
                col = next;
                at = next;
            }
            if (found) { break; }
        }
        // The end of a wrapped (non-last) row is the start of the next: stay on this row.
        if (col == end && r + 1 < line.rows.size() && col > row.start) { col = line.previousStop(col, row.start); }
        return TextPosition(line.toText(col));
    }

    TextRange TextLayoutEngine::lineRange(const TextPosition& position) const {
        if (impl_->lines.empty() || !position.isValid()) {
            return TextRange();
        }
        const Impl::Line& line = impl_->lines[impl_->lineForOffset(position.offset())];
        const std::size_t r = Impl::rowForCol(line, line.toLayout(position.offset()));
        const std::size_t from = line.toText(line.rows[r].start);
        const std::size_t to = line.toText(Impl::rowEnd(line, r));
        return TextRange(from, to > from ? to - from : 0);
    }

    float TextLayoutEngine::contentHeight() const { return impl_->contentHeight; }
    float TextLayoutEngine::contentWidth() const { return impl_->contentWidth; }

    std::vector<Rect> TextLayoutEngine::placeholderRects(float top, float bottom) const {
        std::vector<Rect> result;
        const auto& lines = impl_->lines;
        if (lines.empty()) { return result; }
        for (std::size_t i = impl_->lineForY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            for (const Impl::Placeholder& p : lines[i].placeholders) {
                if (p.length > 0 && !p.inlay) { Impl::appendRangeRects(lines[i], p.layoutStart, p.layoutStart + p.length, result); }
            }
        }
        return result;
    }

    std::vector<InlayRect> TextLayoutEngine::inlayRects(float top, float bottom) const {
        std::vector<InlayRect> result;
        const auto& lines = impl_->lines;
        if (lines.empty()) { return result; }
        std::vector<Rect> rects;
        for (std::size_t i = impl_->lineForY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            for (const Impl::Placeholder& p : lines[i].placeholders) {
                if (!p.inlay) { continue; }
                rects.clear();
                Impl::appendRangeRects(lines[i], p.layoutStart, p.layoutStart + p.length, rects);
                for (const Rect& rect : rects) { result.push_back(InlayRect{ rect, p.color, p.background }); }
            }
        }
        return result;
    }

    bool TextLayoutEngine::foldAtPoint(const Point& localPoint, std::size_t& outFoldStart) const {
        if (impl_->lines.empty()) { return false; }
        const Impl::Line& line = impl_->lines[impl_->lineForY(localPoint.y)];
        if (line.placeholders.empty() || localPoint.y < line.top || localPoint.y >= line.top + line.height) { return false; }
        for (const Impl::Placeholder& p : line.placeholders) {
            if (p.inlay) { continue; }   // not a fold
            std::vector<Rect> rects;
            Impl::appendRangeRects(line, p.layoutStart, p.layoutStart + p.length, rects);
            for (const Rect& r : rects) {
                if (localPoint.x >= r.left() && localPoint.x < r.left() + r.width()
                        && localPoint.y >= r.top() && localPoint.y < r.top() + r.height()) {
                    outFoldStart = p.foldStart;
                    return true;
                }
            }
        }
        return false;
    }

    std::vector<WhitespaceMark> TextLayoutEngine::whitespaceMarks(float top, float bottom) const {
        std::vector<WhitespaceMark> marks;
        const auto& lines = impl_->lines;
        if (lines.empty()) { return marks; }
        auto mark = [&marks](const Impl::Line& line, std::size_t col, std::size_t endCol, WhitespaceKind kind, bool zeroWidth) {
            const Impl::Row& row = line.rows[Impl::rowForCol(line, col)];
            const float x0 = zeroWidth ? row.caretX(col) : row.leftOf(col, endCol);
            const float x1 = zeroWidth ? x0 : row.rightOf(col, endCol);
            marks.push_back({ kind, Rect(x0, line.top + row.top, x1 - x0, row.height) });
        };
        for (std::size_t i = impl_->lineForY(top); i < lines.size() && lines[i].top < bottom; ++i) {
            const Impl::Line& line = lines[i];
            for (const LayoutSegment& segment : line.segments) {   // placeholders aren't text
                for (std::size_t k = 0; k < segment.length; ++k) {
                    const std::size_t at = segment.layoutStart + k;
                    const char16_t ch = line.text[at];
                    if (ch == u' ') { mark(line, at, at + 1, WhitespaceKind::Space, false); }
                    else if (ch == u'\t') { mark(line, at, at + 1, WhitespaceKind::Tab, false); }
                }
            }
            if (line.terminator > 0) {
                mark(line, line.text.size(), line.text.size(),
                    line.terminator == 2 ? WhitespaceKind::CarriageReturnLineFeed
                        : line.terminatorIsCr ? WhitespaceKind::CarriageReturn : WhitespaceKind::LineFeed, true);
            }
        }
        return marks;
    }

    std::size_t TextLayoutEngine::lineCount() const { return impl_->lines.size(); }
    std::size_t TextLayoutEngine::lineStart(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].start : 0; }
    std::size_t TextLayoutEngine::lineLength(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].length : 0; }
    float TextLayoutEngine::lineTop(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].top : 0.0f; }
    float TextLayoutEngine::lineHeight(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].height : 0.0f; }
    std::size_t TextLayoutEngine::lineAt(std::size_t offset) const { return impl_->lines.empty() ? 0 : impl_->lineForOffset(offset); }
    std::size_t TextLayoutEngine::lineAtY(float y) const { return impl_->lines.empty() ? 0 : impl_->lineForY(y); }
    std::size_t TextLayoutEngine::lineNumber(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].textLine : 0; }
    float TextLayoutEngine::lineBaseline(std::size_t line) const {
        return line < impl_->lines.size() ? impl_->lines[line].top + impl_->lines[line].rows.front().ascent : 0.0f;
    }
    std::size_t TextLayoutEngine::layoutsBuiltLastUpdate() const { return impl_->lastBuilt; }
    std::size_t TextLayoutEngine::fullLayouts() const { return impl_->fullLayouts; }

    TextLayoutEngine::LineContent TextLayoutEngine::lineContent(std::size_t line) const {
        if (line >= impl_->lines.size()) {
            return LineContent();
        }
        const Impl::Line& from = impl_->lines[line];
        return LineContent{ from.text, from.segments, from.fontRuns, from.layoutId };
    }

    // ---- TextRenderer ----

    struct TextRenderer::Impl {
        std::vector<BLPoint> positions;   // reused between draws
        std::vector<std::uint32_t> glyphs;
    };

    TextRenderer::TextRenderer() : impl_(std::make_unique<Impl>()) {}
    TextRenderer::~TextRenderer() = default;

    bool TextRenderer::ensureRenderTarget(int, int) { return true; }
    bool TextRenderer::ensureOpaqueRenderTarget(int, int) { return true; }
    void TextRenderer::drawLayouts(BLContext&, int, int, const std::vector<LayoutPiece>&, const Color&, float,
        const std::vector<TextColorRun>&, const Color&) {}

    void TextRenderer::render(BLContext& ctx, int width, int height, const std::u16string& text,
            const Font& font, const Color& textColor, float scrollOffsetY, bool wordWrap,
            const std::vector<TextColorRun>& colorRuns) {
        TextStorage storage(text);
        TextLayoutEngine engine;
        engine.update(storage, font, static_cast<float>(width), static_cast<float>(height), wordWrap);
        render(ctx, width, height, engine, textColor, scrollOffsetY, colorRuns);
    }

    void TextRenderer::render(BLContext& ctx, int width, int height, const TextLayoutEngine& layout,
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color& foldColor) {
        if (width <= 0 || height <= 0) {
            return;
        }
        using LI = TextLayoutEngine::Impl;
        const auto& impl = *layout.impl_;

        struct Piece { std::size_t from, to; Color color; };
        std::vector<Piece> pieces;
        struct VisualPiece { std::size_t from, to; float left, right; bool rightToLeft; Color color; };
        std::vector<VisualPiece> visual;
        for (const auto& line : impl.lines) {
            if (line.top + line.height - scrollOffsetY < 0.0f) { continue; }
            if (line.top - scrollOffsetY > static_cast<float>(height)) { break; }

            // The line's layout columns split by colour: each segment by the colour runs, each placeholder whole.
            pieces.clear();
            for (const LayoutSegment& segment : line.segments) {
                const std::size_t segEnd = segment.textStart + segment.length;
                std::size_t at = segment.textStart;
                while (at < segEnd) {
                    Color color = textColor;
                    std::size_t next = segEnd;
                    for (const TextColorRun& run : colorRuns) {
                        const std::size_t a = run.start, b = run.start + run.length;
                        if (run.length == 0) { continue; }
                        if (at >= a && at < b) { color = run.color; next = std::min(next, b); break; }
                        if (a > at) { next = std::min(next, a); }
                    }
                    next = std::max(next, at + 1);
                    pieces.push_back({ segment.layoutStart + (at - segment.textStart), segment.layoutStart + (next - segment.textStart), color });
                    at = next;
                }
            }
            for (const LI::Placeholder& p : line.placeholders) {
                pieces.push_back({ p.layoutStart, p.layoutStart + p.length, !p.inlay ? foldColor : p.color.isNull() ? textColor : p.color });
            }
            std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });
            // Neighbours of one colour are one piece: nothing is cut, or drawn twice, where they meet.
            std::size_t kept = 0;
            for (std::size_t i = 1; i < pieces.size(); ++i) {
                if (pieces[i].from == pieces[kept].to && pieces[i].color == pieces[kept].color) { pieces[kept].to = pieces[i].to; }
                else { pieces[++kept] = pieces[i]; }
            }
            if (!pieces.empty()) { pieces.resize(kept + 1, pieces.front()); }

            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const auto& row = line.rows[r];
                const std::size_t rowStart = row.start;
                const std::size_t rowEndCol = LI::rowEnd(line, r);
                if (rowEndCol <= rowStart) { continue; }
                const float baseline = line.top + row.top + row.ascent - scrollOffsetY;
                if (baseline + row.height < 0.0f || baseline - row.height > static_cast<float>(height)) { continue; }

                // The pieces in visual order: each a stretch of one colour and direction.
                visual.clear();
                for (const auto& run : row.runs) {
                    const std::size_t begin = visual.size();
                    for (const Piece& piece : pieces) {
                        const std::size_t a = std::max(piece.from, run.from), b = std::min(piece.to, run.to);
                        if (b > a) { visual.push_back({ a, b, row.leftOf(a, b), row.rightOf(a, b), run.rightToLeft, piece.color }); }
                    }
                    if (run.rightToLeft) { std::reverse(visual.begin() + std::ptrdiff_t(begin), visual.end()); }
                }
                for (std::size_t i = 0; i < visual.size(); ++i) {
                    const std::size_t col = visual[i].from, next = visual[i].to;
                    // Cut only where the colour changes: elsewhere glyphs may overhang.
                    const double clipL = i == 0 || visual[i - 1].color == visual[i].color ? -1.0e4 : visual[i].left;
                    const double clipR = i + 1 == visual.size() || visual[i].color == visual[i + 1].color ? 1.0e6 : visual[i].right;
                    const BLRgba32 color = visual[i].color.toBLRgba32();

                    ctx.save();
                    ctx.clip_to_rect(BLRect(clipL, baseline - row.ascent - 1.0, clipR - clipL, row.height + 2.0));
                    // The row's glyphs, one glyph run per font, placed absolutely from the row's columns. A cluster that
                    // two pieces share is drawn by both, each cut to its own part.
                    for (const LI::GlyphRun& run : line.runs) {
                        impl_->glyphs.clear();
                        impl_->positions.clear();
                        for (std::size_t g = 0; g < run.glyphs.size(); ++g) {
                            const std::size_t a = std::max(run.columns[g], rowStart), b = std::min(run.ends[g], rowEndCol);
                            if (b <= col || a >= next) { continue; }
                            impl_->glyphs.push_back(run.glyphs[g]);
                            impl_->positions.emplace_back(row.leftOf(a, b) + run.offsets[g].x, run.offsets[g].y);
                        }
                        if (impl_->glyphs.empty() || run.font == nullptr) { continue; }
                        BLGlyphRun glyphRun;
                        glyphRun.glyph_data = impl_->glyphs.data();
                        glyphRun.placement_data = impl_->positions.data();
                        glyphRun.size = impl_->glyphs.size();
                        glyphRun.glyph_advance = static_cast<std::int8_t>(sizeof(std::uint32_t));
                        glyphRun.placement_advance = static_cast<std::int8_t>(sizeof(BLPoint));
                        glyphRun.placement_type = BL_GLYPH_PLACEMENT_TYPE_USER_UNITS;
                        if (newui::detail::isColorFont(*run.font)) {   // emoji: never slanted
                            newui::detail::drawColorGlyphs(ctx, *run.font, impl_->glyphs.data(), impl_->positions.data(),
                                                           impl_->glyphs.size(), BLPoint(0.0, baseline), color);
                        } else if (run.oblique) {
                            ctx.save();
                            ctx.translate(0.0, baseline);
                            ctx.apply_transform(BLMatrix2D(1.0, 0.0, -kObliqueSlant, 1.0, 0.0, 0.0));
                            ctx.fill_glyph_run(BLPoint(0.0, 0.0), *run.font, glyphRun, color);
                            ctx.restore();
                        } else {
                            ctx.fill_glyph_run(BLPoint(0.0, baseline), *run.font, glyphRun, color);
                        }
                    }
                    for (const auto& d : line.decorations) {
                        const std::size_t a = std::max(d.from, col), b = std::min(d.to, next);
                        if (b <= a) { continue; }
                        const float dx0 = row.leftOf(a, b), dx1 = row.rightOf(a, b);
                        if (d.underline) {
                            ctx.fill_rect(BLRect(dx0, baseline - d.underlinePos - d.thickness * 0.5f, dx1 - dx0, d.thickness), color);
                        }
                        if (d.strike) {
                            ctx.fill_rect(BLRect(dx0, baseline - d.strikePos - d.thickness * 0.5f, dx1 - dx0, d.thickness), color);
                        }
                    }
                    ctx.restore();
                }
            }
        }
    }

}
