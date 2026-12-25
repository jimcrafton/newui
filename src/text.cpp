#include "newui/text.h"
#include "text_platform.h"
#include "newui/fontmanager.h"

#include "newui/uicolormanager.h"
#include "newui/utils.h"

#include <graphemebreak.h>

#include <algorithm>
#include <cmath>
#include <cstring>
#include <map>
#include <tuple>

namespace newui::text {

    Caret::~Caret() {
        stop();
    }

    void Caret::setPosition(const TextPosition& position) {
        const bool moved = position_ != position;
        position_ = position;
        visible_ = true;
        if (moved) {
            onPositionChanged(*this);
        }
    }

    void Caret::start(RunLoop& runLoop) {
        // 0 = blinking disabled (accessibility setting); see text_platform.h.
        start(runLoop, std::chrono::milliseconds(detail::caretBlinkMilliseconds()));
    }

    void Caret::start(RunLoop& runLoop, std::chrono::milliseconds interval) {
        if (active_) {
            return;
        }
        active_ = true;
        visible_ = true;
        runLoop_ = &runLoop;

        if (interval.count() <= 0) {
            // Stay solidly visible, no timer needed at all.
            return;
        }

        timerHandle_ = runLoop.postDelayed(interval, [this]() {
            return onBlinkTick();
            });
    }

    void Caret::stop() {
        if (!active_) {
            return;
        }
        if (runLoop_ != nullptr && timerHandle_ != RunLoop::kInvalidTimerHandle) {
            runLoop_->cancelDelayed(timerHandle_);
        }
        timerHandle_ = RunLoop::kInvalidTimerHandle;
        runLoop_ = nullptr;
        active_ = false;
        visible_ = true;
    }

    bool Caret::onBlinkTick() {
        visible_ = !visible_;
        onVisibilityChanged(*this);
        return false;  // keep blinking until stop()/the destructor cancels this
    }

    void Caret::draw(BLContext& ctx, const Point& topLeft, float height, float width) const {
        if (!isVisible()) {
            return;
        }
        ctx.save();
        ctx.set_fill_style(color_.toBLRgba32());
        if (width > 0.0f) {
            ctx.set_fill_alpha(0.5);
        } else {
            width = static_cast<float>(systemCaretWidth());
        }
        ctx.fill_rect(BLRect(topLeft.x, topLeft.y, width, height));
        ctx.restore();
    }


    void TextSelection::setRange(const TextRange& range) {
        bool canChange = true;
        onBeforeSelectionChanged(*this, range, canChange);
        if (!canChange) {
            return;
        }
        ranges_.clear();
        ranges_.push_back(range);
        onAfterSelectionChanged(*this, range);
    }

    void TextSelection::addRange(const TextRange& range) {
        bool canChange = true;
        onBeforeSelectionChanged(*this, range, canChange);
        if (!canChange) {
            return;
        }
        ranges_.push_back(range);
        onAfterSelectionChanged(*this, range);
    }

    void TextSelection::clear() {
        TextRange none;
        bool canChange = true;
        onBeforeSelectionChanged(*this, none, canChange);
        if (!canChange) {
            return;
        }
        ranges_.clear();
        onAfterSelectionChanged(*this, none);
    }

    bool TextSelection::contains(size_t offset) const {
        for (const TextRange& range : ranges_) {
            if (range.contains(offset)) {
                return true;
            }
        }
        return false;
    }

    Color TextSelection::color() const {
        if (hasColorOverride_) {
            return colorOverride_;
        }
        return UIColorManager::colorFor(UIColorRole::HighlightBackground);
    }

    void TextSelection::draw(BLContext& ctx, const std::vector<Rect>& rects) const {
        draw(ctx, rects, color());
    }

    void TextSelection::draw(BLContext& ctx, const std::vector<Rect>& rects, const Color& fill) const {
        // Deliberately NOT paired 1:1 against ranges_ by index (an
        // earlier version was, via min(ranges_.size(), rects.size())) -
        // a single range wrapped across several visual lines legitimately
        // produces several rects from one TextLayoutEngine::hitTestRange()
        // call (see its own doc comment), so index-pairing against
        // ranges_ silently dropped every rect past the first for a
        // multi-line selection. rects is already exactly "every highlight
        // rect to paint" by the time a caller builds it (TextField/
        // TextController flatten every range's own hitTestRange() output
        // into one vector first) - just draw all of them.
        if (rects.empty()) {
            return;
        }

        ctx.save();
        ctx.set_fill_style(fill.toBLRgba32());
        for (const Rect& r : rects) {
            ctx.fill_rect(BLRect(r.left(), r.top(), r.width(), r.height()));
        }
        ctx.restore();
    }

