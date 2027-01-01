#include "newui/textfolding.h"
#include "newui/fontmanager.h"
#include "newui/keyboard_constants.h"
#include "newui/mouse_constants.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cmath>
#include <string>

namespace newui {

    // -----------------------------------------------------------------
    // TextFoldingController
    // -----------------------------------------------------------------

    TextFoldingController::TextFoldingController(Control& owner) : TextController(owner) {
        // The base constructor attached its model before this class existed.
        modelAttached(model());
    }

    TextFoldingController::~TextFoldingController() {
        afterCharConnection_.disconnect();
        afterRangeConnection_.disconnect();
    }

    void TextFoldingController::modelAttached(text::TextModel& model) {
        afterCharConnection_.disconnect();
        afterRangeConnection_.disconnect();
        afterCharConnection_ = model.onAfterChar.add(this, &TextFoldingController::handleModelAfterChar);
        afterRangeConnection_ = model.onAfterRangeChanged.add(this, &TextFoldingController::handleModelAfterRangeChanged);
        folds_.clear();
        countTextLines();
    }

    void TextFoldingController::countTextLines() {
        textLineCount_ = model().storage().lineCount();
    }

    namespace {
        constexpr float kGutterPad = 4.0f;       // before the numbers
        constexpr const char* kCheckMark = "\xE2\x9C\x93";
        constexpr double kCheckWidth = 1.8;
        constexpr float kNumbersGap = 6.0f;      // numbers to markers
        constexpr float kMarkerSize = 9.0f;
        constexpr float kMarkerGap = 8.0f;       // markers to text, the gutter's edge between
        constexpr float kEdgeInset = 3.0f;       // markers to the edge
        constexpr float kMarkColumnWidth = 16.0f;   // the optional breakpoint / arrow column, left of the numbers
        constexpr float kMarkGlyphSize = 10.0f;
        constexpr float kChangeLaneWidth = 8.0f;    // the optional change bars, before the edge
        constexpr float kChangeBarWidth = 4.0f;
        constexpr float kHeatStrip = 4.0f;          // the optional heat lane, before the numbers: a strip and a label
        constexpr float kHeatGap = 4.0f;            // before, between and after them
        constexpr float kLinkPad = 9.0f;            // each side of a line link
        // No theme role is an added green or a changed blue: fixed, readable on light and dark.
        constexpr std::uint32_t kAddedColor = 0xFF3FA45Bu;
        constexpr std::uint32_t kChangedColor = 0xFF3B8EDBu;
        constexpr std::uint32_t kDeletedColor = 0xFFD9534Fu;
        constexpr std::uint32_t kHeatColor = 0xFFE8832Au;

        std::size_t digitCount(std::size_t value) {
            std::size_t digits = 1;
            while (value >= 10) {
                value /= 10;
                ++digits;
            }
            return digits;
        }
    }

    void TextFoldingController::setGutterVisible(bool visible) {
        if (gutterVisible_ != visible) {
            gutterVisible_ = visible;
            foldsChanged();
        }
    }

    void TextFoldingController::setMarkColumnVisible(bool visible) {
        if (markColumnVisible_ != visible) {
            markColumnVisible_ = visible;
            foldsChanged();
        }
    }

    void TextFoldingController::setGutterMarks(std::vector<GutterMark> marks) {
        marks_ = std::move(marks);
        control().style().markDirty();
    }

    void TextFoldingController::setGutterLabels(std::vector<GutterLabel> labels) {
        if (labels_ == labels) {
            return;
        }
        labels_ = std::move(labels);
        labelDigits_.clear();
        labelSigns_ = false;
        for (const GutterLabel& label : labels_) {
            labelSigns_ = labelSigns_ || !label.sign.empty();
            if (labelDigits_.size() < label.numbers.size()) {
                labelDigits_.resize(label.numbers.size(), 1);
            }
            for (std::size_t i = 0; i < label.numbers.size(); ++i) {
                labelDigits_[i] = std::max(labelDigits_[i], label.numbers[i].size());
            }
        }
        foldsChanged();
    }

    void TextFoldingController::drawLabel(BLContext& ctx, const GutterLabel& label, const BLRgba32& color, float right, float top, float bottom,
                                          float baseline) const {
        BLFont& font = *resolvedFont().blFont();
        const float digit = resolvedFont().measureText("0").width;
        if (!label.background.isNull()) {
            const double left = control().getClientBounds().left();
            ctx.fill_rect(BLRect(left, top, std::floor(gutterColumns().edge) - left, bottom - top), label.background.toBLRgba32());
        }
        if (labelSigns_) {
            ctx.set_fill_style(label.signColor.isNull() ? color : label.signColor.toBLRgba32());
            if (label.sign == kCheckMark) {
                const double x = right - digit;
                const double y = std::floor(baseline);
                ctx.set_stroke_style(label.signColor.isNull() ? color : label.signColor.toBLRgba32());
                ctx.set_stroke_width(kCheckWidth);
                ctx.stroke_line(x, y - digit * 0.5, x + digit * 0.38, y - 0.5);
                ctx.stroke_line(x + digit * 0.38, y - 0.5, x + digit * 1.05, y - digit * 1.1);
                ctx.set_stroke_style(color);
                ctx.set_stroke_width(1.0);
            } else {
                fillText(ctx, pixelSnappedText(ctx, BLPoint(right - digit, baseline)), font, label.sign);
            }
            right -= digit + kNumbersGap;
        }
        ctx.set_fill_style(color);
        for (std::size_t i = labelDigits_.size(); i-- > 0;) {
            if (i < label.numbers.size() && !label.numbers[i].empty()) {
                fillText(ctx, pixelSnappedText(ctx, BLPoint(right - resolvedFont().measureText(label.numbers[i]).width, baseline)), font, label.numbers[i]);
            }
            right -= static_cast<float>(labelDigits_[i]) * digit + kNumbersGap;
        }
    }

