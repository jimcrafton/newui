// The Apple half of newui::text: TextRenderer and TextLayoutEngine on top of Blend2D (shaping and
// drawing through Font::blFont(), which FontManager resolves via Core Text). The shared model classes
// (Caret, TextSelection, TextStorage, TextModel, drawTextDecoration) are in src/text.cpp.
// Word wrap, tab stops and linear-time hit-testing are in; still no per-run font styling, folds,
// whitespace marks. TODO(macport): TextFontRun, folds, bidi/complex scripts via Core Text.
#include "newui/text.h"
#include "../text_platform.h"
#include "newui/font.h"

#include <algorithm>
#include <cmath>

namespace newui::text {

    namespace {
        constexpr double kCaretBlinkDefaultMs = 530.0;

        float digitWidthOf(const Font& font) {
            BLFont* blFont = font.blFont();
            if (blFont == nullptr) { return 8.0f; }
            BLGlyphBuffer gb;
            gb.set_utf16_text(reinterpret_cast<const uint16_t*>(u"0000"), 4);
            blFont->shape(gb);
            BLTextMetrics tm;
            blFont->get_text_metrics(gb, tm);
            return std::max(1.0f, static_cast<float>(tm.advance.x) / 4.0f);
        }

        // Fills xs[0..n] with the x of each code unit boundary of text[0, n), tabs advancing to the next
        // multiple of tabStop (0: 4 x fontSize). Code units inside a cluster (ligature, surrogate pair)
        // are spread evenly across it. One shaping pass per tab-free segment: linear, not quadratic.
        void measure(const Font& font, const char16_t* text, std::size_t n, float tabStop, std::vector<float>& xs) {
            xs.assign(n + 1, 0.0f);
            BLFont* blFont = font.blFont();
            if (blFont == nullptr) { return; }
            if (tabStop <= 0.0f) { tabStop = 4.0f * blFont->size(); }
            float x = 0.0f;
            std::size_t i = 0;
            while (i < n) {
                if (text[i] == u'\t') {
                    const float next = (std::floor(x / tabStop) + 1.0f) * tabStop;
                    xs[i] = x;
                    x = next;
                    ++i;
                    xs[i] = x;
                    continue;
                }
                std::size_t j = i;
                while (j < n && text[j] != u'\t') { ++j; }
                BLGlyphBuffer gb;
                gb.set_utf16_text(reinterpret_cast<const uint16_t*>(text + i), j - i);
                blFont->shape(gb);
                BLTextMetrics tm;
                blFont->get_text_metrics(gb, tm);
                const std::size_t gc = gb.size();
                const BLGlyphInfo* info = gb.info_data();
                const BLGlyphPlacement* pl = gb.placement_data();
                double raw = 0.0;
                for (std::size_t g = 0; g < gc; ++g) { raw += pl[g].advance.x; }
                const double scale = raw > 0.0 ? tm.advance.x / raw : 0.0;
                // Walk glyphs; a glyph's cluster is the code unit it starts at (clusters ascend in LTR text).
                std::size_t g = 0;
                float gx = x;
                std::size_t cu = 0;
                const std::size_t len = j - i;
                while (cu < len) {
                    // Glyphs belonging to the cluster starting at cu.
                    std::size_t g2 = g;
                    float adv = 0.0f;
                    while (g2 < gc && info[g2].cluster <= cu) { adv += static_cast<float>(pl[g2].advance.x * scale); ++g2; }
                    if (g2 == g) {   // no glyph starts here: should not happen; consume one unit
                        xs[i + cu] = gx;
                        ++cu;
                        continue;
                    }
                    std::size_t nextCu = g2 < gc ? info[g2].cluster : len;
                    if (nextCu <= cu) { nextCu = cu + 1; }
                    const std::size_t span = nextCu - cu;
                    for (std::size_t k = 0; k < span; ++k) {
                        xs[i + cu + k] = gx + adv * static_cast<float>(k) / static_cast<float>(span);
                    }
                    gx += adv;
                    cu = nextCu;
                    g = g2;
                }
                x = gx;
                xs[j] = x;
                i = j;
            }
        }
    }

    namespace detail {
        unsigned caretBlinkMilliseconds() {
            return static_cast<unsigned>(kCaretBlinkDefaultMs);
        }
    }

