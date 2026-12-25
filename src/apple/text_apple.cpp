// The Apple half of newui::text: TextRenderer and TextLayoutEngine on Core Text, the way the Windows half is on
// DirectWrite (the rest of newui draws with Blend2D, but text controls use the platform engine). Layout: one
// CTTypesetter per text line, wrapped into CTLine rows; hit-testing through the CTLines; drawing into a CGBitmapContext
// that is then blitted into the Blend2D context. The shared model classes (Caret, TextSelection, TextStorage,
// TextModel, drawTextDecoration) are in src/text.cpp.
#include "newui/text.h"
#include "../text_platform.h"
#include "../fontruns.h"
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

    // The text is laid out one line per layout (split at "\n", "\r\n" or a lone '\r'), or, where a collapsed
    // TextFold hides text, the lines it joins: the text before the fold, its placeholder, then the text after.
    // Segments map the layout's characters back to the text; columns below are layout offsets within the line.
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
        // The columns [from, to) of a row that run in one direction, and where they are drawn.
        struct VisualRun {
            std::size_t from = 0, to = 0;
            float left = 0.0f, right = 0.0f;
            bool rightToLeft = false;
        };
        // One wrapped row: layout columns [start, start + length).
        struct Row {
            std::size_t start = 0;
            std::size_t length = 0;
            Cf<CTLineRef> line;
            std::vector<VisualRun> runs;   // left to right on screen; empty when the row has no right-to-left text
            float top = 0.0f;       // within the text line
            float height = 0.0f;
            float ascent = 0.0f;
            float width = 0.0f;     // without trailing whitespace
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
        std::map<std::string, Cf<CTFontRef>> fonts;
        std::string lastFontKey;
        std::vector<Line> lines;
        float contentWidth = 0.0f;
        float contentHeight = 0.0f;
        std::size_t lastBuilt = 0;
        std::size_t fullLayouts = 0;
        std::size_t nextLayoutId = 1;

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
            return r + 1 < line.rows.size() ? line.rows[r + 1].start : line.text.size();
        }
        // The row's runs in visual order, or none when all of it is left-to-right.
        static std::vector<VisualRun> visualRuns(CTLineRef line) {
            std::vector<VisualRun> runs;
            bool anyRightToLeft = false;
            float x = 0.0f;
            const CFArrayRef glyphRuns = CTLineGetGlyphRuns(line);
            const CFIndex count = glyphRuns ? CFArrayGetCount(glyphRuns) : 0;
            for (CFIndex i = 0; i < count; ++i) {
                const CTRunRef glyphRun = static_cast<CTRunRef>(CFArrayGetValueAtIndex(glyphRuns, i));
                const CFRange range = CTRunGetStringRange(glyphRun);
                VisualRun run;
                run.from = static_cast<std::size_t>(range.location);
                run.to = static_cast<std::size_t>(range.location + range.length);
                run.left = x;
                x += static_cast<float>(CTRunGetTypographicBounds(glyphRun, CFRangeMake(0, 0), nullptr, nullptr, nullptr));
                run.right = x;
                run.rightToLeft = (CTRunGetStatus(glyphRun) & kCTRunStatusRightToLeft) != 0;
                anyRightToLeft = anyRightToLeft || run.rightToLeft;
                runs.push_back(run);
            }
            if (!anyRightToLeft) { runs.clear(); }
            return runs;
        }
        static float lineOffset(const Row& row, std::size_t col) {
            return row.line ? static_cast<float>(CTLineGetOffsetForStringIndex(row.line.get(), static_cast<CFIndex>(col), nullptr)) : 0.0f;
        }
        // Where column col of run (or its end) is: Core Text's own offset is ambiguous only at the run's two ends.
        static float xInRun(const Row& row, const VisualRun& run, std::size_t col) {
            if (col <= run.from) { return run.rightToLeft ? run.right : run.left; }
            if (col >= run.to) { return run.rightToLeft ? run.left : run.right; }
            return lineOffset(row, col);
        }
        // The edge a caret before column col stands at: its left, or in right-to-left text its right (as on Windows and
        // Linux; Core Text would put it after the previous character where the direction changes). After the last column:
        // the far edge of that one.
        static float xOf(const Row& row, std::size_t col) {
            for (const VisualRun& run : row.runs) {
                if (col >= run.from && col < run.to) { return xInRun(row, run, col); }
            }
            for (const VisualRun& run : row.runs) {
                if (col == run.to) { return xInRun(row, run, col); }
            }
            return lineOffset(row, col);
        }
        // Where the row's columns [from, to) are drawn: one span, or more where the row runs in both directions.
        struct Span { float left = 0.0f, right = 0.0f; };
        static std::vector<Span> spansOf(const Row& row, std::size_t from, std::size_t to) {
            std::vector<Span> spans;
            const auto add = [&spans](float x0, float x1) {
                if (x1 < x0) { std::swap(x0, x1); }
                if (x1 <= x0) { return; }
                if (!spans.empty() && std::fabs(x0 - spans.back().right) < 0.01f) {
                    spans.back().right = x1;
                } else {
                    spans.push_back({ x0, x1 });
                }
            };
            if (row.runs.empty()) {
                add(lineOffset(row, from), lineOffset(row, to));
                return spans;
            }
            for (const VisualRun& run : row.runs) {
                const std::size_t a = std::max(from, run.from), b = std::min(to, run.to);
                if (b > a) { add(xInRun(row, run, a), xInRun(row, run, b)); }
            }
            return spans;
        }
        // The rects the layout range [from, to) covers: one per row, or more where the row runs in both directions.
        static void appendRangeRects(const Line& line, std::size_t from, std::size_t to, std::vector<Rect>& out) {
            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const Row& row = line.rows[r];
                const std::size_t a = std::max(from, row.start);
                const std::size_t b = std::min(to, rowEnd(line, r));
                if (b <= a) { continue; }
                for (const Span& span : spansOf(row, a, b)) {
                    out.emplace_back(span.left, line.top + row.top, span.right - span.left, row.height);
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

        const detail::FontRunList sortedRuns = detail::sortedFontRuns(fontRuns);

        auto decorationFor = [](CTFontRef f, std::size_t from, std::size_t to, bool underline, bool strike) {
            Impl::Decoration d;
            d.from = from; d.to = to; d.underline = underline; d.strike = strike;
            d.underlinePos = static_cast<float>(CTFontGetUnderlinePosition(f));
            d.thickness = std::max(1.0f, static_cast<float>(CTFontGetUnderlineThickness(f)));
            d.strikePos = static_cast<float>(CTFontGetXHeight(f)) * 0.5f;
            return d;
        };

        // Lays out one line (segments / placeholders / text / font runs already filled in): its rows.
        auto finish = [&](Impl::Line& line) {
            line.rows.clear();
            line.decorations.clear();
            line.layoutId = impl.nextLayoutId++;
            ++impl.lastBuilt;
            const std::size_t n = line.text.size();
            Cf<CFStringRef> str(CFStringCreateWithCharacters(nullptr, reinterpret_cast<const UniChar*>(line.text.data()), static_cast<CFIndex>(n)));
            Cf<CFMutableAttributedStringRef> as(CFAttributedStringCreateMutable(nullptr, 0));
            CFAttributedStringReplaceString(as.get(), CFRangeMake(0, 0), str.get());
            if (n > 0) {
                CFAttributedStringSetAttribute(as.get(), CFRangeMake(0, n), kCTFontAttributeName, baseFont);
                CFAttributedStringSetAttribute(as.get(), CFRangeMake(0, n), kCTParagraphStyleAttributeName, paragraph.get());
                // Draw in the context's fill colour (set per colour-run piece), not Core Text's default black.
                CFAttributedStringSetAttribute(as.get(), CFRangeMake(0, n), kCTForegroundColorFromContextAttributeName, kCFBooleanTrue);
                if (font.underlined() || font.strikeThrough()) {
                    line.decorations.push_back(decorationFor(baseFont, 0, n, font.underlined(), font.strikeThrough()));
                }
                for (const TextFontRun& run : line.fontRuns) {
                    const std::size_t la = run.start;
                    const std::size_t lb = run.start + run.length;
                    const FontKey key{ run.fontName.empty() ? font.name() : run.fontName,
                        run.fontSize > 0.0f ? run.fontSize : font.size(), font.bold() || run.bold, font.italic() || run.italic };
                    CTFontRef runFont = impl.fontFor(key);
                    CFAttributedStringSetAttribute(as.get(), CFRangeMake(la, lb - la), kCTFontAttributeName, runFont);
                    if (run.underline || run.strikethrough) {
                        line.decorations.push_back(decorationFor(runFont, la, lb, run.underline, run.strikethrough));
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
                    row.runs = Impl::visualRuns(row.line.get());
                }
                // Whole pixels, so baselines and row edges land on pixel boundaries (crisp lines, decorations).
                row.ascent = std::ceil(std::max(static_cast<float>(ascent), baseAscent));
                row.height = row.ascent + std::ceil(std::max(static_cast<float>(descent), baseDescent))
                    + std::round(std::max(static_cast<float>(leading), baseLeading));
                row.top = rowTop;
                row.width = static_cast<float>(std::max(0.0, width));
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
        std::size_t col = row.start;
        if (row.line) {
            const CFIndex idx = CTLineGetStringIndexForPosition(row.line.get(), CGPointMake(p.x, 0));
            if (idx != kCFNotFound) { col = static_cast<std::size_t>(idx); }
        }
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
            const float x = Impl::xOf(row, col);
            Impl::Span span{ x, x };
            if (!zeroWidth) {
                const std::vector<Impl::Span> spans = Impl::spansOf(row, col, endCol);
                if (!spans.empty()) { span = spans.front(); }
            }
            marks.push_back({ kind, Rect(span.left, line.top + row.top, span.right - span.left, row.height) });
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
            const Color& textColor, float scrollOffsetY, const std::vector<TextColorRun>& colorRuns, const Color& foldColor) {
        if (width <= 0 || height <= 0) {
            return;
        }
        using LI = TextLayoutEngine::Impl;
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
                pieces.push_back({ p.layoutStart, p.layoutStart + p.length, !p.inlay ? foldColor : p.color.isNull() ? textColor : p.color });
            }
            std::sort(pieces.begin(), pieces.end(), [](const Piece& a, const Piece& b) { return a.from < b.from; });

            for (std::size_t r = 0; r < line.rows.size(); ++r) {
                const auto& row = line.rows[r];
                const std::size_t rowStart = row.start;
                const std::size_t rowEndCol = LI::rowEnd(line, r);
                if (!row.line || rowEndCol <= rowStart) { continue; }
                const float baseline = line.top + row.top + row.ascent - scrollOffsetY;
                if (baseline + row.height < 0.0f || baseline - row.height > static_cast<float>(height)) { continue; }

                for (std::size_t i = 0; i < pieces.size(); ++i) {
                    const std::size_t col = std::max(pieces[i].from, rowStart);
                    const std::size_t next = std::min(pieces[i].to, rowEndCol);
                    if (next <= col) { continue; }
                    // Leave the row's outer edges open so glyph overhang is not cut.
                    std::vector<CGRect> clips;
                    const auto addClip = [&](float left, float right) {
                        clips.push_back(CGRectMake(left, baseline - row.ascent - 1.0f, right - left, row.height + 2.0f));
                    };
                    if (row.runs.empty()) {
                        const bool first = i == 0 || pieces[i - 1].to <= rowStart;
                        const bool last = i + 1 == pieces.size() || pieces[i + 1].from >= rowEndCol;
                        addClip(first ? -1.0e4f : LI::xOf(row, col), last ? 1.0e6f : LI::xOf(row, next));
                    } else {
                        for (const LI::Span& span : LI::spansOf(row, col, next)) {
                            addClip(span.left <= row.runs.front().left + 0.01f ? -1.0e4f : span.left,
                                span.right >= row.runs.back().right - 0.01f ? 1.0e6f : span.right);
                        }
                    }
                    if (clips.empty()) { continue; }
                    CGContextSaveGState(cg.get());
                    CGContextClipToRects(cg.get(), clips.data(), clips.size());
                    setColor(pieces[i].color);
                    CGContextSetTextPosition(cg.get(), 0, baseline);
                    CTLineDraw(row.line.get(), cg.get());
                    for (const auto& d : line.decorations) {
                        const std::size_t a = std::max(d.from, col), b = std::min(d.to, next);
                        if (b <= a) { continue; }
                        for (const LI::Span& span : LI::spansOf(row, a, b)) {
                            const float length = span.right - span.left;
                            if (d.underline) {
                                CGContextFillRect(cg.get(), CGRectMake(span.left, baseline - d.underlinePos - d.thickness * 0.5f, length, d.thickness));
                            }
                            if (d.strike) {
                                CGContextFillRect(cg.get(), CGRectMake(span.left, baseline - d.strikePos - d.thickness * 0.5f, length, d.thickness));
                            }
                        }
                    }
                    CGContextRestoreGState(cg.get());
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