    void TextFoldingController::setChangeLaneVisible(bool visible) {
        if (changeLaneVisible_ != visible) {
            changeLaneVisible_ = visible;
            foldsChanged();
        }
    }

    void TextFoldingController::setChangeMarks(std::vector<ChangeMark> marks) {
        if (changes_ == marks) {
            return;
        }
        changes_ = std::move(marks);
        control().style().markDirty();
    }

    const ChangeMark* TextFoldingController::changeMarkAt(std::size_t textLine) const {
        // The first mark that ends past the line; a deletion there is on the edge to the line above.
        const auto it = std::lower_bound(changes_.begin(), changes_.end(), textLine, [](const ChangeMark& mark, std::size_t line) {
            return mark.kind == ChangeMarkKind::Deleted ? mark.line < line : mark.line + mark.count <= line;
        });
        if (it == changes_.end() || it->line > textLine + (it->kind == ChangeMarkKind::Deleted ? 1 : 0)) {
            return nullptr;
        }
        return &*it;
    }

    Rect TextFoldingController::changeLane() const {
        const Rect client = control().getClientBounds();
        return changeLaneVisible_ && gutterVisible_ ? Rect(gutterColumns().changeLeft, client.top(), kChangeLaneWidth, client.height()) : Rect();
    }

    void TextFoldingController::setHeatLaneVisible(bool visible) {
        if (heatLaneVisible_ != visible) {
            heatLaneVisible_ = visible;
            foldsChanged();
        }
    }

    void TextFoldingController::setHeatMarks(std::vector<HeatMark> marks) {
        if (heat_ == marks) {
            return;
        }
        heat_ = std::move(marks);
        std::size_t digits = 0;
        for (const HeatMark& mark : heat_) {
            digits = std::max(digits, mark.label.size());
        }
        const bool resized = digits != heatDigits_ && heatLaneVisible_;
        heatDigits_ = digits;
        if (resized) {
            foldsChanged();
        } else {
            control().style().markDirty();
        }
    }

    Rect TextFoldingController::heatLane() const {
        if (!heatLaneVisible_ || !gutterVisible_) {
            return Rect();
        }
        const Rect client = control().getClientBounds();
        const float width = kHeatGap + kHeatStrip + kHeatGap + static_cast<float>(heatDigits_) * resolvedFont().measureText("0").width;
        return Rect(gutterColumns().heatLeft, client.top(), width, client.height());
    }

    std::optional<std::size_t> TextFoldingController::heatLineAt(const Point& pt) const {
        const text::TextLayoutEngine& engine = layoutEngine();
        if (!heatLane().contains(pt) || engine.lineCount() == 0) {
            return std::nullopt;
        }
        const float y = pt.y - control().getClientBounds().top() + scrollOffsetY();
        if (y >= engine.contentHeight()) {
            return std::nullopt;
        }
        return engine.lineNumber(engine.lineAtY(y));
    }

    Color TextFoldingController::heatColor() {
        return Color(BLRgba32(kHeatColor));
    }

    void TextFoldingController::setLineLinks(std::vector<LineLinks> links) {
        links_ = std::move(links);
        if (links_.empty()) {
            hoverLink(false);
        }
        control().style().markDirty();
    }

    void TextFoldingController::setLineLinkMargin(float margin) {
        if (margin != linkMargin_) {
            linkMargin_ = margin;
            control().style().markDirty();
        }
    }

    std::vector<TextFoldingController::LinkPlace> TextFoldingController::linkPlaces() const {
        std::vector<LinkPlace> places;
        const text::TextLayoutEngine& engine = layoutEngine();
        if (links_.empty() || engine.lineCount() == 0) {
            return places;
        }
        const Rect area = textArea();
        const std::size_t length = model().storage().length();
        for (std::size_t i = 0; i < links_.size(); ++i) {
            if (links_[i].offset > length) {
                continue;
            }
            const Rect row = documentRectAt(links_[i].offset);
            const float top = area.top() + row.top() - scrollOffsetY();
            if (row.height() <= 0.0f || top + row.height() <= area.top() || top >= area.bottom()) {
                continue;
            }
            float width = 0.0f;
            for (const std::string& label : links_[i].labels) {
                width += resolvedFont().measureText(label).width + 2.0f * kLinkPad;
            }
            float left = width + linkMargin_ < area.width() ? area.right() - linkMargin_ - width : area.left();   // too narrow: the first ones
            for (std::size_t k = 0; k < links_[i].labels.size(); ++k) {
                const float one = resolvedFont().measureText(links_[i].labels[k]).width + 2.0f * kLinkPad;
                places.push_back({ i, k, Rect(left, top, one, row.height()) });
                left += one;
            }
        }
        return places;
    }