    void TextStorage::setText(const std::u16string& text) {
        tree_ = PieceTree(text);
        flatValid_ = false;
    }

    const std::u16string& TextStorage::text() const {
        if (!flatValid_) {
            flat_ = tree_.str();
            flatValid_ = true;
        }
        return flat_;
    }

    char16_t TextStorage::at(size_t offset) const {
        return tree_.at(offset);
    }

    namespace {

        // How far either side of the caret grapheme breaking looks: a cluster is never near this long, and only a run of
        // flags longer than it could be paired wrongly.
        constexpr size_t kCaretWindow = 1024;

        // Nothing below U+0300 joins the character before or after it: combining marks, joiners, variation selectors,
        // emoji modifiers, flags' letters and prepended characters all lie above. The exceptions are "\r\n", and the
        // emoji among these (U+00A9, U+00AE) after a zero-width joiner, which lies above.
        bool joinsNothing(char16_t c) { return c < 0x300; }

        bool isHighSurrogate(char16_t c) { return c >= 0xD800 && c <= 0xDBFF; }
        bool isLowSurrogate(char16_t c) { return c >= 0xDC00 && c <= 0xDFFF; }

        // breaks[i] is whether a cluster ends after text[i] (libunibreak's GRAPHEMEBREAK_BREAK).
        std::string graphemeBreaks(const std::u16string& text) {
            std::string breaks(text.size(), '\0');
            if (!text.empty()) {
                set_graphemebreaks_utf16(reinterpret_cast<const utf16_t*>(text.data()), text.size(), "", breaks.data());
            }
            return breaks;
        }

    }

    size_t TextStorage::nextCaretStop(size_t offset) const {
        const size_t n = length();
        if (offset + 1 >= n) {
            return n;
        }
        const char16_t here = at(offset);
        const char16_t next = at(offset + 1);
        if (joinsNothing(here) && joinsNothing(next) && !(here == u'\r' && next == u'\n')) {
            return offset + 1;
        }
        size_t start = offset > kCaretWindow ? offset - kCaretWindow : 0;
        if (start > 0 && isLowSurrogate(at(start))) {
            ++start;
        }
        const size_t end = std::min(n, offset + kCaretWindow);
        const std::string breaks = graphemeBreaks(substring(TextRange(start, end - start)));
        for (size_t i = offset - start; i + 1 < breaks.size(); ++i) {
            if (breaks[i] == GRAPHEMEBREAK_BREAK) {
                return start + i + 1;
            }
        }
        return end;
    }

    size_t TextStorage::previousCaretStop(size_t offset) const {
        offset = std::min(offset, length());
        if (offset <= 1) {
            return 0;
        }
        const char16_t before = at(offset - 1);
        const char16_t twoBefore = offset >= 2 ? at(offset - 2) : u'\0';
        if (joinsNothing(before) && joinsNothing(twoBefore) && !(twoBefore == u'\r' && before == u'\n')) {
            return offset - 1;
        }
        size_t start = offset > kCaretWindow ? offset - kCaretWindow : 0;
        if (start > 0 && isLowSurrogate(at(start))) {
            ++start;
        }
        const size_t end = std::min(length(), offset + kCaretWindow);
        const std::string breaks = graphemeBreaks(substring(TextRange(start, end - start)));
        // A stop at start + i, for i from just before offset down to 1, is a break after the unit before it.
        for (size_t i = offset - start; i-- > 1;) {
            if (breaks[i - 1] == GRAPHEMEBREAK_BREAK) {
                return start + i;
            }
        }
        return start;
    }

    std::u16string TextStorage::substring(const TextRange& range) const {
        return tree_.substring(range.start(), range.length());
    }

    void TextStorage::appendTo(const TextRange& range, std::u16string& out) const {
        tree_.appendTo(range.start(), range.length(), out);
    }

    size_t TextStorage::find(char16_t ch, size_t from) const {
        const size_t found = tree_.find(ch, from);
        return found == PieceTree::npos ? npos : found;
    }

    size_t TextStorage::count(char16_t ch, const TextRange& range) const {
        return tree_.count(ch, range.start(), range.length());
    }