    std::uint32_t Caret::systemCaretWidth() {
        return 1;
    }

    // ---- DirectWriteResources: Windows-only; nothing on Apple. ----

    struct DirectWriteResources::Impl {};
    DirectWriteResources::DirectWriteResources() : impl_(std::make_unique<Impl>()) {}
    DirectWriteResources::~DirectWriteResources() = default;

    // ---- TextLayoutEngine ----

    struct TextLayoutEngine::Impl {
        // One wrapped row of a text line: columns [start, start + length) of the line's content.
        struct Row {
            std::size_t start = 0;
            std::size_t length = 0;
            float x0 = 0.0f;   // the line-relative x of its first column
        };
        struct Line {
            std::size_t start = 0;
            std::size_t length = 0;         // including the terminator
            std::size_t contentLength = 0;  // without it
            std::size_t textLine = 0;
            float top = 0.0f;
            float height = 0.0f;            // all rows
            float baseline = 0.0f;          // first row's, from the document top
            std::u16string text;
            std::vector<float> xs;          // contentLength + 1 boundary positions
            std::vector<Row> rows;          // never empty
        };
        Font font;
        float rowHeight = 0.0f;
        std::vector<Line> lines;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        std::size_t lastBuilt = 0;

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
        // The row holding column col (the last row for a column at the line's end).
        static std::size_t rowForCol(const Line& line, std::size_t col) {
            for (std::size_t r = 0; r + 1 < line.rows.size(); ++r) {
                if (col < line.rows[r + 1].start) { return r; }
            }
            return line.rows.size() - 1;
        }
        static float xOf(const Line& line, const Row& row, std::size_t col) {
            return line.xs[std::min(col, line.contentLength)] - row.x0;
        }
        static std::size_t rowEnd(const Line& line, std::size_t r) {
            return r + 1 < line.rows.size() ? line.rows[r + 1].start : line.contentLength;
        }

        void wrap(Line& line, float maxWidth, bool wordWrap) {
            line.rows.clear();
            Row row;
            std::size_t breakAt = 0;   // the last break opportunity after row.start (0: none)
            const std::size_t n = line.contentLength;
            for (std::size_t col = 0; col < n; ++col) {
                const char16_t c = line.text[col];
                const bool space = c == u' ' || c == u'\t';
                if (wordWrap && !space && col > row.start && line.xs[col + 1] - row.x0 > maxWidth) {
                    std::size_t at = breakAt > row.start ? breakAt : col;
                    row.length = at - row.start;
                    line.rows.push_back(row);
                    row.start = at;
                    row.x0 = line.xs[at];
                    breakAt = 0;
                }
                if (space || c == u'-') { breakAt = col + 1; }
            }
            row.length = n - row.start;
            line.rows.push_back(row);
        }
    };

    TextLayoutEngine::TextLayoutEngine() : impl_(std::make_unique<Impl>()) {}
    TextLayoutEngine::~TextLayoutEngine() = default;