    void TextFoldingController::drawLineLinks(BLContext& ctx) const {
        const std::vector<LinkPlace> places = linkPlaces();
        BLFont* blFont = resolvedFont().blFont();
        if (places.empty() || blFont == nullptr) {
            return;
        }
        const Rect area = textArea();
        const BLFontMetrics& metrics = blFont->metrics();
        ctx.save();
        ctx.clip_to_rect(BLRect(area.left(), area.top(), area.width(), area.height()));
        for (const LinkPlace& place : places) {
            const LineLinks& link = links_[place.link];
            const Rect& r = place.bounds;
            if (!link.background.isNull()) {
                ctx.fill_rect(BLRect(r.left(), r.top(), r.width(), r.height()), link.background.toBLRgba32());
            }
            const BLRgba32 color = (link.color.isNull() ? UIColorManager::colorFor(UIColorRole::LinkText) : link.color).toBLRgba32();
            const double baseline = r.top() + (r.height() - metrics.ascent - metrics.descent) * 0.5 + metrics.ascent;
            const BLPoint at = pixelSnappedText(ctx, BLPoint(r.left() + kLinkPad, baseline));
            ctx.set_fill_style(color);
            fillText(ctx, at, *blFont, link.labels[place.label]);
            ctx.fill_rect(BLRect(at.x, std::floor(at.y) + 2.0, r.width() - 2.0f * kLinkPad, 1.0), color);
        }
        ctx.restore();
    }

    void TextFoldingController::moveLinks(std::size_t start, std::size_t removed, std::size_t inserted) {
        const text::TextEdit edit{ start, removed, inserted };
        for (auto it = links_.begin(); it != links_.end();) {
            if (it->offset >= start && it->offset < start + removed) {
                it = links_.erase(it);
            } else {
                it->offset = edit.moved(it->offset);
                ++it;
            }
        }
    }

    bool TextFoldingController::overLabel(const Point& pt) const {
        const text::TextLayoutEngine& engine = layoutEngine();
        if (labels_.empty() || !gutterVisible_ || pt.x >= textArea().left() || engine.lineCount() == 0) {
            return false;
        }
        const float y = toLayoutSpace(pt).y;
        const std::size_t line = engine.lineNumber(engine.lineAtY(y));
        return y < engine.contentHeight() && line < labels_.size() && labels_[line].clickable;
    }

    void TextFoldingController::hoverLink(bool over) {
        if (over == overLink_) {
            return;
        }
        overLink_ = over;
        if (over) {
            cursorBeforeLink_ = control().cursorKind();
        }
        control().cursor().setCursorKind(over ? CursorKind::Hand : cursorBeforeLink_);
    }

    SyncReturn TextFoldingController::handleMouseMove(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        const bool sign = btnMask == 0 && overLabel(pt);
        if (!links_.empty() || overLink_ || sign) {
            bool over = sign;
            for (const LinkPlace& place : btnMask == 0 ? linkPlaces() : std::vector<LinkPlace>()) {
                over = over || place.bounds.contains(pt);
            }
            hoverLink(over);
        }
        return TextController::handleMouseMove(pt, btnMask, keyMask);
    }

    SyncReturn TextFoldingController::handleMouseLeft(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        hoverLink(false);
        return TextController::handleMouseLeft(pt, btnMask, keyMask);
    }

    void TextFoldingController::moveChanges(std::size_t offset) {
        const std::size_t before = textLineCount_;
        countTextLines();
        if ((changes_.empty() && heat_.empty()) || textLineCount_ == before) {
            return;
        }
        const std::size_t edited = model().storage().lineOfOffset(offset);
        const auto movedTo = [&](std::size_t line) {
            const std::size_t moved = line + textLineCount_;
            return line <= edited ? line : moved > before + edited ? moved - before : edited;
        };
        for (ChangeMark& mark : changes_) {
            mark.line = movedTo(mark.line);
        }
        for (HeatMark& mark : heat_) {
            const std::size_t last = movedTo(mark.line + mark.count - 1);
            mark.line = movedTo(mark.line);
            mark.count = last - mark.line + 1;
        }
    }

    TextFoldingController::GutterColumns TextFoldingController::gutterColumns() const {
        const std::size_t digits = digitCount(textLineCount_) < 2 ? 2 : digitCount(textLineCount_);
        GutterColumns columns;
        columns.markLeft = control().getClientBounds().left();
        const float digit = resolvedFont().measureText("0").width;
        float numbers = static_cast<float>(digits) * digit;
        if (!labels_.empty()) {
            numbers = labelSigns_ ? digit : 0.0f;
            for (const std::size_t column : labelDigits_) {
                numbers += static_cast<float>(column) * digit + kNumbersGap;
            }
        }
        columns.heatLeft = columns.markLeft + (markColumnVisible_ ? kMarkColumnWidth : 0.0f);
        const float heat = heatLaneVisible_ ? kHeatGap + kHeatStrip + kHeatGap + static_cast<float>(heatDigits_) * digit : 0.0f;
        columns.numbersRight = columns.heatLeft + heat + kGutterPad + numbers;
        columns.markerLeft = columns.numbersRight + kNumbersGap;
        columns.changeLeft = columns.markerLeft + (labels_.empty() ? kMarkerSize + kEdgeInset : 0.0f);
        columns.edge = columns.changeLeft + (changeLaneVisible_ ? kChangeLaneWidth : 0.0f);
        return columns;
    }

