#include "newui/controls.h"
#include "controls_platform.h"
#include "newui/application.h"
#include "newui/bundle.h"
#include "newui/clipboardmgr.h"
#include "newui/mouse_constants.h"
#include "newui/color.h"
#include "newui/items.h"
#include "newui/keyboard_constants.h"
#include "newui/mouse_constants.h"
#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/layout.h"
#include "newui/popupframe.h"
#include "newui/runloop.h"
#include "newui/uicolormanager.h"
#include "newui/utils.h"

#include <unordered_map>
#include <string_view>
#include <algorithm>
#include <any>
#include <cmath>
#include <cwctype>
#include <stdexcept>
#include <thread>

namespace newui {

    namespace {

        // The rule every control's setController() follows: a controller nobody owns becomes the control's, an owned one
        // is only used, and the one replaced is freed if the control owned it.
        template<typename T>
        T* adoptController(Component& control, T* current, T* replacement) {
            if (replacement->owner() == nullptr) {
                control.addComponent(replacement);
            }
            if (current != nullptr && current != replacement && current->owner() == &control) {
                current->free();
            }
            return replacement;
        }

        // A control's own colour or, none having been set, the system's for role - asked for now, so it follows Light/Dark.
        Color colorOr(const BLVar& own, UIColorRole role) {
            if (own.is_null()) {
                return UIColorManager::colorFor(role);
            }
            BLRgba32 rgba;
            own.to_rgba32(&rgba);
            return Color(rgba);
        }
    }


    // -----------------------------------------------------------------
    // Progress
    // -----------------------------------------------------------------

    Progress::Progress() {
        setVisible(true);

        setStyle(std::make_unique<ThemedProgressBarTrackStyle>());

        fill_ = new SubView();
        fill_->setVisible(true);
        fill_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
        fill_->setStyle(std::make_unique<ThemedProgressBarFillStyle>());
        addChild(fill_);

        onSizeChanged.add(this, &Progress::handleSizeChanged);
        // No themed disabled look exists for a progress bar, so a disabled one fades into its surroundings.
        onStateChanged.add([this](Control&) {
            const float opacity = isEnabled() ? 1.0f : 0.4f;
            style().setOpacity(opacity);
            fill_->style().setOpacity(opacity);
            style().markDirty();
            return SyncReturn::Handled;
        });
    }

    void Progress::setValue(float newValue) {
        newValue = newValue < 0.0f ? 0.0f : (newValue > 1.0f ? 1.0f : newValue);
        if (value_ == newValue) {
            return;
        }
        value_ = newValue;
        updateFillBounds();
        onValueChanged(*this);
    }

    void Progress::setHorizontal(bool value) {
        if (horizontal_ == value) {
            return;
        }
        horizontal_ = value;
        // dynamic_cast, not a cached typed pointer - see fillState()'s
        // own comment (controls.h) for why.
        dynamic_cast<ThemedProgressBarTrackStyle&>(style()).horizontal = value;
        dynamic_cast<ThemedProgressBarFillStyle&>(fill_->style()).horizontal = value;
        updateFillBounds();
    }

    void Progress::updateFillBounds() {
        Rect client = getClientBounds();

        if (horizontal_) {
            float fillWidth = client.size().width * value_;
            fill_->setBounds(Rect(client.left(), client.top(), fillWidth, client.size().height));
        } else {
            // A vertical progress bar fills from the bottom up, matching
            // a real Win32 vertical progress control (and the intuitive
            // "thermometer" reading).
            float fillHeight = client.size().height * value_;
            fill_->setBounds(Rect(client.left(), client.bottom() - fillHeight, client.size().width, fillHeight));
        }

        // setBounds() alone changes fill_'s geometry but never schedules a
        // repaint - this codebase's paint buffer is only re-rendered on an
        // explicit markDirty() (see ViewStyle::markDirty()'s doc comment:
        // "invalidate() alone would just re-blit the existing pixel
        // buffer - markDirty() is what re-runs paint() into it first" -
        // same pattern example1.cpp's own animated-property callback
        // already follows). Without this, value() changes correctly in
        // memory but the screen only ever catches up as an accidental
        // side effect of something *else* triggering a repaint (e.g.
        // RootView::updateHoveredSubView() marking things dirty on mouse
        // move) - exactly the "only moves when the mouse is over the
        // window" symptom this fixes.
        style().markDirty();
    }