    bool TextLayoutEngine::update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap,
            const std::vector<TextFontRun>& fontRuns, const std::vector<TextFold>& folds, std::size_t tabWidth) {
        impl_->font = font;
        impl_->lines.clear();
        impl_->contentWidth = 0.0f;

        BLFont* blFont = font.blFont();
        float ascent = 12.0f, descent = 4.0f;
        if (blFont != nullptr) {
            const BLFontMetrics& fm = blFont->metrics();
            ascent = fm.ascent;
            descent = fm.descent;
        }
        const float rowHeight = ascent + descent;
        impl_->rowHeight = rowHeight;
        const float tabStop = tabWidth > 0 ? static_cast<float>(tabWidth) * digitWidthOf(font) : 0.0f;

        const std::u16string all = storage.text();
        std::size_t pos = 0, textLine = 0;
        float top = 0.0f;
        auto finish = [&](Impl::Line& line) {
            measure(font, line.text.data(), line.text.size(), tabStop, line.xs);
            impl_->wrap(line, maxWidth, wordWrap);
            line.height = rowHeight * static_cast<float>(line.rows.size());
            line.baseline = top + ascent;
            for (const auto& row : line.rows) {
                impl_->contentWidth = std::max(impl_->contentWidth, line.xs[row.start + row.length] - row.x0);
            }
            top += line.height;
            impl_->lines.push_back(std::move(line));
        };
        do {
            std::size_t end = pos;
            while (end < all.size() && all[end] != u'\n' && all[end] != u'\r') { ++end; }
            std::size_t term = 0;
            if (end < all.size()) {
                term = (all[end] == u'\r' && end + 1 < all.size() && all[end + 1] == u'\n') ? 2 : 1;
            }
            Impl::Line line;
            line.start = pos;
            line.contentLength = end - pos;
            line.length = line.contentLength + term;
            line.textLine = textLine++;
            line.top = top;
            line.text = all.substr(pos, line.contentLength);
            finish(line);
            pos = end + term;
            if (term == 0) { break; }
        } while (true);
        // A trailing terminator leaves one more, empty line (the caret can sit on it).
        if (!all.empty() && (all.back() == u'\n' || all.back() == u'\r')) {
            Impl::Line line;
            line.start = all.size();
            line.textLine = textLine;
            line.top = top;
            finish(line);
        }
        impl_->contentHeight = top;
        impl_->lastBuilt = impl_->lines.size();

        lastText_ = storage.snapshot();
        lastMaxWidth_ = maxWidth;
        lastMaxHeight_ = maxHeight;
        lastWordWrap_ = wordWrap;
        lastFontRuns_ = fontRuns;
        lastFolds_ = folds;
        lastTabWidth_ = tabWidth;
        return true;
    }

    std::vector<Rect> TextLayoutEngine::hitTestRange(const TextRange& range) const {
        std::vector<Rect> out;
        if (impl_->lines.empty() || range.isEmpty()) {
            return out;
        }
        for (std::size_t i = impl_->lineForOffset(range.start()); i < impl_->lines.size(); ++i) {
            const Impl::Line& line = impl_->lines[i];
            if (line.start >= range.end()) { break; }
            const std::size_t from = std::max(range.start(), line.start) - line.start;
            const std::size_t to = std::min(range.end(), line.start + line.length) - line.start;
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const Impl::Row& row = line.rows[r];
                const std::size_t rEnd = Impl::rowEnd(line, r);
                const bool last = r + 1 == line.rows.size();
                const std::size_t a = std::max(from, row.start);
                const std::size_t b = std::min(to, last ? line.length : rEnd);
                if (b <= a) { continue; }
                const float x0 = Impl::xOf(line, row, a);
                float x1 = Impl::xOf(line, row, b);
                if (last && to > line.contentLength) { x1 += 4.0f; }   // the selected line ending
                if (x1 > x0) {
                    out.emplace_back(x0, line.top + impl_->rowHeight * static_cast<float>(r), x1 - x0, impl_->rowHeight);
                }
            }
        }
        return out;
    }

    void TextLayoutEngine::hitTestPosition(const TextPosition& position, Point& outTopLeft, float& outHeight) const {
        if (impl_->lines.empty()) {
            outTopLeft = Point(0.0f, 0.0f);
            outHeight = 0.0f;
            return;
        }
        const Impl::Line& line = impl_->lines[impl_->lineForOffset(position.offset())];
        const std::size_t col = std::min(position.offset() - line.start, line.contentLength);
        const std::size_t r = Impl::rowForCol(line, col);
        outTopLeft = Point(Impl::xOf(line, line.rows[r], col), line.top + impl_->rowHeight * static_cast<float>(r));
        outHeight = impl_->rowHeight;
    }

    TextPosition TextLayoutEngine::hitTestPoint(const Point& p) const {
        if (impl_->lines.empty()) {
            return TextPosition(0);
        }
        const Impl::Line& line = impl_->lines[impl_->lineForY(p.y)];
        const float rel = std::max(0.0f, p.y - line.top);
        const std::size_t r = std::min(static_cast<std::size_t>(rel / impl_->rowHeight), line.rows.size() - 1);
        const Impl::Row& row = line.rows[r];
        const std::size_t end = Impl::rowEnd(line, r);
        std::size_t best = row.start;
        float prev = Impl::xOf(line, row, row.start);
        for (std::size_t col = row.start + 1; col <= end; ++col) {
            const float x = Impl::xOf(line, row, col);
            if (p.x < (prev + x) * 0.5f) { break; }
            best = col;
            prev = x;
        }
        // The end of a wrapped (non-last) row is the start of the next: stay on this row.
        if (best == end && r + 1 < line.rows.size() && best > row.start) { --best; }
        return TextPosition(line.start + best);
    }

    TextRange TextLayoutEngine::lineRange(const TextPosition& position) const {
        if (impl_->lines.empty() || !position.isValid()) {
            return TextRange();
        }
        const Impl::Line& line = impl_->lines[impl_->lineForOffset(position.offset())];
        const std::size_t col = std::min(position.offset() - line.start, line.contentLength);
        const std::size_t r = Impl::rowForCol(line, col);
        return TextRange(line.start + line.rows[r].start, Impl::rowEnd(line, r) - line.rows[r].start);
    }

    float TextLayoutEngine::contentHeight() const { return impl_->contentHeight; }
    float TextLayoutEngine::contentWidth() const { return impl_->contentWidth; }

    std::vector<Rect> TextLayoutEngine::placeholderRects(float, float) const { return {}; }
    bool TextLayoutEngine::foldAtPoint(const Point&, std::size_t&) const { return false; }
    std::vector<WhitespaceMark> TextLayoutEngine::whitespaceMarks(float, float) const { return {}; }

    std::size_t TextLayoutEngine::lineCount() const { return impl_->lines.size(); }
    std::size_t TextLayoutEngine::lineStart(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].start : 0; }
    std::size_t TextLayoutEngine::lineLength(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].length : 0; }
    float TextLayoutEngine::lineTop(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].top : 0.0f; }
    float TextLayoutEngine::lineHeight(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].height : 0.0f; }
    std::size_t TextLayoutEngine::lineAt(std::size_t offset) const { return impl_->lines.empty() ? 0 : impl_->lineForOffset(offset); }
    std::size_t TextLayoutEngine::lineAtY(float y) const { return impl_->lines.empty() ? 0 : impl_->lineForY(y); }
    std::size_t TextLayoutEngine::lineNumber(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].textLine : 0; }
    float TextLayoutEngine::lineBaseline(std::size_t line) const { return line < impl_->lines.size() ? impl_->lines[line].baseline : 0.0f; }
    std::size_t TextLayoutEngine::layoutsBuiltLastUpdate() const { return impl_->lastBuilt; }

    // ---- TextRenderer ----

    struct TextRenderer::Impl {};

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

    void TextRenderer::render(BLContext& ctx, int, int height, const TextLayoutEngine& layout,
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color&) {
        BLFont* blFont = layout.impl_->font.blFont();
        if (blFont == nullptr) {
            return;
        }
        ctx.save();
        const auto& impl = *layout.impl_;
        for (const auto& line : impl.lines) {
            if (line.top + line.height - scrollOffsetY < 0.0f) { continue; }
            if (line.top - scrollOffsetY > static_cast<float>(height)) { break; }
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const auto& row = line.rows[r];
                const std::size_t rowLen = TextLayoutEngine::Impl::rowEnd(line, r) - row.start;
                const float y = line.baseline + impl.rowHeight * static_cast<float>(r) - scrollOffsetY;
                if (rowLen == 0) { continue; }
                // Colour runs: split the row at run boundaries.
                std::size_t col = row.start;
                const std::size_t rowEndCol = row.start + rowLen;
                while (col < rowEndCol) {
                    Color color = textColor;
                    std::size_t next = rowEndCol;
                    const std::size_t abs = line.start + col;
                    for (const TextColorRun& run : colorRuns) {
                        const std::size_t a = run.start, b = run.start + run.length;
                        if (abs >= a && abs < b) { color = run.color; next = std::min(next, b - line.start); break; }
                        if (a > abs) { next = std::min(next, a - line.start); }
                    }
                    next = std::min(std::max(next, col + 1), rowEndCol);
                    ctx.set_fill_style(color.toBLRgba32());
                    ctx.fill_utf16_text(BLPoint(TextLayoutEngine::Impl::xOf(line, row, col), y), *blFont,
                        reinterpret_cast<const uint16_t*>(line.text.data()) + col, next - col);
                    col = next;
                }
            }
        }
        ctx.restore();
    }

}