    void TextStorage::forEachChunk(const TextRange& range, const std::function<void(const char16_t*, size_t)>& visit) const {
        tree_.forEachChunk(range.start(), range.length(), visit);
    }

    bool TextStorage::equals(const std::u16string& other) const {
        return tree_.equals(other);
    }

    size_t TextStorage::commonPrefixLength(const std::u16string& other) const {
        return tree_.commonPrefixLength(other);
    }

    size_t TextStorage::commonSuffixLength(const std::u16string& other, size_t limit) const {
        return tree_.commonSuffixLength(other, limit);
    }

    size_t TextStorage::findLineBreak(size_t from, size_t* terminatorLength) const {
        const size_t found = tree_.findLineBreak(from, terminatorLength);
        return found == PieceTree::npos ? npos : found;
    }

    size_t TextStorage::countLineBreaks(const TextRange& range) const {
        return tree_.countLineBreaks(range.start(), range.length());
    }

    size_t TextStorage::lineCount() const {
        return tree_.lineCount();
    }

    size_t TextStorage::lineStart(size_t line) const {
        return tree_.lineStart(line);
    }

    size_t TextStorage::lineOfOffset(size_t offset) const {
        return tree_.lineOfOffset(offset);
    }

    void TextStorage::insert(size_t offset, const std::u16string& text) {
        replace(TextRange(offset, 0), text);
    }

    void TextStorage::remove(const TextRange& range) {
        replace(range, std::u16string());
    }

    void TextStorage::replace(const TextRange& range, const std::u16string& replacement) {
        tree_.replace(range.start(), range.length(), replacement);
        flatValid_ = false;
    }

    char32_t codePointAt(const TextStorage& storage, std::size_t offset) {
        const char16_t first = storage.at(offset);
        if (isHighSurrogate(first) && offset + 1 < storage.length() && isLowSurrogate(storage.at(offset + 1))) {
            return 0x10000 + ((char32_t(first) - 0xD800) << 10) + (char32_t(storage.at(offset + 1)) - 0xDC00);
        }
        return first;
    }

    std::size_t nextCodePoint(const TextStorage& storage, std::size_t offset) {
        if (offset >= storage.length()) {
            return storage.length();
        }
        return offset + (codePointAt(storage, offset) >= 0x10000 ? 2 : 1);
    }

    std::size_t previousCodePoint(const TextStorage& storage, std::size_t offset) {
        if (offset == 0) {
            return 0;
        }
        return offset >= 2 && codePointAt(storage, offset - 2) >= 0x10000 ? offset - 2 : offset - 1;
    }

    bool TextModel::fireBeforeChar(size_t offset, char16_t ch, CharChangeKind kind) {
        bool canChange = true;
        onBeforeChar(*this, offset, ch, kind, canChange);
        return canChange;
    }

    bool TextModel::fireBeforeRangeChanged(const TextRange& range, const std::u16string& replacement) {
        bool canChange = true;
        onBeforeRangeChanged(*this, range, replacement, canChange);
        return canChange;
    }

    void TextModel::setText(const std::u16string& text) {
        TextRange fullRange(0, storage_.length());
        if (!fireBeforeRangeChanged(fullRange, text)) {
            return;
        }
        storage_.setText(text);
        onAfterRangeChanged(*this, fullRange, text);
        notifyChanged();
    }

    void TextModel::insert(size_t offset, const std::u16string& text) {
        size_t clampedOffset = offset < storage_.length() ? offset : storage_.length();

        if (text.size() == 1) {
            if (!fireBeforeChar(clampedOffset, text[0], CharChangeKind::Inserted)) {
                return;
            }
            storage_.insert(offset, text);
            onAfterChar(*this, clampedOffset, text[0], CharChangeKind::Inserted);
        } else {
            TextRange range(clampedOffset, 0);
            if (!fireBeforeRangeChanged(range, text)) {
                return;
            }
            storage_.insert(offset, text);
            onAfterRangeChanged(*this, range, text);
        }
        notifyChanged();
    }