    SyncReturn Progress::handleSizeChanged(View& /*sender*/, const Size& /*size*/) {
        updateFillBounds();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // Button
    // -----------------------------------------------------------------

    Button::Button() {
        setVisible(true);
        setAcceptsFocus(true);

        setStyle(std::make_unique<ThemedButtonStyle>());


        // Separate subscriptions from Control's own private click-tracking
        // (already wired in Control::Control()) - these only manage the
        // visual pressed look and, for a toggle Button, flipping
        // isChecked() once a click is confirmed.
        onMouseDown.add(this, &Button::handlePressStart);
        onMouseUp.add(this, &Button::handlePressEnd);
        onClick.add(this, &Button::handleClicked);
        onStateChanged.add(this, &Button::handleStateChanged);
    }

    Size Button::desiredSize() const {
        const float width = hasDesiredSizeOverride() ? View::desiredSize().width : bounds().width();
        return Size(width, style().resolvedFont().controlHeight(effectiveControlSize()));
    }

    void Button::setText(const std::string& text) {
        if (text_ == text) {
            return;
        }
        text_ = text;
        style().markDirty();
    }

    void Button::setTextColor(BLRgba32 color) {
        textColor_ = color;
        textColorFromRole_ = false;
        textRole_.clear();
        style().markDirty();
    }

    void Button::setTextRole(const std::string& role) {
        textRole_ = role;
        textColorFromRole_ = textRole_.empty();
        themeChanged();
    }

    void Button::themeChanged() {
        Control::themeChanged();
        Color roleColor;
        if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, roleColor)) {
            textColor_ = roleColor.toBLRgba32();
        } else if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::ControlText).toBLRgba32();
        }
    }

    void Button::setChecked(bool value) {
        if (checked_ == value) {
            return;
        }
        checked_ = value;
        updatePressedVisual();
        onCheckedChanged(*this);
    }

    void Button::updatePressedVisual() {
        // dynamic_cast, not a cached ThemedButtonStyle* - see this
        // class's own doc comment (controls.h) for why: style() can be
        // swapped out from under a Button (setStyle() is public on View),
        // and a cached typed pointer would either dangle (if the old
        // style was destroyed) or silently alias the wrong layout (if
        // the new one isn't actually a ThemedButtonStyle). Deriving it
        // live here costs one runtime check per call, in exchange for
        // failing loud (std::bad_cast) instead of either.
        auto& buttonStyle = dynamic_cast<ThemedButtonStyle&>(style());

        bool wantPressed = pressing_ || (isToggleButton_ && checked_);
        bool wantEnabled = isEnabled();
        bool wantDefaulted = isDefaultControl();
        if (buttonStyle.pressed == wantPressed && buttonStyle.enabled == wantEnabled && buttonStyle.defaulted == wantDefaulted) {
            return;
        }
        buttonStyle.pressed = wantPressed;
        buttonStyle.enabled = wantEnabled;
        buttonStyle.defaulted = wantDefaulted;
        style().markDirty();
    }

    SyncReturn Button::handleStateChanged(Control& /*sender*/) {
        updatePressedVisual();
        return SyncReturn::Ignored;
    }

    SyncReturn Button::handlePressStart(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (!isEnabled() || !isClickPress(btnMask)) {
            return SyncReturn::Ignored;
        }
        pressing_ = true;
        updatePressedVisual();
        return SyncReturn::Handled;
    }

    SyncReturn Button::handlePressEnd(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        pressing_ = false;
        updatePressedVisual();
        return SyncReturn::Handled;
    }

    SyncReturn Button::handleClicked(Control& /*sender*/) {
        if (isToggleButton_) {
            setChecked(!checked_);
        }
        return SyncReturn::Handled;
    }

    void Button::paint(BLContext& ctx) {
        if (text_.empty()) {
            return;
        }

        // style().font() - font()/compositingOp()/opacity() below are all
        // declared on ViewStyle itself (viewstyle.h), not ThemedButtonStyle
        // specifically, so no cast is needed to reach them - only
        // updatePressedVisual()'s own .pressed/.enabled (real
        // ThemedButtonStyle-only fields) needs dynamic_cast<ThemedButtonStyle&>.
        //
        // This is a real, Properties-panel-editable property
        // (FontPropertyEditor, cpp_codetools, which already rejects an
        // edit that wouldn't resolve - see its own fontResolves()
        // comment) - but a font set some other way (loading a saved
        // document on a machine missing that face, say) can still fail
        // to resolve here. A real, live-reported crash when this used to
        // throw: skipping the text draw is the graceful degradation; the
        // rest of this Button (its native chrome) still paints normally
        // either way.
        BLFont* blFont = style().resolvedFont().blFont();
        if (blFont == nullptr || !blFont->is_valid()) {
            return;
        }

        Rect clientBounds = getClientBounds();
        if (clientBounds.size().width <= 0.0f || clientBounds.size().height <= 0.0f) {
            return;
        }

        const BLFontMetrics& fontMetrics = blFont->metrics();
        double textWidth = newui::textWidth(*blFont, text_);
        double textHeight = fontMetrics.ascent + fontMetrics.descent;

        constexpr double kEdgeInset = 6.0;
        double x = clientBounds.left() + (clientBounds.size().width - textWidth) * 0.5;
        if (textAlignment_ == TextAlignment::Left) {
            x = clientBounds.left() + kEdgeInset;
        } else if (textAlignment_ == TextAlignment::Right) {
            x = clientBounds.right() - kEdgeInset - textWidth;
        }
        double top = clientBounds.top() + (clientBounds.size().height - textHeight) * 0.5;
        if (verticalTextAlignment_ == VerticalTextAlignment::Top) {
            top = clientBounds.top() + kEdgeInset * 0.5;
        } else if (verticalTextAlignment_ == VerticalTextAlignment::Bottom) {
            top = clientBounds.bottom() - kEdgeInset * 0.5 - textHeight;
        }
        double y = top + fontMetrics.ascent;

        // Same UIColorRole::DisabledText convention Label::handleStateChanged()
        // already uses - the native BUTTON chrome (ThemedButtonStyle::paint())
        // does visibly change for PBS_DISABLED (unlike a flat toolbar button),
        // but the text drawn on top of it still needs to dim independently.
        BLRgba32 effectiveTextColor = isEnabled()
            ? colorOr(textColor_, UIColorRole::ControlText).toBLRgba32()
            : UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32();
        effectiveTextColor = detail::buttonLabelColor(dynamic_cast<const ThemedButtonStyle*>(&style()), effectiveTextColor);

        ctx.save();
        ctx.set_comp_op( toBLCompOp( style().compositingOp()));
        ctx.set_fill_style(effectiveTextColor);
        ctx.set_fill_alpha(style().opacity());
        fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text_);
        ctx.restore();
    }

    // -----------------------------------------------------------------
    // Toggle
    // -----------------------------------------------------------------

    Toggle::Toggle() {
        setVisible(true);
        setAcceptsFocus(true);

        rebuildStyle();

        onMouseDown.add(this, &Toggle::handlePressStart);
        onMouseUp.add(this, &Toggle::handlePressEnd);
        onClick.add(this, &Toggle::handleClicked);
        onStateChanged.add(this, &Toggle::handleStateChanged);
    }

    void Toggle::setRadioStyle(bool value) {
        if (radioStyle_ == value) {
            return;
        }
        radioStyle_ = value;
        rebuildStyle();
    }

    void Toggle::setChecked(bool value) {
        if (checked_ == value) {
            return;
        }
        checked_ = value;
        updateStyleFields();
        onCheckedChanged(*this);
        notifyPropertyChanged("checked");
    }

    void Toggle::paintStyle(BLContext& ctx) {
        if (glyphAlignment_ == TextAlignment::Left && verticalGlyphAlignment_ == VerticalTextAlignment::Middle) {
            View::paintStyle(ctx);
            return;
        }
        const Size full = bounds().size();
        const float side = std::min(full.width, full.height);
        if (side <= 0.0f) {
            return;
        }
        float dx = 0.0f;
        float dy = 0.0f;
        if (glyphAlignment_ == TextAlignment::Center) {
            dx = (full.width - side) * 0.5f;
        } else if (glyphAlignment_ == TextAlignment::Right) {
            dx = full.width - side;
        }
        if (verticalGlyphAlignment_ == VerticalTextAlignment::Middle) {
            dy = (full.height - side) * 0.5f;
        } else if (verticalGlyphAlignment_ == VerticalTextAlignment::Bottom) {
            dy = full.height - side;
        }
        Rect clientBounds;
        ctx.save();
        ctx.translate(dx, dy);
        style().paint(ctx, Size(side, side), isHighlighted(), clientBounds);
        ctx.restore();
    }

    void Toggle::rebuildStyle() {
        if (radioStyle_) {
            setStyle(std::make_unique<ThemedRadioButtonStyle>());
        } else {
            setStyle(std::make_unique<ThemedCheckBoxStyle>());
        }
        updateStyleFields();
    }

    void Toggle::updateStyleFields() {
        // dynamic_cast, not a cached ThemedCheckBoxStyle*/
        // ThemedRadioButtonStyle* - see Button::updatePressedVisual()'s
        // own comment (above) for why. The pointer-form cast (not a
        // throwing reference-form one) is what actually distinguishes
        // which of the two style() legitimately is right now, not just a
        // defensive habit - rebuildStyle() just set it to one or the
        // other above.
        if (auto* radio = dynamic_cast<ThemedRadioButtonStyle*>(&style())) {
            radio->checked = checked_;
            radio->pressed = pressing_;
            radio->enabled = isEnabled();
        } else if (auto* check = dynamic_cast<ThemedCheckBoxStyle*>(&style())) {
            check->checked = checked_;
            check->pressed = pressing_;
            check->enabled = isEnabled();
        } else {
            throw std::runtime_error("Toggle::updateStyleFields: style() is neither ThemedRadioButtonStyle nor ThemedCheckBoxStyle");
        }
        style().markDirty();
    }

    SyncReturn Toggle::handlePressStart(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (!isEnabled() || !isClickPress(btnMask)) {
            return SyncReturn::Ignored;
        }
        pressing_ = true;
        updateStyleFields();
        return SyncReturn::Handled;
    }

    SyncReturn Toggle::handlePressEnd(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        pressing_ = false;
        updateStyleFields();
        return SyncReturn::Handled;
    }

    SyncReturn Toggle::handleClicked(Control& /*sender*/) {
        // Radio semantics: a click always selects, never deselects - see
        // this class's own doc comment (controls.h) for why.
        setChecked(radioStyle_ ? true : !checked_);
        return SyncReturn::Handled;
    }

    SyncReturn Toggle::handleStateChanged(Control& /*sender*/) {
        updateStyleFields();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // Label
    // -----------------------------------------------------------------

    Label::Label() {
        setVisible(true);

        auto labelStyle = std::make_unique<LabelStyle>();
        labelStyle_ = labelStyle.get();
        setStyle(std::move(labelStyle));

        onMouseEntered.add(this, &Label::handleMouseEntered);
        onMouseLeft.add(this, &Label::handleMouseLeft);
        onStateChanged.add(this, &Label::handleStateChanged);
        onClick.add(this, &Label::handleClicked);

        updateTextColor();
    }

    void Label::setText(const std::string& text) {
        if (text_ == text) {
            return;
        }
        text_ = text;
        labelStyle_->setText(text);
        style().markDirty();
    }

    void Label::setHotLink(bool value) {
        if (hotLink_ == value) {
            return;
        }
        hotLink_ = value;
        Font labelFont = labelStyle_->font();
        labelFont.setUnderlined(hotLink_);
        labelStyle_->setFont(labelFont);
        // Only while enabled - matches updateTextColor()'s own "disabled
        // never invites a hyperlink click" rule, so a disabled hot-link
        // Label doesn't show a hand cursor for a click that won't do
        // anything anyway.
        cursor().setCursorKind(hotLink_ && isEnabled() ? CursorKind::Hand : CursorKind::Arrow);
        updateTextColor();
    }

    void Label::setTextColor(BLRgba32 color) {
        textColor_ = color;
        textColorFromRole_ = false;
        labelStyle_->setTextRole("");
        updateTextColor(true);
    }

    void Label::setTextRole(const std::string& role) {
        labelStyle_->setTextRole(role);
        if (role.empty()) {
            updateTextColor(true);
        } else {
            style().markDirty();   // updateTextColor() leaves a color the style holds by itself alone
        }
    }

    void Label::setLinkColor(BLRgba32 color) {
        linkColor_ = color;
        linkColorFromRole_ = false;
        updateTextColor(true);
    }

    void Label::setHoveredLinkColor(BLRgba32 color) {
        hoveredLinkColor_ = color;
        hoveredLinkColorFromRole_ = false;
        updateTextColor(true);
    }

    void Label::themeChanged() {
        Control::themeChanged();
        if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::ControlText).toBLRgba32();
        }
        if (linkColorFromRole_) {
            linkColor_ = UIColorManager::colorFor(UIColorRole::LinkText).toBLRgba32();
        }
        if (hoveredLinkColorFromRole_) {
            hoveredLinkColor_ = UIColorManager::colorFor(UIColorRole::LinkHoverText).toBLRgba32();
        }
        updateTextColor();   // not forced: a color the style was given by hand (a file's textColor, say) stays
    }

    void Label::updateTextColor(bool force) {
        const Color& current = labelStyle_->textColor();
        if (!force && !current.isNull() && current != lastAppliedTextColor_) {
            return;  // manual override - see the declaration's comment (controls.h)
        }

        Color wanted;
        if (!isEnabled()) {
            wanted = UIColorManager::colorFor(UIColorRole::DisabledText);
        } else if (hotLink_) {
            wanted = hovering_ ? colorOr(hoveredLinkColor_, UIColorRole::LinkHoverText)
                               : colorOr(linkColor_, UIColorRole::LinkText);
        } else {
            wanted = colorOr(textColor_, UIColorRole::ControlText);
        }
        const bool changed = wanted != current;
        labelStyle_->setTextColor(wanted);
        lastAppliedTextColor_ = wanted;
        if (changed) {
            style().markDirty();
        }
    }

    // The style draws the text, so a change of Light/Dark reaches it here.
    void Label::paintStyle(BLContext& ctx) {
        updateTextColor();
        Control::paintStyle(ctx);
    }

    SyncReturn Label::handleMouseEntered(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        hovering_ = true;
        updateTextColor();
        return SyncReturn::Handled;
    }

    SyncReturn Label::handleMouseLeft(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        hovering_ = false;
        updateTextColor();
        return SyncReturn::Handled;
    }

    SyncReturn Label::handleStateChanged(Control& /*sender*/) {
        cursor().setCursorKind(hotLink_ && isEnabled() ? CursorKind::Hand : CursorKind::Arrow);
        updateTextColor();
        return SyncReturn::Handled;
    }

    SyncReturn Label::handleClicked(Control& /*sender*/) {
        if (hotLink_) {
            onLinkClicked(*this);
        }
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // GroupBox
    // -----------------------------------------------------------------

    GroupBox::GroupBox() {
        setVisible(true);

        // The style's font is automatic: paint() draws the caption in style().resolvedFont(), the UI font at this box's size.
        setStyle(std::make_unique<ThemedGroupBoxStyle>());

        onStateChanged.add(this, &GroupBox::handleStateChanged);
    }

    void GroupBox::setText(const std::string& text) {
        if (text_ == text) {
            return;
        }
        text_ = text;
        style().markDirty();
    }

    void GroupBox::setTextColor(BLRgba32 color) {
        textColor_ = color;
        textColorFromRole_ = false;
        textRole_.clear();
        style().markDirty();
    }

    void GroupBox::setTextRole(const std::string& role) {
        textRole_ = role;
        textColorFromRole_ = textRole_.empty();
        themeChanged();
    }

    void GroupBox::themeChanged() {
        Control::themeChanged();
        Color roleColor;
        if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, roleColor)) {
            textColor_ = roleColor.toBLRgba32();
        } else if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::WindowText).toBLRgba32();
        }
    }

    SyncReturn GroupBox::handleStateChanged(Control& /*sender*/) {
        // dynamic_cast, not a cached typed pointer - see Button::
        // updatePressedVisual()'s own comment above for why.
        dynamic_cast<ThemedGroupBoxStyle&>(style()).enabled = isEnabled();
        style().markDirty();
        return SyncReturn::Ignored;
    }

    void GroupBox::paint(BLContext& ctx) {
        if (text_.empty()) {
            return;
        }

        BLFont* blFont = style().resolvedFont().blFont();
        if (blFont == nullptr || !blFont->is_valid()) {
            return;
        }

        Size size = bounds().size();
        if (size.width <= 0.0f || size.height <= 0.0f) {
            return;
        }

        const BLFontMetrics& fontMetrics = blFont->metrics();
        double textWidth = newui::textWidth(*blFont, text_);
        double textHeight = fontMetrics.ascent + fontMetrics.descent;

        // A real Win32 GroupBox's caption straddles the top border line
        // itself (half above the control's own top edge, half below) -
        // deliberately not replicated here. This paint() call is
        // View::paint()'s normal, *clipped* phase (View::paintChildren(),
        // view.cpp - clipped to this GroupBox's own bounds, unlike
        // prePaint()/postPaint()'s unclipped phases 1/3), so anything
        // drawn at a negative local y here is silently clipped away
        // entirely, not just visually cut off - confirmed while building
        // this, not left as a guess. Achieving a real straddle would mean
        // moving caption drawing into the *style* (ThemedGroupBoxStyle's
        // own prePaint() override), which breaks this class's established
        // "chrome vs. content" split (style draws chrome only, Control
        // draws its own text - same as Button/ToolbarButton) for a purely
        // cosmetic gain - not worth it. Kept fully inside instead: a
        // small top/left inset, still with the background-colored
        // backdrop faking a gap in the border immediately behind it (same
        // technique a real comctl32 GroupBox uses, just positioned
        // differently) - works the same regardless of which border
        // style() is currently drawing underneath (native or
        // FluentGroupBoxStyle, below), since both draw their top edge at
        // this same local y = 0.
        constexpr double kCaptionLeftInset = 8.0;
        constexpr double kCaptionTopInset = 2.0;
        constexpr double kCaptionBackdropPadding = 4.0;
        double x = kCaptionLeftInset;
        double topOfCaption = kCaptionTopInset;
        double y = topOfCaption + fontMetrics.ascent;

        BLRgba32 effectiveTextColor = isEnabled()
            ? colorOr(textColor_, UIColorRole::WindowText).toBLRgba32()
            : UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32();

        ctx.save();
        ctx.set_comp_op(toBLCompOp(style().compositingOp()));
        ctx.set_fill_alpha(style().opacity());

        if (detail::groupCaptionHasBackdrop()) {
            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32());
            ctx.fill_rect(BLRect(x - kCaptionBackdropPadding, topOfCaption,
                textWidth + kCaptionBackdropPadding * 2.0, textHeight));
        }

        ctx.set_fill_style(effectiveTextColor);
        fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text_);
        ctx.restore();
    }

    // -----------------------------------------------------------------
    // Slider
    // -----------------------------------------------------------------

    Size Slider::desiredSize() const {
        if (!isHorizontal()) {
            return View::desiredSize();
        }
        const float width = hasDesiredSizeOverride() ? View::desiredSize().width : bounds().width();
        const ControlSize size = effectiveControlSize();
        return Size(width, FontManager::uiFont(size).controlHeight(size));
    }

    Slider::Slider() {
        setVisible(true);
        setAcceptsFocus(true);

        setStyle(std::make_unique<ThemedTrackbarTrackStyle>());

        thumb_ = new SubView();
        thumb_->setVisible(true);
        thumb_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
        thumb_->setStyle(std::make_unique<ThemedTrackbarThumbStyle>());
        addChild(thumb_);

        onSizeChanged.add(this, &Slider::handleSizeChanged);
        onStateChanged.add(this, &Slider::handleStateChanged);

        // Both this Slider's own mouse delegates and thumb_'s - see
        // handleDragStart()'s own doc comment (controls.h) for why both
        // are needed.
        onMouseDown.add(this, &Slider::handleDragStart);
        onMouseMove.add(this, &Slider::handleDragMove);
        onMouseUp.add(this, &Slider::handleDragEnd);
        thumb_->onMouseDown.add(this, &Slider::handleDragStart);
        thumb_->onMouseMove.add(this, &Slider::handleDragMove);
        thumb_->onMouseUp.add(this, &Slider::handleDragEnd);

        updateThumbBounds();
    }

    void Slider::setValue(float value) {
        if (step_ > 0.0f) {
            // Relative to min_, not zero - see step()'s own doc comment
            // (controls.h) for why.
            value = min_ + std::round((value - min_) / step_) * step_;
        }
        if (integer_) {
            value = std::round(value);
        }
        value = value < min_ ? min_ : (value > max_ ? max_ : value);
        if (value_ == value) {
            return;
        }
        value_ = value;
        updateThumbBounds();
        onValueChanged(*this);
        notifyPropertyChanged("value");
    }

    void Slider::updateTickCount() {
        if (ticks_ == nullptr) {
            return;
        }
        int count = kDefaultTickIntervals;
        if (step_ > 0.0f && max_ > min_) {
            count = static_cast<int>((max_ - min_) / step_ + 0.5f);
            if (count < 1) {
                count = 1;
            } else if (count > kMaxTickIntervals) {
                count = kMaxTickIntervals;
            }
        }
        // dynamic_cast, not a cached typed pointer - see Progress::
        // fillState()'s own comment (controls.h) for why.
        dynamic_cast<ThemedTrackbarTicksStyle&>(ticks_->style()).tickCount = count;
        style().markDirty();
    }

    void Slider::setStep(float value) {
        // Negative doesn't make sense as a step size - treat it the same
        // as "no stepping" rather than silently misbehaving.
        step_ = value > 0.0f ? value : 0.0f;
        setValue(value_);
        updateTickCount();
    }

    void Slider::setRange(float minValue, float maxValue) {
        min_ = minValue;
        max_ = maxValue;
        // Re-clamp (and re-round, if isInteger()) the existing value into
        // the new range - goes through setValue() rather than touching
        // value_ directly so onValueChanged() still fires if this
        // actually moves it.
        setValue(value_);
        // updateThumbBounds() again, unconditionally: the thumb's
        // fractional position depends on min_/max_ too, not just
        // value_ - if value_ itself is still valid for the new range,
        // setValue() above correctly no-ops (no spurious
        // onValueChanged()) and therefore never repositions the thumb,
        // even though its correct fraction-of-the-track just changed
        // anyway (e.g. value 50 within [0,100] is 50% along the track;
        // the same value 50 within a new [0,200] range needs to land at
        // 25% instead, with no change to value_ itself to trigger it).
        updateThumbBounds();
        updateTickCount();
    }

    void Slider::setInteger(bool value) {
        if (integer_ == value) {
            return;
        }
        integer_ = value;
        setValue(value_);
    }

    void Slider::setHorizontal(bool value) {
        if (horizontal_ == value) {
            return;
        }
        horizontal_ = value;
        dynamic_cast<ThemedTrackbarTrackStyle&>(style()).horizontal = value;
        dynamic_cast<ThemedTrackbarThumbStyle&>(thumb_->style()).horizontal = value;
        if (ticks_ != nullptr) {
            dynamic_cast<ThemedTrackbarTicksStyle&>(ticks_->style()).horizontal = value;
        }
        updateThumbBounds();
        updateTicksBounds();
    }

    void Slider::setShowTicks(bool value) {
        if (showTicks_ == value) {
            return;
        }
        showTicks_ = value;

        if (ticks_ == nullptr) {
            ticks_ = new SubView();
            ticks_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
            auto ticksStyle = std::make_unique<ThemedTrackbarTicksStyle>();
            ticksStyle->horizontal = horizontal_;
            ticks_->setStyle(std::move(ticksStyle));
            addChild(ticks_);
            updateTickCount();
        }
        ticks_->setVisible(showTicks_);

        // The track/thumb's own usable area (trackRect()) depends on
        // showTicks_ too - both need repositioning, not just the ticks
        // strip itself.
        updateThumbBounds();
        updateTicksBounds();
    }

    Size Slider::resolvedThumbSize() const {
        // Neutralize pressed/enabled for the query - stateId() folds both
        // into the state it asks the theme for, and we want the stable
        // "resting" size to use as this Slider's own layout size, not
        // whatever the thumb's current interaction state happens to
        // report (see the doc comment on the declaration, controls.h).
        // Not cached - GetThemePartSize() is cheap, and caching turned
        // out to be actively wrong: it locked in the fallback forever if
        // this ran even once before this Slider's first real paint() (the
        // theme isn't open yet at that point), leaving an untouched
        // Slider stuck at the wrong size even after theming became
        // available - confirmed live (a never-dragged Slider kept
        // rendering the fallback-sized thumb while a dragged one, which
        // happened to re-run this after painting, picked up the real,
        // very different theme size).
        auto& thumbStyle = dynamic_cast<ThemedTrackbarThumbStyle&>(thumb_->style());
        bool wasPressed = thumbStyle.pressed;
        bool wasEnabled = thumbStyle.enabled;
        thumbStyle.pressed = false;
        thumbStyle.enabled = true;
        Size resolved = thumbStyle.partSize(Size(kThumbSize, kThumbSize));
        thumbStyle.pressed = wasPressed;
        thumbStyle.enabled = wasEnabled;
        return resolved;
    }

    Size Slider::resolvedTicksSize() const {
        return dynamic_cast<ThemedTrackbarTicksStyle&>(ticks_->style()).partSize(Size(kTicksSize, kTicksSize));
    }

    Rect Slider::trackRect() const {
        Rect client = getClientBounds();
        if (!showTicks_) {
            return client;
        }
        // Reserve however thick the ticks strip's own theme part
        // actually is (see updateTicksBounds()'s own use of the same
        // query) below (horizontal) or to the right (vertical) for it -
        // see showTicks()'s own doc comment (controls.h). ticks_ is
        // always non-null here (only reachable once showTicks_ is true,
        // which only ever gets set after ticks_ is created - see
        // setShowTicks()).
        Size ticksSize = resolvedTicksSize();
        if (horizontal_) {
            float height = client.size().height - ticksSize.height;
            return Rect(client.left(), client.top(), client.size().width, height > 0.0f ? height : 0.0f);
        }
        float width = client.size().width - ticksSize.width;
        return Rect(client.left(), client.top(), width > 0.0f ? width : 0.0f, client.size().height);
    }

    void Slider::updateThumbBounds() {
        Rect track = trackRect();
        // Queried from the real theme part instead of a guessed fixed
        // constant (kThumbSize is still the fallback, used only until
        // the first real paint() has cached a theme - see partSize()'s
        // own doc comment, viewstyle.h). partId()/stateId() already pick
        // TKP_THUMB vs TKP_THUMBVERT based on horizontal_
        // (ThemedTrackbarThumbStyle, viewstyle.h), so width/height here
        // are already correctly axis-oriented - no swapping needed.
        Size thumbSize = resolvedThumbSize();
        float fraction = (max_ > min_) ? (value_ - min_) / (max_ - min_) : 0.0f;
        fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
        if (auto* trackStyle = dynamic_cast<ThemedTrackbarTrackStyle*>(&style())) {
            trackStyle->fillFraction = fraction;
        }

        if (horizontal_) {
            float usable = track.size().width - thumbSize.width;
            float thumbX = track.left() + fraction * (usable > 0.0f ? usable : 0.0f);
            // Centered within the track's own cross-axis extent, not
            // stretched to fill it - a real trackbar thumb has a fixed
            // natural height, typically shorter than a tall control's
            // own full client height.
            float thumbY = track.top() + (track.size().height - thumbSize.height) * 0.5f;
            thumb_->setBounds(Rect(thumbX, thumbY, thumbSize.width, thumbSize.height));
        } else {
            // max at top - matches Progress::updateFillBounds()'s own
            // "fills from the bottom up" vertical convention.
            float usable = track.size().height - thumbSize.height;
            float thumbY = track.top() + (1.0f - fraction) * (usable > 0.0f ? usable : 0.0f);
            float thumbX = track.left() + (track.size().width - thumbSize.width) * 0.5f;
            thumb_->setBounds(Rect(thumbX, thumbY, thumbSize.width, thumbSize.height));
        }

        style().markDirty();
    }

    void Slider::updateTicksBounds() {
        if (ticks_ == nullptr) {
            return;
        }
        Rect client = getClientBounds();
        Rect track = trackRect();
        Size ticksSize = resolvedTicksSize();
        if (horizontal_) {
            ticks_->setBounds(Rect(client.left(), track.bottom(), client.size().width, ticksSize.height));
        } else {
            ticks_->setBounds(Rect(track.right(), client.top(), ticksSize.width, client.size().height));
        }
        style().markDirty();
    }

    Point Slider::toLocalSpace(View& sender, const Point& pt) const {
        if (&sender == thumb_) {
            return pt + thumb_->bounds().pos();
        }
        return pt;
    }

    void Slider::updateValueFromLocalPoint(const Point& localPt) {
        Rect track = trackRect();
        // Same queried size updateThumbBounds() positions the thumb
        // with - keeps the half-thumb offset below consistent with the
        // thumb's actual on-screen width, so a click doesn't map to a
        // value that's slightly off from where the thumb itself would
        // then be drawn.
        Size thumbSize = resolvedThumbSize();
        float fraction;
        if (horizontal_) {
            float usable = track.size().width - thumbSize.width;
            fraction = usable > 0.0f ? (localPt.x - track.left() - thumbSize.width * 0.5f) / usable : 0.0f;
        } else {
            float usable = track.size().height - thumbSize.height;
            fraction = usable > 0.0f ? 1.0f - (localPt.y - track.top() - thumbSize.height * 0.5f) / usable : 0.0f;
        }
        fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
        setValue(min_ + fraction * (max_ - min_));
    }

    SyncReturn Slider::handleSizeChanged(View& /*sender*/, const Size& /*size*/) {
        // trackRect() (which both of these ultimately depend on) shrinks
        // to reserve room for the ticks strip when showTicks_ is true, so
        // both need recomputing on every resize - not just the thumb.
        // Missing this left ticks_ stuck at whatever (likely zero) bounds
        // it had from construction time, before the Slider had ever been
        // laid out to a real size - invisible not because of any paint()
        // wrong theme size, but because it was never actually visible in
        // in the first place (reported live: "no tick marks displaying").
        updateThumbBounds();
        updateTicksBounds();
        return SyncReturn::Handled;
    }

    SyncReturn Slider::handleDragStart(View& sender, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!isEnabled()) {
            return SyncReturn::Ignored;
        }
        dragging_ = true;
        dynamic_cast<ThemedTrackbarThumbStyle&>(thumb_->style()).pressed = true;
        style().markDirty();
        updateValueFromLocalPoint(toLocalSpace(sender, pt));
        return SyncReturn::Handled;
    }

    SyncReturn Slider::handleDragMove(View& sender, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!dragging_) {
            return SyncReturn::Ignored;
        }
        updateValueFromLocalPoint(toLocalSpace(sender, pt));
        return SyncReturn::Handled;
    }

    SyncReturn Slider::handleDragEnd(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        dragging_ = false;
        dynamic_cast<ThemedTrackbarThumbStyle&>(thumb_->style()).pressed = false;
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn Slider::handleStateChanged(Control& /*sender*/) {
        auto& thumbStyle = dynamic_cast<ThemedTrackbarThumbStyle&>(thumb_->style());
        thumbStyle.enabled = isEnabled();
        if (!isEnabled()) {
            dragging_ = false;
            thumbStyle.pressed = false;
        }
        style().markDirty();
        return SyncReturn::Handled;
    }

    ScrollBar::ScrollBar() {
        setVisible(true);

        auto trackStyle = std::make_unique<ThemedScrollbarTrackStyle>();
        trackStyle->horizontal = horizontal_;
        trackStyle_ = trackStyle.get();
        setStyle(std::move(trackStyle));  // setStyle() sets trackStyle_'s view() to this

        upArrowStyle_ = std::make_unique<ThemedScrollbarArrowStyle>();
        upArrowStyle_->direction = horizontal_ ? ThemedScrollbarArrowStyle::Direction::Left
                                                : ThemedScrollbarArrowStyle::Direction::Up;
        upArrowStyle_->setView(this);

        downArrowStyle_ = std::make_unique<ThemedScrollbarArrowStyle>();
        downArrowStyle_->direction = horizontal_ ? ThemedScrollbarArrowStyle::Direction::Right
                                                  : ThemedScrollbarArrowStyle::Direction::Down;
        downArrowStyle_->setView(this);

        thumbStyle_ = std::make_unique<ThemedScrollbarThumbStyle>();
        thumbStyle_->horizontal = horizontal_;
        thumbStyle_->setView(this);

        onSizeChanged.add(this, &ScrollBar::handleSizeChanged);
        onStateChanged.add(this, &ScrollBar::handleStateChanged);

        onMouseDown.add(this, &ScrollBar::handleMouseDown);
        onMouseMove.add(this, &ScrollBar::handleMouseMove);
        onMouseUp.add(this, &ScrollBar::handleMouseUp);

        updateChildBounds();
    }

    ScrollBar::~ScrollBar() {
        // See startRepeat()'s own doc comment (controls.h) - a repeat
        // task still queued/running past this point becomes a safe no-op
        // instead of touching a dangling this.
        *aliveFlag_ = false;
    }

    void ScrollBar::setValue(float value) {
        float effMax = std::max(min_, max_ - pageSize_);
        value = value < min_ ? min_ : (value > effMax ? effMax : value);
        if (value_ == value) {
            return;
        }
        value_ = value;
        updateChildBounds();
        onValueChanged(*this);
    }

    void ScrollBar::setRange(float minValue, float maxValue) {
        min_ = minValue;
        max_ = maxValue;
        setPageSize(pageSize_);  // re-clamps pageSize_ into the new range, then value_/child rects via the calls below it makes
        setValue(value_);
        // Unconditional, same reasoning as Slider::setRange(): value_'s
        // fraction-of-track depends on min_/max_ too, even when setValue()
        // above correctly no-ops because value_ itself is still in range.
        updateChildBounds();
    }

    void ScrollBar::setPageSize(float pageSize) {
        float maxPage = max_ - min_;
        pageSize = pageSize > 0.0f ? pageSize : 0.0f;
        if (maxPage > 0.0f && pageSize > maxPage) {
            pageSize = maxPage;
        }
        pageSize_ = pageSize;
        setValue(value_);  // effective max (max_-pageSize_) may have moved
        updateChildBounds();  // thumb length depends on pageSize_ too
    }

    void ScrollBar::setLineStep(float lineStep) {
        lineStep_ = lineStep > 0.0f ? lineStep : 0.0f;
    }

    void ScrollBar::useFluentStyle(bool fluent) {
        std::unique_ptr<ThemedScrollbarTrackStyle> track;
        if (fluent) {
            track = std::make_unique<FluentScrollbarTrackStyle>();
        } else {
            track = std::make_unique<ThemedScrollbarTrackStyle>();
        }
        setStyle(std::move(track));
        syncPartStyles();
    }

    bool ScrollBar::usesFluentStyle() const {
        return dynamic_cast<const FluentScrollbarTrackStyle*>(&style()) != nullptr;
    }

    // The thumb and arrows follow the track style (the bar's own `style` property): a Fluent track means Fluent
    // parts. Runs from paint() and layout, so setting the style from a .newui file or from code is enough.
    void ScrollBar::syncPartStyles() {
        trackStyle_ = dynamic_cast<ThemedScrollbarTrackStyle*>(&style());
        if (trackStyle_ != nullptr) {
            trackStyle_->horizontal = horizontal_;
        }
        const bool fluent = usesFluentStyle();
        if (fluent == partsFluent_) {
            return;
        }
        partsFluent_ = fluent;

        if (fluent) {
            upArrowStyle_ = std::make_unique<FluentScrollbarArrowStyle>();
            downArrowStyle_ = std::make_unique<FluentScrollbarArrowStyle>();
            thumbStyle_ = std::make_unique<FluentScrollbarThumbStyle>();
        } else {
            upArrowStyle_ = std::make_unique<ThemedScrollbarArrowStyle>();
            downArrowStyle_ = std::make_unique<ThemedScrollbarArrowStyle>();
            thumbStyle_ = std::make_unique<ThemedScrollbarThumbStyle>();
        }

        upArrowStyle_->direction = horizontal_ ? ThemedScrollbarArrowStyle::Direction::Left
                                                : ThemedScrollbarArrowStyle::Direction::Up;
        downArrowStyle_->direction = horizontal_ ? ThemedScrollbarArrowStyle::Direction::Right
                                                  : ThemedScrollbarArrowStyle::Direction::Down;
        thumbStyle_->horizontal = horizontal_;
        for (ViewStyle* s : { static_cast<ViewStyle*>(upArrowStyle_.get()), static_cast<ViewStyle*>(downArrowStyle_.get()),
                              static_cast<ViewStyle*>(thumbStyle_.get()) }) {
            s->setView(this);
        }
        const bool on = isEnabled();
        upArrowStyle_->enabled = on;
        downArrowStyle_->enabled = on;
        thumbStyle_->enabled = on;

        updateChildBounds();
        style().markDirty();
    }

    void ScrollBar::setHorizontal(bool value) {
        if (horizontal_ == value) {
            return;
        }
        horizontal_ = value;
        if (trackStyle_ != nullptr) trackStyle_->horizontal = value;
        thumbStyle_->horizontal = value;
        upArrowStyle_->direction = value ? ThemedScrollbarArrowStyle::Direction::Left
                                          : ThemedScrollbarArrowStyle::Direction::Up;
        downArrowStyle_->direction = value ? ThemedScrollbarArrowStyle::Direction::Right
                                            : ThemedScrollbarArrowStyle::Direction::Down;
        updateChildBounds();
    }

    void ScrollBar::paint(BLContext& ctx) {
        syncPartStyles();
        // isHighlighted() (View's own, driven by RootView's ordinary
        // hover tracking - "is the cursor anywhere over this ScrollBar")
        // passed to every sub-part uniformly - a real scrollbar
        // highlights as a unit, thumb and both arrows together, not per
        // region. See this class's own doc comment for why that's a
        // single bool here instead of the finer-grained regionAt() used
        // for hit-testing below.
        //
        // dragging_/repeating_ also keep it lit even once the cursor
        // strays outside these bounds mid-gesture - isHighlighted() alone
        // would flip false the instant hitTestChildren() (hover-driven,
        // rootview.cpp) no longer finds this ScrollBar under the cursor,
        // even though mouse capture keeps routing the drag/repeat here
        // regardless of where the cursor actually is - the interaction
        // (and the scroll position it's still changing) is very much
        // still live, so the highlight shouldn't drop out from under it.
        bool hot = isHighlighted() || dragging_ || repeating_;
        Rect unused;

        ctx.save();
        ctx.translate(upArrowRect_.left(), upArrowRect_.top());
        upArrowStyle_->paint(ctx, upArrowRect_.size(), hot, unused);
        ctx.restore();

        ctx.save();
        ctx.translate(downArrowRect_.left(), downArrowRect_.top());
        downArrowStyle_->paint(ctx, downArrowRect_.size(), hot, unused);
        ctx.restore();

        ctx.save();
        ctx.translate(thumbRect_.left(), thumbRect_.top());
        thumbStyle_->paint(ctx, thumbRect_.size(), hot, unused);
        ctx.restore();
    }

    ScrollBar::Region ScrollBar::regionAt(const Point& localPt) const {
        if (upArrowRect_.contains(localPt)) {
            return Region::UpArrow;
        }
        if (downArrowRect_.contains(localPt)) {
            return Region::DownArrow;
        }
        if (thumbRect_.contains(localPt)) {
            return Region::Thumb;
        }
        if (!localRect().contains(localPt)) {
            return Region::None;
        }
        if (horizontal_) {
            return localPt.x < thumbRect_.left() ? Region::TrackBefore : Region::TrackAfter;
        }
        return localPt.y < thumbRect_.top() ? Region::TrackBefore : Region::TrackAfter;
    }

    Rect ScrollBar::localRect() const {
        return Rect(0.0f, 0.0f, bounds().size().width, bounds().size().height);
    }

    Size ScrollBar::resolvedArrowSize() const {
        // Neutralize pressed/enabled for the query, same reasoning as
        // Slider::resolvedThumbSize() - a stable layout size regardless
        // of live interaction state. Only upArrowStyle_ is queried - both
        // arrows share the same SBP_ARROWBTN part, just a different
        // direction/state, and a visual style's natural size for that
        // part doesn't vary by which of the four directions is asked.
        bool wasPressed = upArrowStyle_->pressed;
        bool wasEnabled = upArrowStyle_->enabled;
        upArrowStyle_->pressed = false;
        upArrowStyle_->enabled = true;
        Size resolved = upArrowStyle_->partSize(Size(kArrowFallbackSize, kArrowFallbackSize));
        upArrowStyle_->pressed = wasPressed;
        upArrowStyle_->enabled = wasEnabled;
        return resolved;
    }

    float ScrollBar::resolvedThumbLength(float trackLength) const {
        float range = max_ - min_;
        if (range <= 0.0f || trackLength <= 0.0f) {
            return trackLength > 0.0f ? trackLength : 0.0f;
        }
        float proportional = trackLength * (pageSize_ / range);
        if (proportional < kMinThumbLength) {
            proportional = kMinThumbLength;
        }
        if (proportional > trackLength) {
            proportional = trackLength;
        }
        return proportional;
    }

    Rect ScrollBar::trackRect() const {
        Rect client = localRect();
        Size arrowSize = resolvedArrowSize();
        if (horizontal_) {
            float width = client.size().width - 2.0f * arrowSize.width;
            return Rect(client.left() + arrowSize.width, client.top(),
                width > 0.0f ? width : 0.0f, client.size().height);
        }
        float height = client.size().height - 2.0f * arrowSize.height;
        return Rect(client.left(), client.top() + arrowSize.height,
            client.size().width, height > 0.0f ? height : 0.0f);
    }

    void ScrollBar::updateChildBounds() {
        syncPartStyles();
        Rect client = localRect();
        Size arrowSize = resolvedArrowSize();
        Rect track = trackRect();

        // Position fraction is over the *effective* range
        // [min_, max_-pageSize_], not the full [min_, max_] -
        // resolvedThumbLength() already reserves the track length its
        // own proportional footprint needs, so mapping value_ through the
        // effective range is what actually lands the thumb flush against
        // the far end of the track when value_ is at its maximum - see
        // updateValueFromLocalPoint()'s own comment for the matching
        // inverse mapping.
        float effMax = std::max(min_, max_ - pageSize_);
        float denom = effMax - min_;
        float fraction = denom > 0.0f ? (value_ - min_) / denom : 0.0f;
        fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);

        if (horizontal_) {
            upArrowRect_ = Rect(client.left(), client.top(), arrowSize.width, client.size().height);
            downArrowRect_ = Rect(client.right() - arrowSize.width, client.top(),
                arrowSize.width, client.size().height);

            float trackLen = track.size().width;
            float thumbLen = resolvedThumbLength(trackLen);
            float usable = trackLen - thumbLen;
            float thumbX = track.left() + fraction * (usable > 0.0f ? usable : 0.0f);
            thumbRect_ = Rect(thumbX, track.top(), thumbLen, track.size().height);
        } else {
            upArrowRect_ = Rect(client.left(), client.top(), client.size().width, arrowSize.height);
            downArrowRect_ = Rect(client.left(), client.bottom() - arrowSize.height,
                client.size().width, arrowSize.height);

            float trackLen = track.size().height;
            float thumbLen = resolvedThumbLength(trackLen);
            float usable = trackLen - thumbLen;
            float thumbY = track.top() + fraction * (usable > 0.0f ? usable : 0.0f);
            thumbRect_ = Rect(track.left(), thumbY, track.size().width, thumbLen);
        }

        style().markDirty();
    }

    void ScrollBar::updateValueFromLocalPoint(const Point& localPt) {
        Rect track = trackRect();
        float effMax = std::max(min_, max_ - pageSize_);
        float fraction;
        if (horizontal_) {
            float trackLen = track.size().width;
            float thumbLen = resolvedThumbLength(trackLen);
            float usable = trackLen - thumbLen;
            fraction = usable > 0.0f ? (localPt.x - track.left() - thumbLen * 0.5f) / usable : 0.0f;
        } else {
            float trackLen = track.size().height;
            float thumbLen = resolvedThumbLength(trackLen);
            float usable = trackLen - thumbLen;
            fraction = usable > 0.0f ? (localPt.y - track.top() - thumbLen * 0.5f) / usable : 0.0f;
        }
        fraction = fraction < 0.0f ? 0.0f : (fraction > 1.0f ? 1.0f : fraction);
        setValue(min_ + fraction * (effMax - min_));
    }

    void ScrollBar::pageTowardLocalPoint(const Point& localPt) {
        bool forward;
        if (horizontal_) {
            float thumbCenter = thumbRect_.left() + thumbRect_.size().width * 0.5f;
            forward = localPt.x > thumbCenter;
        } else {
            float thumbCenter = thumbRect_.top() + thumbRect_.size().height * 0.5f;
            forward = localPt.y > thumbCenter;
        }
        float amount = pageSize_ > 0.0f ? pageSize_ : (max_ - min_);
        amount = forward ? amount : -amount;
        setValue(value_ + amount);
        startRepeat(amount, /*isTrackRepeat=*/true, localPt);
    }

    void ScrollBar::startRepeat(float amount, bool isTrackRepeat, const Point& trackClickPt) {
        repeating_ = true;
        trackRepeat_ = isTrackRepeat;
        repeatAmount_ = amount;
        trackClickPt_ = trackClickPt;
        repeatNextTime_ = std::chrono::steady_clock::now() + kRepeatInitialDelay;

        std::shared_ptr<bool> alive = aliveFlag_;
        RunLoop& loop = RunLoop::current();
        if (loop) {
            loop.postIdle([this, alive]() {
                if (!*alive || !repeating_) {
                    return true;  // destroyed, or the press already ended - stop
                }

                auto now = std::chrono::steady_clock::now();
                if (now < repeatNextTime_) {
                    return false;  // not time for the next tick yet - keep polling
                }
                repeatNextTime_ = now + kRepeatInterval;

                if (trackRepeat_ && thumbRect_.contains(trackClickPt_)) {
                    // The thumb has caught up to (or passed) the original
                    // click point - real Win32 track-click paging stops here
                    // on its own, without needing a release.
                    repeating_ = false;
                    return true;
                }

                setValue(value_ + repeatAmount_);
                return false;
                });
        }
    }

    void ScrollBar::stopRepeat() {
        repeating_ = false;
    }

    SyncReturn ScrollBar::handleSizeChanged(View& /*sender*/, const Size& /*size*/) {
        updateChildBounds();
        return SyncReturn::Handled;
    }

    SyncReturn ScrollBar::handleMouseDown(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!isEnabled()) {
            return SyncReturn::Ignored;
        }

        Region region = regionAt(pt);
        switch (region) {
            case Region::Thumb:
                dragging_ = true;
                thumbStyle_->pressed = true;
                style().markDirty();
                break;

            case Region::UpArrow:
            case Region::DownArrow: {
                bool isUp = (region == Region::UpArrow);
                ThemedScrollbarArrowStyle* arrowStyle = isUp ? upArrowStyle_.get() : downArrowStyle_.get();
                arrowStyle->pressed = true;
                style().markDirty();

                float amount = isUp ? -lineStep_ : lineStep_;
                setValue(value_ + amount);
                startRepeat(amount, /*isTrackRepeat=*/false, Point());
                break;
            }

            case Region::TrackBefore:
            case Region::TrackAfter:
                pageTowardLocalPoint(pt);
                break;

            case Region::None:
                return SyncReturn::Ignored;
        }
        return SyncReturn::Handled;
    }

    SyncReturn ScrollBar::handleMouseMove(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (dragging_ || repeating_) {
            // RootView's own hover tracking (updateHoveredSubView(),
            // rootview.cpp) already ran for this same mouse-move just
            // before this handler fires, and will have already cleared
            // isHighlighted() the instant the cursor left this
            // ScrollBar's bounds - correct that back here. A real
            // scrollbar keeps reading as hot for as long as a drag/
            // repeat it started is still live, cursor position
            // notwithstanding - mouse capture keeps routing the gesture
            // here regardless of where the cursor actually is (see
            // RootView::mouseDown()'s capturedSubView_ handling), so the
            // interaction - and the highlight showing it's still live -
            // shouldn't drop out just because the cursor briefly strayed
            // outside these bounds.
            setHighlighted(true);
        }
        if (!dragging_) {
            return SyncReturn::Ignored;
        }
        updateValueFromLocalPoint(pt);
        return SyncReturn::Handled;
    }

    SyncReturn ScrollBar::handleMouseUp(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        dragging_ = false;
        thumbStyle_->pressed = false;
        upArrowStyle_->pressed = false;
        downArrowStyle_->pressed = false;
        // Idempotent no-op if nothing was actually repeating (e.g. this
        // release ends a plain thumb drag, not an arrow/track-click page
        // repeat) - always safe to call.
        stopRepeat();
        // The gesture is over - isHighlighted() should now reflect
        // whether the release actually happened within these bounds, not
        // stay forced on (handleMouseMove()'s own override, above) until
        // some future mouse move happens to correct it.
        setHighlighted(regionAt(pt) != Region::None);
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn ScrollBar::handleStateChanged(Control& /*sender*/) {
        bool enabled = isEnabled();
        thumbStyle_->enabled = enabled;
        upArrowStyle_->enabled = enabled;
        downArrowStyle_->enabled = enabled;
        if (!enabled) {
            dragging_ = false;
            thumbStyle_->pressed = false;
            upArrowStyle_->pressed = false;
            downArrowStyle_->pressed = false;
            stopRepeat();
        }
        style().markDirty();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // Stepper
    // -----------------------------------------------------------------

    Stepper::Stepper() {
        setVisible(true);

        upStyle_ = std::make_unique<ThemedSpinButtonStyle>();
        upStyle_->isUpButton = true;
        upStyle_->setView(this);

        downStyle_ = std::make_unique<ThemedSpinButtonStyle>();
        downStyle_->isUpButton = false;
        downStyle_->setView(this);

        onStateChanged.add(this, &Stepper::handleStateChanged);

        onMouseDown.add(this, &Stepper::handleMouseDown);
        onMouseMove.add(this, &Stepper::handleMouseMove);
        onMouseUp.add(this, &Stepper::handleMouseUp);
        onMouseLeft.add(this, &Stepper::handleMouseLeft);
        onMouseEntered.add(this, &Stepper::handleMouseEnter);
    }

    Stepper::~Stepper() {
        // See startRepeat()'s own doc comment (controls.h) - a repeat
        // task still queued/running past this point becomes a safe no-op
        // instead of touching a dangling this.
        *aliveFlag_ = false;
    }

    void Stepper::setValue(float value) {
        value = value < min_ ? min_ : (value > max_ ? max_ : value);
        if (value_ == value) {
            return;
        }
        value_ = value;
        style().markDirty();
        onValueChanged(*this);
    }

    void Stepper::setRange(float minValue, float maxValue) {
        min_ = minValue;
        max_ = maxValue;
        setValue(value_);
    }

    void Stepper::setStep(float step) {
        step_ = step > 0.0f ? step : step_;
    }

    void Stepper::paint(BLContext& ctx) {
        // Each arrow's HOT look follows hoverRegion_ independently (see
        // its own doc comment, controls.h) - not a single shared flag
        // the way ScrollBar's thumb+arrows share isHighlighted().
        Rect unused;

        Rect up = upRect();
        ctx.save();
        ctx.translate(up.left(), up.top());
        upStyle_->paint(ctx, up.size(), hoverRegion_ == Region::Up, unused);
        ctx.restore();

        Rect down = downRect();
        ctx.save();
        ctx.translate(down.left(), down.top());
        downStyle_->paint(ctx, down.size(), hoverRegion_ == Region::Down, unused);

        printf("paint upStyle_->pressed: %d, downStyle_->pressed: %d\n", (int)upStyle_->pressed, (int)downStyle_->pressed);

        ctx.restore();
    }

    Stepper::Region Stepper::regionAt(const Point& localPt) const {
        if (upRect().contains(localPt)) {
            return Region::Up;
        }
        if (downRect().contains(localPt)) {
            return Region::Down;
        }
        return Region::None;
    }

    Rect Stepper::upRect() const {
        Size size = bounds().size();
        float halfHeight = size.height * 0.5f;
        return Rect(0.0f, 0.0f, size.width, halfHeight);
    }

    Rect Stepper::downRect() const {
        Size size = bounds().size();
        float halfHeight = size.height * 0.5f;
        return Rect(0.0f, halfHeight, size.width, size.height - halfHeight);
    }

    void Stepper::startRepeat(float amount) {
        repeating_ = true;
        repeatAmount_ = amount;
        repeatNextTime_ = std::chrono::steady_clock::now() + kRepeatInitialDelay;

        std::shared_ptr<bool> alive = aliveFlag_;
        RunLoop& loop = RunLoop::current();
        
        loop.postIdle([this, alive]() {
            if (!*alive || !repeating_) {
                return true;  // destroyed, or the press already ended - stop
            }

            auto now = std::chrono::steady_clock::now();
            if (now < repeatNextTime_) {
                return false;  // not time for the next tick yet - keep polling
            }
            repeatNextTime_ = now + kRepeatInterval;

            setValue(value_ + repeatAmount_);
            return false;
        });
    }

    void Stepper::stopRepeat() {
        repeating_ = false;
    }

    SyncReturn Stepper::handleMouseDown(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!isEnabled()) {
            return SyncReturn::Ignored;
        }

        Region region = regionAt(pt);

        if (region == Region::None) {
            return SyncReturn::Ignored;
        }

        hoverRegion_ = region;
        bool isUp = (region == Region::Up);
        upStyle_->pressed = isUp;
        downStyle_->pressed = !isUp;

        style().markDirty();

        float amount = isUp ? step_ : -step_;
        setValue(value_ + amount);
        startRepeat(amount);
        return SyncReturn::Handled;
    }

    SyncReturn Stepper::handleMouseMove(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        Region region = regionAt(pt);

        
        if (region != hoverRegion_) {
            hoverRegion_ = region;
            style().markDirty();
        }
        return SyncReturn::Ignored;
    }

    SyncReturn Stepper::handleMouseUp(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        upStyle_->pressed = false;
        downStyle_->pressed = false;
        stopRepeat();
        hoverRegion_ = regionAt(pt);


        style().markDirty();
        return SyncReturn::Handled;
    }

    

    SyncReturn Stepper::handleMouseEnter(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (hoverRegion_ != Region::None) {

        }

        Region region = regionAt(pt);

        hoverRegion_ = region;

        style().markDirty();
        return SyncReturn::Ignored;
    }

    SyncReturn Stepper::handleMouseLeft(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (hoverRegion_ != Region::None) {
            
        }

        hoverRegion_ = Region::None;

        style().markDirty();
        return SyncReturn::Ignored;
    }

    SyncReturn Stepper::handleStateChanged(Control& /*sender*/) {
        bool enabled = isEnabled();
        upStyle_->enabled = enabled;
        downStyle_->enabled = enabled;
        if (!enabled) {
            upStyle_->pressed = false;
            downStyle_->pressed = false;
            hoverRegion_ = Region::None;
            stopRepeat();
        }
        style().markDirty();
        return SyncReturn::Handled;
    }

    ScrollView::ScrollView() {
        setVisible(true);
        setAcceptsFocus(true);

        viewport_ = new SubView();
        viewport_->setVisible(true);
        // SubView::addChild() explicitly (not this->addChild(), which
        // virtual-dispatches to ScrollView::addChild() below and routes
        // into viewport_ itself instead) - viewport_ is ScrollView's own
        // chrome, not user content, but still needs SubView::addChild()'s
        // real linkage (setParent()/propagateRootView()), not just
        // View::addChild()'s plain childViews_.push_back() - skipping
        // that linkage was a real bug caught live: parent()-walking code
        // (RootView::accumulatedOffset(), the mouse-wheel bubbling in
        // RootView::mouseWheel()) silently stopped dead at viewport_/
        // vBar_/hBar_ since their parent() stayed null, even though
        // painting/rootView() propagation both still worked (those walk
        // childViews_, not parent()) - masking the bug until wheel
        // scrolling was actually tried live.
        SubView::addChild(viewport_);

        vBar_ = new ScrollBar();
        vBar_->setVisible(true);
        vBar_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
        vBar_->setHorizontal(false);
        vBar_->onValueChanged.add(this, &ScrollView::handleVBarValueChanged);
        SubView::addChild(vBar_);

        hBar_ = new ScrollBar();
        hBar_->setVisible(true);
        hBar_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
        hBar_->setHorizontal(true);
        hBar_->onValueChanged.add(this, &ScrollView::handleHBarValueChanged);
        SubView::addChild(hBar_);

        onSizeChanged.add(this, &ScrollView::handleSizeChanged);
        onMouseWheel.add(this, &ScrollView::handleMouseWheel);
        onScroll.add(this, &ScrollView::handleScroll);
        onQueryContentSize.add(this, &ScrollView::handleQueryContentSize);

        updateLayout();
    }

    void ScrollView::addChild(SubView* child) {
        viewport_->addChild(child);
        // See handleContentChildContentSizeChanged()'s own doc comment (controls.h) for why this
        // is needed at all, not just addChild()'s own updateLayout() call below - a real,
        // live-reported bug otherwise: expanding a TreeView row (or any other in-place content
        // change - more text typed, a different font, ...) grows the child's own contentSize()
        // without this ScrollView ever finding out, so its bars stay stale until some unrelated
        // event (a resize) happens to call updateLayout() again.
        child->onContentSizeChanged.add(this, &ScrollView::handleContentChildContentSizeChanged);
        child->onRequestScrollIntoView.add(this, &ScrollView::handleContentRequestScrollIntoView);
        // Picks up child's own contentSize() immediately (see
        // updateLayout()'s own comment) rather than leaving contentSize_
        // at whatever it was (typically the default Size(), showing no
        // bars) until some unrelated event - this ScrollView's own resize,
        // say - happens to trigger a recompute.
        updateLayout();
    }

    void ScrollView::removeChild(SubView* child) {
        // viewport_/vBar_/hBar_ themselves route to the real base
        // behavior (removing from *this* ScrollView's own childViews_),
        // not into viewport_ - real user content (routed into viewport_
        // by addChild() above) is the only thing that should ever be
        // redirected there. Without this check, View::destroy()'s own
        // child-teardown cascade - which calls parent_->removeChild(this)
        // polymorphically on each of *this* ScrollView's own direct
        // children, viewport_ included, via SubView::destroy() - would
        // call ScrollView::removeChild(viewport_) while destroying
        // viewport_ itself, redirecting into viewport_->removeChild(viewport_):
        // searches viewport_'s own (unrelated) child list for itself,
        // finds nothing, and leaves viewport_ never actually removed from
        // *this* ScrollView's childViews_ - so destroy()'s loop, which
        // trusts that removal to shrink the list, keeps re-visiting the
        // same already-destroyed front() entry forever - a real
        // use-after-free crash, caught live by this class's own tests
        // (ScrollView.BarsHiddenWhenContentFitsViewport et al., all
        // called destroy() and crashed before this fix).
        if (child == viewport_ || child == vBar_ || child == hBar_) {
            // Chrome only leaves during destroy(). Anything else asking (the reflection reader replacing a saved
            // child that did not match the one at its position, say) is refused: this ScrollView could not work
            // without its viewport, and a caller that frees what it removed would leave viewport_ dangling.
            if (!child->isDestroying()) {
                return;
            }
            // Clear it first so the virtual updateLayout()
            // SubView::removeChild() triggers sees it gone rather than touching a dying view.
            if (child == viewport_) { viewport_ = nullptr; }
            if (child == vBar_) { vBar_ = nullptr; }
            if (child == hBar_) { hBar_ = nullptr; }
            SubView::removeChild(child);
            return;
        }
        viewport_->removeChild(child);
        updateLayout();
    }

    void ScrollView::reorderChild(SubView* child, std::size_t newIndex) {
        // Same identity guard as removeChild() above - viewport_/vBar_/hBar_ live in
        // *this* ScrollView's own childViews_, not viewport_'s.
        if (child == viewport_ || child == vBar_ || child == hBar_) {
            SubView::reorderChild(child, newIndex);
            return;
        }
        viewport_->reorderChild(child, newIndex);
    }

    void ScrollView::setContentSize(const Size& size) {
        // Unconditional, even on the early-return below - a caller that
        // explicitly calls this at all wants manual control from now on,
        // regardless of whether the value passed happens to match what
        // auto-derivation would already have produced (see
        // contentSizeOverridden_'s own doc comment, controls.h).
        contentSizeOverridden_ = true;
        if (contentSize_ == size) {
            return;
        }
        contentSize_ = size;
        updateLayout();
    }

    void ScrollView::setHBarAlwaysShown(bool always) {
        if (hBarAlwaysShown_ != always) {
            hBarAlwaysShown_ = always;
            updateLayout();
        }
    }

    Point ScrollView::contentOrigin() const {
        return viewport_->origin();
    }

    SyncReturn ScrollView::handleQueryContentSize(View& /*sender*/, Size& outSize) {
        outSize = contentSize_;
        return SyncReturn::Handled;
    }

    SyncReturn ScrollView::handleContentChildContentSizeChanged(View& /*sender*/) {
        updateLayout();
        return SyncReturn::Handled;
    }

    SubView* ScrollView::virtualizedContentChild() const {
        if (viewport_->childViews().size() != 1) {
            return nullptr;
        }
        SubView* child = viewport_->childViews().front();
        Size probe;
        return child->onQueryContentSize.syncCallFirst(*child, probe).handled() ? child : nullptr;
    }

    void ScrollView::updateLayout() {
        // View's constructor-time addChild() calls reach here before all three exist.
        if (viewport_ == nullptr || vBar_ == nullptr || hBar_ == nullptr || isDestroying()) {
            return;
        }
        LayoutPass pass(*this);
        SubView* soleChild = viewport_->childViews().size() == 1 ? viewport_->childViews().front() : nullptr;
        SubView* virtualizedChild = virtualizedContentChild();

        Rect client = getClientBounds();
        // Natural thickness of each bar - its current size once it has
        // one, else a fallback for the very first pass (off by a couple of
        // pixels at most, corrected on the next pass).
        constexpr float kBarThicknessFallback = 16.0f;
        float vBarWidth = vBar_->bounds().size().width > 0.0f ? vBar_->bounds().size().width : kBarThicknessFallback;
        float hBarHeight = hBar_->bounds().size().height > 0.0f ? hBar_->bounds().size().height : kBarThicknessFallback;
        if (virtualizedChild) {
            // Pin to a real width first - contentSize() below needs one to
            // wrap against, and whatever bounds() this child had before
            // being hosted here isn't it. The space left beside the bars
            // as they are now: in the steady state that's also the final
            // width, so the child isn't laid out at two widths every call
            // (a TextControl re-lays out every line on a width change -
            // ~40ms a pass for 5500 lines in Debug, twice per keystroke
            // before this). Re-pinned further down if a bar comes or goes.
            const float width = client.size().width - (vBar_->isVisible() ? vBarWidth : 0.0f);
            const float height = client.size().height - (hBar_->isVisible() ? hBarHeight : 0.0f);
            virtualizedChild->setBounds(Rect(0.0f, 0.0f, width > 0.0f ? width : 0.0f, height > 0.0f ? height : 0.0f));
        }

        // Re-derive contentSize_ from the sole content child's own
        // contentSize() first, if nothing's ever opted this ScrollView
        // into manual control - see contentSizeOverridden_'s own doc
        // comment (controls.h) for why this only applies with exactly one
        // child. Explicitly reset to Size() (rather than just skipping
        // the update) once that's no longer true - a second child added
        // later leaving contentSize_ frozen at whatever the first child's
        // answer used to be would be stale, misleading data (bars ranged/
        // shown for content that's no longer what's actually being
        // measured), not a reasonable "still valid" fallback.
        if (!contentSizeOverridden_) {
            contentSize_ = soleChild ? soleChild->contentSize() : Size();
        }

        // Two-pass: whether one bar is needed can change whether the
        // other is (showing a vertical bar narrows the viewport, which
        // can newly make a horizontal bar necessary, and vice versa) -
        // check both against the full client first, then re-check each
        // against the space actually left after the other is reserved.
        //
        // The needH re-check is skipped for a virtualizedChild: its
        // contentSize_.width was just pinned above (see "Pin to a real
        // width first"), so it's self-referential - it's whatever width
        // it was given, never an independent "wants more width" signal. Left
        // ungated, contentSize_.width > (client.size().width - vBarWidth)
        // is trivially true any time needV is true at all, spuriously
        // reserving a horizontal bar for every vertically-scrolling
        // ListView/TreeView/TextControl regardless of actual content
        // width. contentSizeOverridden_ isn't checked here since
        // overriding it doesn't change whether a virtualizedChild's
        // *natural* answer would have been self-referential.
        bool needV = contentSize_.height > client.size().height;
        bool needH = hBarAlwaysShown_ || contentSize_.width > client.size().width;
        if (needV && !needH && !virtualizedChild && contentSize_.width > (client.size().width - vBarWidth)) {
            needH = true;
        }
        if (needH && !needV && contentSize_.height > (client.size().height - hBarHeight)) {
            needV = true;
        }

        float viewportWidth = client.size().width - (needV ? vBarWidth : 0.0f);
        float viewportHeight = client.size().height - (needH ? hBarHeight : 0.0f);
        viewportWidth = viewportWidth > 0.0f ? viewportWidth : 0.0f;
        viewportHeight = viewportHeight > 0.0f ? viewportHeight : 0.0f;

        viewport_->setBounds(Rect(client.left(), client.top(), viewportWidth, viewportHeight));

        if (virtualizedChild) {
            // Re-pin at the final (possibly narrower) width and re-derive
            // contentSize_ from it - narrowing can only ever increase
            // wrapped height, never decrease it, so this can't oscillate
            // back to "doesn't need one" (same reasoning TextController::
            // paint() used to rely on for its own, now-removed, internal
            // two-pass layout - see HANDOFF.md).
            virtualizedChild->setBounds(Rect(0.0f, 0.0f, viewportWidth, viewportHeight));
            if (!contentSizeOverridden_) {
                contentSize_ = virtualizedChild->contentSize();
            }
        }

        // One "line" is a row for a list/tree, else a fixed step - the bar's own default of 1 made a
        // wheel notch (wheelLines_ lines) and an arrow-button click move a few pixels.
        if (!lineStepOverridden_) {
            float step = kDefaultLineStep;
            if (auto* list = dynamic_cast<ListView*>(virtualizedChild)) {
                step = list->resolvedRowHeight();
            } else if (auto* tree = dynamic_cast<TreeView*>(virtualizedChild)) {
                step = tree->resolvedRowHeight();
            }
            vBar_->setLineStep(step);
        }

        vBar_->setVisible(needV);
        if (needV) {
            vBar_->setBounds(Rect(client.left() + viewportWidth, client.top(), vBarWidth, viewportHeight));
            vBar_->setRange(0.0f, contentSize_.height);
            vBar_->setPageSize(viewportHeight);
        }

        hBar_->setVisible(needH);
        if (needH) {
            hBar_->setBounds(Rect(client.left(), client.top() + viewportHeight, viewportWidth, hBarHeight));
            hBar_->setRange(0.0f, contentSize_.width);
            hBar_->setPageSize(viewportWidth);
        }

        if (virtualizedChild) {
            // The child stays pinned at (0,0) within viewport_, always -
            // it's told its scroll position directly instead (see
            // onScrollOffsetChanged's own doc comment, view.h).
            viewport_->setOrigin(Point(0.0f, 0.0f));
            Point offset(needH ? hBar_->value() : 0.0f, needV ? vBar_->value() : 0.0f);
            virtualizedChild->onScrollOffsetChanged.syncCall(*virtualizedChild, offset);
        } else {
            Point origin = viewport_->origin();
            viewport_->setOrigin(Point(needH ? hBar_->value() : 0.0f, needV ? vBar_->value() : 0.0f));
            if (origin != viewport_->origin()) {
                viewport_->redraw();
            }
        }
    }

    SyncReturn ScrollView::handleSizeChanged(View& /*sender*/, const Size& /*size*/) {
        updateLayout();
        return SyncReturn::Handled;
    }

    SyncReturn ScrollView::handleVBarValueChanged(ScrollBar& /*sender*/) {
        if (SubView* child = virtualizedContentChild()) {            
            child->onScrollOffsetChanged.syncCall(*child, Point(hBar_->isVisible() ? hBar_->value() : 0.0f, vBar_->value()));
            child->redraw();
            return SyncReturn::Handled;
        }
        Point origin = viewport_->origin();
        origin.y = vBar_->value();        
        viewport_->setOrigin(origin);
        viewport_->redraw();
        return SyncReturn::Handled;
    }

    SyncReturn ScrollView::handleHBarValueChanged(ScrollBar& /*sender*/) {
        if (SubView* child = virtualizedContentChild()) {
            child->onScrollOffsetChanged.syncCall(*child, Point(hBar_->value(), vBar_->isVisible() ? vBar_->value() : 0.0f));
            child->redraw();
            return SyncReturn::Handled;
        }
        Point origin = viewport_->origin();
        origin.x = hBar_->value();
        viewport_->setOrigin(origin);
        viewport_->redraw();
        return SyncReturn::Handled;
    }

    SyncReturn ScrollView::handleContentRequestScrollIntoView(View& /*sender*/, const Rect& requestedRect) {
        // setValue() on each bar, not a direct viewport_->setOrigin()/
        // onScrollOffsetChanged call - that's what handleVBarValueChanged()/
        // handleHBarValueChanged() above already do correctly for both the
        // virtualized and ordinary cases, the exact same path a real
        // scrollbar drag goes through. Nothing here needs to know which
        // case applies.
        if (vBar_->isVisible()) {
            float viewportHeight = viewport_->bounds().size().height;
            float currentTop = vBar_->value();
            if (requestedRect.top() < currentTop) {
                vBar_->setValue(requestedRect.top());
            } else if (requestedRect.bottom() > currentTop + viewportHeight) {
                vBar_->setValue(requestedRect.bottom() - viewportHeight);
            }
        }
        if (hBar_->isVisible()) {
            float viewportWidth = viewport_->bounds().size().width;
            float currentLeft = hBar_->value();
            if (requestedRect.left() < currentLeft) {
                hBar_->setValue(requestedRect.left());
            } else if (requestedRect.right() > currentLeft + viewportWidth) {
                hBar_->setValue(requestedRect.right() - viewportWidth);
            }
        }
        return SyncReturn::Handled;
    }

    SyncReturn ScrollView::handleMouseWheel(View& /*sender*/, const Point& /*pt*/, float delta) {
        if (!vBar_->isVisible()) {
            return SyncReturn::Ignored;
        }
        // delta follows WM_MOUSEWHEEL convention (WHEEL_DELTA == 120.0f
        // per notch, positive = away from the user/scroll up) - see
        // RootView's own WM_MOUSEWHEEL handling (rootview.cpp). Scrolls
        // opposite the wheel's sign (wheel up -> content moves up ->
        // vBar_'s value decreases), same direction convention every
        // desktop scroll area uses.
        float notches = delta / 120.0f;
        vBar_->setValue(vBar_->value() - notches * wheelLines_ * vBar_->lineStep());
        return SyncReturn::Handled;
    }


    SyncReturn ScrollView::handleScroll(View& /*sender*/, const Point& /*pt*/, const Point& amount, bool precise) {
        // A vertical wheel notch is handleMouseWheel()'s.
        if (!precise && amount.x == 0.0f) {
            return SyncReturn::Ignored;
        }
        // Taken only if there is a bar for the way it mostly goes, so that a ScrollView around this one can have the rest.
        const bool sideways = std::fabs(amount.x) > std::fabs(amount.y);
        if (!(sideways ? hBar_ : vBar_)->isVisible()) {
            return SyncReturn::Ignored;
        }
        Point move = amount;
        if (precise) {
            // Whole pixels only (content between pixels is blurred); the rest is kept for the next event.
            scrollRemainder_ = scrollRemainder_ + amount;
            move = Point(std::trunc(scrollRemainder_.x), std::trunc(scrollRemainder_.y));
            scrollRemainder_ = scrollRemainder_ - move;
        } else {
            move = Point(amount.x / 120.0f * wheelLines_ * kDefaultLineStep, amount.y / 120.0f * wheelLines_ * vBar_->lineStep());
        }
        if (hBar_->isVisible() && move.x != 0.0f) {
            hBar_->setValue(hBar_->value() - move.x);
        }
        if (vBar_->isVisible() && move.y != 0.0f) {
            vBar_->setValue(vBar_->value() - move.y);
        }
        return SyncReturn::Handled;
    }


    Image::Image()
    {
        setVisible(true);

        auto imageStyle = std::make_unique<ImageFillStyle>();
        // Align/Center, not ImageFillStyle's (ViewStyle's) own inherited
        // Tile default - see this class's own comment (controls.h) for
        // why a dedicated image control's default should differ from the
        // base ViewStyle default every other image-filled View shares.
        imageStyle->setImageFillMode(ImageFillMode::Align);
        imageStyle->setImageAlignment(ImageAlignment::Center);
        setStyle(std::move(imageStyle));

        onImagePathChanged.add(this, &Image::updateImage);
    }

    void Image::setImagePath(const std::string& val)
    {
        if (imagePath_ != val) {
            imagePath_ = val;
            onImagePathChanged(*this, this->imagePath_);
        }
    }

    void Image::setImageFillMode(ImageFillMode mode)
    {
        style().setImageFillMode(mode);
        style().markDirty();
    }

    void Image::setImageAlignment(ImageAlignment align)
    {
        style().setImageAlignment(align);
        style().markDirty();
    }

    // Tries newPath first as a Bundle::instance().loadImage() resource
    // name (Resources/-relative - see bundle.h), then, only if that
    // doesn't resolve, as a plain filesystem path via
    // BLImage::read_from_file() - so either a bare resource name or a
    // real path on disk works through the same setImagePath() call. An
    // absolute path harmlessly fails the Bundle lookup first (Bundle::
    // resourcePath() just checks a resourcesDir()-relative concatenation
    // for existence) before falling through to the direct read.
    SyncReturn Image::updateImage(Image&, const std::string& newPath)
    {
        auto& curStyle = style();

        if (newPath.empty()) {
            return SyncReturn::Handled;
        }

        BLImage image;
        bool loaded = Bundle::instance().loadImage(newPath, image);
        if (!loaded) {
            loaded = image.read_from_file(newPath.c_str()) == BL_SUCCESS;
        }

        if (loaded) {
            curStyle.setBackgroundImage(image);
        }
        curStyle.markDirty();

        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // ToolbarButton
    // -----------------------------------------------------------------

    ToolbarButton::ToolbarButton() {
        setVisible(true);
        setAcceptsFocus(true);

        setStyle(std::make_unique<ThemedToolbarButtonStyle>());

        onMouseDown.add(this, &ToolbarButton::handlePressStart);
        onMouseUp.add(this, &ToolbarButton::handlePressEnd);
        onClick.add(this, &ToolbarButton::handleClicked);
        onStateChanged.add(this, &ToolbarButton::handleStateChanged);
    }

    void ToolbarButton::setText(const std::string& text) {
        if (text_ == text) {
            return;
        }
        text_ = text;
        style().markDirty();
    }

    void ToolbarButton::setTextColor(BLRgba32 color) {
        textColor_ = color;
        textColorFromRole_ = false;
        textRole_.clear();
        style().markDirty();
    }

    void ToolbarButton::setTextRole(const std::string& role) {
        textRole_ = role;
        textColorFromRole_ = textRole_.empty();
        themeChanged();
    }

    void ToolbarButton::themeChanged() {
        Control::themeChanged();
        Color roleColor;
        if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, roleColor)) {
            textColor_ = roleColor.toBLRgba32();
        } else if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::ControlText).toBLRgba32();
        }
    }

    void ToolbarButton::setIcon(const std::string& resourceName) {
        if (icon_ == resourceName) {
            return;
        }
        icon_ = resourceName;
        style().markDirty();
    }

    void ToolbarButton::setIconSize(float size) {
        if (size <= 0.0f) {
            throw std::runtime_error("ToolbarButton::setIconSize: size must be positive");
        }
        iconSize_ = size;
        style().markDirty();
    }

    void ToolbarButton::setChecked(bool value) {
        if (checked_ == value) {
            return;
        }
        checked_ = value;
        updatePressedVisual();
        onCheckedChanged(*this);
    }

    void ToolbarButton::updatePressedVisual() {
        // dynamic_cast, not a cached ThemedToolbarButtonStyle* - see
        // Button::updatePressedVisual()'s own comment (above) for why.
        auto& buttonStyle = dynamic_cast<ThemedToolbarButtonStyle&>(style());

        bool wantPressed = pressing_;
        bool wantChecked = isToggleButton_ && checked_;
        bool wantEnabled = isEnabled();
        if (buttonStyle.pressed == wantPressed && buttonStyle.checked == wantChecked
                && buttonStyle.enabled == wantEnabled) {
            return;
        }
        buttonStyle.pressed = wantPressed;
        buttonStyle.checked = wantChecked;
        buttonStyle.enabled = wantEnabled;
        style().markDirty();
    }

    SyncReturn ToolbarButton::handleStateChanged(Control& /*sender*/) {
        updatePressedVisual();
        return SyncReturn::Ignored;
    }

    SyncReturn ToolbarButton::handlePressStart(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (!isEnabled() || !isClickPress(btnMask)) {
            return SyncReturn::Ignored;
        }
        pressing_ = true;
        updatePressedVisual();
        return SyncReturn::Handled;
    }

    SyncReturn ToolbarButton::handlePressEnd(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        pressing_ = false;
        updatePressedVisual();
        return SyncReturn::Handled;
    }

    SyncReturn ToolbarButton::handleClicked(Control& /*sender*/) {
        if (isToggleButton_) {
            setChecked(!checked_);
        }
        return SyncReturn::Handled;
    }

    void ToolbarButton::paint(BLContext& ctx) {
        bool hasIcon = !icon_.empty();
        bool hasText = !text_.empty();
        if (!hasIcon && !hasText) {
            return;
        }

        Rect clientBounds = getClientBounds();
        if (clientBounds.size().width <= 0.0f || clientBounds.size().height <= 0.0f) {
            return;
        }

        BLFont* blFont = nullptr;
        double textWidth = 0.0;
        double textHeight = 0.0;
        if (hasText) {
            blFont = style().resolvedFont().blFont();
        }
        // style().font() is a real, Properties-panel-editable property (FontPropertyEditor,
        // cpp_codetools) - see Button::paint()'s own comment on why an unresolved font must
        // degrade gracefully (skip drawing the text) instead of throwing/crashing here too.
        if (hasText && (blFont == nullptr || !blFont->is_valid())) {
            hasText = false;
            blFont = nullptr;
        }
        if (hasText) {
            const BLFontMetrics& fontMetrics = blFont->metrics();
            textWidth = newui::textWidth(*blFont, text_);
            textHeight = fontMetrics.ascent + fontMetrics.descent;
        }

        // Icon + text painted as one centered block - assumes the icon
        // paints successfully (a missing icon file leaves a small,
        // accepted gap rather than re-centering after the fact).
        double iconWidth = hasIcon ? (iconSize_ + (hasText ? kIconGap : 0.0f)) : 0.0;
        constexpr double kEdgeInset = 6.0;
        const double blockWidth = iconWidth + textWidth;
        const double blockHeight = std::max(textHeight, hasIcon ? double(iconSize_) : 0.0);
        double x = clientBounds.left() + (clientBounds.size().width - blockWidth) * 0.5;
        if (textAlignment_ == TextAlignment::Left) {
            x = clientBounds.left() + kEdgeInset;
        } else if (textAlignment_ == TextAlignment::Right) {
            x = clientBounds.right() - kEdgeInset - blockWidth;
        }
        double centerY = clientBounds.top() + clientBounds.size().height * 0.5;
        if (verticalTextAlignment_ == VerticalTextAlignment::Top) {
            centerY = clientBounds.top() + kEdgeInset * 0.5 + blockHeight * 0.5;
        } else if (verticalTextAlignment_ == VerticalTextAlignment::Bottom) {
            centerY = clientBounds.bottom() - kEdgeInset * 0.5 - blockHeight * 0.5;
        }

        // A flat toolbar button shows no visible border/fill at rest either
        // way (the style's own enabled field only changes the native
        // TS_DISABLED/TS_NORMAL background chrome, invisible here) - dimming this
        // foreground content is the only real visual signal a disabled
        // ToolbarButton has, same UIColorRole::DisabledText convention
        // Label::handleStateChanged() already uses for its own text.
        bool enabled = isEnabled();

        if (hasIcon) {
            ctx.save();
            if (!enabled) {
                ctx.set_global_alpha(0.4);
            }
            // An icon drawn in currentColor takes the text's color, so it reads in dark mode too.
            x += Item::paintItemIcon(ctx, x, centerY, icon_, iconSize_, kIconGap,
                colorOr(textColor_, UIColorRole::ControlText).toBLRgba32());
            ctx.restore();
        }

        if (hasText) {
            double y = centerY - textHeight * 0.5 + blFont->metrics().ascent;
            BLRgba32 effectiveTextColor = enabled
                ? colorOr(textColor_, UIColorRole::ControlText).toBLRgba32()
                : UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32();

            ctx.save();
            ctx.set_comp_op( toBLCompOp( style().compositingOp()));
            ctx.set_fill_style(effectiveTextColor);
            ctx.set_fill_alpha(style().opacity());
            fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text_);
            ctx.restore();
        }
    }

    // -----------------------------------------------------------------
    // ToolbarSeparator
    // -----------------------------------------------------------------

    ToolbarSeparator::ToolbarSeparator() {
        setVisible(true);

        auto separatorStyle = std::make_unique<ThemedToolbarSeparatorStyle>();
        separatorStyle_ = separatorStyle.get();
        setStyle(std::move(separatorStyle));

        setDesiredSize(Size(9.0f, 0.0f));
    }

    void ToolbarSeparator::setHorizontal(bool value) {
        if (horizontal_ == value) {
            return;
        }
        horizontal_ = value;
        separatorStyle_->horizontal = value;
        setDesiredSize(horizontal_ ? Size(9.0f, 0.0f) : Size(0.0f, 9.0f));
        style().markDirty();
    }

    // -----------------------------------------------------------------
    // Toolbar
    // -----------------------------------------------------------------

    Toolbar::Toolbar(Orientation orientation) {
        setName("Toolbar");
        setVisible(true);
        setStyle(std::make_unique<ThemedRebarBandStyle>());
        setLayout(std::make_unique<FlexLayout>(orientation));
        setDesiredSize(orientation == Orientation::Horizontal ? Size(0.0f, 28.0f) : Size(28.0f, 0.0f));
    }

    Orientation Toolbar::orientation() const {
        return static_cast<FlexLayout*>(layout())->orientation();
    }

    void Toolbar::setOrientation(Orientation orientation) {
        static_cast<FlexLayout*>(layout())->setOrientation(orientation);
    }

    // -----------------------------------------------------------------
    // StatusPane
    // -----------------------------------------------------------------

    StatusPane::StatusPane() {
        setName("StatusPane");
        setVisible(true);

        auto paneStyle = std::make_unique<ThemedStatusPaneStyle>();
        paneStyle->setFont(FontManager::getSystemFont(SystemUIFont::Status));
        setStyle(std::move(paneStyle));
    }

    void StatusPane::setText(const std::string& text) {
        if (text_ == text) {
            return;
        }
        text_ = text;
        style().markDirty();
    }

    void StatusPane::setTextColor(BLRgba32 color) {
        textColor_ = color;
        textColorFromRole_ = false;
        textRole_.clear();
        style().markDirty();
    }

    void StatusPane::setTextRole(const std::string& role) {
        textRole_ = role;
        textColorFromRole_ = textRole_.empty();
        themeChanged();
    }

    void StatusPane::themeChanged() {
        SubView::themeChanged();
        Color roleColor;
        if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, roleColor)) {
            textColor_ = roleColor.toBLRgba32();
        } else if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::ControlText).toBLRgba32();
        }
    }

    void StatusPane::paint(BLContext& ctx) {
        if (text_.empty()) {
            return;
        }

        Rect clientBounds = getClientBounds();
        if (clientBounds.size().width <= 0.0f || clientBounds.size().height <= 0.0f) {
            return;
        }

        // See Button::paint()'s own comment on why an unresolved font degrades to "draw nothing".
        BLFont* blFont = style().resolvedFont().blFont();
        if (blFont == nullptr || !blFont->is_valid()) {
            return;
        }

        const BLFontMetrics& fontMetrics = blFont->metrics();
        double textHeight = fontMetrics.ascent + fontMetrics.descent;
        double x = clientBounds.left() + kTextPadding;
        double y = clientBounds.top() + (clientBounds.size().height - textHeight) * 0.5 + fontMetrics.ascent;

        // Long text is clipped to the pane rather than spilling into the neighbor.
        ctx.save();
        ctx.clip_to_rect(BLRect(clientBounds.left(), clientBounds.top(), clientBounds.size().width, clientBounds.size().height));
        ctx.set_comp_op(toBLCompOp(style().compositingOp()));
        ctx.set_fill_style(colorOr(textColor_, UIColorRole::ControlText).toBLRgba32());
        ctx.set_fill_alpha(style().opacity());
        fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text_);
        ctx.restore();
    }

    // -----------------------------------------------------------------
    // StatusBar
    // -----------------------------------------------------------------

    StatusBar::StatusBar() {
        setName("StatusBar");
        setVisible(true);
        setLayout(std::make_unique<FlexLayout>(Orientation::Horizontal));
        setDesiredSize(Size(0.0f, kDefaultHeight));
    }

    StatusPane& StatusBar::paneAt(std::size_t index) const {
        if (index >= childViews().size()) {
            throw std::runtime_error("StatusBar::paneAt: pane index out of range");
        }
        StatusPane* pane = dynamic_cast<StatusPane*>(childViews()[index]);
        if (pane == nullptr) {
            throw std::runtime_error("StatusBar::paneAt: child is not a StatusPane");
        }
        return *pane;
    }

    std::size_t StatusBar::addPane(const std::string& text, float width) {
        auto* pane = new StatusPane();
        pane->setText(text);
        addChild(pane);
        std::size_t index = childViews().size() - 1;
        setPaneWidth(index, width);
        return index;
    }

    const std::string& StatusBar::paneText(std::size_t index) const {
        return paneAt(index).text();
    }

    void StatusBar::setPaneText(std::size_t index, const std::string& text) {
        paneAt(index).setText(text);
    }

    void StatusBar::setPaneWidth(std::size_t index, float width) {
        StatusPane& pane = paneAt(index);
        if (width > 0.0f) {
            pane.setDesiredSize(Size(width, 0.0f));
            pane.setLayoutParams(std::make_unique<FlexLayoutParams>(0.0f));
        } else {
            pane.setDesiredSize(Size(0.0f, 0.0f));
            pane.setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
        }
    }

    // -----------------------------------------------------------------
    // TextController
    // -----------------------------------------------------------------

    TextController::TextController(Control& control) : control_(control) {
        // Same defaults/reasoning as Button's own textColor_ setup
        // (see Button::Button() above): UIColorManager::colorFor(), not
        // Color::fromSystemColor(), since only the former tracks the
        // modern Light/Dark mode setting. font_ stays automatic.
        textColor_ = UIColorManager::colorFor(UIColorRole::ControlText);

        caret_.onVisibilityChanged.add(this, &TextController::handleCaretVisibilityChanged);
        caret_.onPositionChanged.add(this, &TextController::handleCaretPositionChanged);
        selection_.onAfterSelectionChanged.add(this, &TextController::handleSelectionChanged);

        // Builds the default TextModel and wires it up via setModel()
        // itself (addView()/onBeforeChar/onBeforeRangeChanged, plus
        // Controller::setModel() - see setModel()'s own doc comment) -
        // any later model() mutation (typed input, a future paste, or a
        // direct programmatic setText()/insert() call) marks control_ dirty
        // on its own via Model::updateAllViews() from that point on;
        // handlers below never need to call control_.style().markDirty()
        // themselves after editing model().
        setModel(new text::TextModel());
    }

    // An owned model is still alive here when the controller is deleted (Component frees it later); when the controller
    // is freed it has already gone and Controller has cleared model().
    TextController::~TextController() {
        if (!hasComponentState(ComponentState::TornDown)) {
            detachModel();
        }
    }

    void TextController::beforeDestruction() {
        detachModel();
        Controller::beforeDestruction();
    }

    void TextController::detachModel() {
        for (Connection& connection : modelConnections_) {
            connection.disconnect();
        }
        modelConnections_.clear();
        if (Controller::model() != nullptr) {
            model().removeView(&control_);
        }
    }

    void TextController::setModel(text::TextModel* model) {
        if (model == nullptr || model == Controller::model()) {
            return;
        }
        detachModel();
        Controller::setModel(model);
        model->addView(&control_);
        modelConnections_.push_back(model->onBeforeChar.add(this, &TextController::handleModelBeforeChar));
        modelConnections_.push_back(model->onBeforeRangeChanged.add(this, &TextController::handleModelBeforeRangeChanged));
        modelConnections_.push_back(model->onAfterChar.add(this, &TextController::handleModelAfterChar));
        modelConnections_.push_back(model->onAfterRangeChanged.add(this, &TextController::handleModelAfterRangeChanged));
        fontRuns_.set(fontRuns_.all());   // set again: not moved here from the old text by edits
        modelAttached(*model);
        control_.style().markDirty();
    }

    void TextController::setTextRole(const std::string& role) {
        textRole_ = role;
        textColorFromRole_ = textRole_.empty();
        themeChanged();
        control_.style().markDirty();
    }

    void TextController::themeChanged() {
        Color roleColor;
        if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, roleColor)) {
            textColor_ = roleColor;
        } else if (textColorFromRole_) {
            textColor_ = UIColorManager::colorFor(UIColorRole::ControlText);
        }
        if (textColorFromRole_ || !textRole_.empty()) {
            caret_.setColor(textColor_);   // the caret follows the text it sits in
        }
    }

    void TextField::themeChanged() {
        Control::themeChanged();
        controller_->themeChanged();
    }

    void TextControl::themeChanged() {
        Control::themeChanged();
        controller_->themeChanged();
    }

    SyncReturn TextController::handleCaretVisibilityChanged(text::Caret& sender) {
        control_.style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleGotFocus() {

        if (RunLoop::current()) {
            caret_.start(RunLoop::current());
        }

        // TextField/TextControl both use ThemedEditStyle (see their own
        // constructors) - its stateId() only draws the real native
        // ETS_FOCUSED border when this is true, so this is what actually
        // keeps that in sync with real keyboard focus (nothing else did -
        // the field existed, matched a real theme state, and was never
        // set anywhere, confirmed via ThemedEditStyle's own
        // StateIdPrecedence test only ever driving it by hand).
        if (auto* editStyle = dynamic_cast<ThemedEditStyle*>(&control_.style())) {
            editStyle->focused = true;
        }

        // start()/setPosition() below deliberately don't fire
        // onVisibilityChanged themselves (see Caret's own doc comment -
        // "the caller already knows the outcome at the call site") - this
        // markDirty() is that caller's half of the contract. Confirmed
        // live as a real, easy-to-miss gap: without it, a freshly
        // (re)focused caret doesn't actually appear until whatever the
        // next blink tick happens to be, up to a full blink interval
        // later, reading as "laggy" focus/click response.
        control_.style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleLostFocus() {
        model().breakCoalescing();
        caret_.stop();
        if (auto* editStyle = dynamic_cast<ThemedEditStyle*>(&control_.style())) {
            editStyle->focused = false;
        }
        control_.style().markDirty();
        return SyncReturn::Handled;
    }

    Point TextController::toLayoutSpace(const Point& localPt) const {
        Rect clientBounds = textArea();
        return Point(localPt.x - clientBounds.left() + scrollOffsetX_, localPt.y - clientBounds.top() + scrollOffsetY_);
    }

    Rect TextController::textArea() const {
        Rect client = control_.getClientBounds();
        if (multiline_ || (textAlignment_ == TextAlignment::Left && verticalTextAlignment_ == VerticalTextAlignment::Top)) {
            return client;
        }
        // The text block's size comes from the last layout; a one-line, unwrapped block is the same size whatever width it is given.
        const float keep = 4.0f;   // never squeeze the area to nothing: an empty field's caret still needs room
        float dx = 0.0f;
        float dy = 0.0f;
        const float slackX = std::max(0.0f, client.width() - layoutEngine_.contentWidth() - keep);
        const float slackY = std::max(0.0f, client.height() - layoutEngine_.contentHeight());
        if (textAlignment_ == TextAlignment::Center) {
            dx = slackX * 0.5f;
        } else if (textAlignment_ == TextAlignment::Right) {
            dx = slackX;
        }
        if (verticalTextAlignment_ == VerticalTextAlignment::Middle) {
            dy = slackY * 0.5f;
        } else if (verticalTextAlignment_ == VerticalTextAlignment::Bottom) {
            dy = slackY;
        }
        return Rect(client.left() + dx, client.top() + dy, client.width() - dx, client.height() - dy);
    }

    void TextController::setTextAlignment(TextAlignment value) {
        textAlignment_ = value;
        control_.style().markDirty();
    }

    void TextController::setVerticalTextAlignment(VerticalTextAlignment value) {
        verticalTextAlignment_ = value;
        control_.style().markDirty();
    }

    const Font& TextController::resolvedFont() const {
        if (!font_.isAutomatic()) {
            return font_;
        }
        const Font ui = FontManager::resolveAutomatic(font_, control_.effectiveControlSize());
        uiFont_.setName(ui.name());
        uiFont_.setSize(ui.size());
        uiFont_.setBold(ui.bold());
        uiFont_.setItalic(ui.italic());
        return uiFont_;
    }

    void TextController::ensureLayoutUpToDate() {
        Rect clientBounds = textArea();
        const std::vector<text::TextFold>& folds = traits_.isSecureTextEntry() ? secureFolds() : layoutFolds();
        layoutEngine_.update(model().storage(), fontRuns_, resolvedFont(), clientBounds.width(), clientBounds.height(),
            multiline_ && wordWrap_, folds, tabWidth_, inlays_);
        if (!multiline_ && (textAlignment_ != TextAlignment::Left || verticalTextAlignment_ != VerticalTextAlignment::Top)) {
            // The shift came from the previous layout; settle it on this one.
            clientBounds = textArea();
            layoutEngine_.update(model().storage(), fontRuns_, resolvedFont(), clientBounds.width(), clientBounds.height(),
                false, folds, tabWidth_, inlays_);
        }
    }

    const std::vector<text::TextFold>& TextController::secureFolds() {
        constexpr char16_t kDot = 0x2022;
        const std::size_t length = model().length();
        if (secureFolds_.size() != length) {
            secureFolds_.resize(length);
            for (std::size_t i = 0; i < length; ++i) {
                secureFolds_[i].start = i;
                secureFolds_[i].length = 1;
                secureFolds_[i].placeholder.assign(1, kDot);
                secureFolds_[i].collapsed = true;
            }
        }
        return secureFolds_;
    }

    void TextController::setLineNote(text::LineAnnotation note) {
        if (note.offset == lineNote_.offset && note.text == lineNote_.text && note.color == lineNote_.color) {
            return;
        }
        lineNote_ = std::move(note);
        control_.style().markDirty();
    }

    void TextController::setInlays(std::vector<text::TextInlay> inlays) {
        if (inlays == inlays_) {
            return;
        }
        inlays_ = std::move(inlays);
        control_.style().markDirty();
        control_.onContentSizeChanged(control_);   // a line may be wider now
    }

    void TextController::drawInlayBackgrounds(BLContext& ctx, float visibleHeight) const {
        if (inlays_.empty()) {
            return;
        }
        const std::vector<text::InlayRect> rects = layoutEngine_.inlayRects(scrollOffsetY_, scrollOffsetY_ + visibleHeight);
        ctx.save();
        ctx.translate(0.0f, -scrollOffsetY_);
        for (const text::InlayRect& inlay : rects) {
            if (inlay.background.isNull()) {
                continue;
            }
            ctx.set_fill_style(inlay.background.toBLRgba32());
            ctx.fill_round_rect(BLRoundRect(inlay.rect.left(), inlay.rect.top(), inlay.rect.width(), inlay.rect.height(), 2.0, 2.0));
        }
        ctx.restore();
    }

    void TextController::setWordWrap(bool wrap) {
        if (wordWrap_ == wrap) {
            return;
        }
        wordWrap_ = wrap;
        scrollOffsetX_ = 0.0f;
        control_.style().markDirty();
        control_.onContentSizeChanged(control_);   // the content is a different width now
    }

    void TextController::setScrollOffsetX(float x) {
        scrollOffsetX_ = x > 0.0f ? x : 0.0f;
        control_.style().markDirty();
    }

    const std::vector<text::TextFold>& TextController::layoutFolds() const {
        static const std::vector<text::TextFold> none;
        return none;
    }

    void TextController::setScrollOffsetY(float y) {
        scrollOffsetY_ = y;
        control_.style().markDirty();
    }

    Rect TextController::documentRectAt(std::size_t offset) const {
        Point topLeft;
        float height = 0.0f;
        layoutEngine_.hitTestPosition(text::TextPosition(offset), topLeft, height);
        return Rect(topLeft.x, topLeft.y, 1.0f, height);
    }

    Rect TextController::caretDocumentRect() const {
        Point caretTopLeft;
        float caretHeight = 0.0f;
        layoutEngine_.hitTestPosition(caret_.position(), caretTopLeft, caretHeight);
        return Rect(caretTopLeft.x, caretTopLeft.y, 1.0f, caretHeight);
    }

    void TextController::drawCurrentLineHighlight(BLContext& ctx) const {
        // Deliberately not gated on caret_.isVisible() - that also factors in the blink phase
        // (text.h's own comment on it), and this highlight should stay solid throughout the blink
        // cycle, unlike the caret glyph itself. hitTestPosition() below already no-ops (caretHeight
        // stays 0) for an invalid/never-set position, which is the only real gate needed here.
        //
        // Also deliberately NOT suppressed by an active selection (an earlier version of this did
        // that, on an assumption about matching VS/VS Code that turned out to be wrong in practice -
        // real editors, and this one, keep the current-line tint through an ordinary selection too,
        // e.g. a double-click word-select) - drawn before drawSelection() below (same "chrome
        // first" ordering every draw* method here follows), so the selection highlight still reads
        // clearly on top of it regardless.
        if (!highlightsCurrentLine_) {
            return;
        }
        Point caretTopLeft;
        float caretHeight = 0.0f;
        layoutEngine_.hitTestPosition(caret_.position(), caretTopLeft, caretHeight);
        if (caretHeight <= 0.0f) {
            return;
        }
        const float width = textArea().width();
        if (width <= 0.0f) {
            return;
        }
        // A neutral, theme-adaptive tint (the same "white on dark, black on light" convention
        // FindReplaceController's own match highlighting uses) rather than a fixed hardcoded hue -
        // faint enough (a fraction of the alpha a real selection/match highlight uses) to mark
        // which line the caret is on without fighting with syntax-highlight colors drawn over it.
        const Color base = UIColorManager::isDarkMode() ? Color(1.0f, 1.0f, 1.0f) : Color(0.0f, 0.0f, 0.0f);
        const auto* edit = dynamic_cast<const ThemedEditStyle*>(&control_.style());
        const Color fill = edit != nullptr && !edit->currentLineColor().isNull() ? edit->currentLineColor() : Color(base.r, base.g, base.b, 0.06f);
        ctx.save();
        ctx.translate(0.0f, -scrollOffsetY_);
        ctx.set_fill_style(fill.toBLRgba32());
        ctx.fill_rect(BLRect(0.0, static_cast<double>(caretTopLeft.y), static_cast<double>(width), static_cast<double>(caretHeight)));
        ctx.restore();
    }

    bool TextController::showsSelection() const {
        return !selection_.isEmpty() && control_.isFocused();
    }

    void TextController::drawSelection(BLContext& ctx) const {
        if (!showsSelection()) {
            return;
        }
        // Plain BLContext fills (no intermediate D2D/WIC bitmap the way
        // text/caret rendering involves) - shifting via an ordinary
        // ctx.translate() is exactly as cheap regardless of
        // scrollOffsetY_'s value, no need for a TextRenderer-style
        // small-render-target trick here.
        ctx.save();
        ctx.translate(0.0f, -scrollOffsetY_);
        // Only what shows: all of a large text selected is a lot of lines.
        const text::TextRange visible = visibleText(textArea().height());
        std::vector<Rect> selectionRects;
        const auto add = [&](std::size_t start, std::size_t end) {
            start = start > visible.start() ? start : visible.start();
            end = end < visible.end() ? end : visible.end();
            if (start < end) {
                const std::vector<Rect> rangeRects = layoutEngine_.hitTestRange(text::TextRange(start, end - start));
                selectionRects.insert(selectionRects.end(), rangeRects.begin(), rangeRects.end());
            }
        };
        for (const text::TextRange& range : selection_.ranges()) {
            add(range.start(), range.end());
        }
        for (const text::TextCursor& cursor : extraCursors_) {
            if (cursor.hasSelection()) {
                add(cursor.start(), cursor.end());
            }
        }
        const auto* edit = dynamic_cast<const ThemedEditStyle*>(&control_.style());
        selection_.draw(ctx, selectionRects, edit != nullptr && !edit->selectionColor().isNull() ? edit->selectionColor() : selection_.color());
        ctx.restore();
    }

    void TextController::drawDecorations(BLContext& ctx, bool backgrounds) const {
        if (decorations_.empty()) {
            return;
        }
        const std::size_t textLength = model().length();
        const text::TextRange visible = visibleText(textArea().height());
        ctx.save();
        ctx.translate(0.0f, -scrollOffsetY_);
        for (const text::TextDecoration& decoration : decorations_.touching(visible.start(), visible.end())) {
            if ((decoration.kind == text::TextDecorationKind::Background) != backgrounds
                || decoration.length == 0 || decoration.start >= textLength) {
                continue;
            }
            const std::size_t available = textLength - decoration.start;
            const text::TextRange range(decoration.start, decoration.length < available ? decoration.length : available);
            text::drawTextDecoration(ctx, decoration, layoutEngine_.hitTestRange(range));
        }
        ctx.restore();
    }

    void TextController::setLineAnnotations(std::vector<text::LineAnnotation> annotations) {
        lineAnnotations_ = std::move(annotations);
        annotationOrder_.resize(lineAnnotations_.size());
        for (std::size_t i = 0; i < annotationOrder_.size(); ++i) {
            annotationOrder_[i] = i;
        }
        std::stable_sort(annotationOrder_.begin(), annotationOrder_.end(), [this](std::size_t a, std::size_t b) {
            return lineAnnotations_[a].offset < lineAnnotations_[b].offset;
        });
        control_.style().markDirty();
    }

    std::vector<std::size_t> TextController::annotationsOnLines(std::size_t firstLine, std::size_t lastLine) const {
        std::vector<std::size_t> found;
        const std::size_t lines = layoutEngine_.lineCount();
        if (lines == 0 || lineAnnotations_.empty()) {
            return found;
        }
        lastLine = std::min(lastLine, lines - 1);
        if (firstLine > lastLine) {
            return found;
        }
        const std::size_t from = layoutEngine_.lineStart(firstLine);
        const std::size_t to = layoutEngine_.lineStart(lastLine) + layoutEngine_.lineLength(lastLine);
        auto offsetOf = [this](std::size_t index) { return lineAnnotations_[index].offset; };
        auto it = std::lower_bound(annotationOrder_.begin(), annotationOrder_.end(), from,
            [&](std::size_t index, std::size_t offset) { return offsetOf(index) < offset; });
        for (; it != annotationOrder_.end() && offsetOf(*it) <= to; ++it) {
            found.push_back(*it);
        }
        std::sort(found.begin(), found.end());   // list order: the first listed wins its line
        return found;
    }

    void TextController::drawLineBackgrounds(BLContext& ctx, float visibleWidth, float visibleHeight) const {
        if (lineAnnotations_.empty()) {
            return;
        }
        const std::size_t length = model().storage().length();
        std::vector<std::size_t> tintedLines;

        // Drawn in layout space, already shifted left by the sideways scroll: reach as far past the view's width.
        visibleWidth += scrollOffsetX_;
        ctx.save();
        ctx.clip_to_rect(BLRect(0.0, 0.0, visibleWidth, visibleHeight));
        ctx.translate(0.0f, -scrollOffsetY_);
        for (std::size_t index : annotationsOnLines(layoutEngine_.lineAtY(scrollOffsetY_), layoutEngine_.lineAtY(scrollOffsetY_ + visibleHeight))) {
            const text::LineAnnotation& annotation = lineAnnotations_[index];
            if (annotation.offset > length || (annotation.lineBackground.isNull() && annotation.hatch.isNull())) {
                continue;
            }
            const std::size_t line = layoutEngine_.lineAt(annotation.offset);
            if (std::find(tintedLines.begin(), tintedLines.end(), line) != tintedLines.end()) {
                continue;   // one per line
            }
            const std::size_t lineStart = layoutEngine_.lineStart(line);
            const std::size_t lineEnd = lineStart + layoutEngine_.lineLength(line);

            // From the line's first row to its last (a wrapped line covers several).
            Point firstTopLeft;
            float firstHeight = 0.0f;
            Point lastTopLeft;
            float lastHeight = 0.0f;
            layoutEngine_.hitTestPosition(text::TextPosition(lineStart), firstTopLeft, firstHeight);
            layoutEngine_.hitTestPosition(text::TextPosition(lineEnd), lastTopLeft, lastHeight);
            if (firstHeight <= 0.0f || lastHeight <= 0.0f) {
                continue;
            }
            const float top = firstTopLeft.y;
            const float bottom = lastTopLeft.y + lastHeight;
            if (bottom < scrollOffsetY_ || top > scrollOffsetY_ + visibleHeight) {
                continue;
            }
            if (!annotation.lineBackground.isNull()) {
                ctx.set_fill_style(annotation.lineBackground.toBLRgba32());
                ctx.fill_rect(BLRect(0.0, top, visibleWidth, bottom - top));
            }
            if (!annotation.hatch.isNull()) {
                // Where x + y is a multiple of the step, so they go on from one line to the next.
                constexpr float kStep = 7.0f;
                BLPath lines;
                for (float sum = std::ceil(top / kStep) * kStep; sum < visibleWidth + bottom; sum += kStep) {
                    lines.move_to(sum - top, top);
                    lines.line_to(sum - bottom, bottom);
                }
                ctx.set_stroke_width(1.0);
                ctx.stroke_path(lines, annotation.hatch.toBLRgba32());
            }
            tintedLines.push_back(line);
        }
        ctx.restore();
    }

    Font TextController::annotationFont(bool badge) const {
        Font font(resolvedFont().name(), resolvedFont().size() * kAnnotationFontScale);
        if (!badge) {
            font.setItalic(true);
            if (font.blFont() == nullptr) {
                font.setItalic(false);   // a face with no italic of its own
            }
        }
        return font;
    }

    std::string TextController::shownAnnotation(const text::LineAnnotation& annotation) {
        return annotation.text.substr(0, annotation.text.find('\n'));
    }

    Rect TextController::annotationBounds(const text::LineAnnotation& annotation, BLFont& font, float visibleWidth) const {
        const std::size_t line = layoutEngine_.lineAt(annotation.offset);
        const std::size_t lineEnd = layoutEngine_.lineStart(line) + layoutEngine_.lineLength(line);
        Point topLeft;
        float height = 0.0f;
        layoutEngine_.hitTestPosition(text::TextPosition(lineEnd), topLeft, height);
        if (height <= 0.0f) {
            return Rect();
        }
        const float width = static_cast<float>(textWidth(font, shownAnnotation(annotation)));
        if (annotation.badge.isNull()) {
            const float x = topLeft.x + kAnnotationGap;
            return Rect(x, topLeft.y, width, height);
        }
        const float badgeWidth = width + 2.0f * kBadgePadding;
        const float left = visibleWidth - kBadgePadding - badgeWidth;
        return Rect(scrollOffsetX_ + (left > 0.0f ? left : 0.0f), topLeft.y + 1.0f, badgeWidth, height - 2.0f);
    }

    std::size_t TextController::annotationAt(const Point& localPt) const {
        const Point pt = toLayoutSpace(localPt);
        const std::size_t length = model().storage().length();
        const std::size_t line = layoutEngine_.lineAtY(pt.y);
        for (std::size_t i : annotationsOnLines(line, line)) {
            const text::LineAnnotation& annotation = lineAnnotations_[i];
            if (annotation.offset > length || annotation.text.empty()) {
                continue;
            }
            Font font = annotationFont(!annotation.badge.isNull());
            BLFont* blFont = font.blFont();
            if (blFont == nullptr || !blFont->is_valid()) {
                return npos;
            }
            const Rect bounds = annotationBounds(annotation, *blFont, textArea().width());
            const bool hit = pt.x >= bounds.left() && pt.x < bounds.right() && pt.y >= bounds.top() && pt.y < bounds.bottom();
            return hit ? i : npos;   // only the line's first is drawn
        }
        return npos;
    }

    std::size_t TextController::characterAt(const Point& localPt) const {
        const Point pt = toLayoutSpace(localPt);
        const text::TextPosition hit = layoutEngine_.hitTestPoint(pt);
        if (!hit.isValid()) {
            return npos;
        }
        Point topLeft;
        float height = 0.0f;
        layoutEngine_.hitTestPosition(hit, topLeft, height);
        if (pt.y < topLeft.y || pt.y >= topLeft.y + height) {
            return npos;
        }
        // The hit is the nearest gap between characters: the one before it when the point is to its left.
        if (pt.x < topLeft.x) {
            return hit.offset() > 0 ? hit.offset() - 1 : npos;
        }
        const std::size_t line = layoutEngine_.lineAt(hit.offset());
        return hit.offset() < layoutEngine_.lineStart(line) + layoutEngine_.lineLength(line) ? hit.offset() : npos;
    }

    void TextController::drawLineAnnotations(BLContext& ctx, float visibleWidth, float visibleHeight) const {
        if (lineAnnotations_.empty() && lineNote_.text.empty()) {
            return;
        }
        const std::size_t length = model().storage().length();
        std::vector<std::size_t> drawnLines;

        Font messageFont = annotationFont(false);
        Font badgeFont = annotationFont(true);
        const float viewWidth = visibleWidth;
        visibleWidth += scrollOffsetX_;   // layout space, as in drawLineBackgrounds
        ctx.save();
        ctx.clip_to_rect(BLRect(0.0, 0.0, visibleWidth, visibleHeight));
        ctx.translate(0.0f, -scrollOffsetY_);
        std::vector<const text::LineAnnotation*> shownHere;
        for (std::size_t index : annotationsOnLines(layoutEngine_.lineAtY(scrollOffsetY_), layoutEngine_.lineAtY(scrollOffsetY_ + visibleHeight))) {
            shownHere.push_back(&lineAnnotations_[index]);
        }
        shownHere.push_back(&lineNote_);   // last: a line's own message wins
        for (const text::LineAnnotation* shownOne : shownHere) {
            const text::LineAnnotation& annotation = *shownOne;
            if (annotation.offset > length || annotation.text.empty()) {
                continue;   // stale, or nothing to say
            }
            const std::size_t line = layoutEngine_.lineAt(annotation.offset);
            if (std::find(drawnLines.begin(), drawnLines.end(), line) != drawnLines.end()) {
                continue;   // one per line
            }
            BLFont* blFont = (annotation.badge.isNull() ? messageFont : badgeFont).blFont();
            if (blFont == nullptr || !blFont->is_valid()) {
                continue;
            }
            const Rect bounds = annotationBounds(annotation, *blFont, viewWidth);
            if (bounds.height() <= 0.0f || bounds.bottom() < scrollOffsetY_ || bounds.top() > scrollOffsetY_ + visibleHeight || bounds.left() >= visibleWidth) {
                continue;
            }
            const Color color = annotation.color.isNull() ? textColor() : annotation.color;
            double x = bounds.left();
            if (!annotation.badge.isNull()) {
                const BLRoundRect box(bounds.left() + 0.5, bounds.top() + 0.5, bounds.width() - 1.0, bounds.height() - 1.0, kBadgeRadius);
                ctx.fill_round_rect(box, annotation.badge.toBLRgba32());
                const BLRgba32 ink = color.toBLRgba32();
                const BLRgba32 outline(ink.r(), ink.g(), ink.b(), kBadgeOutlineAlpha);
                ctx.set_stroke_width(1.0);
                ctx.stroke_round_rect(box, outline);
                x += kBadgePadding;
            }
            const BLFontMetrics& metrics = blFont->metrics();
            const double textHeight = metrics.ascent + metrics.descent;
            ctx.set_fill_style(color.toBLRgba32());
            fillText(ctx, pixelSnappedText(ctx, BLPoint(x, bounds.top() + (bounds.height() - textHeight) * 0.5 + metrics.ascent)), *blFont, shownAnnotation(annotation));
            drawnLines.push_back(line);
        }
        ctx.restore();
    }

    void TextController::drawCaret(BLContext& ctx) const {
        if (!caret_.isVisible()) {
            return;
        }
        Point caretTopLeft;
        float caretHeight = 0.0f;
        layoutEngine_.hitTestPosition(caret_.position(), caretTopLeft, caretHeight);
        // Overwrite mode: a block over the character typing would replace (a digit's width at a
        // line end).
        float width = 0.0f;
        if (overwriteMode_ && caret_.position().isValid()) {
            const std::size_t offset = caret_.position().offset();
            const text::TextStorage& storage = model().storage();
            if (offset < storage.length() && storage.at(offset) != u'\n' && storage.at(offset) != u'\r') {
                const std::vector<Rect> rects = layoutEngine_.hitTestRange(text::TextRange(offset, 1));
                width = rects.empty() ? 0.0f : rects.front().width();
            }
            if (width <= 0.0f) {
                width = resolvedFont().measureText("0").width;
            }
        }
        caret_.draw(ctx, Point(caretTopLeft.x, caretTopLeft.y - scrollOffsetY_), caretHeight, width);
        // The extra cursors blink with the primary one.
        for (const text::TextCursor& cursor : extraCursors_) {
            Point topLeft;
            float height = 0.0f;
            layoutEngine_.hitTestPosition(text::TextPosition(cursor.caret), topLeft, height);
            if (height > 0.0f) {
                caret_.draw(ctx, Point(topLeft.x, topLeft.y - scrollOffsetY_), height, width);
            }
        }
    }

    void TextController::drawWhitespace(BLContext& ctx, float visibleHeight) const {
        if (!showsWhitespace_) {
            return;
        }
        const std::vector<text::WhitespaceMark> marks = layoutEngine_.whitespaceMarks(scrollOffsetY_, scrollOffsetY_ + visibleHeight);
        if (marks.empty()) {
            return;
        }
        const BLRgba32 color = UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32();
        const Font labelFont(resolvedFont().name(), resolvedFont().size() * 0.55f);
        BLFont* labelBlFont = labelFont.blFont();
        const float labelAscent = labelFont.measureText("C").ascent;

        ctx.save();
        ctx.translate(0.0f, -scrollOffsetY_);
        ctx.set_fill_style(color);
        ctx.set_stroke_style(color);
        ctx.set_stroke_width(1.0);
        for (const text::WhitespaceMark& mark : marks) {
            const Rect& r = mark.rect;
            const double midY = r.top() + r.height() * 0.5;
            switch (mark.kind) {
                case text::WhitespaceKind::Space:
                    ctx.fill_circle(r.left() + r.width() * 0.5, midY, 1.2);
                    break;
                case text::WhitespaceKind::Tab: {
                    const double left = r.left() + 2.0;
                    const double right = r.left() + r.width() - 2.0;
                    if (right > left) {
                        ctx.stroke_line(left, midY, right, midY);
                        ctx.stroke_line(right - 3.0, midY - 3.0, right, midY);
                        ctx.stroke_line(right - 3.0, midY + 3.0, right, midY);
                    }
                    break;
                }
                default: {
                    // Line endings (and a stray CR): a small boxed label.
                    const char* label = mark.kind == text::WhitespaceKind::CarriageReturnLineFeed ? "CRLF"
                        : mark.kind == text::WhitespaceKind::LineFeed ? "LF" : "CR";
                    if (labelBlFont == nullptr) {
                        break;
                    }
                    const float width = labelFont.measureText(label).width;
                    const double boxLeft = std::floor(r.left() + 3.0) + 0.5;
                    const double boxHeight = labelAscent + 3.0;
                    const double boxTop = std::floor(midY - boxHeight * 0.5) + 0.5;
                    ctx.stroke_round_rect(boxLeft, boxTop, width + 4.0, boxHeight, 2.0);
                    fillText(ctx, pixelSnappedText(ctx, BLPoint(boxLeft + 2.0, boxTop + 1.5 + labelAscent)), *labelBlFont, label);
                    break;
                }
            }
        }
        ctx.restore();
    }

    void TextController::setOverwriteMode(bool overwrite) {
        if (overwriteMode_ != overwrite) {
            overwriteMode_ = overwrite;
            control_.style().markDirty();
            onEditStateChanged(*this);
        }
    }

    void TextController::adjustRunsForEdit(std::size_t start, std::size_t removed, std::size_t inserted) {
        const text::TextEdit edit{ start, removed, inserted };
        colorRuns_.edit(edit);
        fontRuns_.edit(edit);
        decorations_.edit(edit);
        // An annotation is a point, not a range: it moves with the text and is never dropped.
        for (text::LineAnnotation& annotation : lineAnnotations_) {
            annotation.offset = edit.moved(annotation.offset);
        }
        lineNote_.offset = edit.moved(lineNote_.offset);
        // Extra cursors move with someone else's edit the same way (editAtCursors() places them itself).
        if (!editingAtCursors_ && !extraCursors_.empty()) {
            for (text::TextCursor& cursor : extraCursors_) {
                cursor.anchor = edit.moved(cursor.anchor);
                cursor.caret = edit.moved(cursor.caret);
            }
        }
        onRunsAdjusted(*this, start, removed, inserted);
    }

    text::TextRange TextController::visibleText(float visibleHeight) const {
        if (layoutEngine_.lineCount() == 0) {
            return text::TextRange(0, 0);
        }
        const std::size_t last = layoutEngine_.lineAtY(scrollOffsetY_ + visibleHeight);
        const std::size_t from = layoutEngine_.lineStart(layoutEngine_.lineAtY(scrollOffsetY_));
        return text::TextRange(from, layoutEngine_.lineStart(last) + layoutEngine_.lineLength(last) + 1 - from);
    }

    std::vector<text::TextColorRun> TextController::visibleColorRuns(float visibleHeight) const {
        const text::TextRange visible = visibleText(visibleHeight);
        return colorRuns_.touching(visible.start(), visible.end());
    }

    bool TextController::replaceFontRuns(std::size_t from, std::size_t to, const std::vector<text::TextFontRun>& runs) {
        if (fontRuns_.touching(from, to) == runs) {
            return false;
        }
        fontRuns_.replace(from, to, runs);
        control_.style().markDirty();
        return true;
    }

    SyncReturn TextController::handleModelAfterChar(text::TextModel& /*sender*/, size_t offset, char16_t /*ch*/, text::CharChangeKind kind) {
        if (kind == text::CharChangeKind::Inserted) {
            adjustRunsForEdit(offset, 0, 1);
        } else {
            adjustRunsForEdit(offset, 1, 0);
        }
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleModelAfterRangeChanged(text::TextModel& /*sender*/, const text::TextRange& range, const std::u16string& replacement) {
        adjustRunsForEdit(range.start(), range.length(), replacement.size());
        // The whole text replaced (setText()): the cursors meant the old text.
        if (!editingAtCursors_ && range.start() == 0 && range.length() > 0 && model().length() == replacement.size()) {
            clearExtraCursors();
        }
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleCaretPositionChanged(text::Caret& /*sender*/) {
        onEditStateChanged(*this);
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleSelectionChanged(text::TextSelection& /*sender*/, const text::TextRange& /*range*/) {
        if (!selection_.isEmpty() && control_.isFocused() && !traits_.isSecureTextEntry() &&
            ClipboardManager::hasPrimarySelection()) {
            ClipboardManager::setPrimaryText(model().storage().substring(selection_.ranges()[0]), &control_);
        }
        onEditStateChanged(*this);
        return SyncReturn::Handled;
    }

    void TextController::clearSelection() {
        selectionAnchor_ = text::TextPosition();
        selection_.clear();
    }

    std::u16string TextController::copiedText(const text::TextRange& range) {
        std::u16string copied = model().storage().substring(range);
        onCopying.syncCallFirst(*this, range, copied);
        return copied;
    }

    bool TextController::copy() {
        if (traits_.isSecureTextEntry()) {
            return false;
        }
        if (!extraCursors_.empty()) {
            // Every cursor's selection, in document order, one per line.
            std::vector<text::TextCursor> all = cursors();
            std::sort(all.begin(), all.end(), [](const text::TextCursor& a, const text::TextCursor& b) { return a.start() < b.start(); });
            std::u16string joined;
            bool any = false;
            for (const text::TextCursor& cursor : all) {
                if (cursor.hasSelection()) {
                    joined += any ? u"\n" : u"";
                    joined += copiedText(text::TextRange(cursor.start(), cursor.end() - cursor.start()));
                    any = true;
                }
            }
            return any && ClipboardManager::setText(joined, &control_);
        }
        if (selection_.isEmpty()) {
            return false;
        }
        const std::u16string copied = copiedText(selection_.ranges()[0]);
        return !copied.empty() && ClipboardManager::setText(copied, &control_);
    }

    bool TextController::cut() {
        if (traits_.isReadOnly() || !copy()) {
            return false;
        }
        if (!extraCursors_.empty()) {
            return editAtCursors([](const text::TextCursor& c, std::size_t) {
                return CursorEdit{ text::TextRange(c.start(), c.end() - c.start()), std::u16string(), 0 };
            });
        }
        const text::TextRange range = selection_.ranges()[0];
        clearSelection();
        model().remove(range);
        moveCaret(range.start(), false);
        return true;
    }

    bool TextController::paste() {
        std::u16string pasted;
        if (traits_.isReadOnly() || !ClipboardManager::getText(pasted) || pasted.empty()) {
            return false;
        }
        return insertPasted(std::move(pasted));
    }

    bool TextController::pastePrimaryAt(const Point& pt) {
        std::u16string pasted;
        if (traits_.isReadOnly() || !ClipboardManager::getPrimaryText(pasted) || pasted.empty()) {
            return false;
        }
        ensureLayoutUpToDate();   // (a control never painted has none yet)
        const text::TextPosition hitPos = layoutEngine_.hitTestPoint(toLayoutSpace(pt));
        if (!hitPos.isValid()) {
            return false;
        }
        moveCaret(hitPos.offset(), false);   // no selection: the text goes in at the click, replacing nothing
        return insertPasted(std::move(pasted));
    }

    bool TextController::insertPasted(std::u16string pasted) {
        if (!multiline_) {
            std::u16string flat;
            for (std::size_t i = 0; i < pasted.size(); ++i) {
                if (pasted[i] == u'\r' && i + 1 < pasted.size() && pasted[i + 1] == u'\n') {
                    ++i;   // "\r\n" is one break
                }
                flat += (pasted[i] == u'\r' || pasted[i] == u'\n') ? u' ' : pasted[i];
            }
            pasted = std::move(flat);
        }
        if (!extraCursors_.empty()) {
            // As many lines as cursors (what a multi-cursor copy puts there): one line each, in document
            // order. Otherwise the whole text at every cursor.
            std::vector<std::u16string> lines;
            std::size_t from = 0;
            for (std::size_t i = 0; i <= pasted.size(); ++i) {
                if (i == pasted.size() || pasted[i] == u'\n' || pasted[i] == u'\r') {
                    lines.push_back(pasted.substr(from, i - from));
                    if (i + 1 < pasted.size() && pasted[i] == u'\r' && pasted[i + 1] == u'\n') {
                        ++i;
                    }
                    from = i + 1;
                }
            }
            if (lines.size() > 1 && lines.back().empty()) {
                lines.pop_back();   // a trailing line break ends the last line, it doesn't start one
            }
            const bool perCursor = lines.size() == extraCursors_.size() + 1;
            return editAtCursors([&](const text::TextCursor& c, std::size_t index) {
                const std::u16string& text = perCursor ? lines[index] : pasted;
                return CursorEdit{ text::TextRange(c.start(), c.end() - c.start()), text, text.size() };
            });
        }
        const text::PieceTree before = model().snapshot();
        std::size_t caretAt;
        if (!selection_.isEmpty()) {
            const text::TextRange range = selection_.ranges()[0];
            clearSelection();
            model().replace(range, pasted);
            caretAt = range.start() + pasted.size();
        } else {
            const std::size_t at = caret_.position().isValid() ? caret_.position().offset() : model().length();
            model().insert(at, pasted);
            caretAt = at + pasted.size();
        }
        if (model().snapshot().sameAs(before)) {
            return false;   // a listener vetoed it (read-only, max length)
        }
        moveCaret(caretAt, false);
        return true;
    }

    bool TextController::undo() {
        text::TextRange affected;
        if (!model().undo(&affected)) {
            return false;
        }
        clearExtraCursors();
        moveCaret(affected.end(), false);
        return true;
    }

    bool TextController::redo() {
        text::TextRange affected;
        if (!model().redo(&affected)) {
            return false;
        }
        clearExtraCursors();
        moveCaret(affected.end(), false);
        return true;
    }

    void TextController::moveCaret(size_t newOffset, bool extendSelection, bool resetPreferredColumn) {
        model().breakCoalescing();   // moving away ends a typing run
        nextMatchWholeWord_ = false;
        if (resetPreferredColumn) {
            hasPreferredColumnX_ = false;
        }
        if (extendSelection) {
            if (!selectionAnchor_.isValid()) {
                selectionAnchor_ = caret_.position();
            }
            size_t anchorOffset = selectionAnchor_.offset();
            size_t start = (anchorOffset < newOffset) ? anchorOffset : newOffset;
            size_t length = (anchorOffset < newOffset) ? (newOffset - anchorOffset) : (anchorOffset - newOffset);
            if (length > 0) {
                selection_.setRange(text::TextRange(start, length));
            } else {
                selection_.clear();
            }
        } else {
            clearSelection();
        }
        // setPosition() already resets the blink phase to solid/visible
        // internally - markDirty() is what actually gets that (and any
        // selection_ change above) onto screen immediately rather than
        // waiting for the next blink tick (see handleGotFocus()'s own
        // comment on why this is needed).
        caret_.setPosition(text::TextPosition(newOffset));
        control_.style().markDirty();
    }

    void TextController::moveCaretVertically(bool up, bool extendSelection, std::size_t rows) {
        Point currentTopLeft;
        float currentHeight = 0.0f;
        layoutEngine_.hitTestPosition(caret_.position(), currentTopLeft, currentHeight);
        if (currentHeight <= 0.0f) {
            // No layout built yet, or an invalid caret position - nothing
            // sensible to navigate from.
            return;
        }

        float targetX = hasPreferredColumnX_ ? preferredColumnX_ : currentTopLeft.x;
        // The middle of the line that many rows above/below (currentTopLeft.y
        // is the *top* of the current line).
        const float distance = currentHeight * static_cast<float>(rows);
        float targetY = currentTopLeft.y + currentHeight * 0.5f + (up ? -distance : distance);

        text::TextPosition hitPos = layoutEngine_.hitTestPoint(Point(targetX, targetY));
        if (!hitPos.isValid()) {
            // Already on the first/last line - nothing above/below to
            // move to (also where a genuinely single-line TextField
            // always ends up, making this a harmless no-op there).
            return;
        }

        if (!hasPreferredColumnX_) {
            preferredColumnX_ = targetX;
            hasPreferredColumnX_ = true;
        }
        moveCaret(hitPos.offset(), extendSelection, false);
    }

    void TextController::movePage(bool up, bool extendSelection) {
        ensureLayoutUpToDate();
        const Rect caret = caretDocumentRect();
        const float viewHeight = textArea().height();
        if (caret.height() <= 0.0f || viewHeight <= 0.0f) {
            return;
        }
        const std::size_t visibleRows = static_cast<std::size_t>(viewHeight / caret.height());
        const std::size_t rows = visibleRows > 2 ? visibleRows - 1 : 1;
        if (caret.top() >= scrollOffsetY_ && caret.bottom() <= scrollOffsetY_ + viewHeight) {
            const float distance = caret.height() * static_cast<float>(rows);
            control_.onRequestScrollIntoView(control_,
                Rect(scrollOffsetX_, scrollOffsetY_ + (up ? -distance : distance), 1.0f, control_.bounds().height()));
        }
        // else: painting brings the caret into view
        if (extraCursors_.empty()) {
            moveCaretVertically(up, extendSelection, rows);
        } else {
            moveCursors([this, up, rows](std::size_t offset) { return verticalTarget(offset, up, rows); }, extendSelection);
        }
    }

    // ---- multi-cursor editing ----

    text::TextCursor TextController::primaryCursor() const {
        const std::size_t length = model().length();
        std::size_t caret = caret_.position().isValid() ? caret_.position().offset() : length;
        caret = caret < length ? caret : length;
        text::TextCursor cursor{ caret, caret };
        if (!selection_.isEmpty()) {
            const text::TextRange range = selection_.ranges()[0];
            cursor.anchor = caret == range.start() ? range.end() : range.start();
        }
        return cursor;
    }

    std::vector<text::TextCursor> TextController::cursors() const {
        std::vector<text::TextCursor> all;
        all.reserve(extraCursors_.size() + 1);
        all.push_back(primaryCursor());
        all.insert(all.end(), extraCursors_.begin(), extraCursors_.end());
        return all;
    }

    void TextController::setCursors(const std::vector<text::TextCursor>& cursors) {
        if (cursors.empty()) {
            clearExtraCursors();
            return;
        }
        applyCursors(cursors, 0);
    }

    void TextController::clearExtraCursors() {
        if (extraCursors_.empty()) {
            return;
        }
        extraCursors_.clear();
        control_.style().markDirty();
    }

    void TextController::applyCursors(std::vector<text::TextCursor> list, std::size_t primary) {
        if (list.empty()) {
            return;
        }
        const std::size_t length = model().length();
        struct Item {
            text::TextCursor cursor;
            bool primary;
        };
        std::vector<Item> items;
        items.reserve(list.size());
        for (std::size_t i = 0; i < list.size(); ++i) {
            text::TextCursor c = list[i];
            c.anchor = c.anchor < length ? c.anchor : length;
            c.caret = c.caret < length ? c.caret : length;
            items.push_back({ c, i == primary });
        }
        std::stable_sort(items.begin(), items.end(), [](const Item& a, const Item& b) {
            return a.cursor.start() != b.cursor.start() ? a.cursor.start() < b.cursor.start() : a.cursor.end() < b.cursor.end();
        });
        // Overlapping cursors, or two carets on one spot, become one.
        std::vector<Item> merged;
        for (const Item& item : items) {
            if (!merged.empty()) {
                Item& last = merged.back();
                const bool overlaps = item.cursor.start() < last.cursor.end()
                    || (item.cursor.start() == last.cursor.start() && item.cursor.end() == last.cursor.end());
                if (overlaps) {
                    const std::size_t start = last.cursor.start();
                    const std::size_t end = item.cursor.end() > last.cursor.end() ? item.cursor.end() : last.cursor.end();
                    const bool forward = last.cursor.caret >= last.cursor.anchor;
                    last.cursor = forward ? text::TextCursor{ start, end } : text::TextCursor{ end, start };
                    last.primary = last.primary || item.primary;
                    continue;
                }
            }
            merged.push_back(item);
        }
        std::size_t primaryAt = 0;
        for (std::size_t i = 0; i < merged.size(); ++i) {
            if (merged[i].primary) {
                primaryAt = i;
                break;
            }
        }
        const text::TextCursor& p = merged[primaryAt].cursor;
        if (p.hasSelection()) {
            selectionAnchor_ = text::TextPosition(p.anchor);
            selection_.setRange(text::TextRange(p.start(), p.end() - p.start()));
        } else {
            clearSelection();
        }
        caret_.setPosition(text::TextPosition(p.caret));
        extraCursors_.clear();
        for (std::size_t i = 0; i < merged.size(); ++i) {
            if (i != primaryAt) {
                extraCursors_.push_back(merged[i].cursor);
            }
        }
        control_.style().markDirty();
    }

    bool TextController::editAtCursors(const std::function<CursorEdit(const text::TextCursor&, std::size_t)>& makeEdit) {
        if (traits_.isReadOnly()) {
            return false;
        }
        std::vector<text::TextCursor> all = cursors();
        const text::TextCursor primary = all.front();
        std::stable_sort(all.begin(), all.end(), [](const text::TextCursor& a, const text::TextCursor& b) { return a.start() < b.start(); });
        std::size_t primaryAt = 0;
        for (std::size_t i = 0; i < all.size(); ++i) {
            if (all[i] == primary) {
                primaryAt = i;
                break;
            }
        }
        const std::size_t length = model().length();
        std::vector<CursorEdit> edits;
        std::vector<bool> applies;
        edits.reserve(all.size());
        std::size_t lastEnd = 0;
        for (std::size_t index = 0; index < all.size(); ++index) {
            CursorEdit edit = makeEdit(all[index], index);
            const std::size_t start = edit.range.start() < length ? edit.range.start() : length;
            const std::size_t end = edit.range.end() < length ? edit.range.end() : length;
            edit.range = text::TextRange(start, end - start);
            applies.push_back(edits.empty() || start >= lastEnd);   // one reaching into the edit before it is dropped
            if (applies.back()) {
                lastEnd = end;
            }
            edits.push_back(std::move(edit));
        }

        model().breakCoalescing();
        model().beginGroup();
        editingAtCursors_ = true;
        for (std::size_t i = edits.size(); i-- > 0;) {   // last first: the earlier offsets stay put
            const CursorEdit& edit = edits[i];
            if (!applies[i]) {
                continue;
            }
            if (edit.range.length() == 0 && !edit.text.empty()) {
                model().insert(edit.range.start(), edit.text);
            } else if (edit.range.length() > 0 && edit.text.empty()) {
                model().remove(edit.range);
            } else if (edit.range.length() > 0) {
                model().replace(edit.range, edit.text);
            }
        }
        editingAtCursors_ = false;
        model().endGroup();
        model().breakCoalescing();

        std::vector<text::TextCursor> placed;
        placed.reserve(edits.size());
        std::ptrdiff_t shift = 0;
        for (std::size_t i = 0; i < edits.size(); ++i) {
            const CursorEdit& edit = edits[i];
            std::size_t at = 0;
            if (applies[i]) {
                at = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(edit.range.start()) + shift) + edit.caretInText;
                shift += static_cast<std::ptrdiff_t>(edit.text.size()) - static_cast<std::ptrdiff_t>(edit.range.length());
            } else {
                at = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(all[i].caret) + shift);   // merges with its neighbour
            }
            placed.push_back({ at, at });
        }
        applyCursors(std::move(placed), primaryAt);
        return true;
    }

    void TextController::moveCursors(const std::function<std::size_t(std::size_t)>& target, bool extend) {
        model().breakCoalescing();
        std::vector<text::TextCursor> all = cursors();
        for (text::TextCursor& cursor : all) {
            cursor.caret = target(cursor.caret);
            if (!extend) {
                cursor.anchor = cursor.caret;
            }
        }
        applyCursors(std::move(all), 0);
    }

    std::size_t TextController::verticalTarget(std::size_t offset, bool up, std::size_t rows) const {
        Point topLeft;
        float height = 0.0f;
        layoutEngine_.hitTestPosition(text::TextPosition(offset), topLeft, height);
        if (height <= 0.0f) {
            return offset;
        }
        const float distance = height * static_cast<float>(rows);
        const float y = topLeft.y + height * 0.5f + (up ? -distance : distance);
        const text::TextPosition hit = layoutEngine_.hitTestPoint(Point(topLeft.x, y));
        return hit.isValid() ? hit.offset() : offset;
    }

    SyncReturn TextController::handleKeyDownAtCursors(std::uint32_t keyMask, std::uint32_t VKeyCode) {
        const std::uint32_t modifiers = keyMask & (kmShift | kmCtrl | kmAlt);
        const bool extend = (keyMask & kmShift) != 0;
        const std::size_t length = model().length();
        auto removeOr = [](const text::TextCursor& cursor, text::TextRange otherwise) {
            return cursor.hasSelection() ? CursorEdit{ text::TextRange(cursor.start(), cursor.end() - cursor.start()), std::u16string(), 0 }
                                         : CursorEdit{ otherwise, std::u16string(), 0 };
        };
        switch (VKeyCode) {
            case vkEscape:
                clearExtraCursors();
                return SyncReturn::Handled;
            case vkBackSpace:
                editAtCursors([&](const text::TextCursor& c, std::size_t) {
                    return removeOr(c, c.caret > 0 ? text::TextRange(c.caret - 1, 1) : text::TextRange(0, 0));
                });
                return SyncReturn::Handled;
            case vkDelete:
                if (modifiers == kmShift) {
                    return cut() ? SyncReturn::Handled : SyncReturn::Ignored;
                }
                editAtCursors([&](const text::TextCursor& c, std::size_t) {
                    return removeOr(c, c.caret < length ? text::TextRange(c.caret, 1) : text::TextRange(c.caret, 0));
                });
                return SyncReturn::Handled;
            case vkReturn:
                if (!multiline_) {
                    return SyncReturn::Ignored;
                }
                editAtCursors([](const text::TextCursor& c, std::size_t) {
                    return CursorEdit{ text::TextRange(c.start(), c.end() - c.start()), u"\n", 1 };
                });
                return SyncReturn::Handled;
            case vkLeftArrow:
            case vkRightArrow: {
                const bool left = VKeyCode == vkLeftArrow;
                std::vector<text::TextCursor> all = cursors();
                for (text::TextCursor& c : all) {
                    if (!extend && c.hasSelection()) {
                        c.caret = left ? c.start() : c.end();   // a selection collapses to its edge
                    } else {
                        c.caret = left ? (c.caret > 0 ? c.caret - 1 : 0) : (c.caret < length ? c.caret + 1 : length);
                    }
                    if (!extend) {
                        c.anchor = c.caret;
                    }
                }
                model().breakCoalescing();
                applyCursors(std::move(all), 0);
                return SyncReturn::Handled;
            }
            case vkUpArrow:
            case vkDownArrow: {
                const bool up = VKeyCode == vkUpArrow;
                moveCursors([this, up](std::size_t offset) { return verticalTarget(offset, up); }, extend);
                return SyncReturn::Handled;
            }
            case vkHome:
            case vkEnd: {
                const bool home = VKeyCode == vkHome;
                const bool document = (keyMask & kmCtrl) != 0;
                moveCursors([this, home, document, length](std::size_t offset) {
                    if (document) {
                        return home ? std::size_t(0) : length;
                    }
                    const text::TextRange line = layoutEngine_.lineRange(text::TextPosition(offset));
                    return line.isValid() ? (home ? line.start() : line.end()) : offset;
                }, extend);
                return SyncReturn::Handled;
            }
            case vkLetterC:
            case vkLetterX:
            case vkLetterV:
                if (modifiers != kmCtrl) {
                    return SyncReturn::Ignored;
                }
                return (VKeyCode == vkLetterC ? copy() : VKeyCode == vkLetterX ? cut() : paste()) ? SyncReturn::Handled : SyncReturn::Ignored;
            case vkInsert:
                if (modifiers == kmCtrl) {
                    return copy() ? SyncReturn::Handled : SyncReturn::Ignored;
                }
                if (modifiers == kmShift) {
                    return paste() ? SyncReturn::Handled : SyncReturn::Ignored;
                }
                return SyncReturn::Ignored;
            default:
                return SyncReturn::Ignored;
        }
    }

    namespace {
        bool isTextEditingWordChar(char16_t ch) {
            return std::iswalnum(static_cast<wint_t>(ch)) != 0 || ch == u'_';
        }

        enum class CharacterKind { Space, Word, Other };

        CharacterKind characterKind(char32_t ch) {
            if (ch >= 0x10000) {
                return ch >= 0x1F000 && ch < 0x20000 ? CharacterKind::Other : CharacterKind::Word;   // emoji and symbols, or letters
            }
            if (std::iswspace(static_cast<wint_t>(ch)) != 0) {
                return CharacterKind::Space;
            }
            return std::iswalnum(static_cast<wint_t>(ch)) != 0 || ch == U'_' ? CharacterKind::Word : CharacterKind::Other;
        }

        // Half a surrogate pair is no character: empty.
        std::u16string codePointToUtf16(int ch) {
            if (ch < 0 || ch > 0x10FFFF || (ch >= 0xD800 && ch <= 0xDFFF)) {
                return std::u16string();
            }
            if (ch < 0x10000) {
                return std::u16string(1, static_cast<char16_t>(ch));
            }
            const int offset = ch - 0x10000;
            return { static_cast<char16_t>(0xD800 + (offset >> 10)), static_cast<char16_t>(0xDC00 + (offset & 0x3FF)) };
        }

        // An emoji, a character shown as one (variation selector 16) or a keycap.
        bool isEmojiCodePoint(char32_t ch) {
            return (ch >= 0x1F000 && ch < 0x20000) || ch == 0xFE0F || ch == 0x20E3;
        }
    }

    std::size_t TextController::wordBoundary(std::size_t from, bool forward) {
        const text::TextStorage& chars = model().storage();
        // A password has no words to step over.
        if (traits_.isSecureTextEntry()) {
            return forward ? chars.length() : 0;
        }
        std::size_t at = from;
        if (forward) {
            while (at < chars.length() && !isTextEditingWordChar(chars.at(at))) ++at;
            while (at < chars.length() && isTextEditingWordChar(chars.at(at))) ++at;
        } else {
            while (at > 0 && !isTextEditingWordChar(chars.at(at - 1))) --at;
            while (at > 0 && isTextEditingWordChar(chars.at(at - 1))) --at;
        }
        return at;
    }

    void TextController::handleEditKey(detail::TextEditKey edit, bool extend) {
        using detail::TextEditKey;
        const text::TextStorage& chars = model().storage();
        const std::size_t length = chars.length();
        const std::size_t at = caret_.position().isValid() ? caret_.position().offset() : 0;

        const auto lineStart = [&] {
            const text::TextRange line = layoutEngine_.lineRange(caret_.position());
            return line.isValid() ? line.start() : 0;
        };

        std::size_t target = at;
        switch (edit) {
            case TextEditKey::WordLeft:
            case TextEditKey::DeleteWordBackward: target = wordBoundary(at, false); break;
            case TextEditKey::WordRight:
            case TextEditKey::DeleteWordForward: target = wordBoundary(at, true); break;
            case TextEditKey::LineStart:
            case TextEditKey::DeleteToLineStart: target = lineStart(); break;
            case TextEditKey::LineEnd: {
                const text::TextRange line = layoutEngine_.lineRange(caret_.position());
                target = line.isValid() ? line.end() : length;
                break;
            }
            // Already at the paragraph's edge: on to the next one's.
            case TextEditKey::ParagraphStart:
                target = at > 0 ? at - 1 : 0;
                while (target > 0 && chars.at(target - 1) != u'\n') --target;
                break;
            case TextEditKey::ParagraphEnd:
                target = at < length ? at + 1 : length;
                while (target < length && chars.at(target) != u'\n') ++target;
                break;
            case TextEditKey::ThisParagraphStart:
                while (target > 0 && chars.at(target - 1) != u'\n') --target;
                break;
            case TextEditKey::ThisParagraphEnd:
            case TextEditKey::DeleteToParagraphEnd:
                while (target < length && chars.at(target) != u'\n' && chars.at(target) != u'\r') ++target;
                // Nothing left to delete on this line: take the line break.
                if (edit == TextEditKey::DeleteToParagraphEnd && target == at && at < length) {
                    target += chars.at(at) == u'\r' && chars.at(at + 1) == u'\n' ? 2 : 1;
                }
                break;
            case TextEditKey::DocumentStart: target = 0; break;
            case TextEditKey::DocumentEnd: target = length; break;
            case TextEditKey::None: return;
        }

        if (edit < TextEditKey::DeleteWordBackward) {
            moveCaret(target, extend);
            return;
        }

        // A deletion takes the selection if there is one.
        text::TextRange range(std::min(at, target), std::max(at, target) - std::min(at, target));
        if (!selection_.isEmpty()) {
            range = selection_.ranges()[0];
            clearSelection();
        }
        if (range.length() > 0) {
            model().remove(range);
            if (model().length() != length) {   // a read-only field refuses
                caret_.setPosition(text::TextPosition(range.start()));
            }
        }
    }

    std::size_t TextController::nextCharacter(std::size_t offset) {
        ensureLayoutUpToDate();
        return layoutEngine_.nextCluster(model().storage(), offset);
    }

    std::size_t TextController::previousCharacter(std::size_t offset) {
        ensureLayoutUpToDate();
        return layoutEngine_.previousCluster(model().storage(), offset);
    }

    std::size_t TextController::nextWord(std::size_t offset) {
        ensureLayoutUpToDate();
        const text::TextStorage& chars = model().storage();
        const std::size_t length = chars.length();
        // A password has no words to step over.
        if (offset >= length || traits_.isSecureTextEntry()) {
            return length;
        }
        const CharacterKind kind = characterKind(text::codePointAt(chars, offset));
        while (offset < length && kind != CharacterKind::Space && characterKind(text::codePointAt(chars, offset)) == kind) {
            offset = layoutEngine_.nextCluster(chars, offset);
        }
        while (offset < length && characterKind(text::codePointAt(chars, offset)) == CharacterKind::Space) {
            offset = layoutEngine_.nextCluster(chars, offset);
        }
        return offset;
    }

    std::size_t TextController::previousWord(std::size_t offset) {
        ensureLayoutUpToDate();
        const text::TextStorage& chars = model().storage();
        if (traits_.isSecureTextEntry()) {
            return 0;
        }
        std::size_t before = layoutEngine_.previousCluster(chars, offset);
        while (before > 0 && characterKind(text::codePointAt(chars, before)) == CharacterKind::Space) {
            before = layoutEngine_.previousCluster(chars, before);
        }
        if (chars.empty()) {
            return 0;
        }
        const CharacterKind kind = characterKind(text::codePointAt(chars, before));
        while (before > 0) {
            const std::size_t earlier = layoutEngine_.previousCluster(chars, before);
            if (characterKind(text::codePointAt(chars, earlier)) != kind) {
                break;
            }
            before = earlier;
        }
        return before;
    }

    std::size_t TextController::backspaceStart(std::size_t offset) {
        const text::TextStorage& chars = model().storage();
        const std::size_t start = previousCharacter(offset);
        for (std::size_t at = start; at < offset; at = text::nextCodePoint(chars, at)) {
            if (isEmojiCodePoint(text::codePointAt(chars, at))) {
                return start;
            }
        }
        const std::size_t last = text::previousCodePoint(chars, offset);
        return start < last && chars.at(start) != u'\r' ? last : start;
    }

    void TextController::selectWordAt(const Point& localPt) {
        nextMatchWholeWord_ = false;
        text::TextPosition hitPos = layoutEngine_.hitTestPoint(toLayoutSpace(localPt));
        if (!hitPos.isValid()) {
            return;
        }

        const text::TextStorage& chars = model().storage();
        if (chars.empty()) {
            clearSelection();
            caret_.setPosition(text::TextPosition(0));
            control_.style().markDirty();
            return;
        }

        size_t offset = (hitPos.offset() < chars.length()) ? hitPos.offset() : previousCharacter(chars.length());
        const auto isWord = [&chars](size_t at) { return characterKind(text::codePointAt(chars, at)) == CharacterKind::Word; };
        if (!isWord(offset)) {
            clearSelection();
            caret_.setPosition(hitPos);
            control_.style().markDirty();
            return;
        }

        size_t start = offset;
        while (start > 0 && isWord(previousCharacter(start))) {
            start = previousCharacter(start);
        }
        size_t end = offset;
        while (end < chars.length() && isWord(end)) {
            end = nextCharacter(end);
        }

        selectionAnchor_ = text::TextPosition(start);
        selection_.setRange(text::TextRange(start, end - start));
        caret_.setPosition(text::TextPosition(end));
        control_.style().markDirty();
    }

    void TextController::selectAll() {
        clearExtraCursors();
        size_t length = model().length();
        if (length == 0) {
            clearSelection();
            caret_.setPosition(text::TextPosition(0));
        } else {
            selectionAnchor_ = text::TextPosition(0);
            selection_.setRange(text::TextRange(0, length));
            caret_.setPosition(text::TextPosition(length));
        }
        nextMatchWholeWord_ = false;
        control_.style().markDirty();
    }

    bool TextController::addCursorAtNextMatch() {
        const text::TextStorage& chars = model().storage();
        const std::size_t length = chars.length();
        const text::TextCursor primary = primaryCursor();
        if (!primary.hasSelection()) {
            // The first press selects the word at the caret.
            std::size_t start = primary.caret;
            std::size_t end = primary.caret;
            while (start > 0 && isTextEditingWordChar(chars.at(start - 1))) {
                --start;
            }
            while (end < length && isTextEditingWordChar(chars.at(end))) {
                ++end;
            }
            if (start == end) {
                return false;
            }
            std::vector<text::TextCursor> all = cursors();
            all[0] = text::TextCursor{ start, end };
            applyCursors(std::move(all), 0);
            nextMatchWholeWord_ = true;
            return true;
        }

        const std::u16string text = model().text();
        const std::size_t size = primary.end() - primary.start();
        const std::u16string needle = text.substr(primary.start(), size);
        const std::vector<text::TextCursor> all = cursors();
        auto usable = [&](std::size_t at) {
            if (nextMatchWholeWord_ && ((at > 0 && isTextEditingWordChar(text[at - 1]))
                    || (at + size < text.size() && isTextEditingWordChar(text[at + size])))) {
                return false;
            }
            for (const text::TextCursor& cursor : all) {
                if (at < cursor.end() && at + size > cursor.start()) {
                    return false;   // already has a cursor
                }
            }
            return true;
        };
        // After the primary, then from the top (wrapping).
        std::size_t found = std::u16string::npos;
        for (std::size_t at = text.find(needle, primary.end()); at != std::u16string::npos; at = text.find(needle, at + 1)) {
            if (usable(at)) {
                found = at;
                break;
            }
        }
        if (found == std::u16string::npos) {
            for (std::size_t at = text.find(needle); at != std::u16string::npos && at < primary.start(); at = text.find(needle, at + 1)) {
                if (usable(at)) {
                    found = at;
                    break;
                }
            }
        }
        if (found == std::u16string::npos) {
            return false;
        }
        const bool wholeWord = nextMatchWholeWord_;
        std::vector<text::TextCursor> next = all;
        next.insert(next.begin(), text::TextCursor{ found, found + size });   // the new one is the primary: the view goes there
        applyCursors(std::move(next), 0);
        nextMatchWholeWord_ = wholeWord;
        return true;
    }

    void TextController::toggleCursorAt(std::size_t offset) {
        const std::size_t length = model().length();
        offset = offset < length ? offset : length;
        std::vector<text::TextCursor> all = cursors();
        for (std::size_t i = 1; i < all.size(); ++i) {
            if (all[i].caret == offset && !all[i].hasSelection()) {
                all.erase(all.begin() + static_cast<std::ptrdiff_t>(i));
                applyCursors(std::move(all), 0);
                return;
            }
        }
        if (all[0].caret == offset && !all[0].hasSelection()) {
            return;   // the primary is already there
        }
        model().breakCoalescing();
        all.insert(all.begin(), text::TextCursor{ offset, offset });
        applyCursors(std::move(all), 0);
    }

    SyncReturn TextController::handleMouseDown(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        if ((btnMask & mbmMiddleButton) != 0 && ClipboardManager::hasPrimarySelection()) {
            pastePrimaryAt(pt);
            return SyncReturn::Handled;
        }
        const std::size_t annotation = annotationAt(pt);
        if (annotation != npos) {
            onAnnotationClicked(*this, annotation);
            return SyncReturn::Handled;
        }
        text::TextPosition hitPos = layoutEngine_.hitTestPoint(toLayoutSpace(pt));
        if (!hitPos.isValid()) {
            return SyncReturn::Ignored;
        }
        // A right press inside the selection keeps it, for a context menu to act on.
        if ((btnMask & mbmRightButton) != 0) {
            for (const text::TextRange& range : selection_.ranges()) {
                if (range.length() > 0 && hitPos.offset() >= range.start() && hitPos.offset() <= range.end()) {
                    return SyncReturn::Ignored;
                }
            }
        }
        // Alt+click / Ctrl+Alt+click: add (or take away) a cursor.
        if (multiline_ && (keyMask & kmAlt) != 0 && (keyMask & kmShift) == 0) {
            toggleCursorAt(hitPos.offset());
            return SyncReturn::Handled;
        }
        clearExtraCursors();   // a click is back to one cursor

        // Windows has no triple-click message - handleMouseDblClick()
        // (below) already covers click 2 of a rapid sequence, so a plain
        // handleMouseDown landing within the system double-click time/
        // distance window right after that is click 3. Same timing/
        // distance Windows' own double-click detection itself uses
        // (::GetDoubleClickTime()/SM_CXDOUBLECLK/SM_CYDOUBLECLK).
        auto now = std::chrono::steady_clock::now();
        bool withinMultiClickWindow = clickCount_ > 0
            && (now - lastClickTime_) <= std::chrono::milliseconds(detail::doubleClickMilliseconds())
            && std::abs(pt.x - lastClickPos_.x) <= detail::doubleClickSlopX()
            && std::abs(pt.y - lastClickPos_.y) <= detail::doubleClickSlopY();

        lastClickTime_ = now;
        lastClickPos_ = pt;

        if (withinMultiClickWindow && clickCount_ == 2) {
            // Reset immediately (rather than letting it climb further) so
            // a 4th rapid click starts a fresh sequence instead of
            // chaining past "select everything".
            clickCount_ = 0;
            selectAll();
            return SyncReturn::Handled;
        }

        clickCount_ = 1;
        dragging_ = true;
        moveCaret(hitPos.offset(), false);
        // moveCaret(..., false) just went through clearSelection(), which
        // resets selectionAnchor_ - re-set it now so a subsequent drag
        // (handleMouseMove(), below) has a fixed anchor to extend from.
        selectionAnchor_ = hitPos;
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleMouseMove(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        if (!dragging_) {
            const std::size_t annotation = annotationAt(pt);
            if (annotation != hoveredAnnotation_) {
                hoveredAnnotation_ = annotation;
                onAnnotationHovered(*this, annotation);
            }
            return SyncReturn::Ignored;
        }
        text::TextPosition hitPos = layoutEngine_.hitTestPoint(toLayoutSpace(pt));
        if (!hitPos.isValid()) {
            return SyncReturn::Ignored;
        }
        moveCaret(hitPos.offset(), true);
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleMouseLeft(const Point& /*pt*/, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (hoveredAnnotation_ != npos) {
            hoveredAnnotation_ = npos;
            onAnnotationHovered(*this, npos);
        }
        return SyncReturn::Ignored;
    }

    SyncReturn TextController::handleMouseUp(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        bool wasDragging = dragging_;
        dragging_ = false;
        return wasDragging ? SyncReturn::Handled : SyncReturn::Ignored;
    }

    SyncReturn TextController::handleMouseDblClick(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        clickCount_ = 2;
        lastClickTime_ = std::chrono::steady_clock::now();
        lastClickPos_ = pt;
        dragging_ = false;
        clearExtraCursors();
        selectWordAt(pt);
        return SyncReturn::Handled;
    }

    namespace {

        // A right-to-left letter (Hebrew, Arabic, Syriac, Thaana, N'Ko, Samaritan, their presentation forms, the
        // right-to-left scripts above U+FFFF) or a right-to-left mark or embedding.
        bool isRightToLeftUnit(char16_t c) {
            return (c >= 0x0590 && c <= 0x08FF) || (c >= 0xFB1D && c <= 0xFDFF) || (c >= 0xFE70 && c <= 0xFEFF) ||
                   c == 0xD802 || c == 0xD803 || c == 0xD83A || c == 0xD83B ||
                   c == 0x200F || c == 0x202B || c == 0x202E || c == 0x2067;
        }

        constexpr std::size_t kLogicalStep = static_cast<std::size_t>(-1);

        // Where Left or Right moves the caret from offset in a row that has right-to-left text in it: to the caret stop
        // nearest on screen in that direction, so the caret goes the way the arrow points whichever way the text runs.
        // Two stops at the same place (where runs of each direction meet) are told apart by which is logically nearer.
        // Past the row's left or right end, the logically next or previous line. kLogicalStep where the row is all
        // left-to-right, or there is no layout: then the caret steps in text order, as it always has.
        std::size_t visualCaretStop(const text::TextLayoutEngine& layout, const text::TextStorage& storage,
                std::size_t offset, bool right) {
            const text::TextRange row = layout.lineRange(text::TextPosition(offset));
            if (!row.isValid()) {
                return kLogicalStep;
            }
            const std::size_t rowEnd = std::min(row.start() + row.length(), storage.length());
            bool mixed = false;
            for (std::size_t i = row.start(); i < rowEnd && !mixed; ++i) {
                mixed = isRightToLeftUnit(storage.at(i));
            }
            if (!mixed) {
                return kLogicalStep;
            }

            const auto xOf = [&](std::size_t at, float* y = nullptr) {
                Point topLeft;
                float height = 0.0f;
                layout.hitTestPosition(text::TextPosition(at), topLeft, height);
                if (y) { *y = topLeft.y; }
                return topLeft.x;
            };
            float rowY = 0.0f;
            const float from = xOf(offset, &rowY);
            constexpr float kSame = 0.01f;

            std::size_t best = kLogicalStep;
            float bestX = 0.0f;
            for (std::size_t at = row.start();; at = storage.nextCaretStop(at)) {
                float y = 0.0f;
                const float x = xOf(at, &y);
                // The end of a wrapped row is the start of the next one, drawn there.
                const bool onRow = std::fabs(y - rowY) < kSame;
                const bool ahead = right ? x > from + kSame : x < from - kSame;
                if (onRow && at != offset && ahead) {
                    const bool nearer = right ? x < bestX - kSame : x > bestX + kSame;
                    const bool tie = std::fabs(x - bestX) <= kSame;
                    const auto distance = [&](std::size_t a) { return a > offset ? a - offset : offset - a; };
                    if (best == kLogicalStep || nearer || (tie && distance(at) < distance(best))) {
                        best = at;
                        bestX = x;
                    }
                }
                if (at >= rowEnd) {
                    break;
                }
            }
            if (best != kLogicalStep) {
                return best;
            }

            // At the row's end on screen: on to the next or previous line, in the direction the row reads.
            const bool rowReadsRightToLeft = xOf(row.start()) > xOf(rowEnd) + kSame;
            if (right != rowReadsRightToLeft) {
                if (rowEnd < storage.length() && (storage.at(rowEnd) == u'\n' || storage.at(rowEnd) == u'\r')) {
                    return storage.nextCaretStop(rowEnd);
                }
                return rowEnd > offset ? rowEnd : offset;
            }
            return row.start() > 0 ? storage.previousCaretStop(row.start()) : offset;
        }

    }

    SyncReturn TextController::handleKeyPress(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
        const std::u16string typed = codePointToUtf16(keyCharVal);
        // Control characters (Backspace/Tab/Enter/Escape/etc.) arrive
        // here too via WM_CHAR - handleKeyDown() (VKeyCode-driven) is
        // where those are actually handled, not this insertion path.
        // A tab is typed like any character in a multi-line control - it only arrives at all when
        // the owner wantsTabKey() (RootView moves focus on Tab otherwise).
        if (typed.empty() || (keyCharVal < 0x20 && !(keyCharVal == u'\t' && multiline_)) || keyCharVal == 0x7F) {
            return SyncReturn::Ignored;
        }
        if (!extraCursors_.empty()) {
            editAtCursors([&typed](const text::TextCursor& c, std::size_t) {
                return CursorEdit{ text::TextRange(c.start(), c.end() - c.start()), typed, typed.size() };
            });
            return SyncReturn::Handled;
        }

        const text::PieceTree before = model().snapshot();
        size_t insertAt;
        if (!selection_.isEmpty()) {
            text::TextRange range = selection_.ranges()[0];
            clearSelection();
            model().replace(range, typed);
            insertAt = range.start();
        } else {
            insertAt = caret_.position().isValid() ? caret_.position().offset() : model().length();
            const text::TextStorage& storage = model().storage();
            if (overwriteMode_ && insertAt < storage.length() && storage.at(insertAt) != u'\n' && storage.at(insertAt) != u'\r') {
                model().replace(text::TextRange(insertAt, nextCharacter(insertAt) - insertAt), typed);
            } else {
                model().insert(insertAt, typed);
            }
        }
        if (model().snapshot().sameAs(before)) {
            return SyncReturn::Handled;   // a listener vetoed it (read-only, max length)
        }
        insertAt += typed.size();
        caret_.setPosition(text::TextPosition(insertAt));
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleKeyDown(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
        // Left/Right/Up/Down/Home/End below all go through moveCaret()/
        // moveCaretVertically(), which extend selection_ from
        // selectionAnchor_ when extend is true (Shift held) instead of
        // just relocating the caret - see moveCaret()'s own doc comment
        // (controls.h).
        bool extend = (keyMask & kmShift) != 0;
        if (!extraCursors_.empty()) {
            const SyncReturn handled = handleKeyDownAtCursors(keyMask, VKeyCode);
            if (handled == SyncReturn::Handled) {
                return handled;
            }
        }

        const detail::TextEditKey edit = detail::textEditKey(VKeyCode, keyMask);
        if (edit != detail::TextEditKey::None) {
            handleEditKey(edit, extend);
            return SyncReturn::Handled;
        }

        switch (VKeyCode) {
            case vkBackSpace: {
                if (!selection_.isEmpty()) {
                    text::TextRange range = selection_.ranges()[0];
                    clearSelection();
                    model().remove(range);
                    caret_.setPosition(text::TextPosition(range.start()));
                } else if (caret_.position().isValid() && caret_.position().offset() > 0) {
                    const size_t pos = backspaceStart(caret_.position().offset());
                    model().remove(text::TextRange(pos, caret_.position().offset() - pos));
                    caret_.setPosition(text::TextPosition(pos));
                }
                return SyncReturn::Handled;
            }
            case vkDelete: {
                if ((keyMask & (kmShift | kmCtrl | kmAlt | kmMacControl)) == kmShift && !selection_.isEmpty()) {
                    return cut() ? SyncReturn::Handled : SyncReturn::Ignored;   // Shift+Delete
                }
                if (!selection_.isEmpty()) {
                    text::TextRange range = selection_.ranges()[0];
                    clearSelection();
                    model().remove(range);
                    caret_.setPosition(text::TextPosition(range.start()));
                } else if (caret_.position().isValid() && caret_.position().offset() < model().length()) {
                    const size_t at = caret_.position().offset();
                    model().remove(text::TextRange(at, nextCharacter(at) - at));
                }
                return SyncReturn::Handled;
            }
            case vkLeftArrow: {
                size_t current = caret_.position().isValid() ? caret_.position().offset() : 0;
                if ((keyMask & kmCtrl) != 0) {
                    moveCaret(previousWord(current), extend);
                    return SyncReturn::Handled;
                }
                ensureLayoutUpToDate();
                const size_t visual = visualCaretStop(layoutEngine_, model().storage(), current, false);
                moveCaret(visual != kLogicalStep ? visual : previousCharacter(current), extend);
                return SyncReturn::Handled;
            }
            case vkRightArrow: {
                size_t current = caret_.position().isValid() ? caret_.position().offset() : model().length();
                if ((keyMask & kmCtrl) != 0) {
                    moveCaret(nextWord(current), extend);
                    return SyncReturn::Handled;
                }
                ensureLayoutUpToDate();
                const size_t visual = visualCaretStop(layoutEngine_, model().storage(), current, true);
                moveCaret(visual != kLogicalStep ? visual : nextCharacter(current), extend);
                return SyncReturn::Handled;
            }
            case vkUpArrow: {
                moveCaretVertically(true, extend);
                return SyncReturn::Handled;
            }
            case vkDownArrow: {
                moveCaretVertically(false, extend);
                return SyncReturn::Handled;
            }
            case vkPgUp:
            case vkPgDown: {
                // (With more cursors too: handleKeyDownAtCursors() leaves these keys to this.)
                if (!multiline_ || (keyMask & (kmCtrl | kmAlt | kmMacControl)) != 0) {
                    return SyncReturn::Ignored;
                }
                movePage(VKeyCode == vkPgUp, extend);
                return SyncReturn::Handled;
            }
            case vkHome: {
                // Ctrl+Home: the start of the document.
                if ((keyMask & kmCtrl) != 0) {
                    moveCaret(0, extend);
                    return SyncReturn::Handled;
                }
                // Otherwise the start of the *current visual line*, not the whole
                // document - correct unchanged for a single-line
                // TextField too, since its one line's own lineRange()
                // already starts at 0.
                text::TextRange line = layoutEngine_.lineRange(caret_.position());
                moveCaret(line.isValid() ? line.start() : 0, extend);
                return SyncReturn::Handled;
            }
            case vkEnd: {
                // Ctrl+End: the end of the document.
                if ((keyMask & kmCtrl) != 0) {
                    moveCaret(model().length(), extend);
                    return SyncReturn::Handled;
                }
                text::TextRange line = layoutEngine_.lineRange(caret_.position());
                moveCaret(line.isValid() ? line.end() : model().length(), extend);
                return SyncReturn::Handled;
            }
            case vkLetterD: {
                // Ctrl+D: a cursor on the next occurrence of the selection (see addCursorAtNextMatch()).
                if (!multiline_ || (keyMask & (kmShift | kmCtrl | kmAlt)) != kmCtrl) {
                    return SyncReturn::Ignored;
                }
                addCursorAtNextMatch();
                return SyncReturn::Handled;
            }
            case vkLetterZ:
            case vkLetterY: {
                // Ctrl+Z undo, Ctrl+Shift+Z / Ctrl+Y redo. Left alone (Ignored) when there's nothing
                // to do, so a caller above can still act on the key.
                if ((keyMask & kmCtrl) == 0 || (keyMask & (kmAlt | kmMacControl)) != 0) {
                    return SyncReturn::Ignored;
                }
                const bool redoing = VKeyCode == vkLetterY || (keyMask & kmShift) != 0;
                return (redoing ? redo() : undo()) ? SyncReturn::Handled : SyncReturn::Ignored;
            }
            case vkLetterA:
            case vkLetterC:
            case vkLetterX:
            case vkLetterV: {
                // Ctrl alone (Ctrl+Shift+letter and Ctrl+Alt+letter are someone else's).
                if ((keyMask & (kmShift | kmCtrl | kmAlt | kmMacControl)) != kmCtrl) {
                    return SyncReturn::Ignored;
                }
                if (VKeyCode == vkLetterA) {
                    selectAll();
                    return SyncReturn::Handled;
                }
                const bool done = VKeyCode == vkLetterC ? copy() : VKeyCode == vkLetterX ? cut() : paste();
                return done ? SyncReturn::Handled : SyncReturn::Ignored;
            }
            case vkInsert: {
                // Ctrl+Insert / Shift+Insert are copy / paste; plain Insert toggles overwrite.
                const std::uint32_t modifiers = keyMask & (kmShift | kmCtrl | kmAlt | kmMacControl);
                if (modifiers == kmCtrl) {
                    return copy() ? SyncReturn::Handled : SyncReturn::Ignored;
                }
                if (modifiers == kmShift) {
                    return paste() ? SyncReturn::Handled : SyncReturn::Ignored;
                }
                if (modifiers != 0) {
                    return SyncReturn::Ignored;
                }
                setOverwriteMode(!overwriteMode_);
                return SyncReturn::Handled;
            }
            case vkReturn: {
                // Not multiline (TextField) - leave the key alone
                // entirely, for that caller's own onReturnPressed-style
                // hook to react to instead (see TextField::handleKeyDown()).
                if (!multiline_) {
                    return SyncReturn::Ignored;
                }
                size_t insertAt;
                if (!selection_.isEmpty()) {
                    text::TextRange range = selection_.ranges()[0];
                    clearSelection();
                    model().replace(range, u"\n");
                    insertAt = range.start() + 1;
                } else {
                    insertAt = caret_.position().isValid() ? caret_.position().offset() : model().length();
                    model().insert(insertAt, u"\n");
                    insertAt += 1;
                }
                caret_.setPosition(text::TextPosition(insertAt));
                return SyncReturn::Handled;
            }
            default:
                return SyncReturn::Ignored;
        }
    }

    SyncReturn TextController::handleModelBeforeChar(text::TextModel& sender, size_t offset, char16_t ch, text::CharChangeKind kind, bool& canChange) {
        if (traits_.isReadOnly()) {
            canChange = false;
            return SyncReturn::Handled;
        }
        if (kind == text::CharChangeKind::Inserted && traits_.maxLength() > 0 && model().length() >= traits_.maxLength()) {
            canChange = false;
        }
        return SyncReturn::Handled;
    }

    SyncReturn TextController::handleModelBeforeRangeChanged(text::TextModel& sender, const text::TextRange& range, const std::u16string& replacement, bool& canChange) {
        if (traits_.isReadOnly()) {
            canChange = false;
            return SyncReturn::Handled;
        }
        if (traits_.maxLength() > 0) {
            size_t clampedLength = (range.length() > model().length() - range.start()) ? (model().length() - range.start()) : range.length();
            size_t resultLength = model().length() - clampedLength + replacement.size();
            if (resultLength > traits_.maxLength()) {
                canChange = false;
            }
        }
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // TextField
    // -----------------------------------------------------------------

    Size TextField::desiredSize() const {
        const float width = hasDesiredSizeOverride() ? View::desiredSize().width : bounds().width();
        return Size(width, resolvedFont().controlHeight(effectiveControlSize()));
    }

    TextField::TextField() : controller_(createOwned<TextController>(*this)) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        onStateChanged.add([this](Control&) {
            editStyle_->enabled = isEnabled();
            style().markDirty();
            return SyncReturn::Handled;
        });
        onGotFocus.add(this, &TextField::handleGotFocus);
        onLostFocus.add(this, &TextField::handleLostFocus);
        onMouseDown.add(this, &TextField::handleMouseDown);
        onMouseMove.add(this, &TextField::handleMouseMove);
        onMouseUp.add(this, &TextField::handleMouseUp);
        onMouseDblClick.add(this, &TextField::handleMouseDblClick);
        onKeyPress.add(this, &TextField::handleKeyPress);
        onKeyDown.add(this, &TextField::handleKeyDown);
        controller_->model().onChanged.add(this, &TextField::handleModelChanged);
    }

    SyncReturn TextField::handleModelChanged(Model& /*sender*/) {
        notifyPropertyChanged("text");
        return SyncReturn::Handled;
    }

    SyncReturn TextField::handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
        if (onKeyPreview.syncCallFirst(*this, keyMask, keyCharVal, repeatCount, VKeyCode).handled()) {
            return SyncReturn::Handled;
        }
        if (VKeyCode == vkReturn) {
            // A listener that returns Ignored lets the key go on to the window's default button.
            return onReturnPressed.syncCallFirst(*this);
        }
        return controller_->handleKeyDown(keyMask, keyCharVal, repeatCount, VKeyCode);
    }

    void TextField::setController(TextController* controller) {
        if (controller == nullptr || controller == controller_) {
            return;
        }
        controller_ = adoptController(*this, controller_, controller);
        style().markDirty();
    }

    void TextField::paint(BLContext& ctx) {
        if (getClientBounds().width() <= 0.0f || getClientBounds().height() <= 0.0f) {
            return;
        }
        controller_->ensureLayoutUpToDate();
        const Rect clientBounds = controller_->textArea();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return;
        }

        ctx.save();
        ctx.translate(clientBounds.left(), clientBounds.top());
        // A disabled field shows no selection or caret and draws in the disabled colour.
        const bool live = isEnabled();
        if (live) {
            controller_->drawSelection(ctx);
        }
        if (controller_->model().length() == 0 && !placeholder_.empty()) {
            renderer_.render(ctx, static_cast<int>(clientBounds.width()), static_cast<int>(clientBounds.height()),
                utf8ToUtf16(placeholder_), controller_->resolvedFont(), UIColorManager::colorFor(UIColorRole::DisabledText),
                0.0f, /*wordWrap=*/false);
        } else {
            renderer_.render(ctx, static_cast<int>(clientBounds.width()), static_cast<int>(clientBounds.height()),
                controller_->layoutEngine(), live ? controller_->textColor() : UIColorManager::colorFor(UIColorRole::DisabledText),
                controller_->scrollOffsetY(), live ? controller_->colorRuns() : TextController::kNoColorRuns);
        }
        if (live) {
            controller_->drawCaret(ctx);
        }
        ctx.restore();
    }

    // -----------------------------------------------------------------
    // TextControl
    // -----------------------------------------------------------------

    TextControl::TextControl() : controller_(createOwned<TextController>(*this)) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        controller_->setMultiline(true);
        setWantsTabKey(true);   // a multi-line editor: Tab types a tab; Ctrl+Tab still moves focus

        onStateChanged.add([this](Control&) {
            editStyle_->enabled = isEnabled();
            style().markDirty();
            return SyncReturn::Handled;
        });
        onGotFocus.add(this, &TextControl::handleGotFocus);
        onLostFocus.add(this, &TextControl::handleLostFocus);
        onMouseDown.add(this, &TextControl::handleMouseDown);
        onMouseMove.add(this, &TextControl::handleMouseMove);
        onMouseUp.add(this, &TextControl::handleMouseUp);
        onMouseLeft.add(this, &TextControl::handleMouseLeft);
        onMouseDblClick.add(this, &TextControl::handleMouseDblClick);
        onKeyPress.add(this, &TextControl::handleKeyPress);
        onKeyDown.add(this, &TextControl::handleKeyDown);

        // Unconditional (unlike TextField, which never hooks these at
        // all) - see this class's own class comment for why only
        // TextControl participates in ScrollView hosting.
        onQueryContentSize.add(this, &TextControl::handleQueryContentSize);
        onScrollOffsetChanged.add(this, &TextControl::handleScrollOffsetChanged);
        controller_->onRunsAdjusted.add(this, &TextControl::handleRunsAdjusted);
        subscribeToModel();
    }

    void TextControl::subscribeToModel() {
        modelChangedConnection_.disconnect();
        modelChangedConnection_ = controller_->model().onChanged.add(this, &TextControl::handleModelChanged);
    }

    void TextControl::setController(TextController* controller) {
        if (controller == nullptr || controller == controller_) {
            return;
        }
        modelChangedConnection_.disconnect();
        controller_ = adoptController(*this, controller_, controller);
        // A TextControl is always multi-line - without this a swapped-in controller ignores Return.
        controller_->setMultiline(true);
        controller_->onRunsAdjusted.add(this, &TextControl::handleRunsAdjusted);
        subscribeToModel();
        style().markDirty();
        onContentSizeChanged(*this);
    }

    void TextControl::setModel(text::TextModel* model) {
        if (model == nullptr) {
            return;
        }
        controller_->setModel(model);
        subscribeToModel();
        onContentSizeChanged(*this);
    }

    void TextControl::setStyleSheet(TextStyleSheet* sheet) {
        TextStyleSheet* const replaced = styleSheet_;
        styleSheet_ = sheet;
        if (sheet != nullptr && sheet != replaced && sheet->owner() == nullptr) {
            addComponent(sheet);
        }
        if (replaced != nullptr && replaced != sheet && replaced->owner() == this) {
            replaced->free();
        }
        restyle();
    }

    void TextControl::notification(Component& component, Operation operation) {
        if (operation == Operation::Removing && &component == styleSheet_) {
            styleSheet_ = nullptr;
        }
        Control::notification(component, operation);
    }

    // notification() is not called while this is being freed.
    void TextControl::freeOwnedComponent(Component& component) {
        if (&component == styleSheet_) {
            styleSheet_ = nullptr;
        }
        Control::freeOwnedComponent(component);
    }


    const std::vector<text::TextColorRun>& TextControl::colorRuns() const {
        if (!colorsFromLayers_ || styleSheet_ == nullptr) {
            return controller_->colorRuns();
        }
        if (!layerColors_.has_value()) {
            layerColors_.emplace();
            appendTokenColors(0, controller_->model().length(), *layerColors_);
            for (StyleLayer& layer : styleLayers_) {
                catchUp(layer);
                const text::ExpandedStyleLayer expanded = text::expandStyleLayer(*styleSheet_, layer.ranges);
                layerColors_->insert(layerColors_->end(), expanded.colorRuns.begin(), expanded.colorRuns.end());
            }
        }
        return *layerColors_;
    }

    void TextControl::setColorRuns(std::vector<text::TextColorRun> runs) {
        colorsFromLayers_ = false;
        layerColors_.reset();
        controller_->setColorRuns(std::move(runs));
    }

    std::vector<text::TextColorRun> TextControl::visibleColorRuns(float visibleHeight) const {
        if (!colorsFromLayers_ || styleSheet_ == nullptr) {
            return controller_->visibleColorRuns(visibleHeight);
        }
        const text::TextRange visible = controller_->visibleText(visibleHeight);
        std::vector<text::TextColorRun> runs;
        std::vector<text::TextOverlayRun> overlays;
        appendTokenColors(visible.start(), visible.end(), runs);
        for (const StyleLayer& layer : styleLayers_) {
            if (layer.expanded.colored) {
                const text::ExpandedStyleLayer expanded =
                    text::expandStyleLayer(*styleSheet_, rangesTouching(layer, visible.start(), visible.end()));
                runs.insert(runs.end(), expanded.colorRuns.begin(), expanded.colorRuns.end());
                overlays.insert(overlays.end(), expanded.overlays.begin(), expanded.overlays.end());
            }
        }
        text::composeOverlays(runs, overlays, controller_->textColor());
        return runs;
    }

    SyncReturn TextControl::handleRunsAdjusted(TextController& /*sender*/, std::size_t start, std::size_t removed, std::size_t inserted) {
        layerColors_.reset();
        tokens_[kLexerTokens].runs.edit({ start, removed, inserted });
        tokens_[kParserTokens].runs.edit({ start, removed, inserted }, true);
        if (styleLayers_.empty()) {
            return SyncReturn::Ignored;
        }
        // Typing on, or backspacing on, is one longer edit - unless a layer has applied the last one already.
        // Catching up costs a walk over the layer for each edit in the log.
        const bool lastUnseen = !styleEdits_.empty() && std::all_of(styleLayers_.begin(), styleLayers_.end(),
            [this](const StyleLayer& layer) { return layer.editsSeen < editLogEnd(); });
        if (lastUnseen) {
            if (styleEdits_.back().join({ start, removed, inserted })) {
                return SyncReturn::Ignored;
            }
        }
        styleEdits_.push_back({ start, removed, inserted });
        if (styleEdits_.size() > kMaxLoggedEdits) {
            for (StyleLayer& layer : styleLayers_) {
                catchUp(layer);
            }
            trimEditLog();
        }
        return SyncReturn::Ignored;
    }

    void TextControl::catchUp(StyleLayer& layer) const {
        for (std::size_t i = layer.editsSeen; i < editLogEnd(); ++i) {
            const text::TextEdit& edit = styleEdits_[i - styleEditsBase_];
            text::adjustForEdit(layer.ranges, edit);   // keeps their order
            layer.longest += edit.inserted;
            text::adjustForEdit(layer.expanded.fontRuns, edit);
            text::adjustForEdit(layer.expanded.decorations, edit);
            // Points, as in TextController::adjustRunsForEdit(): moved, never dropped.
            for (text::LineAnnotation& annotation : layer.expanded.annotations) {
                annotation.offset = edit.moved(annotation.offset);
            }
        }
        layer.editsSeen = editLogEnd();
    }

    void TextControl::trimEditLog() {
        std::size_t oldest = editLogEnd();
        for (const StyleLayer& layer : styleLayers_) {
            oldest = std::min(oldest, layer.editsSeen);
        }
        styleEdits_.erase(styleEdits_.begin(), styleEdits_.begin() + static_cast<std::ptrdiff_t>(oldest - styleEditsBase_));
        styleEditsBase_ = oldest;
    }

    unsigned TextControl::kindsOf(const text::ExpandedStyleLayer& expanded) {
        unsigned kinds = 0;
        if (expanded.colored) kinds |= kColorKind;
        if (!expanded.fontRuns.empty()) kinds |= kFontKind;
        if (!expanded.decorations.empty()) kinds |= kDecorationKind;
        if (!expanded.annotations.empty()) kinds |= kAnnotationKind;
        return kinds;
    }

    void TextControl::setStyledRanges(std::vector<text::TextStyleRange> ranges) {
        styleLayers_.clear();
        styleEdits_.clear();
        styleEditsBase_ = 0;
        styleLayers_.emplace_back();
        styleLayers_[0].ranges = std::move(ranges);
        indexRanges(styleLayers_[0]);
        restyle();
    }

    std::vector<text::TextStyleRange> TextControl::styledRanges() const {
        std::vector<text::TextStyleRange> all;
        for (StyleLayer& layer : styleLayers_) {
            catchUp(layer);
            all.insert(all.end(), layer.ranges.begin(), layer.ranges.end());
        }
        return all;
    }

    const std::vector<text::TextStyleRange>& TextControl::styleLayer(std::size_t layer) const {
        static const std::vector<text::TextStyleRange> kNone;
        if (layer >= styleLayers_.size()) {
            return kNone;
        }
        catchUp(styleLayers_[layer]);
        return styleLayers_[layer].ranges;
    }

    void TextControl::indexRanges(StyleLayer& layer) {
        layer.sorted = true;
        layer.longest = 0;
        std::size_t previous = 0;
        for (const text::TextStyleRange& range : layer.ranges) {
            layer.sorted = layer.sorted && range.start >= previous;
            previous = range.start;
            layer.longest = std::max(layer.longest, range.length);
        }
    }

    std::vector<text::TextStyleRange> TextControl::styleRangesAt(std::size_t layer, std::size_t offset) const {
        return layer < styleLayers_.size() ? rangesTouching(styleLayers_[layer], offset, offset + 1) : std::vector<text::TextStyleRange>();
    }

    std::vector<text::TextStyleRange> TextControl::rangesTouching(const StyleLayer& layer, std::size_t from, std::size_t to) const {
        std::vector<text::TextStyleRange> found;
        if (from >= to) {
            return found;
        }
        const std::size_t firstEdit = layer.editsSeen - styleEditsBase_;
        // Where the first and last of them were before the edits the layer has not seen: a stretch each, as they may be
        // in text put in since. Any range that covers one now touched it then.
        std::size_t low = from;
        std::size_t high = to - 1;
        for (std::size_t i = styleEdits_.size(); i-- > firstEdit;) {
            const text::TextEdit& edit = styleEdits_[i];
            const std::size_t end = edit.start + edit.inserted;
            low = low < edit.start ? low : low >= end ? low - edit.inserted + edit.removed : edit.start;
            high = high < edit.start ? high : high >= end ? high - edit.inserted + edit.removed : edit.start + edit.removed;
        }
        auto last = layer.ranges.end();
        if (layer.sorted) {
            last = std::upper_bound(layer.ranges.begin(), layer.ranges.end(), high,
                [](std::size_t at, const text::TextStyleRange& range) { return at < range.start; });
        }
        std::vector<text::TextStyleRange> one;
        for (auto at = last; at != layer.ranges.begin();) {
            --at;
            if (layer.sorted && low - std::min(low, at->start) > layer.longest) {
                break;   // it and all before it end too early
            }
            if (at->start > high || at->start + at->length < low) {
                continue;
            }
            one.assign(1, *at);
            for (std::size_t i = firstEdit; i < styleEdits_.size() && !one.empty(); ++i) {
                text::adjustForEdit(one, styleEdits_[i]);
            }
            if (!one.empty() && one[0].start < to && from < one[0].start + one[0].length) {
                found.push_back(one[0]);
            }
        }
        std::reverse(found.begin(), found.end());   // in the layer's order
        return found;
    }

    void TextControl::setStyleLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges) {
        text::ExpandedStyleLayer expanded;
        if (styleSheet_ != nullptr) {
            expanded = text::expandStyleLayer(*styleSheet_, ranges, /*listColors=*/false);
        }
        replaceLayer(layer, std::move(ranges), std::move(expanded));
    }

    void TextControl::setStyleLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges,
                                    text::ExpandedStyleLayer expanded, const TextStyleSheet* expandedWith) {
        if (expandedWith != styleSheet_) {
            setStyleLayer(layer, std::move(ranges));
            return;
        }
        replaceLayer(layer, std::move(ranges), std::move(expanded));
    }

    void TextControl::replaceLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges, text::ExpandedStyleLayer expanded) {
        while (styleLayers_.size() <= layer) {
            styleLayers_.emplace_back();
            styleLayers_.back().editsSeen = editLogEnd();
        }
        StyleLayer& target = styleLayers_[layer];
        const unsigned kinds = kindsOf(target.expanded) | kindsOf(expanded);
        if (target.ranges.size() > kFreeInBackgroundSize) {
            // Freeing a million ranges takes a while: not on the UI thread.
            std::thread([old = std::move(target)]() mutable { StyleLayer dropped = std::move(old); }).detach();
        }
        target.ranges = std::move(ranges);
        indexRanges(target);
        target.expanded = std::move(expanded);
        target.expanded.colorRuns = {};
        target.expanded.overlays = {};
        target.editsSeen = editLogEnd();
        trimEditLog();
        if (styleSheet_ != nullptr) {
            rebuildStyles(kinds);
        }
    }

    void TextControl::restyle() {
        if (styleSheet_ == nullptr) {
            return;
        }
        for (StyleLayer& layer : styleLayers_) {
            catchUp(layer);
            layer.expanded = text::expandStyleLayer(*styleSheet_, layer.ranges, /*listColors=*/false);
        }
        trimEditLog();
        rebuildStyles(kAllKinds);
    }

    void TextControl::rebuildStyles(unsigned kinds) {
        // Only the layers that feed a kind being rebuilt need their edits applied.
        for (StyleLayer& layer : styleLayers_) {
            if ((kindsOf(layer.expanded) & kinds) != 0) {
                catchUp(layer);
            }
        }
        trimEditLog();
        auto gather = [this](auto member) {
            std::size_t total = 0;
            for (const StyleLayer& layer : styleLayers_) {
                total += (layer.expanded.*member).size();
            }
            std::decay_t<decltype(styleLayers_[0].expanded.*member)> all;
            all.reserve(total);
            for (const StyleLayer& layer : styleLayers_) {
                all.insert(all.end(), (layer.expanded.*member).begin(), (layer.expanded.*member).end());
            }
            return all;
        };
        if ((kinds & kColorKind) != 0) {
            colorFromLayers();
        }
        if ((kinds & kFontKind) != 0) {
            std::vector<text::TextFontRun> runs = tokenFontRuns(0, controller_->model().length());
            const std::vector<text::TextFontRun> layers = gather(&text::ExpandedStyleLayer::fontRuns);
            runs.insert(runs.end(), layers.begin(), layers.end());
            setFontRuns(std::move(runs));
        }
        if ((kinds & kDecorationKind) != 0) {
            setDecorations(gather(&text::ExpandedStyleLayer::decorations));
        }
        if ((kinds & kAnnotationKind) != 0) {
            setLineAnnotations(gather(&text::ExpandedStyleLayer::annotations));
        }
    }

    void TextControl::colorFromLayers() {
        controller_->setColorRuns({});   // repaints
        colorsFromLayers_ = true;
        layerColors_.reset();
    }

    void TextControl::setTokenStyles(std::vector<std::string> names, std::size_t set) {
        if (names != tokens_[set].styles) {
            tokens_[set].styles = std::move(names);
            restyle();
        }
    }

    std::vector<const TextStyle*> TextControl::tokenLooks(std::size_t set) const {
        std::vector<const TextStyle*> looks;
        looks.reserve(tokens_[set].styles.size());
        std::unordered_map<std::string_view, const TextStyle*> found;   // many kinds may share a style
        for (const std::string& name : tokens_[set].styles) {
            if (styleSheet_ == nullptr || name.empty()) {
                looks.push_back(nullptr);
                continue;
            }
            const auto [at, added] = found.emplace(name, nullptr);
            if (added) {
                at->second = styleSheet_->style(name);
            }
            looks.push_back(at->second);
        }
        return looks;
    }

    void TextControl::setTokens(std::size_t from, std::size_t to, text::TokenRuns tokens, std::size_t set) {
        tokens_[set].runs.replace(from, to, std::move(tokens));
        layerColors_.reset();
        if (!colorsFromLayers_) {
            colorFromLayers();
        }
        const text::TextRange visible = controller_->visibleText(controller_->textArea().height());
        if (visible.isEmpty() || (from < visible.end() && visible.start() < to)) {   // empty: not laid out yet
            style().markDirty();
        }
        const bool layerFonts = std::any_of(styleLayers_.begin(), styleLayers_.end(),
            [](const StyleLayer& layer) { return !layer.expanded.fontRuns.empty(); });
        if (layerFonts) {
            rebuildStyles(kFontKind);   // the layers' come after them
        } else if (controller_->replaceFontRuns(from, to, tokenFontRuns(from, to))) {
            onContentSizeChanged(*this);
        }
    }

    void TextControl::clearTokens(std::size_t set) {
        if (!tokens_[set].runs.empty()) {
            tokens_[set].runs.clear();
            rebuildStyles(kColorKind | kFontKind);
        }
    }

    std::string TextControl::tokenStyleAt(std::size_t offset, std::size_t set) const {
        std::string name;
        tokens_[set].runs.visit(offset, offset + 1, [&](const text::TextToken& token) {
            name = token.kind < tokens_[set].styles.size() ? tokens_[set].styles[token.kind] : std::string();
        });
        return name;
    }

    void TextControl::appendTokenColors(std::size_t from, std::size_t to, std::vector<text::TextColorRun>& runs) const {
        for (std::size_t set = 0; set < kTokenSets; ++set) {   // a later run draws over an earlier one
            if (tokens_[set].runs.empty()) {
                continue;
            }
            const std::vector<const TextStyle*> looks = tokenLooks(set);
            tokens_[set].runs.visit(from, to, [&](const text::TextToken& token) {
                const TextStyle* style = token.kind < looks.size() ? looks[token.kind] : nullptr;
                if (style != nullptr && !style->color().isNull()) {
                    runs.push_back(text::TextColorRun{ token.start, token.length, style->color() });
                }
            });
        }
    }

    std::vector<text::TextFontRun> TextControl::tokenFontRuns(std::size_t from, std::size_t to) const {
        std::vector<text::TextFontRun> runs;
        for (std::size_t set = 0; set < kTokenSets; ++set) {
            if (tokens_[set].runs.empty()) {
                continue;
            }
            const std::vector<const TextStyle*> looks = tokenLooks(set);
            std::vector<text::TextFontRun> fonts;   // by kind; of no length when it has none
            bool any = false;
            for (const TextStyle* style : looks) {
                fonts.emplace_back();
                any = (style != nullptr && text::fontRunOf(*style, 0, 1, fonts.back())) || any;
            }
            if (!any && runs.empty()) {
                continue;
            }
            // In the text's order and apart, as replaceFontRuns() needs them: a look of this set, with a font or without,
            // cuts the earlier sets' runs where it is.
            std::vector<text::TextFontRun> under = std::move(runs);
            runs.clear();
            std::size_t next = 0;
            const auto takeUnder = [&](std::size_t until, std::size_t resume) {
                while (next < under.size() && under[next].start < until) {
                    text::TextFontRun& run = under[next];
                    const std::size_t end = run.start + run.length;
                    if (end <= until) {
                        runs.push_back(std::move(run));
                        ++next;
                        continue;
                    }
                    runs.push_back(run);
                    runs.back().length = until - run.start;
                    run.start = until;
                    run.length = end - until;
                }
                while (next < under.size() && under[next].start < resume) {
                    text::TextFontRun& run = under[next];
                    const std::size_t end = run.start + run.length;
                    if (end > resume) {
                        run.start = resume;
                        run.length = end - resume;
                        break;
                    }
                    ++next;
                }
            };
            tokens_[set].runs.visit(from, to, [&](const text::TextToken& token) {
                if (token.kind >= looks.size() || looks[token.kind] == nullptr) {
                    return;
                }
                const std::size_t start = token.start > from ? token.start : from;
                const std::size_t end = token.start + token.length < to ? token.start + token.length : to;
                takeUnder(start, end);
                if (fonts[token.kind].length > 0) {
                    runs.push_back(fonts[token.kind]);
                    runs.back().start = start;
                    runs.back().length = end - start;
                }
            });
            takeUnder(to, to);
        }
        return runs;
    }

    void TextControl::paint(BLContext& ctx) {
        Rect clientBounds = controller_->textArea();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return;
        }
        controller_->ensureLayoutUpToDate();

        // Only fires when the caret's document-space rect has actually
        // *changed* since the last paint() that fired it - real, confirmed
        // live bug otherwise (same class as ListView::paint()'s own fix,
        // controls.cpp, see its doc comment for the full reasoning):
        // firing unconditionally every paint() meant scrolling this
        // TextControl's own hosting ScrollView away from the caret via its
        // scrollbar - which itself triggers a repaint - snapped straight
        // back to the caret on the very next paint(), so a user could
        // never actually scroll away from it to look at other text.
        Rect caretRect = controller_->caretDocumentRect();
        if (!controller_->wordWrap()) {
            // The text scrolls sideways under a fixed gutter: ask for room for the gutter's width past
            // the caret too, so it is kept clear of the view's far edge, not left under or beyond it.
            caretRect = Rect(caretRect.left(), caretRect.top(), caretRect.width() + clientBounds.left(), caretRect.height());
        }
        if (caretRect.height() > 0.0f && caretRect != lastScrolledIntoViewCaretRect_ && !keepScroll_) {
            onRequestScrollIntoView(*this, caretRect);
        }
        if (caretRect.height() > 0.0f) {
            lastScrolledIntoViewCaretRect_ = caretRect;
            keepScroll_ = false;
        }

        ctx.save();
        ctx.translate(clientBounds.left(), clientBounds.top());
        // Scrolled sideways, the text must not spill left over what's beside the text area (a gutter):
        // clip first, then shift everything drawn below - selection, caret and all - by the offset.
        ctx.clip_to_rect(BLRect(0.0, 0.0, clientBounds.width(), clientBounds.height()));
        ctx.translate(-controller_->scrollOffsetX(), 0.0f);
        controller_->drawCurrentLineHighlight(ctx);
        controller_->drawLineBackgrounds(ctx, clientBounds.width(), clientBounds.height());
        controller_->drawDecorations(ctx, /*backgrounds=*/true);
        controller_->drawInlayBackgrounds(ctx, clientBounds.height());
        const bool live = isEnabled();
        if (live) {
            controller_->drawSelection(ctx);
        }
        std::vector<text::TextColorRun> runs;
        if (live) {
            runs = visibleColorRuns(clientBounds.height());
        }
        renderer_.render(ctx, static_cast<int>(clientBounds.width() + controller_->scrollOffsetX()),
            static_cast<int>(clientBounds.height()),
            controller_->layoutEngine(), live ? controller_->textColor() : UIColorManager::colorFor(UIColorRole::DisabledText),
            controller_->scrollOffsetY(), runs);
        controller_->drawDecorations(ctx, /*backgrounds=*/false);
        controller_->drawLineAnnotations(ctx, clientBounds.width(), clientBounds.height());
        controller_->drawWhitespace(ctx, clientBounds.height());
        if (live) {
            controller_->drawCaret(ctx);
        }
        ctx.restore();
    }

    SyncReturn TextControl::handleQueryContentSize(View& /*sender*/, Size& outSize) {
        controller_->ensureLayoutUpToDate();
        float width = getClientBounds().width();
        if (!controller_->wordWrap()) {
            // Sideways scrolling: as wide as the longest line (plus the gutter beside the text area, and
            // a little room for the caret past it) - never narrower than the view.
            const float gutter = width - controller_->textArea().width();
            const float needed = gutter + controller_->layoutEngine().contentWidth() + kNoWrapRightMargin;
            width = needed > width ? needed : width;
        }
        outSize = Size(width, controller_->contentHeight());
        return SyncReturn::Handled;
    }

    SyncReturn TextControl::handleScrollOffsetChanged(View& /*sender*/, const Point& offset) {
        controller_->setScrollOffsetY(offset.y);
        controller_->setScrollOffsetX(controller_->wordWrap() ? 0.0f : offset.x);
        return SyncReturn::Handled;
    }

    SyncReturn TextControl::handleModelChanged(Model& /*sender*/) {
        onContentSizeChanged(*this);
        notifyPropertyChanged("text");
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // ListView
    // -----------------------------------------------------------------

    ListView::ListView() : controller_(createOwned<ListController>()) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        detail::styleAsListEdit(*editStyle);
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        onMouseDown.add(this, &ListView::handleMouseDown);
        onMouseMove.add(this, &ListView::handleMouseMove);
        onMouseUp.add(this, &ListView::handleMouseUp);
        onMouseLeft.add(this, &ListView::handleMouseLeft);
        onKeyDown.add(this, &ListView::handleKeyDown);
        onQueryContentSize.add(this, &ListView::handleQueryContentSize);
        onScrollOffsetChanged.add(this, &ListView::handleScrollOffsetChanged);
        onGotFocus.add(this, &ListView::handleGotFocus);
        onLostFocus.add(this, &ListView::handleLostFocus);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &ListView::handleDataChanged);
    }

    ListView::~ListView() {
        // A controller another component owns outlives this view; one this view owned is already gone (the connection
        // holds the delegate only weakly).
        dataChangedConnection_.disconnect();
    }

    SyncReturn ListView::handleGotFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = true;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleLostFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = false;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    void ListView::setHoverHighlightEnabled(bool value) {
        hoverHighlightEnabled_ = value;
        if (!hoverHighlightEnabled_ && hoveredIndex_.has_value()) {
            hoveredIndex_.reset();
            style().markDirty();
        }
    }

    void ListView::setKeyboardHighlightedIndex(std::optional<std::size_t> index) {
        if (index.has_value() && *index >= controller_->itemCount()) {
            index.reset();
        }
        if (index == keyboardHighlightedIndex_) {
            return;
        }
        keyboardHighlightedIndex_ = index;
        style().markDirty();
    }

    void ListView::setController(ListController* controller) {
        if (controller == nullptr || controller == controller_) {
            return;
        }
        dataChangedConnection_.disconnect();
        controller_ = adoptController(*this, controller_, controller);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &ListView::handleDataChanged);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void ListView::setModel(ListModel* model) {
        controller_->setModel(model);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void ListView::setRowHeight(float height) {
        if (height == controller_->defaultItemHeight()) {
            return;
        }
        controller_->setDefaultItemHeight(height);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void ListView::uiFontChanged() {
        Control::uiFontChanged();
        onContentSizeChanged(*this);
        style().markDirty();
    }

    std::optional<std::size_t> ListView::selectedIndex() const {
        if (selectionAnchor_.has_value() && selectedIndices_.count(*selectionAnchor_) != 0) {
            return selectionAnchor_;
        }
        if (selectedIndices_.empty()) {
            return std::nullopt;
        }
        return *selectedIndices_.begin();
    }

    void ListView::replaceSelection(std::set<std::size_t> newSelection) {
        if (newSelection == selectedIndices_) {
            return;
        }
        selectedIndices_ = std::move(newSelection);
        style().markDirty();
        onSelectionChanged(*this);
    }

    void ListView::setSelectedIndex(std::optional<std::size_t> index) {
        std::set<std::size_t> newSelection;
        if (index.has_value()) {
            newSelection.insert(*index);
        }
        replaceSelection(std::move(newSelection));
    }

    void ListView::addToSelection(std::size_t index) {
        if (selectedIndices_.count(index) != 0) {
            return;
        }
        std::set<std::size_t> newSelection = selectedIndices_;
        newSelection.insert(index);
        replaceSelection(std::move(newSelection));
    }

    void ListView::removeFromSelection(std::size_t index) {
        if (selectedIndices_.count(index) == 0) {
            return;
        }
        std::set<std::size_t> newSelection = selectedIndices_;
        newSelection.erase(index);
        replaceSelection(std::move(newSelection));
    }

    void ListView::toggleSelection(std::size_t index) {
        if (selectedIndices_.count(index) != 0) {
            removeFromSelection(index);
        } else {
            addToSelection(index);
        }
    }

    void ListView::selectRange(std::size_t first, std::size_t last) {
        std::size_t lo = first < last ? first : last;
        std::size_t hi = first < last ? last : first;
        std::set<std::size_t> newSelection;
        for (std::size_t i = lo; i <= hi; ++i) {
            newSelection.insert(i);
        }
        replaceSelection(std::move(newSelection));
    }

    void ListView::clearSelection() {
        replaceSelection(std::set<std::size_t>());
    }

    void ListView::paint(BLContext& ctx) {
        Rect clientBounds = getClientBounds();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return;
        }

        std::size_t count = controller_->itemCount();
        if (count == 0) {
            return;
        }

        // Fired before scrollOffsetY_ is read below (matching
        // TextControl::paint()'s own ordering) - not after the row loop.
        // A hosting ScrollView's handleContentRequestScrollIntoView()
        // updates scrollOffsetY_ synchronously (setValue() ->
        // onValueChanged -> handleVBarValueChanged() ->
        // onScrollOffsetChanged.syncCall() -> handleScrollOffsetChanged()
        // above), so firing this first lets the very same paint() pass
        // already draw rows at the corrected offset. Firing it after (the
        // original ordering) meant this frame's rows were drawn with the
        // stale pre-adjustment offset, and the corrected scroll position
        // only became visible on the *next* paint() - a real, confirmed
        // one-frame display lag on every arrow-key/selection-driven
        // scroll (e.g. End wouldn't visibly scroll until a second
        // keypress).
        //
        // Only fires when selectedIndex()/keyboardHighlightedIndex_ has
        // actually *changed* since the last paint() that fired it - a
        // real, confirmed live bug otherwise: firing unconditionally
        // every single paint() (whenever either had a value at all, not
        // just on a real change) meant dragging this ListView's own
        // hosting ScrollView's scrollbar - which itself triggers a
        // repaint via handleScrollOffsetChanged()'s style().markDirty() -
        // immediately snapped straight back to the still-selected row on
        // the very next paint(), so a user could never actually scroll a
        // selected row *out* of view at all.
        std::optional<std::size_t> primaryForScroll = selectedIndex();
        if (primaryForScroll.has_value() && primaryForScroll != lastScrolledIntoViewSelectedIndex_) {
            Rect selectedRect(0.0f, controller_->itemOffset(*primaryForScroll), clientBounds.width(),
                controller_->itemHeight(*primaryForScroll));
            onRequestScrollIntoView(*this, selectedRect);
        }
        lastScrolledIntoViewSelectedIndex_ = primaryForScroll;

        if (keyboardHighlightedIndex_.has_value() && keyboardHighlightedIndex_ != lastScrolledIntoViewHighlightedIndex_) {
            Rect highlightedRect(0.0f, controller_->itemOffset(*keyboardHighlightedIndex_), clientBounds.width(),
                controller_->itemHeight(*keyboardHighlightedIndex_));
            onRequestScrollIntoView(*this, highlightedRect);
        }
        lastScrolledIntoViewHighlightedIndex_ = keyboardHighlightedIndex_;

        ctx.save();
        ctx.translate(clientBounds.left(), clientBounds.top());
        ctx.translate(0.0f, -scrollOffsetY_);

        std::size_t firstVisible = controller_->indexAt(scrollOffsetY_);
        float y = controller_->itemOffset(firstVisible);

        for (std::size_t i = firstVisible; i < count && y < scrollOffsetY_ + clientBounds.height(); ++i) {
            // createItem() never returns nullptr - it throws instead (see
            // ItemController::instantiateItem()'s own doc comment,
            // controllers.h) - a null Item here would only ever mean a
            // real, silent configuration bug (an unregistered Item class),
            // never a legitimate "this row has nothing" state, so there's
            // nothing to skip past.
            ListItem* item = controller_->createItem(i);

            // Item (items.h) is deliberately not a View, so nothing ever
            // calls ViewStyle::setView() for its owned style the way
            // View::setStyle() normally would - without this, a
            // ThemedViewStyle (viewstyle.h) swapped in via setStyle()
            // can't resolve a live HWND (view()->rootView()->windowHandle())
            // and silently draws nothing - a real, confirmed live bug
            // when ListItem used to default to ThemedListItemStyle. Kept
            // here regardless of the current default (plain ViewStyle,
            // unaffected by this) for any caller that swaps in a themed
            // style of their own for the unselected-state chrome.
            item->style().setView(this);

            // setSelected()/setEnabled() (items.h) - not a themed style
            // field - see Item::paint()'s own doc comment for why
            // selected state is a plain flat highlight fill, not a
            // ThemedListItemStyle part.
            item->setSelected(isSelected(i));
            item->setEnabled(isEnabled());
            bool isHovered = hoverHighlightEnabled_ && hoveredIndex_.has_value() && *hoveredIndex_ == i;
            bool isKeyboardHighlighted = keyboardHighlightedIndex_.has_value() && *keyboardHighlightedIndex_ == i;
            item->setHighlighted(isHovered || isKeyboardHighlighted);

            float height = controller_->itemHeight(i);
            if (height <= 0.0f) {
                // A non-positive height would never let y advance -
                // looping forever repainting the same row instead of
                // finishing the frame is worse than failing loudly here,
                // same "fail loud on a genuinely broken invariant"
                // convention ItemController::instantiateItem()'s own
                // throw already uses (controllers.h/.cpp) - a custom
                // ListController::itemHeight() override returning this is
                // a real bug in that override, not a state ListView can
                // do anything sensible with.
                throw std::runtime_error("ListView::paint: ListController::itemHeight() returned a non-positive height");
            }

            Rect rowRect(0.0f, y, clientBounds.width(), height);
            item->paint(ctx, rowRect, i, *controller_);

            controller_->releaseItem(item);
            y += height;
        }

        if (dropGap_.has_value()) {
            const float gapY = *dropGap_ < count ? controller_->itemOffset(*dropGap_) : controller_->itemOffset(count - 1) + controller_->itemHeight(count - 1);
            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
            ctx.fill_rect(BLRect(0.0, double(gapY) - 1.0, double(clientBounds.width()), 2.0));
        }

        ctx.restore();
    }

    void ListView::setRowDragEnabled(bool value) {
        rowDragEnabled_ = value;
        if (!value) {
            dragRow_.reset();
            if (dropGap_.has_value()) {
                dropGap_.reset();
                style().markDirty();
            }
        }
    }

    std::size_t ListView::gapAt(const Point& pt) const {
        const std::size_t count = controller_->itemCount();
        const float localY = pt.y - getClientBounds().top() + scrollOffsetY_;
        if (count == 0 || localY <= 0.0f) {
            return 0;
        }
        const std::size_t row = controller_->indexAt(localY);
        if (row >= count) {
            return count;
        }
        return localY < controller_->itemOffset(row) + controller_->itemHeight(row) * 0.5f ? row : row + 1;
    }

    SyncReturn ListView::handleMouseUp(View& /*sender*/, const Point& /*pt*/, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        const std::optional<std::size_t> from = dragRow_;
        const std::optional<std::size_t> gap = dropGap_;
        dragRow_.reset();
        if (!gap.has_value() || !from.has_value()) {
            return SyncReturn::Ignored;
        }
        dropGap_.reset();
        style().markDirty();
        if (*gap == *from || *gap == *from + 1) {
            return SyncReturn::Handled;
        }
        const std::size_t to = *gap > *from ? *gap - 1 : *gap;
        onRowMoved(*this, *from, to);
        setSelectedIndex(to);
        selectionAnchor_ = to;
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleMouseDown(View& /*sender*/, const Point& pt, std::uint32_t /*btnMask*/, std::uint32_t keyMask) {
        Rect clientBounds = getClientBounds();
        float localY = pt.y - clientBounds.top() + scrollOffsetY_;
        if (localY < 0.0f) {
            return SyncReturn::Ignored;
        }

        std::size_t index = controller_->indexAt(localY);
        if (index >= controller_->itemCount()) {
            return SyncReturn::Ignored;
        }

        if ((keyMask & kmShift) != 0 && selectionAnchor_.has_value()) {
            selectRange(*selectionAnchor_, index);
        } else if ((keyMask & kmCtrl) != 0) {
            toggleSelection(index);
            selectionAnchor_ = index;
        } else {
            setSelectedIndex(index);
            selectionAnchor_ = index;
            if (rowDragEnabled_) {
                dragRow_ = index;
                pressY_ = pt.y;
            }
        }
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleMouseMove(View& /*sender*/, const Point& pt, std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (dragRow_.has_value()) {
            if (btnMask == 0) {
                dragRow_.reset();   // the button came up somewhere this view did not hear about
                if (dropGap_.has_value()) {
                    dropGap_.reset();
                    style().markDirty();
                }
            } else if (dropGap_.has_value() || std::abs(pt.y - pressY_) > kRowDragThreshold) {
                const std::size_t gap = gapAt(pt);
                if (gap != dropGap_) {
                    dropGap_ = gap;
                    style().markDirty();
                }
                return SyncReturn::Handled;
            }
        }
        if (!hoverHighlightEnabled_) {
            return SyncReturn::Ignored;
        }

        Rect clientBounds = getClientBounds();
        float localY = pt.y - clientBounds.top() + scrollOffsetY_;

        std::optional<std::size_t> newHoveredIndex;
        if (localY >= 0.0f) {
            std::size_t index = controller_->indexAt(localY);
            if (index < controller_->itemCount()) {
                newHoveredIndex = index;
            }
        }

        if (newHoveredIndex == hoveredIndex_) {
            return SyncReturn::Ignored;
        }
        hoveredIndex_ = newHoveredIndex;
        style().markDirty();
        return SyncReturn::Handled;
    }

    std::size_t ListView::currentKeyboardLead() const {
        if (keyboardHighlightedIndex_.has_value()) {
            return *keyboardHighlightedIndex_;
        }
        if (selectionAnchor_.has_value()) {
            return *selectionAnchor_;
        }
        if (auto sel = selectedIndex(); sel.has_value()) {
            return *sel;
        }
        return 0;
    }

    // Intra-control behavior (which row is selected inside this already-
    // focused ListView), local to this class - same "handled where the
    // control's own state lives" convention TextController's own vkUpArrow/
    // vkLeftArrow/etc. handling and DropDownList::handleKeyDown() already
    // follow, not something UIInputManager (uiinputmanager.h) routes.
    // UIInputManager owns *inter*-control policy instead (which View gets
    // focus at all, Tab/Shift+Tab between them) - it would only come back
    // into play here for a boundary spatial-jump to a different sibling
    // View, which nothing in this codebase does anywhere yet (deliberately
    // out of scope - see uiinputmanager.h's own class comment).
    SyncReturn ListView::handleKeyDown(View& /*sender*/, std::uint32_t keyMask, int /*keyCharVal*/, int /*repeatCount*/, std::uint32_t VKeyCode) {
        std::size_t count = controller_->itemCount();
        if (count == 0) {
            return SyncReturn::Ignored;
        }

        if (VKeyCode == vkSpaceBar) {
            // The other half of Ctrl+Arrow's "move a preview highlight
            // without touching real selection" contract - toggles
            // whatever's currently highlighted into/out of the real
            // selection. A plain (non-Ctrl) Space is left alone - Control
            // itself already treats a completed Space press like a click
            // via its own onClick tracking, which this shouldn't fight.
            if ((keyMask & kmCtrl) != 0 && keyboardHighlightedIndex_.has_value()) {
                toggleSelection(*keyboardHighlightedIndex_);
                return SyncReturn::Handled;
            }
            return SyncReturn::Ignored;
        }

        std::size_t next;
        bool plainArrowAtOwnBoundary = false;
        switch (VKeyCode) {
            case vkUpArrow: {
                std::size_t lead = currentKeyboardLead();
                next = (lead > 0) ? lead - 1 : 0;
                plainArrowAtOwnBoundary = (next == lead);
                break;
            }
            case vkDownArrow: {
                std::size_t lead = currentKeyboardLead();
                next = (lead + 1 < count) ? lead + 1 : count - 1;
                plainArrowAtOwnBoundary = (next == lead);
                break;
            }
            case vkHome:
                next = 0;
                break;
            case vkEnd:
                next = count - 1;
                break;
            default:
                return SyncReturn::Ignored;
        }

        bool shift = (keyMask & kmShift) != 0;
        bool ctrl = (keyMask & kmCtrl) != 0;

        if (!shift && !ctrl && plainArrowAtOwnBoundary) {
            // Already at the first/last row - nothing left to do locally,
            // so unlike every other case below (which always reports
            // Handled even when next happens to equal the current
            // selection already), this specifically reports Ignored -
            // RootView::keyEvent's arrow-key routing (rootview.cpp) reads
            // that as "the focused View didn't want this" and falls back
            // to UIInputManager::routeArrowKeyDown()'s cross-control
            // spatial jump (uiinputmanager.cpp) instead of silently
            // re-selecting the same row. Shift/Ctrl-modified Up/Down
            // deliberately stay Handled even at the boundary below -
            // those are local selection-extension/preview gestures, not
            // something that should eject focus out of this control
            // mid-gesture.
            return SyncReturn::Ignored;
        }

        if (ctrl && !shift) {
            // Move only - see handleKeyDown()'s own doc comment (controls.h).
            setKeyboardHighlightedIndex(next);
        } else if (shift) {
            if (!selectionAnchor_.has_value()) {
                selectionAnchor_ = currentKeyboardLead();
            }
            selectRange(*selectionAnchor_, next);
            // Tracks the moving edge so a repeated Shift+Arrow keeps
            // extending from here, not resetting to the anchor every time -
            // see currentKeyboardLead()'s own doc comment (controls.h).
            setKeyboardHighlightedIndex(next);
        } else {
            setSelectedIndex(next);
            selectionAnchor_ = next;
            setKeyboardHighlightedIndex(std::nullopt);
			this->redraw();
        }
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleMouseLeft(View& /*sender*/, const Point& /*pt*/, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!hoveredIndex_.has_value()) {
            return SyncReturn::Ignored;
        }
        hoveredIndex_.reset();
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleQueryContentSize(View& /*sender*/, Size& outSize) {
        outSize = Size(getClientBounds().width(), controller_->totalHeight());
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleScrollOffsetChanged(View& /*sender*/, const Point& offset) {
        scrollOffsetY_ = offset.y;
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn ListView::handleDataChanged(ListController& /*sender*/) {
        onContentSizeChanged(*this);
        style().markDirty();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // TreeView
    // -----------------------------------------------------------------

    TreeView::TreeView() : controller_(createOwned<TreeController>()) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        detail::styleAsListEdit(*editStyle);
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        onMouseDown.add(this, &TreeView::handleMouseDown);
        onMouseMove.add(this, &TreeView::handleMouseMove);
        onMouseLeft.add(this, &TreeView::handleMouseLeft);
        onKeyDown.add(this, &TreeView::handleKeyDown);
        onQueryContentSize.add(this, &TreeView::handleQueryContentSize);
        onScrollOffsetChanged.add(this, &TreeView::handleScrollOffsetChanged);
        onGotFocus.add(this, &TreeView::handleGotFocus);
        onLostFocus.add(this, &TreeView::handleLostFocus);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &TreeView::handleDataChanged);
    }

    TreeView::~TreeView() {
        // See ~ListView().
        dataChangedConnection_.disconnect();
    }

    void TreeView::setKeyboardHighlightedIndex(std::optional<std::size_t> index) {
        if (index.has_value() && *index >= controller_->visibleCount()) {
            index.reset();
        }
        if (index == keyboardHighlightedIndex_) {
            return;
        }
        keyboardHighlightedIndex_ = index;
        style().markDirty();
    }

    SyncReturn TreeView::handleGotFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = true;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleLostFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = false;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    void TreeView::setController(TreeController* controller) {
        if (controller == nullptr || controller == controller_) {
            return;
        }
        dataChangedConnection_.disconnect();
        controller_ = adoptController(*this, controller_, controller);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &TreeView::handleDataChanged);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TreeView::setModel(TreeModel* model) {
        controller_->setModel(model);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TreeView::setHoverHighlightEnabled(bool value) {
        hoverHighlightEnabled_ = value;
        if (!hoverHighlightEnabled_ && hoveredVisibleIndex_.has_value()) {
            hoveredVisibleIndex_.reset();
            style().markDirty();
        }
    }

    void TreeView::setRowHeight(float height) {
        if (height == controller_->defaultItemHeight()) {
            return;
        }
        controller_->setDefaultItemHeight(height);
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TreeView::uiFontChanged() {
        Control::uiFontChanged();
        onContentSizeChanged(*this);
        style().markDirty();
    }

    std::optional<std::vector<std::size_t>> TreeView::selectedPath() const {
        if (selectionAnchorPath_.has_value() && selectedPaths_.count(*selectionAnchorPath_) != 0) {
            return selectionAnchorPath_;
        }
        if (selectedPaths_.empty()) {
            return std::nullopt;
        }
        return *selectedPaths_.begin();
    }

    void TreeView::replaceSelection(std::set<std::vector<std::size_t>> newSelection) {
        if (newSelection == selectedPaths_) {
            return;
        }
        selectedPaths_ = std::move(newSelection);
        style().markDirty();
        onSelectionChanged(*this);
    }

    void TreeView::setSelectedPath(std::optional<std::vector<std::size_t>> path) {
        std::set<std::vector<std::size_t>> newSelection;
        if (path.has_value()) {
            newSelection.insert(*path);
        }
        replaceSelection(std::move(newSelection));
    }

    void TreeView::addToSelection(const std::vector<std::size_t>& path) {
        if (selectedPaths_.count(path) != 0) {
            return;
        }
        std::set<std::vector<std::size_t>> newSelection = selectedPaths_;
        newSelection.insert(path);
        replaceSelection(std::move(newSelection));
    }

    void TreeView::removeFromSelection(const std::vector<std::size_t>& path) {
        if (selectedPaths_.count(path) == 0) {
            return;
        }
        std::set<std::vector<std::size_t>> newSelection = selectedPaths_;
        newSelection.erase(path);
        replaceSelection(std::move(newSelection));
    }

    void TreeView::toggleSelection(const std::vector<std::size_t>& path) {
        if (selectedPaths_.count(path) != 0) {
            removeFromSelection(path);
        } else {
            addToSelection(path);
        }
    }

    void TreeView::selectRange(const std::vector<std::size_t>& first, const std::vector<std::size_t>& last) {
        std::optional<std::size_t> firstIndex = controller_->visibleIndexOf(first);
        std::optional<std::size_t> lastIndex = controller_->visibleIndexOf(last);
        if (!firstIndex.has_value() || !lastIndex.has_value()) {
            return;
        }
        std::size_t lo = *firstIndex < *lastIndex ? *firstIndex : *lastIndex;
        std::size_t hi = *firstIndex < *lastIndex ? *lastIndex : *firstIndex;
        std::set<std::vector<std::size_t>> newSelection;
        for (std::size_t i = lo; i <= hi; ++i) {
            newSelection.insert(controller_->pathAt(i));
        }
        replaceSelection(std::move(newSelection));
    }

    void TreeView::clearSelection() {
        replaceSelection(std::set<std::vector<std::size_t>>());
    }

    void TreeView::paint(BLContext& ctx) {
        Rect clientBounds = getClientBounds();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return;
        }

        std::size_t count = controller_->visibleCount();
        if (count == 0) {
            return;
        }

        // Fired before scrollOffsetY_ is read below - see the matching
        // comment in ListView::paint() for why (same synchronous
        // scrollOffsetY_ update chain, same one-frame-lag bug otherwise).
        //
        // Only fires when selectedPath()/keyboardHighlightedIndex_ has
        // actually *changed* since the last paint() that fired it - see
        // ListView::paint()'s own comment (controls.cpp) for the real,
        // confirmed live bug this fixes (scrolling the selected row out
        // of view via this TreeView's own hosting ScrollView's scrollbar
        // immediately snapped straight back to it on the very next
        // paint(), since that repaint alone used to be enough to re-fire
        // this unconditionally).
        std::optional<std::vector<std::size_t>> primaryForScroll = selectedPath();
        if (primaryForScroll.has_value() && primaryForScroll != lastScrolledIntoViewSelectedPath_) {
            std::optional<std::size_t> primaryIndexForScroll = controller_->visibleIndexOf(*primaryForScroll);
            if (primaryIndexForScroll.has_value()) {
                Rect selectedRect(0.0f, controller_->itemOffset(*primaryIndexForScroll), clientBounds.width(),
                    controller_->itemHeight(*primaryIndexForScroll));
                onRequestScrollIntoView(*this, selectedRect);
            }
        }
        lastScrolledIntoViewSelectedPath_ = primaryForScroll;

        if (keyboardHighlightedIndex_.has_value() && keyboardHighlightedIndex_ != lastScrolledIntoViewHighlightedIndex_) {
            Rect highlightedRect(0.0f, controller_->itemOffset(*keyboardHighlightedIndex_), clientBounds.width(),
                controller_->itemHeight(*keyboardHighlightedIndex_));
            onRequestScrollIntoView(*this, highlightedRect);
        }
        lastScrolledIntoViewHighlightedIndex_ = keyboardHighlightedIndex_;

        ctx.save();
        ctx.translate(clientBounds.left(), clientBounds.top());
        ctx.translate(0.0f, -scrollOffsetY_);

        std::size_t firstVisible = controller_->indexAt(scrollOffsetY_);
        float y = controller_->itemOffset(firstVisible);

        for (std::size_t i = firstVisible; i < count && y < scrollOffsetY_ + clientBounds.height(); ++i) {
            std::vector<std::size_t> path = controller_->pathAt(i);
            TreeItem* item = controller_->createItem(path);

            item->style().setView(this);
            item->setSelected(isSelected(path));
            item->setEnabled(isEnabled());
            bool isKeyboardHighlighted = keyboardHighlightedIndex_.has_value() && *keyboardHighlightedIndex_ == i;
            item->setHighlighted((hoverHighlightEnabled_ && hoveredVisibleIndex_.has_value() && *hoveredVisibleIndex_ == i) || isKeyboardHighlighted);

            float height = controller_->itemHeight(i);
            if (height <= 0.0f) {
                throw std::runtime_error("TreeView::paint: TreeController::itemHeight() returned a non-positive height");
            }

            Rect rowRect(0.0f, y, clientBounds.width(), height);
            item->paint(ctx, rowRect, path, *controller_);

            controller_->releaseItem(item);
            y += height;
        }

        ctx.restore();
    }

    std::optional<Rect> TreeView::rectForPath(const std::vector<std::size_t>& path) const {
        std::optional<std::size_t> visibleIndex = controller_->visibleIndexOf(path);
        if (!visibleIndex.has_value()) {
            return std::nullopt;
        }

        Rect clientBounds = getClientBounds();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return std::nullopt;
        }

        float y = controller_->itemOffset(*visibleIndex) - scrollOffsetY_;
        float height = controller_->itemHeight(*visibleIndex);
        return Rect(clientBounds.left(), clientBounds.top() + y, clientBounds.width(), height);
    }

    std::optional<std::size_t> TreeView::visibleIndexAtY(float localY) const {
        if (localY < 0.0f) {
            return std::nullopt;
        }
        std::size_t index = controller_->indexAt(localY);
        if (index >= controller_->visibleCount()) {
            return std::nullopt;
        }
        return index;
    }

    bool TreeView::isOverGlyph(float localX, std::size_t depth) const {
        float glyphLeft = float(depth) * kTreeIndentWidth;
        float glyphRight = glyphLeft + kTreeGlyphWidth;
        return localX >= glyphLeft && localX < glyphRight;
    }

    SyncReturn TreeView::handleMouseDown(View& /*sender*/, const Point& pt, std::uint32_t /*btnMask*/, std::uint32_t keyMask) {
        Rect clientBounds = getClientBounds();
        float localY = pt.y - clientBounds.top() + scrollOffsetY_;
        std::optional<std::size_t> visibleIndex = visibleIndexAtY(localY);
        if (!visibleIndex.has_value()) {
            return SyncReturn::Ignored;
        }

        std::vector<std::size_t> path = controller_->pathAt(*visibleIndex);

        float localX = pt.x - clientBounds.left();
        TreeModel* treeModel = controller_->model();
        bool hasChildren = treeModel != nullptr && treeModel->hasChildren(path);
        if (hasChildren && isOverGlyph(localX, treeDepthOf(path))) {
            controller_->toggleExpanded(path);
            return SyncReturn::Handled;
        }

        if (std::optional<Rect> row = rectForPath(path)) {
            bool claimed = false;
            onRowPressed.syncCallFirst(*this, path, Point(pt.x - row->left(), pt.y - row->top()), keyMask, claimed);
            if (claimed) {
                return SyncReturn::Handled;
            }
        }

        if ((keyMask & kmShift) != 0 && selectionAnchorPath_.has_value()) {
            selectRange(*selectionAnchorPath_, path);
        } else if ((keyMask & kmCtrl) != 0) {
            toggleSelection(path);
            selectionAnchorPath_ = path;
        } else {
            setSelectedPath(path);
            selectionAnchorPath_ = path;
        }
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleMouseMove(View& /*sender*/, const Point& pt, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!hoverHighlightEnabled_) {
            return SyncReturn::Ignored;
        }

        Rect clientBounds = getClientBounds();
        float localY = pt.y - clientBounds.top() + scrollOffsetY_;
        std::optional<std::size_t> newHoveredIndex = visibleIndexAtY(localY);

        if (newHoveredIndex == hoveredVisibleIndex_) {
            return SyncReturn::Ignored;
        }
        hoveredVisibleIndex_ = newHoveredIndex;
        style().markDirty();
        return SyncReturn::Handled;
    }

    std::size_t TreeView::currentKeyboardLead() const {
        if (keyboardHighlightedIndex_.has_value()) {
            return *keyboardHighlightedIndex_;
        }
        if (selectionAnchorPath_.has_value()) {
            if (auto idx = controller_->visibleIndexOf(*selectionAnchorPath_); idx.has_value()) {
                return *idx;
            }
        }
        if (auto sel = selectedPath(); sel.has_value()) {
            if (auto idx = controller_->visibleIndexOf(*sel); idx.has_value()) {
                return *idx;
            }
        }
        return 0;
    }

    // Same "intra-control, not UIInputManager" reasoning as ListView::
    // handleKeyDown()'s own doc comment (controls.h).
    SyncReturn TreeView::handleKeyDown(View& /*sender*/, std::uint32_t keyMask, int /*keyCharVal*/, int /*repeatCount*/, std::uint32_t VKeyCode) {
        std::size_t count = controller_->visibleCount();
        if (count == 0) {
            return SyncReturn::Ignored;
        }

        if (VKeyCode == vkSpaceBar) {
            // See ListView::handleKeyDown()'s own Ctrl+Space handling
            // (controls.cpp) - same contract, path-keyed.
            if ((keyMask & kmCtrl) != 0 && keyboardHighlightedIndex_.has_value()) {
                toggleSelection(controller_->pathAt(*keyboardHighlightedIndex_));
                return SyncReturn::Handled;
            }
            return SyncReturn::Ignored;
        }

        if (VKeyCode == vkLeftArrow || VKeyCode == vkRightArrow) {
            std::vector<std::size_t> path = controller_->pathAt(currentKeyboardLead());
            TreeModel* treeModel = controller_->model();
            bool hasChildren = treeModel != nullptr && treeModel->hasChildren(path);
            bool expanded = hasChildren && controller_->isExpanded(path);

            if (VKeyCode == vkLeftArrow) {
                if (expanded) {
                    controller_->setExpanded(path, false);
                    return SyncReturn::Handled;
                }
                // Already collapsed (or a leaf) - move to the parent path,
                // if there is one. An empty path (path.size() == 1, a
                // top-level node) has no parent - nothing left to do.
                if (path.size() <= 1) {
                    return SyncReturn::Ignored;
                }
                path.pop_back();
                if (auto idx = controller_->visibleIndexOf(path); idx.has_value()) {
                    setSelectedPath(path);
                    selectionAnchorPath_ = path;
                    setKeyboardHighlightedIndex(std::nullopt);
                    return SyncReturn::Handled;
                }
                return SyncReturn::Ignored;
            }

            // vkRightArrow
            if (hasChildren && !expanded) {
                controller_->setExpanded(path, true);
                return SyncReturn::Handled;
            }
            if (expanded) {
                path.push_back(0);
                if (auto idx = controller_->visibleIndexOf(path); idx.has_value()) {
                    setSelectedPath(path);
                    selectionAnchorPath_ = path;
                    setKeyboardHighlightedIndex(std::nullopt);
                    return SyncReturn::Handled;
                }
            }
            return SyncReturn::Ignored;
        }

        std::size_t next;
        bool plainArrowAtOwnBoundary = false;
        switch (VKeyCode) {
            case vkUpArrow: {
                std::size_t lead = currentKeyboardLead();
                next = (lead > 0) ? lead - 1 : 0;
                plainArrowAtOwnBoundary = (next == lead);
                break;
            }
            case vkDownArrow: {
                std::size_t lead = currentKeyboardLead();
                next = (lead + 1 < count) ? lead + 1 : count - 1;
                plainArrowAtOwnBoundary = (next == lead);
                break;
            }
            case vkHome:
                next = 0;
                break;
            case vkEnd:
                next = count - 1;
                break;
            default:
                return SyncReturn::Ignored;
        }

        bool shift = (keyMask & kmShift) != 0;
        bool ctrl = (keyMask & kmCtrl) != 0;

        if (!shift && !ctrl && plainArrowAtOwnBoundary) {
            // Same "hand off to UIInputManager's cross-control spatial
            // jump instead of silently re-selecting the same row" reasoning
            // as ListView::handleKeyDown()'s own Up/Down boundary case
            // (controls.cpp) - kept ahead of nextPath's own computation
            // below since there's nothing to do with it in this case.
            return SyncReturn::Ignored;
        }

        std::vector<std::size_t> nextPath = controller_->pathAt(next);

        if (ctrl && !shift) {
            setKeyboardHighlightedIndex(next);
        } else if (shift) {
            if (!selectionAnchorPath_.has_value()) {
                selectionAnchorPath_ = controller_->pathAt(currentKeyboardLead());
            }
            selectRange(*selectionAnchorPath_, nextPath);
            setKeyboardHighlightedIndex(next);
        } else {
            setSelectedPath(nextPath);
            selectionAnchorPath_ = nextPath;
            setKeyboardHighlightedIndex(std::nullopt);
        }
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleMouseLeft(View& /*sender*/, const Point& /*pt*/, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (!hoveredVisibleIndex_.has_value()) {
            return SyncReturn::Ignored;
        }
        hoveredVisibleIndex_.reset();
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleQueryContentSize(View& /*sender*/, Size& outSize) {
        outSize = Size(getClientBounds().width(), controller_->totalHeight());
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleScrollOffsetChanged(View& /*sender*/, const Point& offset) {
        scrollOffsetY_ = offset.y;
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn TreeView::handleDataChanged(TreeController& /*sender*/) {
        onContentSizeChanged(*this);
        style().markDirty();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // TableView
    // -----------------------------------------------------------------

    namespace {
        // Spreadsheet-style column label: 0 -> "A", 25 -> "Z", 26 -> "AA", ...
        std::string spreadsheetColumnLabel(std::size_t column) {
            std::string label;
            std::size_t n = column + 1;
            while (n > 0) {
                std::size_t rem = (n - 1) % 26;
                label.insert(label.begin(), char('A' + rem));
                n = (n - 1) / 26;
            }
            return label;
        }

        // Draws text left-aligned (or centered) and vertically centered in rect - the same
        // BLFont/glyph-buffer idiom as the other controls here, clipped to rect so a long label
        // can't bleed into a neighboring header cell.
        void paintTableText(BLContext& ctx, const Rect& rect, const std::string& text, BLRgba32 color, bool centered) {
            if (text.empty() || rect.size().width <= 0.0f || rect.size().height <= 0.0f) {
                return;
            }

            Font font = FontManager::getSystemFont(SystemUIFont::Message);
            BLFont* blFont = font.blFont();
            if (blFont == nullptr || !blFont->is_valid()) {
                return;
            }

            const BLFontMetrics& fontMetrics = blFont->metrics();
            double textHeight = fontMetrics.ascent + fontMetrics.descent;

            double x = rect.left() + 4.0;
            if (centered) {
                x = rect.left() + (rect.size().width - textWidth(*blFont, text)) * 0.5;
            }
            double y = rect.top() + (rect.size().height - textHeight) * 0.5 + fontMetrics.ascent;

            ctx.save();
            ctx.clip_to_rect(BLRect(rect.left(), rect.top(), rect.size().width, rect.size().height));
            ctx.set_fill_style(color);
            fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text);
            ctx.restore();
        }
    }

    TableView::TableView() : controller_(createOwned<TableController>()) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        detail::styleAsListEdit(*editStyle);
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        onMouseDown.add(this, &TableView::handleMouseDown);
        onMouseMove.add(this, &TableView::handleMouseMove);
        onMouseUp.add(this, &TableView::handleMouseUp);
        onKeyDown.add(this, &TableView::handleKeyDown);
        onQueryContentSize.add(this, &TableView::handleQueryContentSize);
        onScrollOffsetChanged.add(this, &TableView::handleScrollOffsetChanged);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &TableView::handleDataChanged);
    }

    TableView::~TableView() {
        // See ~ListView().
        dataChangedConnection_.disconnect();
    }

    void TableView::setController(TableController* controller) {
        if (controller == nullptr) {
            throw std::runtime_error("TableView::setController: controller must not be null");
        }
        if (controller == controller_) {
            return;
        }
        dataChangedConnection_.disconnect();
        controller_ = adoptController(*this, controller_, controller);
        dataChangedConnection_ = controller_->onDataChanged.add(this, &TableView::handleDataChanged);
        activeRow_.reset();
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TableView::setModel(TableModel* model) {
        controller_->setModel(model);
        activeRow_.reset();
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TableView::uiFontChanged() {
        Control::uiFontChanged();
        onContentSizeChanged(*this);
        style().markDirty();
    }

    void TableView::setHeadersVisible(bool value) {
        if (headersVisible_ == value) {
            return;
        }
        headersVisible_ = value;
        onContentSizeChanged(*this);
        style().markDirty();
    }

    float TableView::gutterWidth() const {
        return headersVisible_ ? controller_->rowHeaderWidth() : 0.0f;
    }

    float TableView::headerHeight() const {
        return headersVisible_ ? controller_->resolvedHeaderHeight() : 0.0f;
    }

    std::size_t TableView::activeRow() const {
        if (!activeRow_.has_value()) {
            throw std::runtime_error("TableView::activeRow: no active cell");
        }
        return *activeRow_;
    }

    std::size_t TableView::activeColumn() const {
        if (!activeRow_.has_value()) {
            throw std::runtime_error("TableView::activeColumn: no active cell");
        }
        return activeColumn_;
    }

    std::optional<CellRange> TableView::selectedRange() const {
        if (!activeRow_.has_value()) {
            return std::nullopt;
        }
        std::size_t rows = controller_->rowCount();
        std::size_t columns = controller_->columnCount();
        if (rows == 0 || columns == 0) {
            return std::nullopt;
        }

        CellRange range;
        range.firstRow = anchorRow_ < *activeRow_ ? anchorRow_ : *activeRow_;
        range.lastRow = anchorRow_ < *activeRow_ ? *activeRow_ : anchorRow_;
        range.firstColumn = anchorColumn_ < activeColumn_ ? anchorColumn_ : activeColumn_;
        range.lastColumn = anchorColumn_ < activeColumn_ ? activeColumn_ : anchorColumn_;
        if (columnSelection_) {
            range.firstRow = 0;
            range.lastRow = rows - 1;
        }
        if (rowSelection_) {
            range.firstColumn = 0;
            range.lastColumn = columns - 1;
        }
        return range;
    }

    bool TableView::isCellSelected(std::size_t row, std::size_t column) const {
        std::optional<CellRange> range = selectedRange();
        return range.has_value() && range->contains(row, column);
    }

    void TableView::setActiveCell(std::size_t row, std::size_t column, bool extend) {
        std::size_t rows = controller_->rowCount();
        std::size_t columns = controller_->columnCount();
        if (rows == 0 || columns == 0) {
            return;
        }
        row = row < rows ? row : rows - 1;
        column = column < columns ? column : columns - 1;

        std::optional<CellRange> before = selectedRange();
        std::optional<std::size_t> beforeRow = activeRow_;
        std::size_t beforeColumn = activeColumn_;

        if (!extend || !activeRow_.has_value()) {
            anchorRow_ = row;
            anchorColumn_ = column;
            columnSelection_ = false;
            rowSelection_ = false;
        }
        activeRow_ = row;
        activeColumn_ = column;

        std::optional<CellRange> after = selectedRange();
        bool rangeChanged = before.has_value() != after.has_value()
            || (before.has_value() && (before->firstRow != after->firstRow || before->lastRow != after->lastRow
                || before->firstColumn != after->firstColumn || before->lastColumn != after->lastColumn));

        requestCellVisible(row, column);
        style().markDirty();
        if (rangeChanged || beforeRow != activeRow_ || beforeColumn != activeColumn_) {
            onSelectionChanged(*this);
        }
    }

    void TableView::selectColumn(std::size_t column, bool extend) {
        setActiveCell(0, column, extend);
        if (!extend) {
            columnSelection_ = true;
            rowSelection_ = false;
        }
        style().markDirty();
        onSelectionChanged(*this);
    }

    void TableView::selectRow(std::size_t row, bool extend) {
        setActiveCell(row, 0, extend);
        if (!extend) {
            rowSelection_ = true;
            columnSelection_ = false;
        }
        style().markDirty();
        onSelectionChanged(*this);
    }

    void TableView::selectAll() {
        std::size_t rows = controller_->rowCount();
        std::size_t columns = controller_->columnCount();
        if (rows == 0 || columns == 0) {
            return;
        }
        anchorRow_ = 0;
        anchorColumn_ = 0;
        activeRow_ = rows - 1;
        activeColumn_ = columns - 1;
        columnSelection_ = false;
        rowSelection_ = false;
        style().markDirty();
        onSelectionChanged(*this);
    }

    void TableView::clearSelection() {
        if (!activeRow_.has_value()) {
            return;
        }
        activeRow_.reset();
        columnSelection_ = false;
        rowSelection_ = false;
        style().markDirty();
        onSelectionChanged(*this);
    }

    // The rect handed to onRequestScrollIntoView is in content coordinates (the ScrollView
    // viewport's own space, which includes the pinned header strip and gutter), grown up/left by
    // the header/gutter size so a cell is never "scrolled into view" underneath them.
    void TableView::scrollCellIntoView(std::size_t row, std::size_t column) {
        const std::size_t rows = controller_->rowCount();
        const std::size_t columns = controller_->columnCount();
        if (rows == 0 || columns == 0) {
            return;
        }
        requestCellVisible(row < rows ? row : rows - 1, column < columns ? column : columns - 1);
    }

    void TableView::requestCellVisible(std::size_t row, std::size_t column) {
        float gutter = gutterWidth();
        float header = headerHeight();
        float cellLeft = gutter + controller_->columnOffset(column);
        float cellTop = header + controller_->rowOffset(row);
        Rect cellRect(cellLeft - gutter, cellTop - header,
            controller_->columnWidth(column) + gutter, controller_->resolvedRowHeight() + header);
        onRequestScrollIntoView(*this, cellRect);
    }

    Rect TableView::cellBounds(std::size_t row, std::size_t column) const {
        Rect client = getClientBounds();
        float x = client.left() + gutterWidth() + controller_->columnOffset(column) - scrollOffset_.x;
        float y = client.top() + headerHeight() + controller_->rowOffset(row) - scrollOffset_.y;
        return Rect(x, y, controller_->columnWidth(column), controller_->resolvedRowHeight());
    }

    TableView::Hit TableView::hitTest(const Point& pt) const {
        Hit hit;
        Rect clientBounds = getClientBounds();
        float x = pt.x - clientBounds.left();
        float y = pt.y - clientBounds.top();
        float gutter = gutterWidth();
        float header = headerHeight();
        if (x < 0.0f || y < 0.0f) {
            return hit;
        }

        std::size_t columns = controller_->columnCount();
        std::size_t rows = controller_->rowCount();

        if (y < header) {
            if (x < gutter) {
                hit.kind = HitKind::Corner;
                return hit;
            }
            float contentX = x - gutter + scrollOffset_.x;
            std::size_t column = controller_->columnAt(contentX);
            if (column >= columns) {
                return hit;
            }
            constexpr float kGrip = 3.0f;
            float left = controller_->columnOffset(column);
            float right = left + controller_->columnWidth(column);
            if (right - contentX <= kGrip) {
                hit.kind = HitKind::ColumnBorder;
                hit.column = column;
            } else if (contentX - left <= kGrip && column > 0) {
                hit.kind = HitKind::ColumnBorder;
                hit.column = column - 1;
            } else {
                hit.kind = HitKind::ColumnHeader;
                hit.column = column;
            }
            return hit;
        }

        std::size_t row = controller_->rowAt(y - header + scrollOffset_.y);
        if (row >= rows) {
            return hit;
        }
        hit.row = row;
        if (x < gutter) {
            hit.kind = HitKind::RowHeader;
            return hit;
        }
        std::size_t column = controller_->columnAt(x - gutter + scrollOffset_.x);
        if (column >= columns) {
            return hit;
        }
        hit.kind = HitKind::Cell;
        hit.column = column;
        return hit;
    }

    void TableView::paint(BLContext& ctx) {
        Rect clientBounds = getClientBounds();
        if (clientBounds.width() <= 0.0f || clientBounds.height() <= 0.0f) {
            return;
        }

        std::size_t rows = controller_->rowCount();
        std::size_t columns = controller_->columnCount();
        float gutter = gutterWidth();
        float header = headerHeight();
        float rowHeight = controller_->resolvedRowHeight();
        if (rowHeight <= 0.0f) {
            throw std::runtime_error("TableView::paint: TableController::resolvedRowHeight() must be positive");
        }

        float viewWidth = clientBounds.width();
        float viewHeight = clientBounds.height();
        BLRgba32 gridColor = UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32();
        BLRgba32 textColor = UIColorManager::colorFor(UIColorRole::ControlText).toBLRgba32();
        BLRgba32 headerColor = UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32();
        BLRgba32 accentColor = UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32();

        ctx.save();
        ctx.translate(clientBounds.left(), clientBounds.top());
        ctx.clip_to_rect(BLRect(0.0, 0.0, viewWidth, viewHeight));

        std::optional<CellRange> range = selectedRange();

        // ---- Cells: only the visible rows x columns are ever touched. ----
        if (rows > 0 && columns > 0) {
            ctx.save();
            ctx.clip_to_rect(BLRect(gutter, header, viewWidth - gutter, viewHeight - header));

            // Derived from the offset each frame (never accumulated) - see the class comment on
            // float scroll-offset precision.
            std::size_t firstRow = std::size_t(std::floor(double(scrollOffset_.y) / double(rowHeight)));
            std::size_t firstColumn = controller_->columnAt(scrollOffset_.x);
            if (firstRow >= rows) {
                firstRow = rows - 1;
            }
            if (firstColumn >= columns) {
                firstColumn = columns - 1;
            }

            float firstColumnLeft = gutter + controller_->columnOffset(firstColumn) - scrollOffset_.x;
            for (std::size_t r = firstRow; r < rows; ++r) {
                float y = header + float(double(r) * double(rowHeight) - double(scrollOffset_.y));
                if (y >= viewHeight) {
                    break;
                }

                float x = firstColumnLeft;
                for (std::size_t c = firstColumn; c < columns && x < viewWidth; ++c) {
                    float width = controller_->columnWidth(c);

                    // createItem() never returns nullptr - it throws instead (see
                    // ItemController::instantiateItem()). Item isn't a View, so it needs its
                    // style pointed at this one by hand - see ListView::paint()'s comment.
                    TableItem* item = controller_->createItem(r, c);
                    item->style().setView(this);

                    bool isActive = activeRow_.has_value() && *activeRow_ == r && activeColumn_ == c;
                    // As in a spreadsheet, the active cell stays unfilled inside a tinted range.
                    item->setSelected(!isActive && range.has_value() && range->contains(r, c));
                    item->setHighlighted(false);
                    item->setEnabled(isEnabled());

                    // Each cell clips its own text: a long value must not run into the cells beside it.
                    ctx.save();
                    ctx.clip_to_rect(BLRect(x, y, width, rowHeight));
                    item->paint(ctx, Rect(x, y, width, rowHeight), r, c, *controller_);
                    ctx.restore();
                    controller_->releaseItem(item);
                    x += width;
                }
            }

            // Grid lines, one stroked path for all of them.
            float contentRight = gutter + controller_->totalWidth() - scrollOffset_.x;
            float contentBottom = header + controller_->totalHeight() - scrollOffset_.y;
            float gridRight = contentRight < viewWidth ? contentRight : viewWidth;
            float gridBottom = contentBottom < viewHeight ? contentBottom : viewHeight;

            BLPath grid;
            float x = firstColumnLeft;
            for (std::size_t c = firstColumn; c < columns && x < viewWidth; ++c) {
                x += controller_->columnWidth(c);
                double px = std::floor(x) - 0.5;
                grid.move_to(px, header);
                grid.line_to(px, gridBottom);
            }
            for (std::size_t r = firstRow; r < rows; ++r) {
                float y = header + float(double(r + 1) * double(rowHeight) - double(scrollOffset_.y));
                if (y - rowHeight >= viewHeight) {
                    break;
                }
                double py = std::floor(y) - 0.5;
                grid.move_to(gutter, py);
                grid.line_to(gridRight, py);
            }
            ctx.set_stroke_style(gridColor);
            ctx.set_stroke_width(1.0);
            ctx.stroke_path(grid);

            // Active cell: a heavier accent border drawn over the grid.
            if (activeRow_.has_value()) {
                double ax = gutter + controller_->columnOffset(activeColumn_) - scrollOffset_.x;
                double ay = header + double(*activeRow_) * double(rowHeight) - double(scrollOffset_.y);
                ctx.set_stroke_style(accentColor);
                ctx.set_stroke_width(2.0);
                ctx.stroke_rect(BLRect(ax, ay, controller_->columnWidth(activeColumn_), rowHeight));
            }
            ctx.restore();
        }

        // ---- Pinned headers, painted over the cells. ----
        if (headersVisible_) {
            ctx.save();
            ctx.set_fill_style(headerColor);
            ctx.fill_rect(BLRect(0.0, 0.0, viewWidth, header));
            ctx.fill_rect(BLRect(0.0, header, gutter, viewHeight - header));

            ctx.save();
            ctx.clip_to_rect(BLRect(gutter, 0.0, viewWidth - gutter, header));
            std::size_t firstColumn = columns > 0 ? controller_->columnAt(scrollOffset_.x) : 0;
            if (firstColumn >= columns) {
                firstColumn = columns > 0 ? columns - 1 : 0;
            }
            float x = gutter + controller_->columnOffset(firstColumn) - scrollOffset_.x;
            for (std::size_t c = firstColumn; c < columns && x < viewWidth; ++c) {
                float width = controller_->columnWidth(c);
                std::string title = controller_->model() != nullptr ? controller_->model()->columnTitle(c) : std::string();
                if (title.empty()) {
                    title = spreadsheetColumnLabel(c);
                }
                bool inSelection = range.has_value() && c >= range->firstColumn && c <= range->lastColumn;
                if (inSelection) {
                    ctx.set_fill_style(accentColor);
                    ctx.set_fill_alpha(0.35);
                    ctx.fill_rect(BLRect(x, 0.0, width, header));
                    ctx.set_fill_alpha(1.0);
                }
                ctx.save();
                ctx.clip_to_rect(BLRect(x, 0.0, width, header));
                paintTableText(ctx, Rect(x, 0.0f, width, header), title, textColor, true);
                ctx.restore();
                x += width;
            }
            ctx.restore();

            ctx.save();
            ctx.clip_to_rect(BLRect(0.0, header, gutter, viewHeight - header));
            if (rows > 0) {
                std::size_t firstRow = std::size_t(std::floor(double(scrollOffset_.y) / double(rowHeight)));
                if (firstRow >= rows) {
                    firstRow = rows - 1;
                }
                for (std::size_t r = firstRow; r < rows; ++r) {
                    float y = header + float(double(r) * double(rowHeight) - double(scrollOffset_.y));
                    if (y >= viewHeight) {
                        break;
                    }
                    bool inSelection = range.has_value() && r >= range->firstRow && r <= range->lastRow;
                    if (inSelection) {
                        ctx.set_fill_style(accentColor);
                        ctx.set_fill_alpha(0.35);
                        ctx.fill_rect(BLRect(0.0, y, gutter, rowHeight));
                        ctx.set_fill_alpha(1.0);
                    }
                    paintTableText(ctx, Rect(0.0f, y, gutter, rowHeight), std::to_string(r + 1), textColor, true);
                }
            }
            ctx.restore();

            // Header borders.
            BLPath borders;
            borders.move_to(0.0, std::floor(header) - 0.5);
            borders.line_to(viewWidth, std::floor(header) - 0.5);
            borders.move_to(std::floor(gutter) - 0.5, 0.0);
            borders.line_to(std::floor(gutter) - 0.5, viewHeight);
            x = gutter + controller_->columnOffset(firstColumn) - scrollOffset_.x;
            for (std::size_t c = firstColumn; c < columns && x < viewWidth; ++c) {
                x += controller_->columnWidth(c);
                if (x > gutter) {
                    borders.move_to(std::floor(x) - 0.5, 0.0);
                    borders.line_to(std::floor(x) - 0.5, header);
                }
            }
            ctx.set_stroke_style(gridColor);
            ctx.set_stroke_width(1.0);
            ctx.stroke_path(borders);
            ctx.restore();
        }

        ctx.restore();
    }

    SyncReturn TableView::handleMouseDown(View& /*sender*/, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) {
        bool shift = (keyMask & kmShift) != 0;
        Hit hit = hitTest(pt);
        switch (hit.kind) {
            case HitKind::Cell:
                if ((btnMask & mbmRightButton) != 0) {
                    // A right click inside the selection keeps it (the menu acts on all of it); outside, it selects the cell.
                    std::optional<CellRange> range = selectedRange();
                    if (!range.has_value() || !range->contains(hit.row, hit.column)) {
                        setActiveCell(hit.row, hit.column, false);
                    }
                    onCellContextMenu(*this, hit.row, hit.column, pt);
                    return SyncReturn::Handled;
                }
                setActiveCell(hit.row, hit.column, shift);
                selecting_ = true;
                return SyncReturn::Handled;
            case HitKind::ColumnHeader:
                selectColumn(hit.column, shift);
                onColumnHeaderClicked(*this, hit.column, keyMask);
                return SyncReturn::Handled;
            case HitKind::RowHeader:
                selectRow(hit.row, shift);
                return SyncReturn::Handled;
            case HitKind::Corner:
                selectAll();
                return SyncReturn::Handled;
            case HitKind::ColumnBorder:
                resizingColumn_ = hit.column;
                resizeStartX_ = pt.x;
                resizeStartWidth_ = controller_->columnWidth(hit.column);
                return SyncReturn::Handled;
            case HitKind::None:
                break;
        }
        return SyncReturn::Ignored;
    }

    SyncReturn TableView::handleMouseMove(View& /*sender*/, const Point& pt, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        if (resizingColumn_.has_value()) {
            float width = resizeStartWidth_ + (pt.x - resizeStartX_);
            constexpr float kMinColumnWidth = 20.0f;
            if (width < kMinColumnWidth) {
                width = kMinColumnWidth;
            }
            if (width != controller_->columnWidth(*resizingColumn_)) {
                controller_->setColumnWidth(*resizingColumn_, width);
                onColumnResized(*this, *resizingColumn_);
            }
            return SyncReturn::Handled;
        }

        if (selecting_) {
            // While dragging, a position outside the cell area still extends the range - clamp
            // into the table instead of requiring the pointer to stay over a real cell.
            Rect clientBounds = getClientBounds();
            float x = pt.x - clientBounds.left() - gutterWidth() + scrollOffset_.x;
            float y = pt.y - clientBounds.top() - headerHeight() + scrollOffset_.y;
            std::size_t rows = controller_->rowCount();
            std::size_t columns = controller_->columnCount();
            std::size_t row = y < 0.0f ? 0 : controller_->rowAt(y);
            std::size_t column = x < 0.0f ? 0 : controller_->columnAt(x);
            if (row >= rows) {
                row = rows > 0 ? rows - 1 : 0;
            }
            if (column >= columns) {
                column = columns > 0 ? columns - 1 : 0;
            }
            setActiveCell(row, column, true);
            return SyncReturn::Handled;
        }

        bool onBorder = hitTest(pt).kind == HitKind::ColumnBorder;
        if (onBorder != overColumnBorder_) {
            overColumnBorder_ = onBorder;
            setCursor(Cursor(onBorder ? CursorKind::SizeWE : CursorKind::Arrow));
        }
        return SyncReturn::Ignored;
    }

    SyncReturn TableView::handleMouseUp(View& /*sender*/, const Point& /*pt*/, std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        selecting_ = false;
        resizingColumn_.reset();
        return SyncReturn::Ignored;
    }

    void TableView::moveActiveCell(std::size_t row, std::size_t column, bool extend) {
        setActiveCell(row, column, extend);
    }

    SyncReturn TableView::handleKeyDown(View& /*sender*/, std::uint32_t keyMask, int /*keyCharVal*/, int /*repeatCount*/, std::uint32_t VKeyCode) {
        std::size_t rows = controller_->rowCount();
        std::size_t columns = controller_->columnCount();
        if (rows == 0 || columns == 0) {
            return SyncReturn::Ignored;
        }

        bool shift = (keyMask & kmShift) != 0;
        bool ctrl = (keyMask & kmCtrl) != 0;

        if (ctrl && VKeyCode == vkLetterA) {
            selectAll();
            return SyncReturn::Handled;
        }

        // The cell navigation moves from: the active cell (the moving edge when extending).
        std::size_t row = activeRow_.has_value() ? *activeRow_ : 0;
        std::size_t column = activeRow_.has_value() ? activeColumn_ : 0;
        float pageHeight = getClientBounds().height() - headerHeight();
        const float rowHeight = controller_->resolvedRowHeight();
        std::size_t pageRows = pageHeight > rowHeight ? std::size_t(pageHeight / rowHeight) : 1;

        switch (VKeyCode) {
            case vkUpArrow:
                row = ctrl ? 0 : (row > 0 ? row - 1 : 0);
                break;
            case vkDownArrow:
                row = ctrl ? rows - 1 : (row + 1 < rows ? row + 1 : rows - 1);
                break;
            case vkLeftArrow:
                column = ctrl ? 0 : (column > 0 ? column - 1 : 0);
                break;
            case vkRightArrow:
                column = ctrl ? columns - 1 : (column + 1 < columns ? column + 1 : columns - 1);
                break;
            case vkPgUp:
                row = row > pageRows ? row - pageRows : 0;
                break;
            case vkPgDown:
                row = row + pageRows < rows ? row + pageRows : rows - 1;
                break;
            case vkHome:
                column = 0;
                if (ctrl) {
                    row = 0;
                }
                break;
            case vkEnd:
                column = columns - 1;
                if (ctrl) {
                    row = rows - 1;
                }
                break;
            case vkTab:
                // Wraps to the next/previous row, like a spreadsheet; never extends a range.
                if (shift) {
                    if (column > 0) {
                        --column;
                    } else if (row > 0) {
                        --row;
                        column = columns - 1;
                    }
                } else {
                    if (column + 1 < columns) {
                        ++column;
                    } else if (row + 1 < rows) {
                        ++row;
                        column = 0;
                    }
                }
                shift = false;
                break;
            case vkEnter:
                if (shift) {
                    row = row > 0 ? row - 1 : 0;
                } else {
                    row = row + 1 < rows ? row + 1 : rows - 1;
                }
                shift = false;
                break;
            default:
                return SyncReturn::Ignored;
        }

        moveActiveCell(row, column, shift);
        return SyncReturn::Handled;
    }

    SyncReturn TableView::handleQueryContentSize(View& /*sender*/, Size& outSize) {
        outSize = Size(gutterWidth() + controller_->totalWidth(), headerHeight() + controller_->totalHeight());
        return SyncReturn::Handled;
    }

    SyncReturn TableView::handleScrollOffsetChanged(View& /*sender*/, const Point& offset) {
        scrollOffset_ = offset;
        style().markDirty();
        return SyncReturn::Handled;
    }

    SyncReturn TableView::handleDataChanged(TableController& /*sender*/) {
        onContentSizeChanged(*this);
        style().markDirty();
        return SyncReturn::Handled;
    }

    // -----------------------------------------------------------------
    // DropDownList
    // -----------------------------------------------------------------

    Size DropDownList::desiredSize() const {
        const float width = hasDesiredSizeOverride() ? View::desiredSize().width : bounds().width();
        const ControlSize size = effectiveControlSize();
        return Size(width, FontManager::uiFont(size).controlHeight(size));
    }

    DropDownList::DropDownList() : controller_(createOwned<ListController>()) {
        setVisible(true);
        setAcceptsFocus(true);

        auto editStyle = std::make_unique<ThemedEditStyle>();
        editStyle_ = editStyle.get();
        setStyle(std::move(editStyle));

        onStateChanged.add([this](Control&) {
            editStyle_->enabled = isEnabled();
            style().markDirty();
            return SyncReturn::Handled;
        });
        onMouseDown.add(this, &DropDownList::handleMouseDown);
        onKeyDown.add(this, &DropDownList::handleKeyDown);
        onGotFocus.add(this, &DropDownList::handleGotFocus);
        onLostFocus.add(this, &DropDownList::handleLostFocus);
    }

    SyncReturn DropDownList::handleGotFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = true;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    SyncReturn DropDownList::handleLostFocus(View& /*sender*/) {
        if (editStyle_ != nullptr) {
            editStyle_->focused = false;
            style().markDirty();
        }
        return SyncReturn::Handled;
    }

    // The popup is owned, so it is freed (and its window destroyed) before this goes.
    DropDownList::~DropDownList() = default;

    void DropDownList::notification(Component& component, Operation operation) {
        Control::notification(component, operation);
        if (operation == Operation::Removing && &component == popup_) {
            popup_ = nullptr;
            popupScroll_ = nullptr;
            popupListView_ = nullptr;
        }
    }

    void DropDownList::setController(ListController* controller) {
        if (controller == nullptr || controller == controller_) {
            return;
        }
        // Adopted here first, so the popup list only uses it, and moved off the old one there before that is freed.
        ListController* const previous = controller_;
        controller_ = adoptController<ListController>(*this, nullptr, controller);
        if (popupListView_) {
            popupListView_->setController(controller_);
        }
        if (previous->owner() == this) {
            previous->free();
        }
        ListModel* model = controller_->model();
        if (selectedIndex_.has_value() && (model == nullptr || *selectedIndex_ >= model->size())) {
            selectedIndex_.reset();
        }
        style().markDirty();
    }

    void DropDownList::setModel(ListModel* model) {
        controller_->setModel(model);
        if (selectedIndex_.has_value() && (model == nullptr || *selectedIndex_ >= model->size())) {
            selectedIndex_.reset();
        }
        // The popup list shares controller_, so it already sees the new model - it only needs a
        // content-size refresh and a repaint.
        if (popupListView_) {
            popupListView_->onContentSizeChanged(*popupListView_);
            popupListView_->style().markDirty();
        }
        style().markDirty();
    }

    void DropDownList::setSelectedIndex(std::optional<std::size_t> index) {
        if (index == selectedIndex_) {
            return;
        }
        selectedIndex_ = index;
        style().markDirty();
        onSelectionChanged(*this);
    }

    bool DropDownList::isOpen() const {
        return popup_ != nullptr && popup_->isVisible();
    }

    Rect DropDownList::buttonRect() const {
        Rect clientBounds = getClientBounds();
        float buttonWidth = clientBounds.size().height;
        if (buttonWidth > clientBounds.size().width) {
            buttonWidth = clientBounds.size().width;
        }
        return Rect(clientBounds.left() + clientBounds.size().width - buttonWidth, clientBounds.top(),
            buttonWidth, clientBounds.size().height);
    }

    void DropDownList::paint(BLContext& ctx) {
        Rect clientBounds = getClientBounds();
        if (clientBounds.size().width <= 0.0f || clientBounds.size().height <= 0.0f) {
            return;
        }

        Rect button = buttonRect();
        float textWidth = button.left() - clientBounds.left();
        if (textWidth < 0.0f) {
            textWidth = 0.0f;
        }

        if (selectedIndex_.has_value() && controller_->model() != nullptr && textWidth > 0.0f) {
            std::any value = controller_->model()->value(*selectedIndex_);
            if (const std::string* s = std::any_cast<std::string>(&value)) {
                const std::string& text = *s;
                if (!text.empty()) {
                    Font font = FontManager::uiFont(effectiveControlSize());
                    BLFont* blFont = font.blFont();
                    if (blFont == nullptr || !blFont->is_valid()) {
                        throw std::runtime_error("DropDownList::paint: font not resolved to a valid BLFont");
                    }

                    const BLFontMetrics& fontMetrics = blFont->metrics();
                    double textHeight = fontMetrics.ascent + fontMetrics.descent;
                    double x = clientBounds.left();
                    double y = clientBounds.top() + (clientBounds.size().height - textHeight) * 0.5 + fontMetrics.ascent;

                    ctx.save();
                    ctx.set_fill_style(UIColorManager::colorFor(isEnabled() ? UIColorRole::ControlText : UIColorRole::DisabledText).toBLRgba32());
                    fillText(ctx, pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text);
                    ctx.restore();
                }
            }
        }

        detail::paintDropDownArrow(ctx, button, isOpen(), isEnabled());
    }

    void DropDownList::openPopup() {
        if (controller_->model() == nullptr || controller_->model()->size() == 0) {
            return;
        }

        RootView* root = rootView();
        if (root == nullptr) {
            return;
        }
        // The popup's owner has to be the real top-level window, not RootView's own child window (the same reasoning
        // MenuBarButtonClicked() (menus.cpp) documents for TrackPopupMenu's owner). detail::popupOwnerWindow() is null
        // when the RootView has no live native window, or no top-level one to hang a popup on.
        NativeWindowHandle ownerHwnd = detail::popupOwnerWindow(*root);
        if (ownerHwnd == nullptr) {
            return;
        }

        // A popup whose views have gone (its window destroyed with the one that owned it) is built again.
        if (popup_ != nullptr && !popupListView_) {
            popup_->free();
            popup_ = nullptr;
        }

        bool firstOpen = (popup_ == nullptr);
        if (firstOpen) {
            popup_ = createOwned<PopupFrame>();
            popup_->onDismissed.add(this, &DropDownList::handlePopupDismissed);

            popupListView_ = new ListView();
            // Windows destroys the popup, and with it these views, together with the window that owns it.
            connect(popupListView_->onFreeing(), [this](Component&) {
                popupScroll_ = nullptr;
                popupListView_ = nullptr;
                return SyncReturn(SyncReturn::Ignored);
            });
            popupListView_->setVisible(true);
            // One controller, two views over the same data - so a custom Item class / row height /
            // subclass set on this control's controller() applies to the popup rows too.
            popupListView_->setController(controller_);

            // Wrapped in a real ScrollView (not added to popup_->rootView() directly) so a popup
            // taller than kMaxPopupHeight's worth of rows below gets a real vertical scrollbar and
            // responds to the mouse wheel - real, live-reported gap (FontPropertyEditor's "name"
            // dropdown, cpp_codetools, is the first DropDownList content long enough to overflow
            // kMaxPopupHeight at all). ListView already answers onQueryContentSize (its own
            // constructor) - same "virtualized content child" shape ScrollView::updateLayout()
            // already handles for TextControl/TreeView - so it needs no LayoutParams of its own
            // once it's popupScroll_'s content child; only popupScroll_ itself does, below.
            popupScroll_ = new ScrollView();
            popupScroll_->setVisible(true);
            popupScroll_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
            popupScroll_->addChild(popupListView_);

            // A real Layout (not manual bounds-poking) is load-bearing
            // here, not just tidy - see the long comment on why in this
            // method's own header. RootView::setBounds() (rootview.cpp)
            // already calls updateLayout() synchronously as part of
            // handling the real WM_SIZE that show()'s own ShowWindow()
            // triggers - giving popup_->rootView() a FlexLayout means
            // popupScroll_ gets arranged to fill it automatically, in
            // that same synchronous call, with no separately-timed
            // setBounds() call of our own that could race show()'s
            // immediate forced repaint.
            auto popupLayout = std::make_unique<FlexLayout>(Orientation::Vertical);
            popupLayout->setSpacing(0.0f);
            popupLayout->setPadding(0.0f);
            popup_->rootView().setLayout(std::move(popupLayout));
            popup_->rootView().addChild(popupScroll_);

            // Without an explicit background, whatever's behind an
            // unpainted RootView shows through as a solid black rect
            // (confirmed live). Matches the plain WindowBackground fill
            // the main window's own root View gets in examples/mvc1.cpp.
            popup_->rootView().style().setBackgroundColor(
                UIColorManager::colorFor(UIColorRole::WindowBackground));
        }

        // popupListView_ shares controller_ (see setController() above), so it already has the
        // model - just refresh its content size for the current row count.
        popupListView_->onContentSizeChanged(*popupListView_);
        popupListView_->style().markDirty();

        // Restore this control's own current selection into the popup's
        // ListView before wiring/re-triggering its own onSelectionChanged -
        // see restoringPopupSelection_'s own doc comment (controls.h) for
        // why this has to happen before that subscription is (first)
        // installed below.
        restoringPopupSelection_ = true;
        popupListView_->setSelectedIndex(selectedIndex_);
        restoringPopupSelection_ = false;

        // Seeds the keyboard-highlight preview at the already-selected row
        // (or clears it if nothing's selected) - see
        // moveKeyboardHighlight()'s own doc comment (controls.h) for why
        // this needs a well-defined starting point before the first arrow
        // press.
        popupListView_->setKeyboardHighlightedIndex(selectedIndex_);

        if (firstOpen) {
            popupListView_->onSelectionChanged.add(this, &DropDownList::handlePopupListSelectionChanged);
            popupListView_->onMouseDown.add(this, &DropDownList::handlePopupListMouseDown);
        }

        Point controlTopLeftScreen = root->localToScreen(root->accumulatedOffset(this));
        Point screenPt = root->localToScreen(root->accumulatedOffset(this) + Point(0.0f, bounds().size().height));

        static constexpr float kMaxPopupHeight = 200.0f;
        float desiredHeight = popupListView_->controller().totalHeight();
        float popupHeight = desiredHeight > 0.0f
            ? (desiredHeight < kMaxPopupHeight ? desiredHeight : kMaxPopupHeight)
            : controller_->resolvedItemHeight();

        // Flips the popup above the control (its bottom edge aligned with
        // the control's own top edge) instead of below it, when there
        // isn't enough room below on the control's current monitor but
        // there is above - per user direction, so a DropDownList near the
        // bottom of the screen still shows a fully visible popup rather
        // than one clipped off/pushed past the screen edge. Best-effort:
        // if MonitorFromWindow()/GetMonitorInfo() fails, or the popup
        // doesn't actually fit in *either* direction, falls back to the
        // plain below placement rather than adding further clamping logic
        // nothing has asked for.
        float workTop = 0.0f, workBottom = 0.0f;
        if (detail::workAreaAround(ownerHwnd, workTop, workBottom)) {
            float spaceBelow = workBottom - screenPt.y;
            float spaceAbove = controlTopLeftScreen.y - workTop;
            if (popupHeight > spaceBelow && popupHeight <= spaceAbove) {
                screenPt.y = controlTopLeftScreen.y - popupHeight;
            }
        }

        Rect popupBounds(screenPt.x, screenPt.y, bounds().size().width, popupHeight);
        popup_->setAnchor(Rect(controlTopLeftScreen, bounds().size()));

        if (firstOpen) {
            popup_->setBounds(popupBounds);
            if (!popup_->initialize(ownerHwnd)) {
                popup_->free();
                popup_ = nullptr;
                popupScroll_ = nullptr;
                popupListView_ = nullptr;
                return;
            }
        } else {
            popup_->moveTo(popupBounds);
        }

        popup_->show();

        style().markDirty();
    }

    void DropDownList::closePopup() {
        if (popup_ != nullptr) {
            popup_->hide();
        }

        // Reclaims both this app's own focus tracking and real Win32
        // keyboard focus back onto this control - closing the popup from
        // an in-app interaction (this method's only callers: the button
        // toggling it closed, a row click, Enter, Escape) must not leave
        // focus wherever RootView::handleMessage()'s own WM_LBUTTONDOWN
        // tail (rootview.cpp) last pointed it. That tail unconditionally
        // calls ::SetFocus(viewHwnd_)/::SetCapture(viewHwnd_) right after
        // dispatching a click - for a row click, popup_->hide() above (via
        // handlePopupListMouseDown(), controls.cpp) already ran *during*
        // that same click's dispatch on the popup's own RootView, so those
        // calls end up targeting the popup's own now-hidden child HWND
        // instead - confirmed live as "the dropdown control loses focus"
        // and a following click landing on whatever's underneath instead
        // (the TreeView, in the reported case). Deliberately NOT done for
        // the outside-click-dismiss path (handlePopupDismissed() below,
        // never routed through this method) - the user dismissed by
        // clicking elsewhere on purpose, so stealing focus back would be
        // exactly the kind of rude behavior a badly-behaved popup does.
        RootView* root = rootView();
        if (root != nullptr) {
            root->setFocusedSubView(this);
            detail::focusNativeWindow(*root);
        }

        style().markDirty();
    }

    SyncReturn DropDownList::handleMouseDown(View& /*sender*/, const Point& pt,
            std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (!isEnabled() || !isClickPress(btnMask)) {
            return SyncReturn::Ignored;
        }
        if (!buttonRect().contains(pt)) {
            return SyncReturn::Ignored;
        }
        if (isOpen()) {
            closePopup();
        } else {
            openPopup();
        }
        return SyncReturn::Handled;
    }

    SyncReturn DropDownList::handlePopupListSelectionChanged(ListView& sender) {
        if (restoringPopupSelection_) {
            return SyncReturn::Ignored;
        }
        // Only syncs selectedIndex_ - does NOT close the popup itself
        // (see handlePopupListMouseDown()'s own doc comment, controls.h,
        // for why: this only fires when the selected *value* actually
        // changes, so re-clicking the already-selected row would never
        // reach here at all).
        setSelectedIndex(sender.selectedIndex());
        return SyncReturn::Handled;
    }

    SyncReturn DropDownList::handlePopupListMouseDown(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        // popupListView_'s own onMouseDown (added in its constructor) has
        // already run by the time this fires - subscriptions call in
        // add()-order, and this is added after that one (openPopup()) -
        // so the click has already been applied to its selection, if it
        // was going to be. This handler only decides whether to close.
        Rect clientBounds = popupListView_->getClientBounds();
        float localY = pt.y - clientBounds.top();
        if (localY < 0.0f) {
            return SyncReturn::Ignored;
        }
        std::size_t index = popupListView_->controller().indexAt(localY);
        if (index >= popupListView_->controller().itemCount()) {
            return SyncReturn::Ignored;
        }
        closePopup();
        return SyncReturn::Ignored;
    }

    SyncReturn DropDownList::handlePopupDismissed(PopupFrame& /*sender*/) {
        style().markDirty();
        return SyncReturn::Handled;
    }

    void DropDownList::moveKeyboardHighlight(int delta) {
        if (!popupListView_) {
            return;
        }
        std::size_t count = popupListView_->controller().itemCount();
        if (count == 0) {
            return;
        }
        std::optional<std::size_t> current = popupListView_->keyboardHighlightedIndex();
        long next = current.has_value() ? static_cast<long>(*current) + delta : 0;
        if (next < 0) {
            next = 0;
        }
        if (next >= static_cast<long>(count)) {
            next = static_cast<long>(count) - 1;
        }
        popupListView_->setKeyboardHighlightedIndex(static_cast<std::size_t>(next));
    }

    SyncReturn DropDownList::handleKeyDown(View& /*sender*/, std::uint32_t /*keyMask*/,
            int /*keyCharVal*/, int /*repeatCount*/, std::uint32_t VKeyCode) {
        if (!isEnabled()) {
            return SyncReturn::Ignored;
        }

        if (isOpen()) {
            switch (VKeyCode) {
                case vkUpArrow:
                    moveKeyboardHighlight(-1);
                    return SyncReturn::Handled;
                case vkDownArrow:
                    moveKeyboardHighlight(1);
                    return SyncReturn::Handled;
                case vkReturn: {
                    std::optional<std::size_t> highlighted = popupListView_->keyboardHighlightedIndex();
                    if (highlighted.has_value()) {
                        setSelectedIndex(highlighted);
                    }
                    closePopup();
                    return SyncReturn::Handled;
                }
                case vkEscape:
                    closePopup();
                    return SyncReturn::Handled;
                default:
                    return SyncReturn::Ignored;
            }
        }

        // Popup not visible - Up/Down move the committed selection
        // directly to the prev/next item, per user direction. Starts from
        // index 0 the first time nothing's selected yet, in either
        // direction - a simple, predictable default rather than treating
        // "no selection" as one-before-the-first/one-past-the-last.
        if (controller_->model() == nullptr) {
            return SyncReturn::Ignored;
        }
        std::size_t count = controller_->model()->size();
        if (count == 0) {
            return SyncReturn::Ignored;
        }

        switch (VKeyCode) {
            case vkUpArrow: {
                std::size_t next = 0;
                if (selectedIndex_.has_value() && *selectedIndex_ > 0) {
                    next = *selectedIndex_ - 1;
                }
                setSelectedIndex(next);
                return SyncReturn::Handled;
            }
            case vkDownArrow: {
                std::size_t next = 0;
                if (selectedIndex_.has_value()) {
                    next = *selectedIndex_ + 1;
                    if (next >= count) {
                        next = count - 1;
                    }
                }
                setSelectedIndex(next);
                return SyncReturn::Handled;
            }
            default:
                return SyncReturn::Ignored;
        }
    }

}

// Internal to TabControl - not declared in tabcontrol.h, same "keep
// implementation machinery out of the public header" convention
// cursor.cpp/menus.cpp already use.
namespace {

constexpr float kHorizontalStripThickness = 28.0f;  // strip height when the strip is a horizontal row (Top/Bottom)
constexpr float kVerticalStripThickness = 100.0f;    // strip width when the strip is a vertical column (Left/Right)
constexpr float kButtonMainAxisPadding = 24.0f;      // extra width/height beyond the raw text extent

class TabItemButtonView : public newui::SubView {
public:
    std::string text;
    std::vector<std::string> icons;

    float iconsWidth() const { return static_cast<float>(icons.size()) * (newui::TabPage::kIconSize + newui::TabPage::kIconGap); }

    // Non-owning - points into the owning TabControl's own tree, which
    // outlives this button (rebuilt/destroyed together in
    // TabControl::addTab()/its own destroy() cascade).
    newui::TabControl* owner = nullptr;
    std::size_t tabIndex = 0;

    void paint(BLContext& ctx) override {
        newui::Font font = newui::FontManager::getSystemFont(newui::SystemUIFont::Message);
        BLFont* blFont = font.blFont();
        if (blFont == nullptr) {
            return;
        }

        newui::TextMetrics tm = font.measureText(text);

        newui::Rect bounds = getClientBounds();
        float x = bounds.left() + (bounds.size().width - tm.width - iconsWidth()) * 0.5f;
        for (const std::string& icon : icons) {
            newui::Item::paintItemIcon(ctx, x, bounds.top() + bounds.size().height * 0.5f, icon, newui::TabPage::kIconSize, 0.0f);
            x += newui::TabPage::kIconSize + newui::TabPage::kIconGap;
        }
        float textHeight = tm.ascent + tm.descent;
        float baselineY = bounds.top() + (bounds.size().height - textHeight) * 0.5f + tm.ascent;

        const bool live = owner == nullptr || owner->isEnabled();
        ctx.set_fill_style(newui::UIColorManager::colorFor(live ? newui::UIColorRole::ControlText : newui::UIColorRole::DisabledText).toBLRgba32());
        newui::fillText(ctx, newui::pixelSnappedText(ctx, BLPoint(x, baselineY)), *blFont, text);
    }
};

// Needs no live window at all (unlike MenuBar's button click handler) -
// selecting a tab just switches which already-built page is visible via
// CardLayout, entirely in-process.
newui::SyncReturn TabItemButtonClicked(newui::View& sender, const newui::Point&, std::uint32_t, std::uint32_t) {
    auto& button = static_cast<TabItemButtonView&>(sender);
    if (button.owner != nullptr) {
        button.owner->selectTab(button.tabIndex);
    }
    return newui::SyncReturn::Handled;
}

bool IsHorizontalStrip(newui::ThemedTabItemStyle::TabAlignment alignment) {
    return alignment == newui::ThemedTabItemStyle::TabAlignment::Top
        || alignment == newui::ThemedTabItemStyle::TabAlignment::Bottom;
}

// Text, name and desired size all follow the label - used when a button is built and when its
// page's title changes.
void ApplyButtonText(TabItemButtonView& button, const std::string& text, bool stripHorizontal) {
    button.text = text;
    button.setName(text);
    newui::Font font = newui::FontManager::getSystemFont(newui::SystemUIFont::Message);
    newui::TextMetrics tm = font.measureText(text);
    button.setDesiredSize(stripHorizontal
        ? newui::Size(tm.width + button.iconsWidth() + kButtonMainAxisPadding, kHorizontalStripThickness)
        : newui::Size(kVerticalStripThickness, tm.ascent + tm.descent + kButtonMainAxisPadding * 0.5f));
}

}  // namespace

namespace newui {

TabControl::TabControl(ThemedTabItemStyle::TabAlignment alignment) : alignment_(alignment) {
    setName("TabControl");
    setVisible(true);
    // The whole strip is one tab stop, like a real Win32 tab control -
    // individual TabItemButtonView instances (addTab(), below) stay
    // non-focusable; switching which tab is selected once this control
    // has focus is a job for arrow keys, not Tab (see handleKeyDown()
    // below), matching native tab control behavior.
    setAcceptsFocus(true);
    onStateChanged.add([this](Control&) {
        if (stripRow_ != nullptr) {
            for (SubView* button : stripRow_->childViews()) {
                if (auto* style = dynamic_cast<ThemedTabItemStyle*>(&button->style())) {
                    style->enabled = isEnabled();
                    button->style().markDirty();
                }
            }
        }
        return SyncReturn::Handled;
    });
    onKeyDown.add(this, &TabControl::handleKeyDown);
    setStyle(std::make_unique<ThemedTabPaneStyle>());

    const bool stripHorizontal = IsHorizontalStrip(alignment_);

    // Top/Bottom: strip above/below the pages, stacked vertically.
    // Left/Right: strip beside the pages, side by side horizontally.
    setLayout(std::make_unique<FlexLayout>(stripHorizontal ? Orientation::Vertical : Orientation::Horizontal));

    stripRow_ = new SubView();
    stripRow_->setName("TabControlStrip");
    stripRow_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
    stripRow_->setVisible(true);
    stripRow_->setLayout(std::make_unique<FlexLayout>(stripHorizontal ? Orientation::Horizontal : Orientation::Vertical));
    stripRow_->setLayoutParams(std::make_unique<FlexLayoutParams>(0.0f));
    stripRow_->setDesiredSize(stripHorizontal
        ? Size(0.0f, kHorizontalStripThickness)
        : Size(kVerticalStripThickness, 0.0f));

    pagesArea_ = new TabPageContainer();
    pagesArea_->owner_ = this;
    pagesArea_->setName("TabControlPages");
    pagesArea_->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);  // its pages are the user's, not flagged
    pagesArea_->setVisible(true);
    pagesArea_->setLayout(std::make_unique<CardLayout>());
    pagesArea_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));

    // Top/Left: strip comes first (visually above/left of the pages).
    // Bottom/Right: pages come first.
    const bool stripFirst = (alignment_ == ThemedTabItemStyle::TabAlignment::Top
        || alignment_ == ThemedTabItemStyle::TabAlignment::Left);
    if (stripFirst) {
        addChild(stripRow_);
        addChild(pagesArea_);
    } else {
        addChild(pagesArea_);
        addChild(stripRow_);
    }
}

std::unique_ptr<ThemedTabItemStyle> TabControl::makeTabStyle() const {
    std::unique_ptr<ThemedTabItemStyle> style;
    if (fluent_) {
        style = std::make_unique<FluentTabItemStyle>();
    } else {
        style = std::make_unique<ThemedTabItemStyle>();
    }
    style->alignment = alignment_;
    style->enabled = isEnabled();
    return style;
}

void TabControl::useFluentStyle(bool fluent) {
    if (fluent_ == fluent) {
        return;
    }
    fluent_ = fluent;

    if (fluent) {
        setStyle(std::make_unique<FluentTabPaneStyle>());
    } else {
        setStyle(std::make_unique<ThemedTabPaneStyle>());
    }
    const auto& buttons = stripRow_->childViews();
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        auto style = makeTabStyle();
        style->selected = (i == selectedIndex_);
        buttons[i]->setStyle(std::move(style));
    }
    updateTabPositions();
    this->style().markDirty();
}

SubView* TabControl::addTab(const std::string& text, SubView* page) {
    if (auto* tabPage = dynamic_cast<TabPage*>(page)) {
        tabPage->title_ = text;
    }
    pendingTabText_ = text;
    hasPendingTabText_ = true;
    pagesArea_->addChild(page);  // -> pageAdded() builds the matching button
    hasPendingTabText_ = false;
    return page;
}

void TabControl::pageAdded(SubView* page) {
    const bool stripHorizontal = IsHorizontalStrip(alignment_);
    const bool wasEmpty = stripRow_->childViews().empty();

    std::string text;
    if (hasPendingTabText_) {
        text = pendingTabText_;
    } else if (auto* tabPage = dynamic_cast<TabPage*>(page); tabPage != nullptr && !tabPage->title().empty()) {
        text = tabPage->title();
    } else {
        text = "Tab " + std::to_string(stripRow_->childViews().size() + 1);
    }

    auto* button = new TabItemButtonView();
    button->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
    button->setVisible(true);
    button->owner = this;
    button->tabIndex = stripRow_->childViews().size();
    button->setStyle(makeTabStyle());
    if (auto* tabPage = dynamic_cast<TabPage*>(page)) {
        button->icons = tabPage->icons();
    }
    ApplyButtonText(*button, text, stripHorizontal);

    button->onMouseDown.add(&TabItemButtonClicked);

    stripRow_->addChild(button);

    updateTabPositions();

    if (wasEmpty) {
        selectTab(0);
    }
}

void TabControl::pageRemoved(std::size_t index) {
    if (isDestroying()) {
        return;   // the strip, destroyed before the pages, is already gone
    }
    const auto& buttons = stripRow_->childViews();
    if (index >= buttons.size()) {
        return;
    }

    buttons[index]->free();

    for (std::size_t i = 0; i < buttons.size(); ++i) {
        static_cast<TabItemButtonView*>(buttons[i])->tabIndex = i;
    }
    updateTabPositions();

    if (buttons.empty()) {
        selectedIndex_ = 0;
    } else {
        std::size_t next = selectedIndex_;
        if (index < selectedIndex_) {
            next = selectedIndex_ - 1;
        } else if (next >= buttons.size()) {
            next = buttons.size() - 1;
        }
        selectTab(next);
    }
}

void TabControl::pageMoved(std::size_t from, std::size_t to) {
    const auto& buttons = stripRow_->childViews();
    if (from >= buttons.size() || to >= buttons.size()) {
        return;
    }

    stripRow_->reorderChild(buttons[from], to);
    for (std::size_t i = 0; i < buttons.size(); ++i) {
        static_cast<TabItemButtonView*>(buttons[i])->tabIndex = i;
    }
    updateTabPositions();

    // The same tab stays selected: follow it to its new index.
    std::size_t selected = selectedIndex_;
    if (selected == from) {
        selected = to;
    } else if (from < selected && selected <= to) {
        --selected;
    } else if (to <= selected && selected < from) {
        ++selected;
    }
    selectTab(selected);
}

void TabControl::refreshTabTitle(const TabPage* page) {
    const auto& pages = pagesArea_->childViews();
    const auto& buttons = stripRow_->childViews();
    for (std::size_t i = 0; i < pages.size() && i < buttons.size(); ++i) {
        if (pages[i] == page) {
            static_cast<TabItemButtonView*>(buttons[i])->icons = page->icons();
            ApplyButtonText(*static_cast<TabItemButtonView*>(buttons[i]), page->title(), IsHorizontalStrip(alignment_));
            stripRow_->updateLayout();
            buttons[i]->style().markDirty();
            return;
        }
    }
}

SubView* TabControl::removeTab(std::size_t index) {
    if (index >= pagesArea_->childViews().size()) {
        return nullptr;
    }

    SubView* removedPage = pagesArea_->childViews()[index];
    pagesArea_->removeChild(removedPage);  // -> pageRemoved() destroys the matching button
    return removedPage;
}

TabPage::TabPage() {
    setVisible(true);
}

void TabPage::setTitle(const std::string& title) {
    title_ = title;
    if (auto* container = dynamic_cast<TabPageContainer*>(parent()); container != nullptr && container->owner_ != nullptr) {
        container->owner_->refreshTabTitle(this);
    }
}

void TabPage::setIcons(std::vector<std::string> icons) {
    if (icons == icons_) {
        return;
    }
    icons_ = std::move(icons);
    if (auto* container = dynamic_cast<TabPageContainer*>(parent()); container != nullptr && container->owner_ != nullptr) {
        container->owner_->refreshTabTitle(this);
    }
}

void TabPageContainer::addChild(SubView* child) {
    SubView::addChild(child);
    if (owner_ != nullptr) {
        owner_->pageAdded(child);
    }
}

void TabPageContainer::removeChild(SubView* child) {
    bool found = false;
    std::size_t index = 0;
    for (; index < childViews().size(); ++index) {
        if (childViews()[index] == child) {
            found = true;
            break;
        }
    }
    SubView::removeChild(child);
    if (found && owner_ != nullptr) {
        owner_->pageRemoved(index);
    }
}

void TabPageContainer::reorderChild(SubView* child, std::size_t newIndex) {
    std::size_t from = childViews().size();
    for (std::size_t i = 0; i < childViews().size(); ++i) {
        if (childViews()[i] == child) {
            from = i;
            break;
        }
    }
    SubView::reorderChild(child, newIndex);
    if (owner_ == nullptr || from >= childViews().size()) {
        return;
    }
    for (std::size_t i = 0; i < childViews().size(); ++i) {
        if (childViews()[i] == child) {
            if (i != from) {
                owner_->pageMoved(from, i);
            }
            return;
        }
    }
}

std::size_t TabControl::tabCount() const {
    return stripRow_->childViews().size();
}

SubView* TabControl::tabButton(std::size_t index) const {
    const auto& buttons = stripRow_->childViews();
    return index < buttons.size() ? buttons[index] : nullptr;
}

SubView* TabControl::page(std::size_t index) const {
    const auto& pages = pagesArea_->childViews();
    return index < pages.size() ? pages[index] : nullptr;
}

void TabControl::selectTab(std::size_t index) {
    const auto& buttons = stripRow_->childViews();
    if (index >= buttons.size()) {
        return;
    }

    for (std::size_t i = 0; i < buttons.size(); ++i) {
        auto* style = dynamic_cast<ThemedTabItemStyle*>(&buttons[i]->style());
        if (style == nullptr) {
            continue;
        }
        style->selected = (i == index);
        buttons[i]->style().markDirty();
    }

    selectedIndex_ = index;

    auto* cardLayout = dynamic_cast<CardLayout*>(pagesArea_->layout());
    if (cardLayout != nullptr) {
        cardLayout->show(index);
    }

    onTabChanged.syncCall(*this, index);
}

SyncReturn TabControl::handleKeyDown(View& /*sender*/, std::uint32_t /*keyMask*/, int /*keyCharVal*/, int /*repeatCount*/, std::uint32_t VKeyCode) {
    const std::size_t count = tabCount();
    if (count == 0) {
        return SyncReturn::Ignored;
    }

    const bool horizontal = IsHorizontalStrip(alignment_);
    const bool advance = VKeyCode == (horizontal ? vkRightArrow : vkDownArrow);
    const bool retreat = VKeyCode == (horizontal ? vkLeftArrow : vkUpArrow);
    if (!advance && !retreat) {
        return SyncReturn::Ignored;
    }

    // Wraps at either end, matching native Win32 tab control behavior
    // (and moveFocus()'s own Tab-wrap convention, uiinputmanager.cpp) -
    // +count before the retreat's %count keeps the subtraction from ever
    // going negative on an unsigned type when selectedIndex_ is 0.
    std::size_t next = advance ? (selectedIndex_ + 1) % count : (selectedIndex_ + count - 1) % count;
    selectTab(next);
    return SyncReturn::Handled;
}

void TabControl::updateTabPositions() {
    const auto& buttons = stripRow_->childViews();
    const std::size_t count = buttons.size();

    for (std::size_t i = 0; i < count; ++i) {
        auto* style = dynamic_cast<ThemedTabItemStyle*>(&buttons[i]->style());
        if (style == nullptr) {
            continue;
        }

        if (count == 1) {
            style->position = ThemedTabItemStyle::Position::Only;
        } else if (i == 0) {
            style->position = ThemedTabItemStyle::Position::Left;
        } else if (i == count - 1) {
            style->position = ThemedTabItemStyle::Position::Right;
        } else {
            style->position = ThemedTabItemStyle::Position::Middle;
        }
    }
}

}  // namespace newui
