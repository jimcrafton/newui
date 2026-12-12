// The Apple half of newui::text: TextRenderer and TextLayoutEngine on Core Text, the way the Windows half is on
// DirectWrite (the rest of newui draws with Blend2D, but text controls use the platform engine). Layout: one
// CTTypesetter per text line, wrapped into CTLine rows; hit-testing through the CTLines; drawing into a CGBitmapContext
// that is then blitted into the Blend2D context. The shared model classes (Caret, TextSelection, TextStorage,
// TextModel, drawTextDecoration) are in src/text.cpp.
// TODO(macport): folds (collapsed placeholders), RTL-aware range rects.
#include "newui/text.h"
#include "../text_platform.h"
#include "newui/font.h"

#include <CoreText/CoreText.h>
#include <CoreGraphics/CoreGraphics.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <string>

namespace newui::text {

    namespace {
        constexpr double kCaretBlinkDefaultMs = 530.0;

        // Owns one Core Foundation reference.
        template <class T>
        class Cf {
        public:
            Cf() = default;
            explicit Cf(T ref) : ref_(ref) {}
            Cf(Cf&& o) noexcept : ref_(o.ref_) { o.ref_ = nullptr; }
            Cf& operator=(Cf&& o) noexcept {
                if (this != &o) { reset(); ref_ = o.ref_; o.ref_ = nullptr; }
                return *this;
            }
            Cf(const Cf&) = delete;
            Cf& operator=(const Cf&) = delete;
            ~Cf() { reset(); }
            void reset() { if (ref_ != nullptr) { CFRelease(ref_); ref_ = nullptr; } }
            T get() const { return ref_; }
            explicit operator bool() const { return ref_ != nullptr; }
        private:
            T ref_ = nullptr;
        };

        struct FontKey {
            std::string name;
            float size;
            bool bold, italic;
        };

        std::string keyString(const FontKey& k) {
            return k.name + "|" + std::to_string(k.size) + (k.bold ? "|b" : "|") + (k.italic ? "i" : "");
        }

        Cf<CTFontRef> createFont(const FontKey& k) {
            const CGFloat size = k.size > 0.0f ? k.size : 13.0f;
            CTFontRef font = nullptr;
            if (k.name.empty()) {
                font = CTFontCreateUIFontForLanguage(kCTFontUIFontSystem, size, nullptr);
            } else {
                Cf<CFStringRef> name(CFStringCreateWithCString(nullptr, k.name.c_str(), kCFStringEncodingUTF8));
                font = CTFontCreateWithName(name.get(), size, nullptr);
            }
            if (font == nullptr) {
                font = CTFontCreateWithName(CFSTR("Helvetica"), size, nullptr);
            }
            CTFontSymbolicTraits traits = 0;
            if (k.bold) { traits |= kCTFontTraitBold; }
            if (k.italic) { traits |= kCTFontTraitItalic; }
            if (traits != 0) {
                CTFontRef styled = CTFontCreateCopyWithSymbolicTraits(font, size, nullptr, traits, traits);
                if (styled != nullptr) {
                    CFRelease(font);
                    font = styled;
                }
            }
            return Cf<CTFontRef>(font);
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
            Cf<CTLineRef> line;
            float top = 0.0f;       // within the text line
            float height = 0.0f;
            float ascent = 0.0f;
            float width = 0.0f;     // without trailing whitespace
        };
        // Underline / strikethrough over line columns [from, to); metrics from the font it was set in.
        struct Decoration {
            std::size_t from = 0, to = 0;
            bool underline = false, strike = false;
            float underlinePos = 0.0f, thickness = 1.0f, strikePos = 0.0f;
        };
        struct Line {
            std::size_t start = 0;
            std::size_t length = 0;         // including the terminator
            std::size_t contentLength = 0;  // without it
            std::size_t terminator = 0;     // 0 none, 1 LF, 2 CR, 3 CRLF
            std::size_t textLine = 0;
            float top = 0.0f;
            float height = 0.0f;            // all rows
            std::u16string text;
            std::vector<Row> rows;          // never empty
            std::vector<Decoration> decorations;
        };
        std::map<std::string, Cf<CTFontRef>> fonts;
        std::vector<Line> lines;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        std::size_t lastBuilt = 0;

