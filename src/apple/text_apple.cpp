// The Apple half of newui::text: TextRenderer and TextLayoutEngine on top of Blend2D (shaping and
// drawing through Font::blFont(), which FontManager resolves via Core Text). The shared model classes
// (Caret, TextSelection, TextStorage, TextModel, drawTextDecoration) are in src/text.cpp.
// First cut: one layout line per text line, no word wrap, no per-run font styling, no folds, no
// whitespace marks. TODO(macport): word wrap, TextFontRun, folds, bidi/complex scripts via Core Text.
#include "newui/text.h"
#include "../text_platform.h"
#include "newui/font.h"

#include <algorithm>

namespace newui::text {

    namespace {
        constexpr double kCaretBlinkDefaultMs = 530.0;

        // Width of text[0, count) of line, in pixels.
        float prefixWidth(const Font& font, const char16_t* text, std::size_t count) {
            BLFont* blFont = font.blFont();
            if (blFont == nullptr || count == 0) {
                return 0.0f;
            }
            BLGlyphBuffer gb;
            gb.set_utf16_text(reinterpret_cast<const uint16_t*>(text), count);
            blFont->shape(gb);
            BLTextMetrics tm;
            blFont->get_text_metrics(gb, tm);
            return static_cast<float>(tm.advance.x);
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
        struct Line {
            std::size_t start = 0;
            std::size_t length = 0;       // including the terminator
            std::size_t contentLength = 0;  // without it
            std::size_t textLine = 0;
            float top = 0.0f;
            float height = 0.0f;
            float baseline = 0.0f;
            std::u16string text;
        };
        Font font;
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
            std::size_t found = 0;
            for (std::size_t i = 0; i < lines.size(); ++i) {
                if (lines[i].top <= y) { found = i; } else { break; }
            }
            return found;
        }
        float xOf(const Line& line, std::size_t col) const {
            return prefixWidth(font, line.text.data(), std::min(col, line.contentLength));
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
        const float lineHeight = ascent + descent;

        const std::u16string all = storage.text();
        std::size_t pos = 0, textLine = 0;
        float top = 0.0f;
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
            line.height = lineHeight;
            line.baseline = top + ascent;
            line.text = all.substr(pos, line.contentLength);
            impl_->contentWidth = std::max(impl_->contentWidth, prefixWidth(font, line.text.data(), line.text.size()));
            impl_->lines.push_back(std::move(line));
            top += lineHeight;
            pos = end + term;
            if (term == 0) { break; }
        } while (true);
        // A trailing terminator leaves one more, empty line (the caret can sit on it).
        if (!all.empty() && (all.back() == u'\n' || all.back() == u'\r')) {
            Impl::Line line;
            line.start = all.size();
            line.textLine = textLine;
            line.top = top;
            line.height = lineHeight;
            line.baseline = top + ascent;
            impl_->lines.push_back(std::move(line));
            top += lineHeight;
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
        const std::size_t first = impl_->lineForOffset(range.start());
        for (std::size_t i = first; i < impl_->lines.size(); ++i) {
            const Impl::Line& line = impl_->lines[i];
            if (line.start >= range.end()) { break; }
            const std::size_t from = std::max(range.start(), line.start) - line.start;
            const std::size_t to = std::min(range.end(), line.start + line.length) - line.start;
            const float x0 = impl_->xOf(line, from);
            float x1 = impl_->xOf(line, to);
            if (to > line.contentLength) { x1 += 4.0f; }   // the selected line ending
            if (x1 > x0) { out.emplace_back(x0, line.top, x1 - x0, line.height); }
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
        outTopLeft = Point(impl_->xOf(line, position.offset() - line.start), line.top);
        outHeight = line.height;
    }

    TextPosition TextLayoutEngine::hitTestPoint(const Point& p) const {
        if (impl_->lines.empty()) {
            return TextPosition(0);
        }
        const Impl::Line& line = impl_->lines[impl_->lineForY(p.y)];
        std::size_t best = 0;
        float prev = 0.0f;
        for (std::size_t col = 1; col <= line.contentLength; ++col) {
            const float x = impl_->xOf(line, col);
            if (p.x < (prev + x) * 0.5f) { break; }
            best = col;
            prev = x;
        }
        return TextPosition(line.start + best);
    }

    TextRange TextLayoutEngine::lineRange(const TextPosition& position) const {
        if (impl_->lines.empty()) {
            return TextRange(0, 0);
        }
        const Impl::Line& line = impl_->lines[impl_->lineForOffset(position.offset())];
        return TextRange(line.start, line.length);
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
        for (const auto& line : layout.impl_->lines) {
            const float y = line.baseline - scrollOffsetY;
            if (y + line.height < 0.0f || y - line.height > static_cast<float>(height) || line.text.empty()) {
                continue;
            }
            // Colour runs: split the line at run boundaries.
            std::size_t col = 0;
            while (col < line.text.size()) {
                Color color = textColor;
                std::size_t next = line.text.size();
                for (const TextColorRun& run : colorRuns) {
                    const std::size_t a = run.start, b = run.start + run.length;
                    const std::size_t abs = line.start + col;
                    if (abs >= a && abs < b) { color = run.color; next = std::min(next, b - line.start); break; }
                    if (a > abs) { next = std::min(next, a - line.start); }
                }
                next = std::max(next, col + 1);
                next = std::min(next, line.text.size());
                ctx.set_fill_style(color.toBLRgba32());
                ctx.fill_utf16_text(BLPoint(layout.impl_->xOf(line, col), y), *blFont,
                    reinterpret_cast<const uint16_t*>(line.text.data()) + col, next - col);
                col = next;
            }
        }
        ctx.restore();
    }

}