    void TextModel::remove(const TextRange& range) {
        size_t clampedStart = range.start() < storage_.length() ? range.start() : storage_.length();
        size_t clampedEnd = range.end() < storage_.length() ? range.end() : storage_.length();
        if (clampedEnd < clampedStart) {
            clampedEnd = clampedStart;
        }
        size_t clampedLength = clampedEnd - clampedStart;

        if (clampedLength == 1) {
            char16_t removedChar = storage_.at(clampedStart);
            if (!fireBeforeChar(clampedStart, removedChar, CharChangeKind::Removed)) {
                return;
            }
            storage_.remove(range);
            onAfterChar(*this, clampedStart, removedChar, CharChangeKind::Removed);
        } else {
            TextRange clampedRange(clampedStart, clampedLength);
            if (!fireBeforeRangeChanged(clampedRange, std::u16string())) {
                return;
            }
            storage_.remove(range);
            onAfterRangeChanged(*this, clampedRange, std::u16string());
        }
        notifyChanged();
    }

    void TextModel::replace(const TextRange& range, const std::u16string& replacement) {
        size_t clampedStart = range.start() < storage_.length() ? range.start() : storage_.length();
        size_t clampedEnd = range.end() < storage_.length() ? range.end() : storage_.length();
        if (clampedEnd < clampedStart) {
            clampedEnd = clampedStart;
        }
        TextRange clampedRange(clampedStart, clampedEnd - clampedStart);

        if (!fireBeforeRangeChanged(clampedRange, replacement)) {
            return;
        }
        storage_.replace(range, replacement);
        onAfterRangeChanged(*this, clampedRange, replacement);
        notifyChanged();
    }

    std::any TextModel::value(const std::any& key) {
        return std::any(storage_.text());
    }

    void TextModel::setValue(const std::any& newValue, const std::any& key) {
        if (const std::u16string* text = std::any_cast<std::u16string>(&newValue)) {
            setText(*text);
        }
    }

    void TextModel::clear() {
        TextRange fullRange(0, storage_.length());
        if (!fireBeforeRangeChanged(fullRange, std::u16string())) {
            return;
        }
        storage_.setText(std::u16string());
        Model::clear();  // fires onCleared()
        onAfterRangeChanged(*this, fullRange, std::u16string());
        notifyChanged();
    }
    void drawTextDecoration(BLContext& ctx, const TextDecoration& decoration, const std::vector<Rect>& rects) {
        const BLRgba32 color = decoration.color.toBLRgba32();
        const double thickness = decoration.thickness > 0.0f ? decoration.thickness : 1.0f;
        ctx.save();
        ctx.set_stroke_width(thickness);
        ctx.set_stroke_style(color);
        ctx.set_fill_style(color);
        for (const Rect& r : rects) {
            if (r.width() <= 0.0f || r.height() <= 0.0f) {
                continue;
            }
            switch (decoration.kind) {
            case TextDecorationKind::Background:
                ctx.fill_rect(r.left(), r.top(), r.width(), r.height());
                break;
            case TextDecorationKind::Underline: {
                const double y = r.bottom() - thickness * 0.5;
                ctx.stroke_line(r.left(), y, r.right(), y);
                break;
            }
            case TextDecorationKind::Squiggle: {
                // A zigzag along the bottom of the line: 2px up and down every 2px.
                const double amplitude = 1.5;
                const double step = 2.0;
                const double baseY = r.bottom() - amplitude - thickness * 0.5;
                BLPath wave;
                wave.move_to(r.left(), baseY + amplitude);
                bool up = true;
                for (double x = r.left() + step; x <= r.right(); x += step) {
                    wave.line_to(x, up ? baseY - amplitude : baseY + amplitude);
                    up = !up;
                }
                ctx.stroke_path(wave);
                break;
            }
            case TextDecorationKind::Box:
                ctx.stroke_rect(r.left() + thickness * 0.5, r.top() + thickness * 0.5,
                    r.width() - thickness, r.height() - thickness);
                break;
            case TextDecorationKind::RoundBox:
                ctx.stroke_round_rect(r.left() + thickness * 0.5, r.top() + thickness * 0.5,
                    r.width() - thickness, r.height() - thickness, decoration.radius);
                break;
            case TextDecorationKind::None:
                break;
            }
        }
        ctx.restore();
    }

    bool TextLayoutEngine::update(const TextStorage& storage, const Font& font, float maxWidth, float maxHeight, bool wordWrap,
            const std::vector<TextFontRun>& fontRuns, const std::vector<TextFold>& folds, std::size_t tabWidth,
            const std::vector<TextInlay>& inlays) {
        EditedRuns<TextFontRun> runs = lastFontRuns_;
        if (runs.all() != fontRuns || !storage.snapshot().equals(lastText_)) {
            runs.set(fontRuns);
        }
        return update(storage, runs, font, maxWidth, maxHeight, wordWrap, folds, tabWidth, inlays);
    }

}