    float TextFoldingController::gutterWidth() const {
        if (!gutterVisible_) {
            return 0.0f;
        }
        // Whole pixels, so the text beside it starts on a pixel boundary (sharp, and ClearType-able).
        return std::ceil(gutterColumns().edge - kEdgeInset + kMarkerGap - control().getClientBounds().left());
    }

    Rect TextFoldingController::textArea() const {
        const Rect client = control().getClientBounds();
        const float gutter = gutterWidth();
        const float width = client.width() > gutter ? client.width() - gutter : 0.0f;
        return Rect(client.left() + gutter, client.top(), width, client.height());
    }

    std::size_t TextFoldingController::markerFold(std::size_t line) const {
        const text::TextLayoutEngine& engine = layoutEngine();
        if (line >= engine.lineCount()) {
            return kNoFold;
        }
        const std::size_t lineStart = engine.lineStart(line);
        const std::size_t lineEnd = lineStart + engine.lineLength(line);
        auto it = std::lower_bound(folds_.begin(), folds_.end(), lineStart,
            [](const text::TextFold& fold, std::size_t offset) { return fold.start < offset; });
        for (; it != folds_.end() && it->start <= lineEnd; ++it) {
            // Collapsed: its placeholder is on this line. Expanded: it runs on past it.
            if (it->collapsed || it->end() > lineEnd) {
                return static_cast<std::size_t>(it - folds_.begin());
            }
        }
        return kNoFold;
    }

    // The marks on text line `textLine`, centred in the mark column on the line's first row.
    // No theme role is a breakpoint red / current-line yellow, so these are fixed colors.
    void TextFoldingController::drawMarks(BLContext& ctx, std::size_t textLine, float columnLeft, float top, float baseline,
                                          float descent) const {
        const double cx = columnLeft + kMarkColumnWidth * 0.5;
        const double cy = (top + baseline + descent) * 0.5;
        const double half = kMarkGlyphSize * 0.5;
        for (const GutterMark& mark : marks_) {
            if (mark.line != textLine) {
                continue;
            }
            switch (mark.kind) {
                case GutterMarkKind::Breakpoint:
                    ctx.set_fill_style(BLRgba32(0xFFD13438u));
                    ctx.fill_circle(cx, cy, half);
                    break;
                case GutterMarkKind::BreakpointDisabled:
                    ctx.set_stroke_style(BLRgba32(0xFFD13438u));
                    ctx.set_stroke_width(1.5);
                    ctx.stroke_circle(cx, cy, half - 1.0);
                    break;
                case GutterMarkKind::CurrentLine: {
                    // A right-pointing arrow: a shaft and a head.
                    BLPath arrow;
                    arrow.move_to(cx - half, cy - half * 0.4);
                    arrow.line_to(cx, cy - half * 0.4);
                    arrow.line_to(cx, cy - half);
                    arrow.line_to(cx + half, cy);
                    arrow.line_to(cx, cy + half);
                    arrow.line_to(cx, cy + half * 0.4);
                    arrow.line_to(cx - half, cy + half * 0.4);
                    arrow.close();
                    ctx.set_fill_style(BLRgba32(0xFFFFCC00u));
                    ctx.fill_path(arrow);
                    ctx.set_stroke_style(BLRgba32(0xFF5A4B00u));
                    ctx.set_stroke_width(1.0);
                    ctx.stroke_path(arrow);
                    break;
                }
                case GutterMarkKind::Suggestion: {
                    // A light bulb: the glass, and two lines of its base.
                    ctx.set_fill_style(BLRgba32(0xFFE8A317u));
                    ctx.fill_circle(cx, cy - half * 0.25, half * 0.75);
                    ctx.fill_rect(cx - half * 0.35, cy + half * 0.35, half * 0.7, half * 0.25);
                    ctx.fill_rect(cx - half * 0.35, cy + half * 0.75, half * 0.7, half * 0.25);
                    break;
                }
            }
        }
    }

    // The part of the change marks beside one laid-out line (all its rows).
    void TextFoldingController::drawChanges(BLContext& ctx, std::size_t line, float laneLeft, float top, float bottom) const {
        const text::TextLayoutEngine& engine = layoutEngine();
        const std::size_t first = engine.lineNumber(line);
        // The text lines hidden in folds on it count too.
        const std::size_t next = line + 1 < engine.lineCount() ? engine.lineNumber(line + 1) : textLineCount_;
        const double x = std::floor(laneLeft + (kChangeLaneWidth - kChangeBarWidth) * 0.5f);
        auto it = std::lower_bound(changes_.begin(), changes_.end(), first, [](const ChangeMark& mark, std::size_t at) {
            return mark.kind == ChangeMarkKind::Deleted ? mark.line < at : mark.line + mark.count <= at;
        });
        for (; it != changes_.end() && it->line <= next; ++it) {
            if (it->kind == ChangeMarkKind::Deleted) {
                const bool above = it->line == first;
                if (!above && it->line == next && next < textLineCount_) {
                    continue;   // the next line draws it
                }
                // A wedge pointing at the gap, on the edge between the two lines.
                const double y = above ? top : bottom;
                const double reach = above && line == 0 ? 0.0 : 4.0;
                ctx.fill_triangle(BLTriangle(x, y - reach, x, y + 4.0, x + kChangeBarWidth + 2.0, y), BLRgba32(kDeletedColor));
            } else if (it->line < next) {
                ctx.fill_rect(BLRect(x, top, kChangeBarWidth, bottom - top),
                              BLRgba32(it->kind == ChangeMarkKind::Added ? kAddedColor : kChangedColor));
            }
        }
    }