        CTFontRef fontFor(const FontKey& k) {
            const std::string key = keyString(k);
            auto it = fonts.find(key);
            if (it == fonts.end()) { it = fonts.emplace(key, createFont(k)).first; }
            return it->second.get();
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
            return r + 1 < line.rows.size() ? line.rows[r + 1].start : line.contentLength;
        }
        // x of column col within its row (relative to the row's origin).
        static float xOf(const Row& row, std::size_t col) {
            return row.line ? static_cast<float>(CTLineGetOffsetForStringIndex(row.line.get(), static_cast<CFIndex>(col), nullptr)) : 0.0f;
        }
    };

    TextLayoutEngine::TextLayoutEngine() : impl_(std::make_unique<Impl>()) {}
    TextLayoutEngine::~TextLayoutEngine() = default;

    bool TextLayoutEngine::update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap,
            const std::vector<TextFontRun>& fontRuns, const std::vector<TextFold>& folds, std::size_t tabWidth) {
        Impl& impl = *impl_;
        impl.lines.clear();
        impl.contentWidth = 0.0f;

        const FontKey baseKey{ font.name(), font.size(), font.bold(), font.italic() };
        CTFontRef baseFont = impl.fontFor(baseKey);
        const float baseAscent = static_cast<float>(CTFontGetAscent(baseFont));
        const float baseDescent = static_cast<float>(CTFontGetDescent(baseFont));
        const float baseLeading = static_cast<float>(CTFontGetLeading(baseFont));

        CGFloat tabStop;
        {
            UniChar zero = '0';
            CGGlyph glyph = 0;
            CGSize adv{ 0, 0 };
            if (tabWidth > 0 && CTFontGetGlyphsForCharacters(baseFont, &zero, &glyph, 1)) {
                CTFontGetAdvancesForGlyphs(baseFont, kCTFontOrientationHorizontal, &glyph, &adv, 1);
            }
            tabStop = tabWidth > 0 && adv.width > 0 ? adv.width * static_cast<CGFloat>(tabWidth) : 4.0 * baseKey.size;
            if (tabStop <= 0) { tabStop = 32; }
        }
        Cf<CTParagraphStyleRef> paragraph;
        {
            Cf<CFArrayRef> noStops(CFArrayCreate(nullptr, nullptr, 0, &kCFTypeArrayCallBacks));
            CFArrayRef stops = noStops.get();
            CTParagraphStyleSetting settings[2] = {
                { kCTParagraphStyleSpecifierDefaultTabInterval, sizeof(CGFloat), &tabStop },
                { kCTParagraphStyleSpecifierTabStops, sizeof(CFArrayRef), &stops },
            };
            paragraph = Cf<CTParagraphStyleRef>(CTParagraphStyleCreate(settings, 2));
        }

        const std::u16string all = storage.text();
        std::size_t pos = 0, textLine = 0;
        float top = 0.0f;

        auto finish = [&](Impl::Line& line) {
            const std::size_t n = line.contentLength;
            Cf<CFStringRef> str(CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar*>(line.text.data()), static_cast<CFIndex>(n)));
            Cf<CFMutableAttributedStringRef> as(CFAttributedStringCreateMutable(nullptr, 0));
            CFAttributedStringReplaceString(as.get(), CFRangeMake(0, 0), str.get());
            if (n > 0) {
                CFAttributedStringSetAttribute(as.get(), CFRangeMake(0, n), kCTFontAttributeName, baseFont);
                CFAttributedStringSetAttribute(as.get(), CFRangeMake(0, n), kCTParagraphStyleAttributeName, paragraph.get());
                if (font.underlined() || font.strikeThrough()) {
                    Impl::Decoration d;
                    d.from = 0; d.to = n;
                    d.underline = font.underlined(); d.strike = font.strikeThrough();
                    d.underlinePos = static_cast<float>(CTFontGetUnderlinePosition(baseFont));
                    d.thickness = std::max(1.0f, static_cast<float>(CTFontGetUnderlineThickness(baseFont)));
                    d.strikePos = static_cast<float>(CTFontGetXHeight(baseFont)) * 0.5f;
                    line.decorations.push_back(d);
                }
                for (const TextFontRun& run : fontRuns) {
                    const std::size_t a = std::max(run.start, line.start);
                    const std::size_t b = std::min(run.start + run.length, line.start + n);
                    if (run.length == 0 || b <= a) { continue; }
                    FontKey key{ run.fontName.empty() ? font.name() : run.fontName,
                        run.fontSize > 0.0f ? run.fontSize : font.size(), font.bold() || run.bold, font.italic() || run.italic };
                    CTFontRef runFont = impl.fontFor(key);
                    CFAttributedStringSetAttribute(as.get(), CFRangeMake(a - line.start, b - a), kCTFontAttributeName, runFont);
                    if (run.underline || run.strikethrough) {
                        Impl::Decoration d;
                        d.from = a - line.start; d.to = b - line.start;
                        d.underline = run.underline; d.strike = run.strikethrough;
                        d.underlinePos = static_cast<float>(CTFontGetUnderlinePosition(runFont));
                        d.thickness = std::max(1.0f, static_cast<float>(CTFontGetUnderlineThickness(runFont)));
                        d.strikePos = static_cast<float>(CTFontGetXHeight(runFont)) * 0.5f;
                        line.decorations.push_back(d);
                    }
                }
            }
            Cf<CTTypesetterRef> typesetter(CTTypesetterCreateWithAttributedString(as.get()));
            std::size_t at = 0;
            float rowTop = 0.0f;
            do {
                std::size_t count = n - at;
                if (wordWrap && maxWidth > 0.0f && count > 0) {
                    const CFIndex suggested = CTTypesetterSuggestLineBreak(typesetter.get(), static_cast<CFIndex>(at), maxWidth);
                    count = suggested > 0 ? std::min<std::size_t>(static_cast<std::size_t>(suggested), count) : 1;
                }
                Impl::Row row;
                row.start = at;
                row.length = count;
                row.line = Cf<CTLineRef>(CTTypesetterCreateLine(typesetter.get(), CFRangeMake(static_cast<CFIndex>(at), static_cast<CFIndex>(count))));
                CGFloat ascent = 0, descent = 0, leading = 0;
                double width = 0.0;
                if (row.line) {
                    width = CTLineGetTypographicBounds(row.line.get(), &ascent, &descent, &leading);
                    width -= CTLineGetTrailingWhitespaceWidth(row.line.get());
                }
                row.ascent = std::max(static_cast<float>(ascent), baseAscent);
                row.height = row.ascent + std::max(static_cast<float>(descent), baseDescent) + std::max(static_cast<float>(leading), baseLeading);
                row.top = rowTop;
                row.width = static_cast<float>(std::max(0.0, width));
                impl.contentWidth = std::max(impl.contentWidth, row.width);
                rowTop += row.height;
                line.rows.push_back(std::move(row));
                at += count;
            } while (at < n);
            line.height = rowTop;
            top += line.height;
            impl.lines.push_back(std::move(line));
        };

        do {
            std::size_t end = pos;
            while (end < all.size() && all[end] != u'\n' && all[end] != u'\r') { ++end; }
            std::size_t term = 0;
            std::size_t kind = 0;
            if (end < all.size()) {
                const bool crlf = all[end] == u'\r' && end + 1 < all.size() && all[end + 1] == u'\n';
                term = crlf ? 2 : 1;
                kind = crlf ? 3 : (all[end] == u'\r' ? 2 : 1);
            }
            Impl::Line line;
            line.start = pos;
            line.contentLength = end - pos;
            line.length = line.contentLength + term;
            line.terminator = kind;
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
        impl.contentHeight = top;
        impl.lastBuilt = impl.lines.size();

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
                const bool last = r + 1 == line.rows.size();
                const std::size_t a = std::max(from, row.start);
                const std::size_t b = std::min(to, last ? line.length : Impl::rowEnd(line, r));
                if (b <= a) { continue; }
                float x0 = Impl::xOf(row, a);
                float x1 = Impl::xOf(row, std::min(b, line.contentLength));
                if (x1 < x0) { std::swap(x0, x1); }
                if (last && to > line.contentLength) { x1 += 4.0f; }   // the selected line ending
                if (x1 > x0) { out.emplace_back(x0, line.top + row.top, x1 - x0, row.height); }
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
        const Impl::Row& row = line.rows[Impl::rowForCol(line, col)];
        outTopLeft = Point(Impl::xOf(row, col), line.top + row.top);
        outHeight = row.height;
    }

    TextPosition TextLayoutEngine::hitTestPoint(const Point& p) const {
        if (impl_->lines.empty()) {
            return TextPosition(0);
        }
        const Impl::Line& line = impl_->lines[impl_->lineForY(p.y)];
        const std::size_t r = Impl::rowForY(line, p.y);
        const Impl::Row& row = line.rows[r];
        const std::size_t end = Impl::rowEnd(line, r);
        std::size_t col = row.start;
        if (row.line) {
            const CFIndex idx = CTLineGetStringIndexForPosition(row.line.get(), CGPointMake(p.x, 0));
            if (idx != kCFNotFound) { col = static_cast<std::size_t>(idx); }
        }
        col = std::min(std::max(col, row.start), end);
        // The end of a wrapped (non-last) row is the start of the next: stay on this row.
        if (col == end && r + 1 < line.rows.size() && col > row.start) { --col; }
        return TextPosition(line.start + col);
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

    std::vector<WhitespaceMark> TextLayoutEngine::whitespaceMarks(float top, float bottom) const {
        std::vector<WhitespaceMark> out;
        for (const Impl::Line& line : impl_->lines) {
            if (line.top + line.height <= top) { continue; }
            if (line.top >= bottom) { break; }
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const Impl::Row& row = line.rows[r];
                const std::size_t end = Impl::rowEnd(line, r);
                const float y = line.top + row.top;
                for (std::size_t col = row.start; col < end; ++col) {
                    const char16_t c = line.text[col];
                    if (c != u' ' && c != u'\t') { continue; }
                    const float x0 = Impl::xOf(row, col), x1 = Impl::xOf(row, col + 1);
                    out.push_back({ c == u' ' ? WhitespaceKind::Space : WhitespaceKind::Tab,
                        Rect(std::min(x0, x1), y, std::fabs(x1 - x0), row.height) });
                }
                if (r + 1 == line.rows.size() && line.terminator != 0) {
                    static const WhitespaceKind kinds[] = { WhitespaceKind::LineFeed, WhitespaceKind::LineFeed,
                        WhitespaceKind::CarriageReturn, WhitespaceKind::CarriageReturnLineFeed };
                    out.push_back({ kinds[line.terminator], Rect(Impl::xOf(row, line.contentLength), y, 0.0f, row.height) });
                }
            }
        }
        return out;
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
        std::vector<std::uint8_t> pixels;   // BGRA, premultiplied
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
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color&) {
        if (width <= 0 || height <= 0) {
            return;
        }
        const auto& impl = *layout.impl_;
        const std::size_t stride = static_cast<std::size_t>(width) * 4;
        impl_->pixels.assign(stride * static_cast<std::size_t>(height), 0);

        Cf<CGColorSpaceRef> space(CGColorSpaceCreateWithName(kCGColorSpaceSRGB));
        Cf<CGContextRef> cg(CGBitmapContextCreate(impl_->pixels.data(), width, height, 8, stride, space.get(),
            kCGImageAlphaPremultipliedFirst | kCGBitmapByteOrder32Little));
        if (!cg) {
            return;
        }
        CGContextTranslateCTM(cg.get(), 0, height);
        CGContextScaleCTM(cg.get(), 1, -1);
        CGContextSetTextMatrix(cg.get(), CGAffineTransformMakeScale(1, -1));
        CGContextSetShouldSmoothFonts(cg.get(), false);
        CGContextSetShouldAntialias(cg.get(), true);
        CGContextSetAllowsFontSubpixelPositioning(cg.get(), true);

        auto setColor = [&](const Color& c) { CGContextSetRGBFillColor(cg.get(), c.r, c.g, c.b, c.a); };

        for (const auto& line : impl.lines) {
            if (line.top + line.height - scrollOffsetY < 0.0f) { continue; }
            if (line.top - scrollOffsetY > static_cast<float>(height)) { break; }
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const auto& row = line.rows[r];
                const std::size_t rowStart = row.start;
                const std::size_t rowEndCol = TextLayoutEngine::Impl::rowEnd(line, r);
                if (!row.line || rowEndCol <= rowStart) { continue; }
                const float baseline = line.top + row.top + row.ascent - scrollOffsetY;
                if (baseline + row.height < 0.0f || baseline - row.height > static_cast<float>(height)) { continue; }

                // Split the row at colour-run boundaries; each piece is drawn clipped to its x range.
                std::size_t col = rowStart;
                while (col < rowEndCol) {
                    Color color = textColor;
                    std::size_t next = rowEndCol;
                    const std::size_t abs = line.start + col;
                    for (const TextColorRun& run : colorRuns) {
                        const std::size_t a = run.start, b = run.start + run.length;
                        if (run.length == 0) { continue; }
                        if (abs >= a && abs < b) { color = run.color; next = std::min(next, b - line.start); break; }
                        if (a > abs) { next = std::min(next, a - line.start); }
                    }
                    next = std::min(std::max(next, col + 1), rowEndCol);
                    float x0 = TextLayoutEngine::Impl::xOf(row, col), x1 = TextLayoutEngine::Impl::xOf(row, next);
                    if (x1 < x0) { std::swap(x0, x1); }
                    // Leave the outer edges open so glyph overhang is not cut.
                    const float clipL = col == rowStart ? -1.0e4f : x0;
                    const float clipR = next == rowEndCol ? 1.0e6f : x1;
                    CGContextSaveGState(cg.get());
                    CGContextClipToRect(cg.get(), CGRectMake(clipL, baseline - row.ascent - 1.0f, clipR - clipL, row.height + 2.0f));
                    setColor(color);
                    CGContextSetTextPosition(cg.get(), 0, baseline);
                    CTLineDraw(row.line.get(), cg.get());
                    for (const auto& d : line.decorations) {
                        const std::size_t a = std::max(d.from, col), b = std::min(d.to, next);
                        if (b <= a) { continue; }
                        float dx0 = TextLayoutEngine::Impl::xOf(row, a), dx1 = TextLayoutEngine::Impl::xOf(row, b);
                        if (dx1 < dx0) { std::swap(dx0, dx1); }
                        if (d.underline) {
                            CGContextFillRect(cg.get(), CGRectMake(dx0, baseline - d.underlinePos - d.thickness * 0.5f, dx1 - dx0, d.thickness));
                        }
                        if (d.strike) {
                            CGContextFillRect(cg.get(), CGRectMake(dx0, baseline - d.strikePos - d.thickness * 0.5f, dx1 - dx0, d.thickness));
                        }
                    }
                    CGContextRestoreGState(cg.get());
                    col = next;
                }
            }
        }
        cg.reset();

        // A copy, not a view of pixels: the Blend2D context may draw after this call returns.
        BLImage image;
        BLImageData data{};
        if (image.create(width, height, BL_FORMAT_PRGB32) == BL_SUCCESS && image.make_mutable(&data) == BL_SUCCESS) {
            for (int y = 0; y < height; ++y) {
                std::memcpy(static_cast<std::uint8_t*>(data.pixel_data) + static_cast<std::size_t>(y) * data.stride,
                    impl_->pixels.data() + static_cast<std::size_t>(y) * stride, stride);
            }
            ctx.blit_image(BLPointI(0, 0), image);
        }
    }

}
