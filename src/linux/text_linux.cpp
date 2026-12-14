// The Linux half of newui::text: TextRenderer and TextLayoutEngine on Blend2D's own shaping, the first cut of
// docs/linux-wayland-port-plan.md 7.8 (one direction, no font fallback; HarfBuzz, SheenBidi and libunibreak come in
// Phase 2b). The shared model classes (Caret, TextSelection, TextStorage, TextModel, drawTextDecoration) are in
// src/text.cpp.
//
// The line model is the Mac engine's (src/apple/text_apple.cpp): the text is laid out one line per layout, or where a
// collapsed TextFold hides text, the lines it joins (text before the fold, its placeholder, the text after); segments
// map layout columns back to text offsets. Each line is shaped once per font run; every UTF-16 column gets the advance
// of the glyphs whose cluster starts there, and rows (word wrap) place tabs and measure from those advances.
// TODO(linuxport): bidi, font fallback, grapheme-aware caret stops (Phase 2b).
#include "newui/text.h"
#include "../text_platform.h"
#include "newui/font.h"
#include "newui/fontmanager.h"

#include <blend2d/blend2d.h>

#include <algorithm>
#include <cmath>
#include <map>
#include <string>

namespace newui::text {

    namespace {
        constexpr unsigned kCaretBlinkMs = 530;   // TODO(linuxport): the desktop's cursor-blink-time (portal)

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
        unsigned caretBlinkMilliseconds() { return kCaretBlinkMs; }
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
        };
        // One shaped run of a line: glyphs of one font, positioned relative to their cluster's column.
        struct GlyphRun {
            const BLFont* font = nullptr;
            bool oblique = false;
            std::vector<std::uint32_t> glyphs;
            std::vector<std::size_t> columns;   // the layout column each glyph's cluster starts at
            std::vector<BLPoint> offsets;       // from that column's x: earlier glyphs of the cluster plus placement
        };
        // One wrapped row: layout columns [start, start + length).
        struct Row {
            std::size_t start = 0;
            std::size_t length = 0;
            std::vector<float> xs;   // x of each column start..start+length (inclusive), from the row's left edge
            float top = 0.0f;        // within the text line
            float height = 0.0f;
            float ascent = 0.0f;
            float width = 0.0f;      // without trailing whitespace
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
            std::vector<Row> rows;       // never empty
            std::vector<Decoration> decorations;
            std::vector<GlyphRun> runs;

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
        static float xOf(const Row& row, std::size_t col) {
            if (row.xs.empty()) { return 0.0f; }
            const std::size_t i = col < row.start ? 0 : std::min(col - row.start, row.xs.size() - 1);
            return row.xs[i];
        }
        // One rect per row the layout range [from, to) covers.
        static void appendRangeRects(const Line& line, std::size_t from, std::size_t to, std::vector<Rect>& out) {
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const Row& row = line.rows[r];
                const std::size_t a = std::max(from, row.start);
                const std::size_t b = std::min(to, rowEnd(line, r));
                if (b <= a) { continue; }
                float x0 = xOf(row, a), x1 = xOf(row, b);
                if (x1 < x0) { std::swap(x0, x1); }
                if (x1 > x0) { out.emplace_back(x0, line.top + row.top, x1 - x0, row.height); }
            }
        }
    };

    TextLayoutEngine::TextLayoutEngine() : impl_(std::make_unique<Impl>()) {}
    TextLayoutEngine::~TextLayoutEngine() = default;

    bool TextLayoutEngine::update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap,
            const std::vector<TextFontRun>& fontRuns, const std::vector<TextFold>& folds, std::size_t tabWidth) {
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

        const FontKey baseKey{ font.name(), font.size(), font.bold(), font.italic() };
        const std::string baseKeyString = keyString(baseKey);
        const bool sameShape = baseKeyString == impl.lastFontKey && lastMaxWidth_ == maxWidth && lastMaxHeight_ == maxHeight
            && lastWordWrap_ == wordWrap && lastTabWidth_ == tabWidth && !impl.lines.empty();
        if (sameShape && snapshot.equals(lastText_) && lastFontRuns_ == fontRuns && lastFolds_ == collapsed) {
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
            BLGlyphBuffer zero;
            const std::uint16_t zeroChar = u'0';
            zero.set_utf16_text(&zeroChar, 1);
            if (baseFont->shape(zero) == BL_SUCCESS && zero.size() == 1 && zero.placement_data() != nullptr) {
                tabStop = static_cast<float>(zero.placement_data()[0].advance.x * baseFont->matrix().m00) * static_cast<float>(tabWidth);
            }
        }
        if (tabStop <= 0.0f) { tabStop = 4.0f * (baseKey.size > 0.0f ? baseKey.size : 12.0f); }

        // Font runs by start, swept alongside the segments (which only move forward).
        std::vector<const TextFontRun*> sortedRuns;
        for (const TextFontRun& run : fontRuns) {
            if (run.length > 0) { sortedRuns.push_back(&run); }
        }
        std::sort(sortedRuns.begin(), sortedRuns.end(), [](const TextFontRun* a, const TextFontRun* b) { return a->start < b->start; });

        auto decorationFor = [](const BLFont* f, std::size_t from, std::size_t to, bool underline, bool strike) {
            Impl::Decoration d;
            d.from = from; d.to = to; d.underline = underline; d.strike = strike;
            const BLFontMetrics& m = f->metrics();
            d.underlinePos = -m.underline_position;   // Blend2D measures it downwards; stored as height above the baseline
            d.thickness = std::max(1.0f, m.underline_thickness);
            d.strikePos = m.x_height * 0.5f;
            return d;
        };

        // Lays out one line (segments / placeholders / text already filled in): its glyphs, rows, and the runs on it.
        std::size_t nextRun = 0;
        std::vector<const TextFontRun*> activeRuns;
        auto finish = [&](Impl::Line& line, std::vector<Impl::Line>& out) {
            const std::size_t n = line.text.size();

            // The font of each column: the base font, or the run that sets it.
            std::vector<Face> fontOf(n, baseFace);
            if (n > 0) {
                if (font.underlined() || font.strikeThrough()) {
                    line.decorations.push_back(decorationFor(baseFont, 0, n, font.underlined(), font.strikeThrough()));
                }
                for (const LayoutSegment& segment : line.segments) {
                    const std::size_t segEnd = segment.textStart + segment.length;
                    while (nextRun < sortedRuns.size() && sortedRuns[nextRun]->start < segEnd) { activeRuns.push_back(sortedRuns[nextRun++]); }
                    activeRuns.erase(std::remove_if(activeRuns.begin(), activeRuns.end(), [&](const TextFontRun* run) {
                        return run->start + run->length <= segment.textStart;
                    }), activeRuns.end());
                    for (const TextFontRun* run : activeRuns) {
                        const std::size_t a = std::max(run->start, segment.textStart);
                        const std::size_t b = std::min(run->start + run->length, segEnd);
                        if (b <= a) { continue; }
                        const std::size_t la = segment.layoutStart + (a - segment.textStart);
                        const FontKey key{ run->fontName.empty() ? font.name() : run->fontName,
                            run->fontSize > 0.0f ? run->fontSize : font.size(), font.bold() || run->bold, font.italic() || run->italic };
                        Face runFace = impl.faceFor(key);
                        if (runFace.font == nullptr) { runFace = baseFace; }
                        const BLFont* runFont = runFace.font;
                        std::fill(fontOf.begin() + static_cast<std::ptrdiff_t>(la), fontOf.begin() + static_cast<std::ptrdiff_t>(la + (b - a)), runFace);
                        if (run->underline || run->strikethrough) {
                            line.decorations.push_back(decorationFor(runFont, la, la + (b - a), run->underline, run->strikethrough));
                        }
                    }
                }
            }

            // Shape each stretch of one font; each column gets the advance of the glyphs whose cluster starts there.
            std::vector<float> advance(n, 0.0f);
            std::vector<bool> stop(n + 1, true);   // whether a caret can stand before this column
            float ascent = baseMetrics.ascent, descent = baseMetrics.descent, gap = baseMetrics.line_gap;
            for (std::size_t from = 0; from < n;) {
                const Face face = fontOf[from];
                const BLFont* f = face.font;
                std::size_t to = from + 1;
                while (to < n && fontOf[to] == face) { ++to; }
                ascent = std::max(ascent, f->metrics().ascent);
                descent = std::max(descent, f->metrics().descent);
                gap = std::max(gap, f->metrics().line_gap);

                BLGlyphBuffer gb;
                gb.set_utf16_text(reinterpret_cast<const std::uint16_t*>(line.text.data() + from), to - from);
                Impl::GlyphRun run;
                run.font = f;
                run.oblique = face.oblique;
                if (f->shape(gb) == BL_SUCCESS && gb.placement_data() != nullptr) {
                    const double sx = f->matrix().m00, sy = f->matrix().m11;
                    const BLGlyphInfo* info = gb.info_data();
                    const BLGlyphPlacement* place = gb.placement_data();
                    const std::uint32_t* ids = gb.content();
                    std::size_t lastCluster = static_cast<std::size_t>(-1);
                    float withinCluster = 0.0f;
                    for (std::size_t g = 0; g < gb.size(); ++g) {
                        const std::size_t col = from + std::min<std::size_t>(info[g].cluster, to - from - 1);
                        if (col != lastCluster) { withinCluster = 0.0f; lastCluster = col; }
                        const float adv = static_cast<float>(place[g].advance.x * sx);
                        if (line.text[col] != u'\t') {   // a tab's width depends on where it lands: set per row
                            run.glyphs.push_back(ids[g]);
                            run.columns.push_back(col);
                            run.offsets.emplace_back(withinCluster + place[g].placement.x * sx, place[g].placement.y * sy);
                            advance[col] += adv;
                        }
                        withinCluster += adv;
                    }
                    // A column no glyph cluster starts at is inside a cluster (a surrogate pair's second half, a
                    // ligature's later characters): no caret stop there.
                    std::vector<bool> starts(to - from, false);
                    for (std::size_t g = 0; g < gb.size(); ++g) {
                        starts[std::min<std::size_t>(info[g].cluster, to - from - 1)] = true;
                    }
                    for (std::size_t c = from + 1; c < to; ++c) {
                        stop[c] = starts[c - from];
                    }
                }
                // Never split a surrogate pair, whatever the shaper said.
                for (std::size_t c = from + 1; c < to; ++c) {
                    if (isLowSurrogate(line.text[c]) && isHighSurrogate(line.text[c - 1])) { stop[c] = false; }
                }
                line.runs.push_back(std::move(run));
                from = to;
            }

            // Whole pixels, so baselines and row edges land on pixel boundaries (crisp lines, decorations).
            const float rowAscent = std::ceil(ascent);
            const float rowHeight = rowAscent + std::ceil(descent) + std::round(gap);

            // x of each column from a row's left edge, tabs placed at the tab stops.
            auto place = [&](std::size_t from, std::size_t to, std::vector<float>& xs) {
                xs.assign(1, 0.0f);
                float x = 0.0f;
                for (std::size_t c = from; c < to; ++c) {
                    x = line.text[c] == u'\t' ? (std::floor(x / tabStop + 1e-4f) + 1.0f) * tabStop : x + advance[c];
                    xs.push_back(x);
                }
            };

            std::size_t at = 0;
            float rowTop = 0.0f;
            do {
                std::size_t count = n - at;
                if (wordWrap && maxWidth > 0.0f && count > 0) {
                    // The longest stretch whose text (trailing whitespace hangs) fits, ending after whitespace if one
                    // does; a word wider than the row breaks where it stops fitting, keeping at least one character.
                    float x = 0.0f;
                    std::size_t lastBreak = 0;   // columns after `at` that end just after a run of spaces
                    std::size_t fit = 0;
                    std::size_t c = at;
                    for (; c < n; ++c) {
                        const char16_t ch = line.text[c];
                        const float next = ch == u'\t' ? (std::floor(x / tabStop + 1e-4f) + 1.0f) * tabStop : x + advance[c];
                        if (!isBreakingSpace(ch) && next > maxWidth && c > at) { break; }
                        x = next;
                        if (isBreakingSpace(ch) && (c + 1 >= n || !isBreakingSpace(line.text[c + 1]))) { lastBreak = c + 1 - at; }
                        if (stop[c + 1]) { fit = c + 1 - at; }
                    }
                    if (c < n) {
                        count = lastBreak > 0 ? lastBreak : std::max<std::size_t>(fit, 1);
                        while (at + count < n && !stop[at + count]) { ++count; }   // don't split a cluster
                    }
                }
                Impl::Row row;
                row.start = at;
                row.length = count;
                place(at, at + count, row.xs);
                std::size_t visible = count;
                while (visible > 0 && isBreakingSpace(line.text[at + visible - 1])) { --visible; }
                row.width = row.xs[visible];
                row.ascent = rowAscent;
                row.height = rowHeight;
                row.top = rowTop;
                rowTop += row.height;
                line.rows.push_back(std::move(row));
                at += count;
            } while (at < n);
            line.height = rowTop;
            out.push_back(std::move(line));
        };

        // Lays out the lines from text offset from (a line's start) until one would start at stopAt or past it, or the text ends.
        auto build = [&](std::size_t from, std::size_t stopAt, std::vector<Impl::Line>& out) {
            std::size_t nextFold = static_cast<std::size_t>(std::lower_bound(collapsed.begin(), collapsed.end(), from,
                [](const TextFold& fold, std::size_t offset) { return fold.start < offset; }) - collapsed.begin());
            nextRun = static_cast<std::size_t>(std::lower_bound(sortedRuns.begin(), sortedRuns.end(), from,
                [](const TextFontRun* run, std::size_t offset) { return run->start < offset; }) - sortedRuns.begin());
            activeRuns.clear();
            for (std::size_t i = 0; i < nextRun; ++i) {
                if (sortedRuns[i]->start + sortedRuns[i]->length > from) { activeRuns.push_back(sortedRuns[i]); }   // began earlier
            }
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
                    if (nextFold < collapsed.size() && collapsed[nextFold].start <= end) {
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
                finish(line, out);
            }
        };

        // An edit re-lays out only the lines it touched: the lines wholly before the changed span, and the ones after it
        // (moved by the edit's delta), are kept - provided nothing else about the layout changed.
        std::vector<Impl::Line> old = std::move(impl.lines);
        std::vector<Impl::Line> fresh;
        std::size_t keepHead = 0, keepTailFrom = old.size();
        std::ptrdiff_t delta = 0;
        if (sameShape && lastFontRuns_ == fontRuns && lastFolds_ == collapsed) {
            const std::size_t oldSize = lastText_.length();
            const std::size_t shorter = std::min(oldSize, textSize);
            const std::size_t prefix = snapshot.commonPrefixLength(lastText_);
            const std::size_t suffix = snapshot.commonSuffixLength(lastText_, shorter - std::min(prefix, shorter));
            delta = static_cast<std::ptrdiff_t>(textSize) - static_cast<std::ptrdiff_t>(oldSize);
            // Lines ending (break included) strictly inside the unchanged prefix: a following char is unchanged too, so a
            // "\r" still can't have become half of a new "\r\n".
            while (keepHead < old.size() && old[keepHead].terminator > 0
                    && old[keepHead].end() + old[keepHead].terminator < prefix) {
                ++keepHead;
            }
            // Lines starting past the unchanged suffix's first char (so the break before them is unchanged as well). Their
            // text moves by delta, which folds or runs reaching past the edit would not follow - so those block it.
            bool movable = delta == 0;
            if (!movable) {
                movable = true;
                for (const TextFold& f : collapsed) { movable = movable && f.start + f.length <= prefix; }
                for (const TextFontRun& r : fontRuns) { movable = movable && r.start + r.length <= prefix; }
            }
            if (movable) {
                std::size_t j = old.size();
                while (j > keepHead && old[j - 1].start > oldSize - suffix) { --j; }
                keepTailFrom = j;
            }
        }
        std::vector<Impl::Line> lines;
        lines.reserve(old.size() + 4);
        for (std::size_t i = 0; i < keepHead; ++i) { lines.push_back(std::move(old[i])); }
        const std::size_t from = keepHead == 0 ? 0 : lines.back().end() + lines.back().terminator;
        const std::size_t stopAt = keepTailFrom < old.size()
            ? static_cast<std::size_t>(static_cast<std::ptrdiff_t>(old[keepTailFrom].start) + delta) : textSize + 1;
        build(from, stopAt, fresh);
        impl.lastBuilt = fresh.size();
        for (auto& line : fresh) { lines.push_back(std::move(line)); }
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
                if (range.start() < p.foldEnd && range.end() > p.foldStart && p.length > 0) {
                    Impl::appendRangeRects(line, p.layoutStart, p.layoutStart + p.length, result);
                }
            }
            // The line break itself, when the range runs through it: a sliver at the line's end.
            if (line.terminator > 0 && range.start() <= line.end() && range.end() > line.end()) {
                const Impl::Row& row = line.rows.back();
                result.emplace_back(Impl::xOf(row, line.text.size()), line.top + row.top, row.height * 0.3f, row.height);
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
        outTopLeft = Point(Impl::xOf(row, col), line.top + row.top);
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
        // The column whose character's nearer edge is closest: past a character's midpoint means after it.
        std::size_t col = row.start;
        for (std::size_t c = row.start; c < end; ++c) {
            const float mid = (Impl::xOf(row, c) + Impl::xOf(row, c + 1)) * 0.5f;
            if (p.x < mid) { break; }
            col = c + 1;
        }
        // Not inside a surrogate pair.
        while (col > row.start && col < line.text.size() && isLowSurrogate(line.text[col]) && isHighSurrogate(line.text[col - 1])) { --col; }
        col = std::min(std::max(col, row.start), end);
        // The end of a wrapped (non-last) row is the start of the next: stay on this row.
        if (col == end && r + 1 < line.rows.size() && col > row.start) { --col; }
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
                if (p.length > 0) { Impl::appendRangeRects(lines[i], p.layoutStart, p.layoutStart + p.length, result); }
            }
        }
        return result;
    }

    bool TextLayoutEngine::foldAtPoint(const Point& localPoint, std::size_t& outFoldStart) const {
        if (impl_->lines.empty()) { return false; }
        const Impl::Line& line = impl_->lines[impl_->lineForY(localPoint.y)];
        if (line.placeholders.empty() || localPoint.y < line.top || localPoint.y >= line.top + line.height) { return false; }
        for (const Impl::Placeholder& p : line.placeholders) {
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
            const float x0 = Impl::xOf(row, col);
            const float x1 = zeroWidth ? x0 : Impl::xOf(row, endCol);
            marks.push_back({ kind, Rect(std::min(x0, x1), line.top + row.top, std::fabs(x1 - x0), row.height) });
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
                pieces.push_back({ p.layoutStart, p.layoutStart + p.length, foldColor });
            }
            std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });

            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const auto& row = line.rows[r];
                const std::size_t rowStart = row.start;
                const std::size_t rowEndCol = LI::rowEnd(line, r);
                if (rowEndCol <= rowStart) { continue; }
                const float baseline = line.top + row.top + row.ascent - scrollOffsetY;
                if (baseline + row.height < 0.0f || baseline - row.height > static_cast<float>(height)) { continue; }

                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    const std::size_t col = std::max(pieces[i].from, rowStart);
                    const std::size_t next = std::min(pieces[i].to, rowEndCol);
                    if (next <= col) { continue; }
                    float x0 = LI::xOf(row, col), x1 = LI::xOf(row, next);
                    if (x1 < x0) { std::swap(x0, x1); }
                    // Leave the outer edges open so glyph overhang is not cut.
                    const bool first = i == 0 || pieces[i - 1].to <= rowStart;
                    const bool last = i + 1 == pieces.size() || pieces[i + 1].from >= rowEndCol;
                    const double clipL = first ? -1.0e4 : x0;
                    const double clipR = last ? 1.0e6 : x1;
                    const BLRgba32 color = pieces[i].color.toBLRgba32();

                    ctx.save();
                    ctx.clip_to_rect(BLRect(clipL, baseline - row.ascent - 1.0, clipR - clipL, row.height + 2.0));
                    // The row's glyphs, one glyph run per font, placed absolutely from the row's columns.
                    for (const LI::GlyphRun& run : line.runs) {
                        impl_->glyphs.clear();
                        impl_->positions.clear();
                        for (std::size_t g = 0; g < run.glyphs.size(); ++g) {
                            const std::size_t c = run.columns[g];
                            if (c < col || c >= next) { continue; }
                            impl_->glyphs.push_back(run.glyphs[g]);
                            impl_->positions.emplace_back(LI::xOf(row, c) + run.offsets[g].x, run.offsets[g].y);
                        }
                        if (impl_->glyphs.empty() || run.font == nullptr) { continue; }
                        BLGlyphRun glyphRun;
                        glyphRun.glyph_data = impl_->glyphs.data();
                        glyphRun.placement_data = impl_->positions.data();
                        glyphRun.size = impl_->glyphs.size();
                        glyphRun.glyph_advance = static_cast<std::int8_t>(sizeof(std::uint32_t));
                        glyphRun.placement_advance = static_cast<std::int8_t>(sizeof(BLPoint));
                        glyphRun.placement_type = BL_GLYPH_PLACEMENT_TYPE_USER_UNITS;
                        if (run.oblique) {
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
                        float dx0 = LI::xOf(row, a), dx1 = LI::xOf(row, b);
                        if (dx1 < dx0) { std::swap(dx0, dx1); }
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