    void TextFoldingController::drawHeat(BLContext& ctx, std::size_t textLine, const GutterColumns& columns, const BLRgba32& ink, float top, float bottom,
                                         float baseline) const {
        const HeatMark* labelled = nullptr;
        const double x = std::floor(columns.heatLeft + kHeatGap);
        const double right = heatLane().right();
        const auto shade = [](float heat, float weakest, float strongest) {
            const float part = heat < 0.0f ? 0.0f : heat > 1.0f ? 1.0f : heat;
            return BLRgba32((kHeatColor & 0x00FFFFFFu) | static_cast<std::uint32_t>((weakest + (strongest - weakest) * part) * 255.0f) << 24);
        };
        for (const HeatMark& mark : heat_) {
            if (mark.line > textLine) {
                break;   // in line order
            }
            if (textLine >= mark.line + mark.count) {
                continue;
            }
            if (mark.count > 1) {
                // A bracket: its line beside all of them, its ends pointing at the first and the last.
                const double left = std::floor(columns.heatLeft) + 1.0;
                ctx.fill_rect(BLRect(left, textLine == mark.line ? top + 2.0 : top, 1.0, bottom - top - (textLine == mark.line ? 2.0 : 0.0)), BLRgba32(kHeatColor));
                if (textLine == mark.line) {
                    ctx.fill_rect(BLRect(left, top + 2.0, kHeatGap, 1.0), BLRgba32(kHeatColor));
                }
                if (textLine + 1 == mark.line + mark.count) {
                    ctx.fill_rect(BLRect(left, bottom - 2.0, kHeatGap, 1.0), BLRgba32(kHeatColor));
                }
            } else {
                ctx.fill_rect(BLRect(x, top, right - x, bottom - top), shade(mark.heat, 0.06f, 0.45f));
                ctx.fill_rect(BLRect(x, top, kHeatStrip, bottom - top), shade(mark.heat, 0.35f, 1.0f));
            }
            if (mark.line == textLine && !mark.label.empty() && (labelled == nullptr || mark.count > labelled->count)) {
                labelled = &mark;
            }
        }
        if (labelled != nullptr) {
            ctx.set_fill_style(ink);
            fillText(ctx, pixelSnappedText(ctx, BLPoint(right - resolvedFont().measureText(labelled->label).width, baseline)), *resolvedFont().blFont(), labelled->label);
        }
    }

    void TextFoldingController::drawGutter(BLContext& ctx) const {
        const Rect client = control().getClientBounds();
        BLFont* blFont = resolvedFont().blFont();
        if (!gutterVisible_ || blFont == nullptr || client.width() <= 0.0f || client.height() <= 0.0f) {
            return;
        }
        const text::TextLayoutEngine& engine = layoutEngine();
        const GutterColumns columns = gutterColumns();
        const float descent = resolvedFont().measureText("0").descent;
        const auto* edit = dynamic_cast<const ThemedEditStyle*>(&control().style());
        const bool coded = edit != nullptr && !edit->codeBackground().isNull();
        const BLRgba32 color = edit != nullptr && !edit->lineNumberColor().isNull()
            ? edit->lineNumberColor().toBLRgba32() : UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32();

        ctx.save();
        const double width = gutterWidth();
        ctx.clip_to_rect(BLRect(client.left(), client.top(), width, client.height()));

        // Set apart from the text: a shade of its background toward the text color (so it works
        // in light and dark themes alike), and a recessed (etched) edge - a shadow line, then a
        // highlight.
        // A code background (ThemedEditStyle::codeBackground) and its text color stand in for the roles.
        const Color background = coded ? edit->codeBackground() : UIColorManager::colorFor(UIColorRole::ControlBackground);
        const Color ink = coded && !textColor().isNull() ? textColor() : UIColorManager::colorFor(UIColorRole::ControlText);
        auto toward = [&](float amount) {
            return Color(background.r + (ink.r - background.r) * amount, background.g + (ink.g - background.g) * amount,
                background.b + (ink.b - background.b) * amount, 1.0f).toBLRgba32();
        };
        ctx.fill_rect(BLRect(client.left(), client.top(), width, client.height()), toward(0.06f));
        const double edge = std::floor(columns.edge) + 0.5;
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(toward(0.28f));
        ctx.stroke_line(edge, client.top(), edge, client.bottom());
        ctx.set_stroke_style(background.toBLRgba32());
        ctx.stroke_line(edge + 1.0, client.top(), edge + 1.0, client.bottom());

        ctx.set_fill_style(color);
        ctx.set_stroke_style(color);
        ctx.set_stroke_width(1.0);
        for (std::size_t line = engine.lineAtY(scrollOffsetY()); line < engine.lineCount(); ++line) {
            const float top = client.top() + engine.lineTop(line) - scrollOffsetY();
            if (top >= client.bottom()) {
                break;
            }
            const float baseline = top + engine.lineBaseline(line);
            const float bottom = line + 1 < engine.lineCount() ? client.top() + engine.lineTop(line + 1) - scrollOffsetY()
                : top + engine.contentHeight() - engine.lineTop(line);
            if (heatLaneVisible_ && !heat_.empty()) {
                drawHeat(ctx, engine.lineNumber(line), columns, ink.toBLRgba32(), top, bottom, baseline);
                ctx.set_fill_style(color);
            }
            const std::string number = labels_.empty() ? std::to_string(engine.lineNumber(line) + 1) : std::string();
            if (engine.lineNumber(line) < labels_.size()) {
                drawLabel(ctx, labels_[engine.lineNumber(line)], color, columns.numbersRight, top, bottom, baseline);
            }
            fillText(ctx, pixelSnappedText(ctx, BLPoint(columns.numbersRight - resolvedFont().measureText(number).width, baseline)), *blFont, number);

            if (markColumnVisible_) {
                drawMarks(ctx, engine.lineNumber(line), columns.markLeft, top, baseline, descent);
                // drawMarks changed the fill/stroke styles: put the gutter's back.
                ctx.set_fill_style(color);
                ctx.set_stroke_style(color);
                ctx.set_stroke_width(1.0);
            }

            if (changeLaneVisible_ && !changes_.empty()) {
                drawChanges(ctx, line, columns.changeLeft, top, bottom);
            }

            const std::size_t fold = labels_.empty() ? markerFold(line) : kNoFold;
            if (fold == kNoFold) {
                continue;
            }
            // A box centred on the first row, with a minus - and a plus's upright when collapsed.
            const double x = std::floor(columns.markerLeft) + 0.5;
            const double y = std::floor((top + baseline + descent) * 0.5f - kMarkerSize * 0.5f) + 0.5;
            const double size = kMarkerSize - 1.0;
            ctx.stroke_rect(x, y, size, size);
            ctx.stroke_line(x + 2.0, y + size * 0.5, x + size - 2.0, y + size * 0.5);
            if (folds_[fold].collapsed) {
                ctx.stroke_line(x + size * 0.5, y + 2.0, x + size * 0.5, y + size - 2.0);
            }
        }
        ctx.restore();
    }

    void TextFoldingController::setFolds(std::vector<text::TextFold> folds) {
        folds.erase(std::remove_if(folds.begin(), folds.end(), [](const text::TextFold& fold) { return fold.length == 0; }),
            folds.end());
        std::stable_sort(folds.begin(), folds.end(), [](const text::TextFold& a, const text::TextFold& b) {
            return a.start != b.start ? a.start < b.start : a.length > b.length;
        });
        folds_ = std::move(folds);
        if (caret().position().isValid()) {
            expandFoldsAt(caret().position().offset());
        }
        foldsChanged();
    }

    void TextFoldingController::setFoldCollapsed(std::size_t index, bool collapsed) {
        if (index >= folds_.size() || folds_[index].collapsed == collapsed) {
            return;
        }
        folds_[index].collapsed = collapsed;
        if (collapsed && caret().position().isValid()) {
            const std::size_t offset = caret().position().offset();
            if (offset > folds_[index].start && offset < folds_[index].end()) {
                moveCaret(folds_[index].start, false);
            }
        }
        foldsChanged();
    }

    bool TextFoldingController::expandFoldsAt(std::size_t offset) {
        bool expanded = false;
        for (text::TextFold& fold : folds_) {
            if (fold.collapsed && offset > fold.start && offset < fold.end()) {
                fold.collapsed = false;
                expanded = true;
            }
        }
        if (expanded) {
            foldsChanged();
        }
        return expanded;
    }

    void TextFoldingController::foldsChanged() {
        control().style().markDirty();
        control().onContentSizeChanged(control());
    }

    void TextFoldingController::drawFoldPlaceholders(BLContext& ctx, float visibleHeight) const {
        const std::vector<Rect> rects = layoutEngine().placeholderRects(scrollOffsetY(), scrollOffsetY() + visibleHeight);
        if (rects.empty()) {
            return;
        }
        ctx.save();
        ctx.translate(-scrollOffsetX(), -scrollOffsetY());
        ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32());
        ctx.set_stroke_width(1.0);
        for (const Rect& r : rects) {
            ctx.stroke_round_rect(r.left() - 1.5, r.top() + 0.5, r.width() + 3.0, r.height() - 1.0, 2.0);
        }
        ctx.restore();
    }

    std::size_t TextFoldingController::stepOver(std::size_t offset, bool forward) const {
        std::size_t result = offset;
        for (const text::TextFold& fold : folds_) {
            if (!fold.collapsed) {
                continue;
            }
            if (forward && fold.start == offset && fold.end() > result) {
                result = fold.end();
            } else if (!forward && fold.end() == offset && fold.start < result) {
                result = fold.start;
            }
        }
        return result;
    }

    SyncReturn TextFoldingController::handleMouseDown(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        ensureLayoutUpToDate();
        const text::TextLayoutEngine& engine = layoutEngine();
        if (gutterVisible_ && pt.x < textArea().left()) {
            if (engine.lineCount() == 0) {
                return SyncReturn::Handled;
            }
            const std::size_t line = engine.lineAtY(toLayoutSpace(pt).y);
            if (markColumnVisible_ && pt.x < gutterColumns().markLeft + kMarkColumnWidth) {
                onMarginClicked(*this, engine.lineNumber(line));
                return SyncReturn::Handled;
            }
            if (changeLaneVisible_ && pt.x >= gutterColumns().changeLeft) {
                const ChangeMark* mark = changeMarkAt(engine.lineNumber(line));
                if (mark != nullptr) {
                    onChangeMarkClicked(*this, static_cast<std::size_t>(mark - changes_.data()));
                    return SyncReturn::Handled;
                }
            }
            if (overLabel(pt)) {
                onGutterLabelClicked(*this, engine.lineNumber(line));
                return SyncReturn::Handled;
            }
            const std::size_t fold = labels_.empty() ? markerFold(line) : kNoFold;
            if (fold != kNoFold && pt.x >= gutterColumns().markerLeft - 2.0f) {
                setFoldCollapsed(fold, !folds_[fold].collapsed);
                return SyncReturn::Handled;
            }
            // A line number: select its line, break included.
            const std::size_t end = line + 1 < engine.lineCount() ? engine.lineStart(line + 1) : model().length();
            moveCaret(engine.lineStart(line), false);
            moveCaret(end, true);
            return SyncReturn::Handled;
        }
        if ((btnMask & mbmLeftButton) != 0) {
            for (const LinkPlace& place : linkPlaces()) {
                if (place.bounds.contains(pt)) {
                    onLineLinkClicked(*this, links_[place.link].id, place.label);
                    return SyncReturn::Handled;
                }
            }
        }
        std::size_t foldStart = 0;
        if (engine.foldAtPoint(toLayoutSpace(pt), foldStart)) {
            for (text::TextFold& fold : folds_) {
                if (fold.collapsed && fold.start == foldStart) {
                    fold.collapsed = false;
                }
            }
            moveCaret(foldStart, false);
            foldsChanged();
            return SyncReturn::Handled;
        }
        return TextController::handleMouseDown(pt, btnMask, keyMask);
    }

    SyncReturn TextFoldingController::handleKeyDown(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
        const bool extend = (keyMask & kmShift) != 0;
        const bool hasCaret = caret().position().isValid();
        const std::size_t offset = hasCaret ? caret().position().offset() : 0;
        switch (VKeyCode) {
            case vkLeftArrow:
            case vkRightArrow: {
                const std::size_t target = hasCaret ? stepOver(offset, VKeyCode == vkRightArrow) : offset;
                if (target != offset) {
                    moveCaret(target, extend);
                    return SyncReturn::Handled;
                }
                break;
            }
            case vkBackSpace:
            case vkDelete: {
                // Against a collapsed fold: open it rather than delete text nobody can see.
                if (hasCaret && selection().isEmpty() && stepOver(offset, VKeyCode == vkDelete) != offset) {
                    for (text::TextFold& fold : folds_) {
                        if (fold.collapsed && (VKeyCode == vkDelete ? fold.start : fold.end()) == offset) {
                            fold.collapsed = false;
                        }
                    }
                    foldsChanged();
                    return SyncReturn::Handled;
                }
                break;
            }
            default:
                break;
        }
        const SyncReturn result = TextController::handleKeyDown(keyMask, keyCharVal, repeatCount, VKeyCode);
        if (caret().position().isValid()) {
            expandFoldsAt(caret().position().offset());
        }
        return result;
    }

    SyncReturn TextFoldingController::handleModelAfterChar(text::TextModel& sender, size_t offset, char16_t ch, text::CharChangeKind kind) {
        if (kind == text::CharChangeKind::Inserted) {
            adjustFolds(offset, 0, 1);
            moveLinks(offset, 0, 1);
        } else {
            adjustFolds(offset, 1, 0);
            moveLinks(offset, 1, 0);
        }
        moveChanges(offset);
        return SyncReturn::Handled;
    }

    SyncReturn TextFoldingController::handleModelAfterRangeChanged(text::TextModel& sender, const text::TextRange& range, const std::u16string& replacement) {
        adjustFolds(range.start(), range.length(), replacement.size());
        moveLinks(range.start(), range.length(), replacement.size());
        moveChanges(range.start());
        return SyncReturn::Handled;
    }

    void TextFoldingController::adjustFolds(std::size_t start, std::size_t removed, std::size_t inserted) {
        const std::size_t editEnd = start + removed;
        for (auto it = folds_.begin(); it != folds_.end();) {
            text::TextFold& fold = *it;
            if (fold.end() <= start) {
                ++it;   // before the edit
            } else if (fold.start >= editEnd) {
                fold.start = fold.start + inserted - removed;   // after it
                ++it;
            } else if (start <= fold.start && editEnd >= fold.end()) {
                it = folds_.erase(it);   // all of it replaced
            } else if (start >= fold.start && editEnd <= fold.end()) {
                fold.length = fold.length + inserted - removed;   // inside it
                fold.collapsed = false;
                ++it;
            } else {
                it = folds_.erase(it);   // across an edge
            }
        }
    }

    // -----------------------------------------------------------------
    // TextFoldingControl
    // -----------------------------------------------------------------

    TextFoldingControl::TextFoldingControl() {
        setController(new TextFoldingController(*this));
        setFont(FontManager::monospaceFont());   // a code control
    }

    const std::vector<text::TextFold>& TextFoldingControl::folds() const {
        static const std::vector<text::TextFold> none;
        const TextFoldingController* folding = foldingController();
        return folding != nullptr ? folding->folds() : none;
    }

    void TextFoldingControl::setFolds(std::vector<text::TextFold> folds) {
        if (TextFoldingController* folding = foldingController()) {
            folding->setFolds(std::move(folds));
        }
    }

    void TextFoldingControl::setFoldCollapsed(std::size_t index, bool collapsed) {
        if (TextFoldingController* folding = foldingController()) {
            folding->setFoldCollapsed(index, collapsed);
        }
    }

    bool TextFoldingControl::gutterVisible() const {
        const TextFoldingController* folding = foldingController();
        return folding != nullptr && folding->gutterVisible();
    }

    void TextFoldingControl::setGutterVisible(bool visible) {
        if (TextFoldingController* folding = foldingController()) {
            folding->setGutterVisible(visible);
        }
    }

    bool TextFoldingControl::markColumnVisible() const {
        const TextFoldingController* folding = foldingController();
        return folding != nullptr && folding->markColumnVisible();
    }

    void TextFoldingControl::setMarkColumnVisible(bool visible) {
        if (TextFoldingController* folding = foldingController()) {
            folding->setMarkColumnVisible(visible);
        }
    }

    const std::vector<GutterMark>& TextFoldingControl::gutterMarks() const {
        static const std::vector<GutterMark> none;
        const TextFoldingController* folding = foldingController();
        return folding != nullptr ? folding->gutterMarks() : none;
    }

    
    void TextFoldingControl::setGutterMarks(std::vector<GutterMark> marks) {
        if (TextFoldingController* folding = foldingController()) {
            folding->setGutterMarks(std::move(marks));
        }
    }


    void TextFoldingControl::automationItems(std::vector<AutomationItem>& out) const {
        const TextFoldingController* folding = foldingController();
        if (folding == nullptr) {
            return;
        }
        for (const TextFoldingController::LinkPlace& place : folding->linkPlaces()) {
            const LineLinks& link = folding->lineLinks()[place.link];
            AutomationItem item;
            item.kind = "link";
            item.text = link.labels[place.label];
            item.detail = std::to_string(folding->model().storage().lineOfOffset(link.offset) + 1);
            item.bounds = place.bounds;
            out.push_back(std::move(item));
        }
        const text::TextLayoutEngine& engine = folding->layoutEngine();
        const std::vector<GutterLabel>& labels = folding->gutterLabels();
        const Rect area = folding->textArea();
        for (std::size_t line = labels.empty() ? engine.lineCount() : engine.lineAtY(folding->scrollOffsetY()); line < engine.lineCount(); ++line) {
            const float top = area.top() + engine.lineTop(line) - folding->scrollOffsetY();
            if (top >= area.bottom()) {
                break;
            }
            const std::size_t textLine = engine.lineNumber(line);
            if (textLine < labels.size() && labels[textLine].clickable) {
                AutomationItem item;
                item.kind = "sign";
                item.text = labels[textLine].sign;
                item.detail = std::to_string(textLine + 1);
                item.bounds = Rect(getClientBounds().left(), top, folding->gutterWidth(), engine.lineHeight(line));
                out.push_back(std::move(item));
            }
        }
        if (folding->heatLaneVisible()) {
            const Rect heat = folding->heatLane();
            for (std::size_t line = engine.lineAtY(folding->scrollOffsetY()); line < engine.lineCount(); ++line) {
                const float top = heat.top() + engine.lineTop(line) - folding->scrollOffsetY();
                if (top >= heat.bottom()) {
                    break;
                }
                for (const HeatMark& mark : folding->heatMarks()) {
                    if (mark.line == engine.lineNumber(line)) {
                        AutomationItem item;
                        item.kind = "heat";
                        item.text = mark.label;
                        item.detail = std::to_string(mark.line + 1) + (mark.count > 1 ? "-" + std::to_string(mark.line + mark.count) : std::string());
                        item.bounds = Rect(heat.left(), top, heat.width(), engine.lineBaseline(line));
                        out.push_back(std::move(item));
                    }
                }
            }
        }
        if (!folding->changeLaneVisible()) {
            return;
        }
        const Rect lane = folding->changeLane();
        for (std::size_t line = engine.lineAtY(folding->scrollOffsetY()); line < engine.lineCount(); ++line) {
            const float top = lane.top() + engine.lineTop(line) - folding->scrollOffsetY();
            if (top >= lane.bottom()) {
                break;
            }
            const std::size_t textLine = engine.lineNumber(line);
            for (const ChangeMark& mark : folding->changeMarks()) {
                const bool atEnd = mark.line == textLine + 1 && line + 1 == engine.lineCount();
                if (mark.line != textLine && !(mark.kind == ChangeMarkKind::Deleted && atEnd)) {
                    continue;
                }
                AutomationItem item;
                item.kind = mark.kind == ChangeMarkKind::Added ? "added" : mark.kind == ChangeMarkKind::Changed ? "changed" : "deleted";
                item.text = std::to_string(mark.line + 1);
                item.detail = std::to_string(mark.kind == ChangeMarkKind::Deleted ? 0 : mark.count);
                item.bounds = Rect(lane.left(), top, lane.width(), engine.lineBaseline(line));
                out.push_back(std::move(item));
            }
        }
    }

    void TextFoldingControl::paint(BLContext& ctx) {
        TextControl::paint(ctx);
        const TextFoldingController* folding = foldingController();
        if (folding == nullptr) {
            return;
        }
        const Rect area = folding->textArea();
        if (area.width() > 0.0f && area.height() > 0.0f) {
            ctx.save();
            ctx.translate(area.left(), area.top());
            ctx.clip_to_rect(BLRect(0.0, 0.0, area.width(), area.height()));   // not over the gutter, scrolled sideways
            folding->drawFoldPlaceholders(ctx, area.height());
            ctx.restore();
        }
        folding->drawLineLinks(ctx);
        folding->drawGutter(ctx);
    }

}
