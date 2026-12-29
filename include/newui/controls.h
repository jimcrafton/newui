#pragma once

#include <chrono>
#include <cstdint>
#include <functional>
#include <memory>
#include <optional>
#include <set>
#include <stdexcept>

#include <newui/newui.h>
#include <newui/action.h>

#include <newui/control.h>
#include <newui/controllers.h>
#include <newui/delegate.h>
#include <newui/geometry.h>
#include <newui/subview.h>
#include <newui/text.h>
#include <newui/textstyle.h>
#include <newui/viewstyle.h>
#include <newui/themedstyles.h>

#include <blend2d/blend2d.h>

namespace newui {
    namespace detail {
        enum class TextEditKey;  // controls_platform.h
    }





    // A native pushbutton (BUTTON/BP_PUSHBUTTON, via ThemedButtonStyle)
    // with its own text drawn on top in paint() - unlike Progress, no
    // child SubView for the content. That's deliberate, not just simpler:
    // hit-testing walks to the *deepest* SubView under the cursor (see
    // View::hitTestChildren()), so a text child would intercept hover and
    // become RootView's hoveredSubView_ instead of the Button itself -
    // and PBS_HOT (the native "hot"/hover look, see
    // ThemedButtonStyle::stateId()) is driven by isHighlighted(), which
    // only ever gets set on whichever SubView RootView actually considers
    // hovered. Drawing text directly in this Button's own paint() means
    // there's nothing else that could steal the hover.
    // @reflect category=basic
    class Button : public Control {
    public:
        Button();
        virtual ~Button() {}

        // A button's height is always that of its font (Font::controlHeight()), so all buttons of one font match; setDesiredSize() (or the
        // width in a .newui file) only sets the width, which is otherwise the current one.
        Size desiredSize() const override;

        const std::string& text() const { return text_; }
        void setText(const std::string& text);

        // Drawn on top of the native chrome - ThemedButtonStyle (like
        // every other ThemedViewStyle) only knows how to draw the native
        // part itself, not text (same "chrome vs. content" split
        // LabelStyle handles for a plain ViewStyle, viewstyle.h).
        void setTextColor(BLRgba32 color);

        // A UIColorRole name the text follows, read again on every theme change (see Label::setTextRole()).
        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role);

        // Centered both ways by default. Left / Right and Top / Bottom keep the text a few pixels in from the edge.
        TextAlignment textAlignment() const { return textAlignment_; }
        void setTextAlignment(TextAlignment value) { textAlignment_ = value; style().markDirty(); }
        VerticalTextAlignment verticalTextAlignment() const { return verticalTextAlignment_; }
        void setVerticalTextAlignment(VerticalTextAlignment value) { verticalTextAlignment_ = value; style().markDirty(); }

        // Momentary (default, a normal push button) vs. toggle mode. A
        // momentary Button's pressed look only follows the live mouse-
        // down-inside gesture. A toggle Button additionally flips
        // isChecked() on every completed click (the same down-then-up-
        // inside gesture that fires onClick()) and stays visually pressed
        // (PBS_PRESSED) while isChecked() is true, even once the mouse is
        // released - e.g. a toolbar Bold/Italic toggle. This is a
        // *pushbutton* that stays sunken, not the checkbox/radio glyph -
        // see ThemedCheckBoxStyle/ThemedRadioButtonStyle (viewstyle.h)
        // for that shape instead.
        bool isToggleButton() const { return isToggleButton_; }
        void setToggleButton(bool value) { isToggleButton_ = value; }

        bool isChecked() const { return checked_; }
        void setChecked(bool value);

        typedef Delegate<Button> CheckedChangedDelegate;
        // Fired whenever isChecked() actually changes - both from a
        // completed toggle click and from a direct setChecked() call.
        CheckedChangedDelegate onCheckedChanged;

        bool activatedByKey(std::uint32_t VKeyCode) const override { return VKeyCode == vkReturn || VKeyCode == vkSpaceBar; }

        void paint(BLContext& ctx) override;

    protected:
        void defaultControlChanged() override { updatePressedVisual(); }

    private:
        void updatePressedVisual();

        TextAlignment textAlignment_ = TextAlignment::Center;
        VerticalTextAlignment verticalTextAlignment_ = VerticalTextAlignment::Middle;

        // Separate from Control's own private tracking_ (click-gesture
        // detection, already correct - see Control::handleTrackingMouseUp())
        // - this Button additionally listens to the same onMouseDown/
        // onMouseUp to know when to *look* pressed. Doesn't attempt real
        // Win32 button behavior of un-pressing while the cursor drags
        // outside the bounds before releasing - stays visually pressed
        // for the whole gesture once started over this Button, same
        // simplification Control's own click-tracking doesn't make
        // (that one already correctly requires release-*inside* to fire
        // onClick - only the intermediate visual feedback is simplified
        // here).
        SyncReturn handlePressStart(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handlePressEnd(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleClicked(Control& sender);
        SyncReturn handleStateChanged(Control& sender);

        void themeChanged() override;

        std::string text_;
        BLVar textColor_;
        std::string textRole_;
        bool textColorFromRole_ = true;   // false once setTextColor() gave it a color of its own
        bool isToggleButton_ = false;
        bool checked_ = false;
        bool pressing_ = false;
    };

    // A checkable Control drawn as a native checkbox (BUTTON/BP_CHECKBOX)
    // or radio button (BUTTON/BP_RADIOBUTTON) glyph - own style() is
    // whichever of ThemedCheckBoxStyle/ThemedRadioButtonStyle
    // isRadioStyle() currently selects (see rebuildStyle(), controls.cpp),
    // swapped wholesale rather than shared through one style with a flag,
    // since the two are different theme parts, not the same part with
    // different state values. No text/label of its own (unlike Button/
    // Label) - just the indicator glyph, the same "one focused thing per
    // Control" shape as Slider's thumb/track; pair with a sibling Label
    // in a row for a captioned checkbox/radio, the same way the
    // controls1 demo already pairs a Label next to each Slider.
    //
    // isRadioStyle(false) (the default) behaves like a real Win32
    // checkbox: each completed click (Control::onClick(), the down-then-
    // up-inside gesture) flips isChecked(). isRadioStyle(true) behaves
    // like a real radio button instead: a completed click always *sets*
    // isChecked() to true and never clears it - clicking an already-
    // checked radio-style Toggle is a no-op, matching how a real radio
    // button only turns off when a *different* one in its group gets
    // selected. This class has no group/mutual-exclusion concept of its
    // own (no shared owner, no "the other Toggles in this group" list) -
    // a caller wanting real radio-group behavior across several Toggles
    // wires that up itself, e.g. each Toggle's onCheckedChanged calling
    // setChecked(false) on the rest of the group.
    // @reflect category=basic
    class Toggle : public Control {
    public:
        Toggle();
        virtual ~Toggle() {}

        bool isRadioStyle() const { return radioStyle_; }
        void setRadioStyle(bool value);

        bool isChecked() const { return checked_; }
        void setChecked(bool value);

        typedef Delegate<Toggle> CheckedChangedDelegate;
        // Fired whenever isChecked() actually changes - both from a
        // completed click and from a direct setChecked() call (same
        // "fires either way" shape as Button::onCheckedChanged).
        CheckedChangedDelegate onCheckedChanged;

        bool activatedByKey(std::uint32_t VKeyCode) const override { return VKeyCode == vkSpaceBar; }

        // A Toggle has no text: the glyph fills the view. Setting either alignment away from its default (Left, Middle) instead draws
        // a square glyph, the view's shorter side, placed left / centre / right and top / middle / bottom of the view.
        TextAlignment glyphAlignment() const { return glyphAlignment_; }
        void setGlyphAlignment(TextAlignment value) { glyphAlignment_ = value; style().markDirty(); }
        VerticalTextAlignment verticalGlyphAlignment() const { return verticalGlyphAlignment_; }
        void setVerticalGlyphAlignment(VerticalTextAlignment value) { verticalGlyphAlignment_ = value; style().markDirty(); }

        void paintStyle(BLContext& ctx) override;

    private:
        // Replaces style() with a fresh instance of whichever concrete
        // type isRadioStyle() currently selects, carrying checked_/
        // pressing_/isEnabled() over into it - called once from the
        // constructor and again on every setRadioStyle() change.
        void rebuildStyle();
        // Pushes checked_/pressing_/isEnabled() into style() - a
        // dynamic_cast<ThemedRadioButtonStyle*>/<ThemedCheckBoxStyle*> to
        // whichever one it actually currently is, not a cached typed
        // pointer (same "style() can be swapped out from under this
        // Control" reasoning Button::updatePressedVisual()'s own comment,
        // controls.cpp, gives).
        void updateStyleFields();

        TextAlignment glyphAlignment_ = TextAlignment::Left;
        VerticalTextAlignment verticalGlyphAlignment_ = VerticalTextAlignment::Middle;

        SyncReturn handlePressStart(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handlePressEnd(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleClicked(Control& sender);
        SyncReturn handleStateChanged(Control& sender);

        bool radioStyle_ = false;
        bool checked_ = false;
        bool pressing_ = false;
    };

    // A text-only Control - own style() is a LabelStyle (which already
    // does exactly "background/border plus centered text", see
    // viewstyle.h), reused directly rather than reimplementing text
    // drawing the way Button has to (Button's chrome is native/uxtheme,
    // LabelStyle's is plain Blend2D, so there's nothing to layer text on
    // top of here - no paint() override needed). No child SubView either,
    // same reasoning as Button: a text child would intercept hover
    // (View::hitTestChildren() walks to the deepest SubView) instead of
    // this Label itself.
    //
    // isHotLink(false) (the default) is a plain, non-interactive caption -
    // Control's own click-tracking still technically runs (same as
    // Progress ignoring clicks, see its own class comment) but nothing
    // ever reacts to it. isHotLink(true) turns this into an HTML-anchor-
    // like control: text recolors between linkColor()/hoveredLinkColor()
    // as the mouse enters/leaves (onMouseEntered()/onMouseLeft(), the
    // same RootView-driven hover delegates Button's own PBS_HOT look
    // relies on isHighlighted() for - this uses the delegates directly
    // instead, since there's no native "hot" state to hook into here),
    // shows a hand cursor, and a completed click (the same down-then-up-
    // inside gesture Control::onClick() already detects) fires
    // onLinkClicked() specifically, in addition to onClick() itself
    // (which always fires regardless of hotLink()). Disabled
    // (!isEnabled()) always shows DisabledText and never recolors on
    // hover, regardless of hotLink() - matches Control's own "no clicks
    // while disabled" behavior extending to "no hyperlink invitation
    // either".
    // @reflect category=basic
    class Label : public Control {
    public:
        Label();
        virtual ~Label() {}

        const std::string& text() const { return text_; }
        void setText(const std::string& text);

        // Centered by default.
        TextAlignment textAlignment() const { return labelStyle_->textAlignment(); }
        void setTextAlignment(TextAlignment value) { labelStyle_->setTextAlignment(value); style().markDirty(); }

        // Middle by default.
        VerticalTextAlignment verticalTextAlignment() const { return labelStyle_->verticalTextAlignment(); }
        void setVerticalTextAlignment(VerticalTextAlignment value) { labelStyle_->setVerticalTextAlignment(value); style().markDirty(); }

        bool isHotLink() const { return hotLink_; }
        void setHotLink(bool value);

        // Defaults: UIColorRole::ControlText/LinkText/LinkHoverText
        // (uicolormanager.h) - all three already track Windows' OS-level
        // Light/Dark mode setting, so a caller only needs these setters
        // for a genuinely custom palette, not just to support dark mode.
        void setTextColor(BLRgba32 color);
        void setLinkColor(BLRgba32 color);
        void setHoveredLinkColor(BLRgba32 color);

        // A UIColorRole name ("MutedText", "HighlightBackground", ...) the text follows, read again on every theme change
        // (LabelStyle::textRole()). Empty goes back to the state-driven color. A color set with setTextColor() replaces it.
        const std::string& textRole() const { return labelStyle_->textRole(); }
        void setTextRole(const std::string& role);

        void paintStyle(BLContext& ctx) override;

        typedef Delegate<Label> LinkClickedDelegate;
        LinkClickedDelegate onLinkClicked;

    private:
        // Applies the state-derived color (disabled/link/hovered-link/normal) to the style's
        // textColor - unless something else (e.g. the Properties grid) set a non-null
        // LabelStyle::textColor that Label didn't write itself, which counts as a manual
        // override and is left alone (set it back to Color::null() to resume state-driven
        // color). force = true (Label's own setTextColor()/setLinkColor()/... setters) always
        // applies, clearing any override.
        void updateTextColor(bool force = false);
        SyncReturn handleMouseEntered(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseLeft(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleStateChanged(Control& sender);
        SyncReturn handleClicked(Control& sender);
        void themeChanged() override;

        std::string text_;
        bool hotLink_ = false;
        bool hovering_ = false;
        Color lastAppliedTextColor_ = Color::null();  // what updateTextColor() itself last wrote
        BLVar textColor_;
        BLVar linkColor_;
        BLVar hoveredLinkColor_;
        // false once the matching setter gave the color a value of its own; only a role color is read again on a theme change
        bool textColorFromRole_ = true;
        bool linkColorFromRole_ = true;
        bool hoveredLinkColorFromRole_ = true;
        LabelStyle* labelStyle_ = nullptr;
    };

    // A bordered frame grouping related sibling content, with an
    // optional caption in its top-left corner - the same "fieldset/
    // legend" idea a native Win32 GroupBox (BUTTON/BP_GROUPBOX) uses,
    // though not pixel-identical to it (see paint()'s own comment,
    // controls.cpp, for why the caption sits fully inside the frame here
    // rather than straddling the border line the way a real one does).
    // Own style() is ThemedGroupBoxStyle (chrome only, no text - same
    // "chrome vs. content" split Button/ToolbarButton's own class
    // comments already describe); this Control draws the caption text
    // itself on top of the border, the same way Button/ToolbarButton
    // draw their own text on top of their own chrome.
    //
    // Purely a container - real content is added as ordinary child
    // SubViews via addChild(), positioned however the caller likes (a
    // Layout, or by hand) within getClientBounds() (already deflated for
    // the frame's own border - see ThemedGroupBoxStyle::computeClientBounds()).
    // No focus/click handling of its own (acceptsFocus() stays Control's
    // own default, false) - a GroupBox is a passive grouping frame, not
    // itself a target, matching a real Win32 GroupBox (which never sets
    // WS_TABSTOP).
    class GroupBox : public Control {
    public:
        GroupBox();
        virtual ~GroupBox() {}

        const std::string& text() const { return text_; }
        void setText(const std::string& text);

        // Drawn on top of the border - see this class's own comment.
        void setTextColor(BLRgba32 color);

        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role);

        void paint(BLContext& ctx) override;

    private:
        SyncReturn handleStateChanged(Control& sender);
        void themeChanged() override;

        std::string text_;
        BLVar textColor_;
        std::string textRole_;
        bool textColorFromRole_ = true;
    };

    // A read-only status Control - not really interactive (still inherits
    // Control's click tracking, same as a real Win32 progress bar just
    // ignores clicks rather than this class specially suppressing them),
    // just "represents something the user interacts with, or displays
    // information" per Control's own class comment, the "displays
    // information" half.
    //
    // Built the same two-part way a real Win32 progress bar (and this
    // toolkit's own ThemedTrackbarTrackStyle/ThemedTrackbarThumbStyle
    // pairing) already is: this Control's own style() is
    // ThemedProgressBarTrackStyle (the background/track, sized to the
    // whole control), and it owns one child SubView, fill() - styled with
    // ThemedProgressBarFillStyle - whose bounds are kept proportional to
    // value() automatically, so a caller never positions fill() by hand
    // (see updateFillBounds()). Matches ThemedProgressBarFillStyle's own
    // doc comment: "how much of the bar is filled isn't a field there -
    // that's the caller's job via ordinary bounds" - this class is that
    // caller.
    // @reflect category=textinput
    class Progress : public Control {
    public:
        Progress();
        virtual ~Progress() {}

        typedef Delegate<Progress> ValueChangedDelegate;

        // Fired whenever value() actually changes (setValue() clamps and
        // no-ops if the clamped result is unchanged).
        ValueChangedDelegate onValueChanged;

        // 0.0 (empty) - 1.0 (full). Clamped on the way in.
        float value() const { return value_; }
        void setValue(float newValue);

        bool isHorizontal() const { return horizontal_; }
        void setHorizontal(bool value);

        // PBFS_NORMAL/ERROR/PAUSED - see ThemedProgressBarFillStyle::FillState.
        // dynamic_cast, not a cached typed pointer - see Button::
        // updatePressedVisual()'s own comment (controls.cpp) for why:
        // fill()'s own doc comment above explicitly invites a caller to
        // fill()->setStyle() a different ThemedProgressBarFillStyle
        // subclass (e.g. FluentProgressBarFillStyle), which a cached
        // pointer here would then dangle into.
        ThemedProgressBarFillStyle::FillState fillState() const {
            auto* fillStyle = dynamic_cast<ThemedProgressBarFillStyle*>(&fill_->style());
            if (fillStyle == nullptr) {
                throw std::runtime_error("Progress::fillState: fill()'s style() is not a ThemedProgressBarFillStyle");
            }
            return fillStyle->state;
        }
        void setFillState(ThemedProgressBarFillStyle::FillState state) {
            auto* fillStyle = dynamic_cast<ThemedProgressBarFillStyle*>(&fill_->style());
            if (fillStyle == nullptr) {
                throw std::runtime_error("Progress::setFillState: fill()'s style() is not a ThemedProgressBarFillStyle");
            }
            fillStyle->state = state;
            style().markDirty();
        }

        // The child SubView representing the filled portion - exposed
        // read-only in case a caller wants to reach past this class's own
        // ThemedProgressBarFillStyle defaults (e.g. setStyle() a custom
        // one), though normal use never needs to touch this directly.
        //
        // Still reflectgen-registered - same reasoning as Slider::thumb()'s
        // own comment: the write-time dedup (reflection.h), not an ignore
        // annotation, is what keeps fill_ (also a real childViews entry)
        // from being written out twice.
        SubView* fill() const { return fill_; }

    private:
        void updateFillBounds();
        SyncReturn handleSizeChanged(View& sender, const Size& size);

        float value_ = 0.0f;
        bool horizontal_ = true;
        SubView* fill_ = nullptr;
    };

    // A draggable value control - native trackbar groove
    // (ThemedTrackbarTrackStyle, this Control's own style()) plus a
    // draggable thumb child (thumb(), ThemedTrackbarThumbStyle) kept
    // proportional to value() the same two-part way Progress's fill()
    // already is (see its own class comment) - except here the caller
    // (the user, via mouse drag) drives value() instead of this class's
    // own setValue() being the only way it changes.
    //
    // Vertical orientation puts maxValue() at the *top*, matching
    // Progress::updateFillBounds()'s own "fills from the bottom up"
    // convention for consistency between the two.
    //
    // isInteger(true) rounds value() to the nearest whole number (both on
    // setValue() and mid-drag) - independent of minValue()/maxValue(),
    // which stay plain floats either way (an integer-mode Slider from 0
    // to 10 is exactly as valid as one from 0.0 to 1.0, just always
    // landing on whole numbers within that range).
    //
    // Deliberately draws no text of its own (no value label, no format
    // string) - a caller wanting to show the current value pairs this
    // with its own Label, refreshed from onValueChanged(), the same way
    // controls1.cpp's demo already pairs a Progress with a caption Label.
    // @reflect category=textinput
    class Slider : public Control {
    public:
        Slider();
        virtual ~Slider() {}

        // A horizontal slider is as tall as a text field next to it (Font::controlHeight() of the UI font); only its width can be set.
        Size desiredSize() const override;

        typedef Delegate<Slider> ValueChangedDelegate;
        // Fired whenever value() actually changes (setValue() rounds -
        // if isInteger() - then clamps, and no-ops if the result is
        // unchanged) - both from a drag and from a direct setValue()
        // call.
        ValueChangedDelegate onValueChanged;

        float value() const { return value_; }
        void setValue(float value);

        float minValue() const { return min_; }
        float maxValue() const { return max_; }
        // Re-clamps the current value() into the new range immediately -
        // onValueChanged() fires if that actually changes it.
        void setRange(float minValue, float maxValue);

        bool isInteger() const { return integer_; }
        void setInteger(bool value);

        // 0 (the default) means continuous - no snapping, value() can
        // land anywhere in [minValue(), maxValue()] (subject to
        // isInteger() alone, if that's also set). A positive step()
        // snaps value() to the nearest multiple of step() *relative to
        // minValue()* (so e.g. minValue() 10, step() 5 lands on
        // 10/15/20/..., not 10/14/19/... - "the nearest reachable
        // stop counting from the start of the range", not from zero).
        // Applied before isInteger()'s own rounding in setValue() - the
        // two are independent knobs, not reconciled with each other, so
        // a fractional step() combined with isInteger() is the caller's
        // own responsibility to keep sensible (e.g. don't set step() to
        // 0.5 on an integer Slider and expect anything other than
        // isInteger()'s rounding to win last).
        float step() const { return step_; }
        void setStep(float value);

        bool isHorizontal() const { return horizontal_; }
        void setHorizontal(bool value);

        // The child SubView representing the draggable thumb - exposed
        // read-only in case a caller wants to reach past this class's own
        // ThemedTrackbarThumbStyle defaults, though normal use never
        // needs to touch this directly.
        //
        // Still reflectgen-registered (unlike a back-reference such as
        // View::rootView()) - thumb_ is a real, owned child, also added via
        // addChild() (controls.cpp), so it's reachable through the base
        // View's own "childViews" collection too, but
        // newui::reflection::collectionElementAddresses()/TypedClass<T>::
        // write()'s own dedup (reflection.h) - not an ignore annotation -
        // is what keeps it from being written out a second time as its own
        // "thumb" key; the property stays real (e.g. for
        // Class::property("thumb")->get(...) generic lookup), only the
        // *serialized* duplicate is suppressed.
        SubView* thumb() const { return thumb_; }

        // Off by default. ThemedTrackbarTicksStyle (viewstyle.h) reserves
        // a strip alongside the track (below for horizontal, to the right
        // for vertical - see trackRect()) and draws the actual tick lines
        // itself via Blend2D - uxtheme's own TKP_TICS/TKP_TICSVERT theme
        // asset turned out to render as a flat, featureless fill in
        // current Windows visual styles (real trackbar tick marks are
        // drawn by comctl32's own non-themed control code, not by
        // uxtheme), so relying on it alone left the strip visible but
        // blank. updateTickCount() keeps the drawn tick count in sync
        // with step()/minValue()/maxValue() (capped - see its own doc
        // comment) every time setShowTicks(true)/setStep()/setRange() run.
        bool showTicks() const { return showTicks_; }
        void setShowTicks(bool value);

        // The child SubView representing the tick-mark strip - nullptr
        // until the first setShowTicks(true) call (not created up front
        // the way thumb() always is, since most Sliders never use this).
        //
        // Still reflectgen-registered - same reasoning as thumb()'s own
        // comment above: the write-time dedup (reflection.h), not an
        // ignore annotation, keeps ticks_ (also a real childViews entry)
        // from being written out twice.
        SubView* ticks() const { return ticks_; }

    private:
        // getClientBounds() minus the reserved tick-strip region when
        // showTicks() is true (unchanged otherwise) - what
        // updateThumbBounds()/updateValueFromLocalPoint() actually treat
        // as "the track" instead of raw getClientBounds() directly, so
        // the thumb's travel and the value-from-click mapping both stay
        // confined to the actual groove once a tick strip is reserved
        // alongside it.
        Rect trackRect() const;
        void updateThumbBounds();
        void updateTicksBounds();
        // Derives ThemedTrackbarTicksStyle::tickCount from step()/range -
        // one interval per step() if set (rounded, so a step that doesn't
        // divide the range evenly still gets a sane mark count), else a
        // fixed default. Capped at kMaxTickIntervals so a tiny step()
        // (e.g. 0.01 across [0,10]) can't paint hundreds of marks into a
        // solid smear - reported live as "too many tick marks" before
        // this cap existed. No-op if ticksStyle_ is still null (nothing
        // to update until the first setShowTicks(true)).
        void updateTickCount();
        // ThemedViewStyle::partSize() queries GetThemePartSize() using
        // whatever stateId() the style's *current* runtime fields resolve
        // to right now - for ThemedTrackbarThumbStyle that includes the
        // live pressed flag, not just the highlighted argument. Some
        // visual styles report a visibly smaller natural size for
        // TUS_PRESSED than TUS_NORMAL, so querying thumbStyle_->partSize()
        // directly from updateThumbBounds() while a drag is in progress
        // (handleDragStart() sets pressed=true first) made the thumb's
        // *layout* size shrink the instant it was clicked (reported and
        // confirmed live). resolvedThumbSize() neutralizes pressed/enabled
        // for the query so layout stays stable regardless of interaction
        // state. Deliberately not cached - see its own definition
        // (controls.cpp) for why an earlier cached version was wrong.
        Size resolvedThumbSize() const;
        Size resolvedTicksSize() const;
        // Maps a point (in this Slider's own local space - see
        // toLocalSpace() below for what handles the thumb's own local
        // space instead) to the nearest value() and applies it.
        void updateValueFromLocalPoint(const Point& localPt);
        // handleDragStart/Move/End are subscribed to *both* this
        // Slider's own onMouseDown/onMouseMove/onMouseUp and thumb_'s -
        // hit-testing walks to the deepest SubView (View::hitTestChildren()),
        // so a drag that starts exactly on the thumb delivers its events
        // to thumb_, not this Slider, and RootView's mouse-capture then
        // keeps routing the rest of that same drag to whichever of the
        // two was actually hit first (see RootView::mouseMove()'s
        // capturedSubView_ handling) - this needs to work starting from
        // either one. pt therefore arrives in *sender's* own local space
        // (this Slider's if the drag started on empty track, thumb_'s if
        // it started on the thumb itself) - toLocalSpace() converts
        // either case into this Slider's own local space uniformly
        // before updateValueFromLocalPoint() does the actual mapping.
        Point toLocalSpace(View& sender, const Point& pt) const;

        SyncReturn handleSizeChanged(View& sender, const Size& size);
        SyncReturn handleDragStart(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleDragMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleDragEnd(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleStateChanged(Control& sender);

        static constexpr float kThumbSize = 14.0f;
        static constexpr float kTicksSize = 8.0f;
        static constexpr int kDefaultTickIntervals = 10;
        static constexpr int kMaxTickIntervals = 20;

        float value_ = 0.0f;
        float min_ = 0.0f;
        float max_ = 100.0f;
        float step_ = 0.0f;
        bool integer_ = false;
        bool horizontal_ = true;
        bool dragging_ = false;
        bool showTicks_ = false;
        SubView* thumb_ = nullptr;
        SubView* ticks_ = nullptr;
    };

    // A real, interactive scrollbar (SCROLLBAR/SBP_ARROWBTN +
    // SBP_THUMBBTNHORZ|VERT + SBP_*TRACK*, via ThemedScrollbarArrowStyle/
    // ThemedScrollbarThumbStyle/ThemedScrollbarTrackStyle - viewstyle.h,
    // previously only ever hand-wired as loose demo SubViews, never a real
    // control). value()/minValue()/maxValue()/setRange() borrow Slider's
    // own shape (above), but two things are genuinely different, not just
    // relabeled:
    //  - value()/minValue()/maxValue() describe a *viewport into a larger
    //    range*, not a single point on a track - pageSize() is how much of
    //    [minValue(),maxValue()] is visible at once, so the effective
    //    scrollable position range is [minValue(), maxValue()-pageSize()]
    //    and the thumb is sized proportionally to pageSize()/(maxValue()-
    //    minValue()), not fixed-size like Slider's thumb.
    //  - two arrow buttons step by lineStep() on click, and a click
    //    anywhere on the empty track pages by pageSize() toward the click
    //    side. Both auto-repeat while held (see startRepeat() below).
    //
    // Unlike Slider, the arrows/thumb aren't separate child SubViews - see
    // this class's own doc comment just above private: for why (a real,
    // live-diagnosed bug with that shape, not a style preference).
    //
    // See ScrollView for the composite that actually wires a pair of these
    // to a scrollable content view's origin() - a bare ScrollBar is just
    // the generic range control, same "usable standalone, not just as
    // scrolling plumbing" spirit as Slider.
    // A single View, not four - up/down arrows and the thumb are plain
    // Rects this ScrollBar tracks and hit-tests itself (regionAt()) rather
    // than separate child SubViews, each drawn by calling its own
    // Themed*Style::paint() directly (they still exist, just as plain
    // owned style objects - never attached to a SubView via setStyle())
    // translated to its own rect from this ScrollBar's own paint()
    // override. Two real problems with an earlier per-part-SubView
    // version drove this:
    //  - each part's own ThemedViewStyle::computeClientBounds() queries
    //    GetThemeBackgroundContentRect() for SBP_ARROWBTN/THUMBBTN* -
    //    fine for a part sized like a real scrollbar, but a query against
    //    a *cross-axis*-thin box (this ScrollBar's own short axis, e.g. a
    //    horizontal bar's ~16px height) came back with a content-rect
    //    deflation large enough to collapse arrows/thumb to a sliver -
    //    confirmed live (screenshot showed arrows/thumb squashed to a
    //    couple of pixels while the track background painted at full
    //    size, since *that* still uses the un-deflated bounds_.size()).
    //    A single View sidesteps the whole question - regionAt() and
    //    updateChildBounds() below work in this ScrollBar's own plain
    //    bounds, never asking uxtheme for a content rect at all.
    //  - four independent SubViews meant four independent
    //    RootView::hoveredSubView_ targets, each getting its own
    //    isHighlighted() independently - hovering across arrow/thumb/
    //    track read as hopping between separate controls rather than one
    //    cohesive scrollbar. A real scrollbar highlights as a unit -
    //    thumb and both arrows all read "hot" together the instant the
    //    cursor is anywhere over the control, not per-region - which a
    //    single View gets for free: isHighlighted() (View's own, driven
    //    by RootView::updateHoveredSubView() same as any other View) is
    //    passed as every sub-part's own "highlighted" paint() argument
    //    below, uniformly. regionAt() still exists and still matters -
    //    which region a *click* landed in still needs to be known,
    //    for setValue() and startRepeat() to do the right thing - it's
    //    only the hover *highlight* that's unified, not hit-testing.
    class ScrollBar : public Control {
    public:
        ScrollBar();
        ~ScrollBar() override;

        typedef Delegate<ScrollBar> ValueChangedDelegate;
        ValueChangedDelegate onValueChanged;

        float value() const { return value_; }
        void setValue(float value);

        float minValue() const { return min_; }
        float maxValue() const { return max_; }
        // Re-clamps the current value() (and pageSize(), if it no longer
        // fits) into the new range immediately.
        void setRange(float minValue, float maxValue);

        // How much of [minValue(),maxValue()] is visible at once - drives
        // both the thumb's proportional size and how far a track-click
        // pages. Clamped to (0, maxValue()-minValue()] - a zero or
        // negative pageSize() would make the effective scrollable range
        // and the thumb's own size both meaningless.
        float pageSize() const { return pageSize_; }
        void setPageSize(float pageSize);

        // The thumb in this ScrollBar's own coordinates (as last laid out); automation and tests
        // use it to aim a drag.
        // @reflect ignore=true
        const Rect& thumbBounds() const { return thumbRect_; }

        // How far one arrow click moves value(). Clamped to > 0 - see
        // pageSize()'s own reasoning.
        float lineStep() const { return lineStep_; }
        void setLineStep(float lineStep);

        bool isHorizontal() const { return horizontal_; }
        void setHorizontal(bool value);

        // The bar's own `style` (a FluentScrollbarTrackStyle or the default Themed one) picks the look; the
        // thumb and arrows follow it. These two are conveniences for setting that style from code.
        void useFluentStyle(bool fluent);
        bool usesFluentStyle() const;

        void paint(BLContext& ctx) override;

    private:
        // Rebuilds the thumb/arrow styles to match style() when it changed.
        void syncPartStyles();
        bool partsFluent_ = false;
        enum class Region { None, UpArrow, DownArrow, Thumb, TrackBefore, TrackAfter };

        // Which of upArrowRect_/downArrowRect_/thumbRect_/neither a local
        // point falls in - TrackBefore/TrackAfter is empty track on the
        // near/far side of the thumb (main-axis position relative to
        // thumbRect_, not just "not the thumb/an arrow") since a track
        // click needs to know which direction to page.
        Region regionAt(const Point& localPt) const;

        // This ScrollBar's own plain bounds as a zero-origin Rect - what
        // updateChildBounds()/regionAt() work in, deliberately *not*
        // getClientBounds() - see this class's own doc comment above for
        // why.
        Rect localRect() const;
        // localRect() minus both arrow buttons' reserved length along the
        // main axis - what updateChildBounds()/updateValueFromLocalPoint()/
        // pageTowardLocalPoint() all treat as "the track".
        Rect trackRect() const;
        // Natural arrow-button size, queried the same "neutralize
        // pressed/enabled before asking" way Slider::resolvedThumbSize()
        // does and for the same reason (stable layout size regardless of
        // live interaction state).
        Size resolvedArrowSize() const;
        // Track length (main axis) the thumb has to travel in, and the
        // thumb's own proportional length along it - factored out since
        // both updateChildBounds() and updateValueFromLocalPoint() need
        // them kept in exact agreement (a click has to map to the value
        // that would actually put the thumb there).
        float resolvedThumbLength(float trackLength) const;
        // Recomputes upArrowRect_/downArrowRect_/thumbRect_ - called
        // whenever this ScrollBar's own bounds or anything value_/min_/
        // max_/pageSize_/horizontal_ depends on changes.
        void updateChildBounds();
        void updateValueFromLocalPoint(const Point& localPt);
        // pageSize() applied in whichever direction localPt falls on the
        // far side of thumbRect_ from - the direction a real track click
        // pages toward.
        void pageTowardLocalPoint(const Point& localPt);

        // amount is signed (already includes direction) - added to
        // value() again on every qualifying repeat tick (the *first* step
        // is the caller's own immediate setValue() call, not this)
        // until stopRepeat() (mouse released, disabled, or - for a
        // track-click repeat only - the thumb has reached trackClickPt_,
        // matching real Win32 auto-paging behavior that stops once the
        // thumb catches up to the cursor without needing a release).
        // Queues one postIdle task, guarded by aliveFlag_ the same way
        // RootView::scheduleRepaint() guards its own postIdle task
        // against outliving *this - safe to call again mid-repeat (e.g.
        // never actually happens today since mouse capture serializes
        // press/release, but doing so would just queue a second task
        // alongside the first rather than corrupt state).
        void startRepeat(float amount, bool isTrackRepeat, const Point& trackClickPt);
        void stopRepeat();

        SyncReturn handleSizeChanged(View& sender, const Size& size);
        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleStateChanged(Control& sender);

        static constexpr float kArrowFallbackSize = 16.0f;
        static constexpr float kMinThumbLength = 16.0f;
        static constexpr std::chrono::milliseconds kRepeatInitialDelay{400};
        static constexpr std::chrono::milliseconds kRepeatInterval{60};

        float value_ = 0.0f;
        float min_ = 0.0f;
        float max_ = 100.0f;
        float pageSize_ = 10.0f;
        float lineStep_ = 1.0f;
        bool horizontal_ = false;
        bool dragging_ = false;

        bool repeating_ = false;
        bool trackRepeat_ = false;
        float repeatAmount_ = 0.0f;
        Point trackClickPt_;
        std::chrono::steady_clock::time_point repeatNextTime_;

        // See startRepeat()'s own doc comment - flips false in ~ScrollBar()
        // so a repeat task still queued/running past this control's
        // destruction becomes a safe no-op instead of touching a dangling
        // this.
        std::shared_ptr<bool> aliveFlag_ = std::make_shared<bool>(true);

        Rect upArrowRect_;
        Rect downArrowRect_;
        Rect thumbRect_;

        ThemedScrollbarTrackStyle* trackStyle_ = nullptr;  // this ScrollBar's own style() - owned there, not here
        std::unique_ptr<ThemedScrollbarThumbStyle> thumbStyle_;
        std::unique_ptr<ThemedScrollbarArrowStyle> upArrowStyle_;
        std::unique_ptr<ThemedScrollbarArrowStyle> downArrowStyle_;
    };

    // A native up/down spin-button pair (SPIN/SPNP_UP + SPNP_DOWN, via
    // ThemedSpinButtonStyle) that increments/decrements a numeric value()
    // by step() - called "Stepper" rather than the Win32 name "spin
    // button"/"up-down control", since that's what most callers actually
    // mean by it (matches macOS's NSStepper for the same shape). Two
    // stacked arrows and nothing else - own style() is left as the
    // default plain (invisible) ViewStyle, since a real up-down control
    // has no background chrome of its own around the two buttons. Same
    // single-View, hand-rolled hit-testing shape ScrollBar's own arrows
    // already use, and for the same reasons (see ScrollBar's own class
    // comment) - a themed content-rect query against a tiny box and
    // independent per-part hover are both real, previously-diagnosed
    // bugs that shape avoids by construction. Always vertical (up on
    // top, down on bottom) - SPIN has no horizontal counterpart the way
    // SCROLLBAR does.
    //
    // Pair with a sibling EditControl/Label showing the live value() the
    // same way a caller is expected to pair Slider with its own value
    // display (see its class comment) - Stepper draws no text of its own.
    // @reflect category=textinput
    class Stepper : public Control {
    public:
        Stepper();
        ~Stepper() override;

        typedef Delegate<Stepper> ValueChangedDelegate;
        // Fired whenever value() actually changes (setValue() clamps and
        // no-ops if the clamped result is unchanged) - both from a
        // click/repeat and from a direct setValue() call.
        ValueChangedDelegate onValueChanged;

        float value() const { return value_; }
        void setValue(float value);

        float minValue() const { return min_; }
        float maxValue() const { return max_; }
        // Re-clamps the current value() into the new range immediately -
        // onValueChanged() fires if that actually changes it.
        void setRange(float minValue, float maxValue);

        // How much one click (or one auto-repeat tick while held) moves
        // value(). Clamped to > 0.
        float step() const { return step_; }
        void setStep(float step);

        void paint(BLContext& ctx) override;

    private:
        enum class Region { None, Up, Down };
        Region regionAt(const Point& localPt) const;
        // The top/bottom half of this Stepper's own bounds - no theme
        // query needed (unlike ScrollBar::resolvedArrowSize()) since
        // these two arrows always fill the whole control between them,
        // rather than reserving natural-sized room at the ends of a
        // separate track.
        Rect upRect() const;
        Rect downRect() const;

        // amount is signed (already includes direction) - added to
        // value() again on every qualifying repeat tick (the *first*
        // step is the caller's own immediate setValue() call in
        // handleMouseDown(), not this), same convention/timing constants
        // ScrollBar::startRepeat() already uses.
        void startRepeat(float amount);
        void stopRepeat();

        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseLeft(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseEnter(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleStateChanged(Control& sender);

        static constexpr std::chrono::milliseconds kRepeatInitialDelay{400};
        static constexpr std::chrono::milliseconds kRepeatInterval{60};

        float value_ = 0.0f;
        float min_ = 0.0f;
        float max_ = 100.0f;
        float step_ = 1.0f;

        // Which half the cursor is actually over right now - drives each
        // arrow's own independent HOT look in paint(). Deliberately NOT
        // the whole-Control isHighlighted() ScrollBar's own arrows share
        // (see this class's own doc comment on why that shape doesn't fit
        // here): up/down are two spatially separate buttons, not one
        // draggable unit, so a single shared hot flag lit *both* arrows
        // together the instant the cursor entered either half - including
        // the one NOT under the cursor, which read as "the wrong button
        // is highlighted" (confirmed live: clicking the top arrow
        // correctly incremented value() while the bottom arrow lit up
        // HOT, since it never got pressed=true and this shared flag was
        // still true for it too). pressed (per-style, already correct)
        // still wins over this in ThemedSpinButtonStyle::stateId(), so
        // this only ever matters for the un-pressed idle/hover look.
        Region hoverRegion_ = Region::None;

        bool repeating_ = false;
        float repeatAmount_ = 0.0f;
        std::chrono::steady_clock::time_point repeatNextTime_;

        // See startRepeat()'s own doc comment - flips false in
        // ~Stepper() so a repeat task still queued/running past this
        // control's destruction becomes a safe no-op instead of
        // touching a dangling this - same convention ScrollBar's own
        // aliveFlag_ already uses.
        std::shared_ptr<bool> aliveFlag_ = std::make_shared<bool>(true);

        std::unique_ptr<ThemedSpinButtonStyle> upStyle_;
        std::unique_ptr<ThemedSpinButtonStyle> downStyle_;
    };

    // A scrollable container - bundles a content viewport with a vertical
    // and/or horizontal ScrollBar and mouse-wheel support, wired together
    // automatically. Real content goes in via the ordinary addChild()/
    // removeChild() (overridden below to redirect into viewport_ instead
    // of this ScrollView's own child list - see viewport_'s own doc
    // comment for why) - nothing about using a ScrollView looks different
    // from using a plain SubView as a container, it just also scrolls.
    //
    // contentSize() is caller-declared, not auto-measured from viewport_'s
    // children - this toolkit has no intrinsic-content-size measurement
    // (a Layout arranges children into whatever bounds it's given, it
    // doesn't report how much room its content would *like*), and
    // guessing from children's current bounds would silently misbehave
    // for any content that uses its own internal Layout. Same "give
    // hooks, not policy" spirit as DocumentController not dictating
    // unsaved-changes UI - the caller (who actually knows their content's
    // real size) sets it explicitly, once, whenever it changes.
    // @reflect category=containers
    class ScrollView : public Control {
    public:
        ScrollView();
        ~ScrollView() override {}

        void addChild(SubView* child) override;
        void removeChild(SubView* child) override;
        void reorderChild(SubView* child, std::size_t newIndex) override;

        // Not an override of View::contentSize() above (that one's
        // non-virtual, deliberately - see its own doc comment) - just the
        // same name for the same idea, kept as its own const-ref accessor
        // since callers that already know they have a ScrollView (the
        // overwhelming majority) shouldn't have to go through a query
        // delegate for a value this class already owns outright. A caller
        // holding this ScrollView only as a View*/SubView* still gets a
        // consistent answer either way - see the constructor, which hooks
        // this ScrollView's own onQueryContentSize to answer with
        // contentSize_ too (making a ScrollView nested inside another
        // ScrollView work automatically, same as any other child).
        const Size& contentSize() const { return contentSize_; }
        // Explicit, permanent opt-in to manual control - once called, this
        // ScrollView stops auto-deriving contentSize_ from its sole
        // content child's own contentSize() (see updateLayout()), even if
        // that child could answer it. Most callers with a single child
        // that already knows its own content size (or the common case of
        // no scrolling content view at all - manually positioned children)
        // never need to call this at all; it exists for the child that
        // *can't* answer for itself (a plain container of manually-placed
        // children whose combined extent nothing computes automatically).
        void setContentSize(const Size& size);

        // How many lineStep()s of vBar() one mouse-wheel notch scrolls -
        // see handleMouseWheel(). Default 3, the same convention most
        // desktop toolkits use for "one notch" (Windows' own
        // SPI_GETWHEELSCROLLLINES default).
        int wheelLines() const { return wheelLines_; }
        void setWheelLines(int lines) { wheelLines_ = lines; }

        // What one "line" of vertical scrolling is, in pixels - a wheel notch scrolls wheelLines() of
        // them and an arrow-button click one. Unless set here it follows the content: the row height
        // of a ListView/TreeView, else kDefaultLineStep.
        static constexpr float kDefaultLineStep = 20.0f;
        void setLineStep(float lineStep) {
            lineStepOverridden_ = true;
            vBar_->setLineStep(lineStep);
        }

        // Still reflectgen-registered (both) - same reasoning as Slider::
        // thumb()'s own comment: the write-time dedup (reflection.h), not
        // an ignore annotation, keeps vBar_/hBar_ (also real childViews
        // entries, added via SubView::addChild(), controls.cpp) from being
        // written out twice.
        // Shown even when everything fits: two of these side by side then have the same height.
        bool hBarAlwaysShown() const { return hBarAlwaysShown_; }
        void setHBarAlwaysShown(bool always);

        ScrollBar* vBar() const { return vBar_; }
        ScrollBar* hBar() const { return hBar_; }

        // Current scroll position - viewport_'s own origin() (view.h),
        // exposed read-only since viewport_ itself isn't (it's internal
        // chrome, not something a caller should add/remove children
        // through directly - see viewport_'s own doc comment). Always
        // matches (hBar()->value(), vBar()->value()) for whichever of the
        // two is currently visible() (0 on the axis the other has no
        // corresponding scrolling need on).
        Point contentOrigin() const;

        // Recomputes which of vBar_/hBar_ are needed for the current
        // contentSize_ vs. this ScrollView's own bounds, each visible
        // bar's range()/pageSize(), and viewport_'s bounds (client area
        // minus whichever bar(s) end up reserved) - called from
        // setBounds() (via View), handleSizeChanged(), setContentSize(),
        // and addChild()/removeChild(), every place that can change the
        // answer. A no-op until the constructor has created the chrome.
        //
        // First re-derives contentSize_ itself when !contentSizeOverridden_
        // and viewport_ has exactly one content child: queries that
        // child's own View::contentSize() (view.h) and uses it directly,
        // the same way a caller's own setContentSize() call would have -
        // see contentSizeOverridden_'s own doc comment for why this only
        // ever applies with exactly one child (a caller with zero or
        // several still has to call setContentSize() itself; there's no
        // single sensible auto answer to "combined extent of N siblings"
        // without a real layout to consult).
        //
        // Then, if that sole child is *virtualized* (see
        // virtualizedContentChild()'s own doc comment) - pins its bounds()
        // to viewport_'s own bounds (never grows it to contentSize_ the
        // ordinary way) and, once vBar_/hBar_ visibility/range/pageSize
        // are settled below, fires the child's own onScrollOffsetChanged
        // (view.h) with the current scroll position instead of shifting
        // viewport_'s own origin() - viewport_'s origin() stays (0,0)
        // for the virtualized case; the child is told directly, and is
        // small enough (pinned to viewport size) that shifting anything
        // via origin() would just be shifting it out of its own clip
        // rect for no reason.
        void updateLayout() override;

    private:

        // viewport_'s sole content child, if (and only if) it answers
        // View::onQueryContentSize (view.h) - nullptr for zero, several,
        // or one ordinary (non-content-size-reporting) child. A view
        // that answers is treated as *virtualized*: it wants to stay
        // pinned at whatever size this ScrollView gives it rather than
        // being grown to contentSize_ and repositioned via origin() the
        // way an ordinary child is - see updateLayout()'s own comment for
        // exactly how, and TextController's own class comment (this
        // file) for a real consumer and why it can't work the ordinary
        // way. Re-derived on every call (a plain delegate dispatch, cheap)
        // rather than cached - whether the sole child even still exists,
        // let alone still answers, can change at any time.
        SubView* virtualizedContentChild() const;

        SyncReturn handleSizeChanged(View& sender, const Size& size);
        SyncReturn handleVBarValueChanged(ScrollBar& sender);
        SyncReturn handleHBarValueChanged(ScrollBar& sender);
        SyncReturn handleMouseWheel(View& sender, const Point& pt, float delta);
        // Sideways scrolling, and trackpads in both directions (View::onScroll).
        SyncReturn handleScroll(View& sender, const Point& pt, const Point& amount, bool precise);
        // Answers this ScrollView's own onQueryContentSize with
        // contentSize_ - see contentSize()'s own doc comment above.
        SyncReturn handleQueryContentSize(View& sender, Size& outSize);
        // Subscribed to every real content child's own onContentSizeChanged
        // (view.h) in addChild() below - re-runs updateLayout() so bar
        // visibility/range and (for a virtualized child) its own pinned
        // bounds stay correct after the child's content changes on its
        // own (more text typed, a different font, ...), not just after
        // this ScrollView's own resize or an add/removeChild() call. Not
        // unsubscribed in removeChild() - same "shares its owner's
        // lifetime, or is gone before this would matter" reasoning
        // vBar_'s/hBar_'s own onValueChanged subscriptions above already
        // rely on (see this class's own constructor).
        SyncReturn handleContentChildContentSizeChanged(View& sender);

        // Subscribed to every real content child's own
        // onRequestScrollIntoView (view.h) in addChild() below - a
        // content-space rect a caret (TextControl), a selected row
        // (ListView), or a keyboard-highlighted row/node (ListView/
        // TreeView, and everything's Ctrl+Arrow preview highlight) wants
        // scrolled fully into view. Nudges vBar_/hBar_'s own value() just
        // far enough (never further - already-visible is left alone) via
        // their normal setValue(), which is what actually moves the
        // scroll position (see handleVBarValueChanged()/
        // handleHBarValueChanged() above - the exact same path a real
        // scrollbar drag already goes through), so this never needs to
        // touch viewport_'s origin()/the virtualized child's
        // onScrollOffsetChanged directly itself. A bar that isn't
        // currently visible() (content fits on that axis already) is
        // left untouched - there's nothing to scroll there regardless of
        // what requestedRect says.
        SyncReturn handleContentRequestScrollIntoView(View& sender, const Rect& requestedRect);

        Size contentSize_;
        // False (the default) until setContentSize() is called explicitly
        // at least once - see updateLayout()'s own comment for what that
        // gates: while false, updateLayout() keeps contentSize_ in sync
        // automatically from viewport_'s sole child's own contentSize()
        // (View::contentSize(), view.h) instead of requiring the caller
        // to maintain it by hand. A single explicit setContentSize() call
        // opts a ScrollView permanently back into manual mode, even if a
        // later call happens to pass the same value the auto-query would
        // have produced anyway - simpler and more predictable than trying
        // to tell "caller wants manual control" apart from "caller's
        // value just happened to match."
        bool contentSizeOverridden_ = false;
        bool hBarAlwaysShown_ = false;
        int wheelLines_ = 3;
        bool lineStepOverridden_ = false;
        Point scrollRemainder_;  // the part of a pixel a trackpad has asked for and not yet been given

        // Real content lives here, not directly under this ScrollView -
        // origin() (View's own scroll-offset primitive - see its doc
        // comment, view.h) lives on viewport_, not on this ScrollView
        // itself, so vBar_/hBar_ (this ScrollView's OWN direct children,
        // its always-visible chrome) stay pinned in place regardless of
        // scroll position instead of scrolling along with the content
        // they control.
        SubView* viewport_ = nullptr;
        ScrollBar* vBar_ = nullptr;
        ScrollBar* hBar_ = nullptr;
    };

    // Displays one image, loaded from either a plain filesystem path or a
    // name resolved against Bundle::instance() (bundle.h) - see
    // setImagePath()'s own comment for how updateImage() decides which.
    // Styled with ImageFillStyle (viewstyle.h) rather than a plain
    // ViewStyle, so a loaded PNG with a real alpha channel automatically
    // gets a checkerboard backdrop the same way an image editor's canvas
    // would - imageFillMode()/imageAlignment() below are just this
    // control's own typed view onto that style's inherited
    // ViewStyle::imageFillMode/imageAlignment fields.
    // @reflect category=basic
    class Image : public Control {
    public:
        Image();
        virtual ~Image() {}

        typedef Delegate<Image, const std::string&> ImagePathChanged;


        ImagePathChanged onImagePathChanged;

        // Tried first as a Bundle::instance().loadImage() resource name
        // (Resources/-relative), then, if that doesn't resolve, as a
        // plain filesystem path via BLImage::read_from_file() - see
        // updateImage() (controls.cpp). Either a bare resource name
        // ("icon.png") or a real absolute/relative path on disk works
        // through this one setter.
        std::string imagePath() const { return imagePath_; }
        void setImagePath(const std::string& val);

        // How the loaded image maps onto this control's own bounds - see
        // ViewStyle::ImageFillMode/ImageAlignment (viewstyle.h). Defaults
        // to Align/Center (a plain, unscaled, centered image) rather than
        // ViewStyle's own base default of Tile - a control meant to show
        // one picture/icon should show it once, centered, not repeated,
        // unless asked otherwise.
        ImageFillMode imageFillMode() const { return style().imageFillMode(); }
        void setImageFillMode(ImageFillMode mode);

        ImageAlignment imageAlignment() const { return style().imageAlignment(); }
        void setImageAlignment(ImageAlignment align);


    private:
        std::string imagePath_;
        SyncReturn updateImage(Image&, const std::string& newPath);
    };

    // A native toolbar button (TOOLBAR/TP_BUTTON, via
    // ThemedToolbarButtonStyle) - same "own text drawn on top of native
    // chrome, no child SubView" shape as Button (see its own class
    // comment for why hit-testing requires that), and the same
    // momentary-vs-toggle distinction (setToggleButton()/isChecked()/
    // onCheckedChanged) - just a different, more compact native part
    // meant to sit inside a Toolbar rather than stand alone (e.g. a
    // toolbar Bold/Italic button that stays visually pressed while
    // isChecked() is true). A Control, not a bare SubView, for the same
    // reason Button is: the toggle behavior needs Control's own click-
    // tracking (onMouseDown/onMouseUp -> onClick on a down-then-up-
    // inside gesture), not something worth reimplementing here.
    // @reflect category=menutoolbar
    class ToolbarButton : public Control {
    public:
        static constexpr float kIconSize = 16.0f;
        static constexpr float kIconGap = 6.0f;

        ToolbarButton();
        virtual ~ToolbarButton() {}

        const std::string& text() const { return text_; }
        void setText(const std::string& text);

        void setTextColor(BLRgba32 color);

        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role);

        // Resources/-relative path (Bundle::resourcePath()) - "" means no
        // icon (text-only, unchanged behavior). Painted via Item::
        // paintItemIcon() (items.h), same shared cache/blit every other
        // icon-bearing control in this framework uses.
        const std::string& icon() const { return icon_; }
        void setIcon(const std::string& resourceName);

        // Icon edge length in pixels; defaults to kIconSize. Smaller values suit dense toolbars.
        float iconSize() const { return iconSize_; }
        void setIconSize(float size);

        // Where the icon and text sit as one block. Centered both ways by default; Left / Right and Top / Bottom keep it a few pixels in from the edge.
        TextAlignment textAlignment() const { return textAlignment_; }
        void setTextAlignment(TextAlignment value) { textAlignment_ = value; style().markDirty(); }
        VerticalTextAlignment verticalTextAlignment() const { return verticalTextAlignment_; }
        void setVerticalTextAlignment(VerticalTextAlignment value) { verticalTextAlignment_ = value; style().markDirty(); }

        bool isToggleButton() const { return isToggleButton_; }
        void setToggleButton(bool value) { isToggleButton_ = value; }

        bool isChecked() const { return checked_; }
        void setChecked(bool value);

        typedef Delegate<ToolbarButton> CheckedChangedDelegate;
        // Fired whenever isChecked() actually changes - both from a
        // completed toggle click and from a direct setChecked() call.
        CheckedChangedDelegate onCheckedChanged;

        bool activatedByKey(std::uint32_t VKeyCode) const override { return VKeyCode == vkReturn || VKeyCode == vkSpaceBar; }

        void paint(BLContext& ctx) override;

    private:
        void updatePressedVisual();

        SyncReturn handlePressStart(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handlePressEnd(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleClicked(Control& sender);
        SyncReturn handleStateChanged(Control& sender);
        void themeChanged() override;

        std::string text_;
        BLVar textColor_;
        std::string textRole_;
        bool textColorFromRole_ = true;
        std::string icon_;
        float iconSize_ = kIconSize;
        TextAlignment textAlignment_ = TextAlignment::Center;
        VerticalTextAlignment verticalTextAlignment_ = VerticalTextAlignment::Middle;
        bool isToggleButton_ = false;
        bool checked_ = false;
        bool pressing_ = false;
    };

    // A toolbar separator (TOOLBAR/TP_SEPARATOR or TP_SEPARATORVERT, via
    // ThemedToolbarSeparatorStyle) - a thin, non-interactive divider
    // between groups of ToolbarButtons. Unlike ToolbarButton, a plain
    // SubView rather than a Control - there's no click/toggle/state
    // behavior here to inherit, just a themed background. isHorizontal()
    // should normally match the owning Toolbar's own orientation() (true
    // for a horizontal toolbar, whose separator is drawn as a vertical
    // dividing line - see ThemedToolbarSeparatorStyle's own doc comment);
    // Toolbar's addChild() doesn't enforce this since a ToolbarSeparator
    // is just an ordinary child from Toolbar's point of view.
    // @reflect category=menutoolbar
    class ToolbarSeparator : public SubView {
    public:
        ToolbarSeparator();
        virtual ~ToolbarSeparator() {}

        bool isHorizontal() const { return horizontal_; }
        void setHorizontal(bool value);

    private:
        bool horizontal_ = true;
        ThemedToolbarSeparatorStyle* separatorStyle_ = nullptr;
    };

    // A horizontal (or vertical) strip container for ToolbarButton/
    // ToolbarSeparator children - FlexLayout-based, the same "own
    // ThemedViewStyle background + FlexLayout arranges the children"
    // shape as MenuBar (menus.h), but plain addChild()/removeChild()
    // rather than MenuBar's own setMenuItems(): a toolbar's items are
    // already real, independently useful Controls the caller constructs
    // directly, not synthesized from a lightweight MenuItem-style data
    // model, so there's nothing for Toolbar itself to own or build.
    // Background is ThemedRebarBandStyle (REBAR/RP_BAND) - the same
    // native chrome a real toolbar sits inside of when hosted in a
    // rebar control.
    // @reflect category=menutoolbar
    class Toolbar : public SubView {
    public:
        explicit Toolbar(Orientation orientation = Orientation::Horizontal);
        virtual ~Toolbar() {}

        Orientation orientation() const;
        void setOrientation(Orientation orientation);
    };

    // One cell of a StatusBar (below) - native status-bar pane chrome (ThemedStatusPaneStyle's
    // STATUS/SP_PANE divider) with a single line of left-aligned text drawn on top, same "own
    // text on top of native chrome" shape as ToolbarButton. Not interactive; a StatusBar creates
    // and owns these, so application code normally talks to StatusBar::setPaneText() instead of
    // holding a StatusPane itself.
    // @reflect category=menutoolbar
    class StatusPane : public SubView {
    public:
        static constexpr float kTextPadding = 6.0f;

        // Declared (not implicit) so reflectgen registers it - a design reload builds one through it.
        StatusPane();
        virtual ~StatusPane() {}

        const std::string& text() const { return text_; }
        void setText(const std::string& text);

        void setTextColor(BLRgba32 color);

        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role);

        void paint(BLContext& ctx) override;

    private:
        void themeChanged() override;

        std::string text_;
        BLVar textColor_;
        std::string textRole_;
        bool textColorFromRole_ = true;
    };

    // A horizontal strip of StatusPanes along the bottom of a window - FlexLayout-based, same
    // shape as Toolbar (a plain container of real child Views), plus a small pane-oriented API
    // so a caller can write setPaneText(1, "Ln 3, Col 7") without ever touching a StatusPane.
    //
    // A pane is either fixed-width (addPane(text, width) with width > 0) or flexible (width 0:
    // shares leftover space equally with every other flexible pane, FlexLayoutParams weight 1).
    // Panes are the bar's own childViews() - nothing here tracks them separately - so a bar
    // saved to and reloaded from a .newui file comes back with its panes intact.
    // @reflect category=menutoolbar
    class StatusBar : public SubView {
    public:
        static constexpr float kDefaultHeight = 22.0f;

        StatusBar();
        virtual ~StatusBar() {}

        // Returns the new pane's index.
        std::size_t addPane(const std::string& text = std::string(), float width = 0.0f);

        // Not a reflected property - childViews() already is, and carries the panes.
        // @reflect ignore=true
        std::size_t paneCount() const { return childViews().size(); }

        // Both throw std::runtime_error for an index past paneCount().
        const std::string& paneText(std::size_t index) const;
        void setPaneText(std::size_t index, const std::string& text);

        // width > 0 pins the pane to that width; 0 makes it flexible again.
        void setPaneWidth(std::size_t index, float width);

    private:
        StatusPane& paneAt(std::size_t index) const;
    };

    // The shared "how a text-editing Control behaves" logic behind both
    // TextField (single-line, below) and TextControl (multi-line,
    // further below) - owns exactly the state text.h provides for
    // editing (TextModel/TextSelection/Caret/TextInputTraits) plus
    // TextLayoutEngine (the DirectWrite hit-testing/measurement bridge -
    // see below for why this class, not the layout/paint split its name
    // might suggest, still owns it) and every mouse/keyboard input
    // handler, so neither owning Control has to duplicate any of it. Held
    // by each owning Control as a member (now std::unique_ptr<TextController>,
    // swappable via setController() - see TextField/TextControl), not a
    // shared base class TextField/TextControl would inherit from - matches
    // this toolkit's existing Control/Controller split (see Controller's
    // own class comment, controllers.h): "a data-driven Control is
    // expected to own a Controller as a member, not inherit from it."
    //
    // A genuine Controller subclass, though (unlike an earlier version of
    // this class, which duplicated Controller's own model-tracking
    // machinery side-by-side instead of reusing it) - this class really is
    // "the C in MVC" for a text-editing Control, same as Controller's own
    // doc comment describes, just with real hit-testing/coordinate-
    // translation responsibilities layered on top via subclassing.
    // model()/setModel() below narrow Controller's own generic Model-based
    // pair (controllers.h) to the concrete text::TextModel every caller
    // here actually wants. Ownership is Controller's own (it holds the
    // model in a unique_ptr) - TextController adds only the wiring a
    // TextModel needs (addView(), the vetoable Before handlers).
    //
    // Deliberately does NOT own paint(), TextRenderer, or any of the
    // ScrollView-hosting delegates (onQueryContentSize/onScrollOffsetChanged/
    // onContentSizeChanged/onRequestScrollIntoView, view.h) - painting is
    // a View responsibility, full stop, and TextField/TextControl paint
    // genuinely differently (single-line vs. word-wrapped multi-line,
    // never-scrolled vs. ScrollView-hostable) - see each class's own
    // paint() override. What stays here (model_/selection_/caret_/
    // traits_, every mouse/keyboard handler, layoutEngine_ itself) is
    // identical between the two regardless of that difference; what
    // doesn't (word-wrap on/off, whether a hosting ScrollView can drive
    // scrollOffsetY()) is exactly the axis TextField and TextControl
    // split on, so it lives in each of them instead. layoutEngine_ stays
    // here anyway, despite being "layout," because the shared mouse/
    // keyboard handlers (toLayoutSpace(), selectWordAt(), Home/End's own
    // lineRange() call) need real hit-testing to do their job regardless
    // of line mode - only *how* layoutEngine_ is configured (wordWrap,
    // via multiline_) differs, not whether this class needs one at all.
    //
    // Holds a non-owning Control& back-reference purely to call
    // style().markDirty() and read getClientBounds() - the same "the
    // owner outlives what it's given to" convention Caret::runLoop_
    // already uses - never reaches into anything else on it.
    //
    // setMultiline(true) (TextControl's own constructor) changes exactly
    // two behaviors from the TextField (single-line) default: Enter
    // inserts a newline into model_ instead of being ignored, and
    // ensureLayoutUpToDate() configures layoutEngine_ to word-wrap
    // instead of building a real single-line (DWRITE_WORD_WRAPPING_NO_WRAP)
    // layout. Up/Down arrow (moveCaretVertically()) stays unconditional -
    // a harmless no-op on a genuinely single-line control regardless
    // (there's nowhere else to go, wrapped or not), so it isn't worth
    // duplicating per line-mode. Every other shared behavior - click/
    // drag/multi-click selection, Shift+Arrow extension, Home/End
    // (already scoped to the *current visual line* via
    // TextLayoutEngine::lineRange(), not the whole document, so it's
    // correct unchanged for both), Backspace/Delete, traits_
    // enforcement - is identical regardless of line mode too.
    //
    // scrollOffsetY_ is a plain member, written only via setScrollOffsetY()
    // - TextField never calls it (stays 0 forever, matching "TextField
    // never scrolls" - it doesn't hook View::onScrollOffsetChanged at
    // all, see its own class comment), TextControl's own
    // handleScrollOffsetChanged() (controls.cpp) is the only real
    // caller, forwarding a hosting ScrollView's notification straight
    // through. Deliberately not control_'s own origin() (View's existing
    // scroll-offset primitive, view.h) - see onScrollOffsetChanged's own
    // doc comment (view.h) for why that specific reuse is wrong for a
    // view that might own real children of its own (an earlier version
    // of this class did, see HANDOFF.md's Part 53-55 history).
    class TextController : public Controller {
    public:
        explicit TextController(Control& control);

        // Unregisters control_ from the model (Model::removeView()) when beforeDestruction() did not (a plain delete,
        // where the model this owns is destroyed later, by ~Component()).
        ~TextController();

    protected:
        // Unregisters control_ from the model while the model still exists: free() frees an owned model before the
        // destructor runs.
        void beforeDestruction() override;

    public:

        // Narrows Controller's own model()/setModel() (controllers.h) to the concrete text::TextModel every
        // caller here actually wants - hides (doesn't override; a
        // pointer-to-reference/Model-to-TextModel return type isn't
        // covariant) Controller::model()/setModel() for any caller
        // holding this as a TextController (or narrower, TextField/
        // TextControl). Controller::model()/Controller::setModel() are
        // still reachable via an explicit qualified call for the rare
        // generic-Model-pointer need.
        text::TextModel& model() { return static_cast<text::TextModel&>(*Controller::model()); }
        const text::TextModel& model() const { return static_cast<const text::TextModel&>(*Controller::model()); }

        // Swaps in a different TextModel (e.g. a custom subclass), with Controller::setModel()'s
        // ownership rule. A no-op for nullptr: model() is never null here. Unregisters control_ from
        // the old model and drops this controller's subscriptions to it before it may be freed, then
        // wires the new one up the way the constructor does for the default instance.
        void setModel(text::TextModel* model);

        text::TextSelection& selection() { return selection_; }
        const text::TextSelection& selection() const { return selection_; }

        text::Caret& caret() { return caret_; }
        const text::Caret& caret() const { return caret_; }

        // Multi-cursor editing. cursors[0] becomes the primary cursor (caret() / selection()); the rest
        // are extra cursors. Typing, Enter, Tab, Backspace, Delete, cut and paste then act at every
        // cursor as one undo step, and the arrows, Home and End move them all. Cursors that come to
        // overlap merge. Esc, a click, select-all, undo / redo and a whole-text replace leave just the
        // primary. Offsets out of range are clamped.
        //@reflect ignore=true
        void setCursors(const std::vector<text::TextCursor>& cursors);
        // The primary cursor first, then the extra ones in document order.
        //@reflect ignore=true
        std::vector<text::TextCursor> cursors() const;
        bool hasExtraCursors() const { return !extraCursors_.empty(); }
        void clearExtraCursors();
        // Ctrl+D: with no selection, selects the word at the caret; otherwise adds a cursor selecting the
        // next occurrence of the primary selection (after it, wrapping, skipping ones that already have a
        // cursor) and makes it the primary. Whole-word when it began from a word. False when there's nothing
        // to add.
        bool addCursorAtNextMatch();
        // Alt+click / Ctrl+Alt+click (multi-line only): a new primary cursor at offset - or, on an extra
        // cursor's caret, removes that cursor.
        void toggleCursorAt(std::size_t offset);

        // Overwrite mode: typing replaces the character after the caret (never a line break)
        // instead of inserting, and the caret is drawn as a block. Insert toggles it.
        bool isOverwriteMode() const { return overwriteMode_; }
        void setOverwriteMode(bool overwrite);

        // Fired when the caret moves, the selection changes or overwrite mode flips - what a
        // status bar shows.
        // Query: the text of a range about to go to the clipboard; a listener may put another in its place (none: no copy).
        Delegate<TextController, const text::TextRange&, std::u16string&> onCopying;

        typedef Delegate<TextController> EditStateChangedDelegate;
        EditStateChangedDelegate onEditStateChanged;

        // Fired after an edit moved the runs, decorations and annotations (start, removed, inserted), so
        // whoever keeps ranges of its own can move them the same way.
        typedef Delegate<TextController, std::size_t, std::size_t, std::size_t> RunsAdjustedDelegate;
        RunsAdjustedDelegate onRunsAdjusted;

        text::TextInputTraits& inputTraits() { return traits_; }
        const text::TextInputTraits& inputTraits() const { return traits_; }

        // As ViewStyle::font(): an automatic font (the default) is the UI font at the control's size; lay out and draw with
        // resolvedFont().
        const Font& font() const { return font_; }
        void setFont(const Font& font) { font_ = font; control_.style().markDirty(); }
        //@reflect ignore=true
        const Font& resolvedFont() const;

        const Color& textColor() const { return textColor_; }
        void setTextColor(const Color& color) { textColor_ = color; textColorFromRole_ = false; textRole_.clear(); control_.style().markDirty(); }
        // A UIColorRole name the text follows, read again on every theme change (see Label::setTextRole()).
        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role);
        // The owner's themeChanged(): reads the role color again unless setTextColor() gave it one of its own.
        void themeChanged();

        // Per-range colors over textColor() (text::TextColorRun) - e.g. syntax highlighting; empty =
        // plain text. Edits move them along (see adjustRunsForEdit()), so they stay on the right
        // characters until the caller next sets them - e.g. a highlighter that re-runs after typing
        // pauses.
        //@reflect ignore=true
        const std::vector<text::TextColorRun>& colorRuns() const { return colorRuns_.all(); }
        // What a disabled control draws with, without copying colorRuns().
        //@reflect ignore=true
        static inline const std::vector<text::TextColorRun> kNoColorRuns;
        //@reflect ignore=true
        void setColorRuns(std::vector<text::TextColorRun> runs) { colorRuns_.set(std::move(runs)); control_.style().markDirty(); }

        // The color runs reaching the lines visible in `visibleHeight` from the scroll offset. Up to date layout assumed.
        // Unlike colorRuns(), cheap right after an edit.
        //@reflect ignore=true
        std::vector<text::TextColorRun> visibleColorRuns(float visibleHeight) const;
        // The text from the first to past the last of those lines.
        //@reflect ignore=true
        text::TextRange visibleText(float visibleHeight) const;

        // Bold / italic / underline / strikethrough ranges (text::TextFontRun) - applied to the
        // one layout that's both drawn and hit-tested, so the caret stays on the glyphs. Same
        // keep-in-step contract as setColorRuns(); bold can change the content size.
        //@reflect ignore=true
        const std::vector<text::TextFontRun>& fontRuns() const { return fontRuns_.all(); }
        // Only what is in [from, to), for runs in the text's order and apart. False, with nothing done, when they are these.
        //@reflect ignore=true
        bool replaceFontRuns(std::size_t from, std::size_t to, const std::vector<text::TextFontRun>& runs);
        //@reflect ignore=true
        void setFontRuns(std::vector<text::TextFontRun> runs) { fontRuns_.set(std::move(runs)); control_.style().markDirty(); }

        // The layout this controller draws and hit-tests against - current as of the last
        // ensureLayoutUpToDate().
        //@reflect ignore=true
        const text::TextLayoutEngine& layoutEngine() const { return layoutEngine_; }

        // Squiggles, underlines, boxes and background fills over ranges of the text
        // (text::TextDecoration) - same keep-in-step contract as setColorRuns().
        //@reflect ignore=true
        const std::vector<text::TextDecoration>& decorations() const { return decorations_.all(); }
        //@reflect ignore=true
        void setDecorations(std::vector<text::TextDecoration> decorations) { decorations_.set(std::move(decorations)); control_.style().markDirty(); }

        // Messages after, and tints behind, the lines holding each one's offset (text::LineAnnotation)
        // - same keep-in-step contract as setDecorations(): the offsets move with edits. One of each is
        // drawn per line (the first listed that has one).
        //@reflect ignore=true
        const std::vector<text::LineAnnotation>& lineAnnotations() const { return lineAnnotations_; }
        //@reflect ignore=true
        void setLineAnnotations(std::vector<text::LineAnnotation> annotations);

        // One more message, drawn like an annotation's when its line has none (who last changed the caret's line). Not in
        // lineAnnotations(): it takes no clicks. No text: none. Moves with edits; the host replaces it.
        //@reflect ignore=true
        const text::LineAnnotation& lineNote() const { return lineNote_; }
        //@reflect ignore=true
        void setLineNote(text::LineAnnotation note);

        // Text laid out inline that isn't part of the document (text::TextInlay) - same keep-in-step
        // contract as setDecorations(). Their backgrounds are filled under the selection and text.
        //@reflect ignore=true
        const std::vector<text::TextInlay>& inlays() const { return inlays_; }
        //@reflect ignore=true
        void setInlays(std::vector<text::TextInlay> inlays);

        // The index into lineAnnotations() of the message shown under localPt (this control's own
        // coordinates), or npos. Same one-per-line rule as drawLineAnnotations().
        static constexpr std::size_t npos = static_cast<std::size_t>(-1);
        std::size_t annotationAt(const Point& localPt) const;
        // The offset of the character drawn under localPt, or npos (past a line's end, below the text).
        std::size_t characterAt(const Point& localPt) const;

        // A click on a message (it doesn't move the caret), and the pointer entering one / leaving it
        // (npos): the index into lineAnnotations().
        typedef Delegate<TextController, std::size_t> AnnotationDelegate;
        AnnotationDelegate onAnnotationClicked;
        AnnotationDelegate onAnnotationHovered;

        // Whether spaces (a dot), tabs (an arrow) and line endings (CR / LF / CRLF) are marked.
        bool showsWhitespace() const { return showsWhitespace_; }
        void setShowsWhitespace(bool shows) { showsWhitespace_ = shows; control_.style().markDirty(); }

        // Whether the caret's own line gets a faint full-width background tint (VS/VS Code-style
        // "current line highlight") - see drawCurrentLineHighlight()'s own comment for why this
        // needs to be a dedicated draw call rather than a TextDecoration (a Background decoration
        // only ever covers the *text's* own extent on that line, never the full control width, and
        // this needs to span it regardless of how short the line's actual text is).
        bool highlightsCurrentLine() const { return highlightsCurrentLine_; }
        void setHighlightsCurrentLine(bool highlight) { highlightsCurrentLine_ = highlight; control_.style().markDirty(); }

        // Tab stops every tabWidth() characters (default 4; 0: DirectWrite's default).
        std::size_t tabWidth() const { return tabWidth_; }
        void setTabWidth(std::size_t width) { tabWidth_ = width; control_.style().markDirty(); }

        bool isMultiline() const { return multiline_; }
        void setMultiline(bool value) { multiline_ = value; }

        // Whether a multiline text wraps at the control's width (the default). Off, each line stays on
        // one row however long it is, and the view scrolls sideways (scrollOffsetX()) - a code editor's
        // way. Meaningless for a single-line control, which never wraps.
        bool wordWrap() const { return wordWrap_; }
        void setWordWrap(bool wrap);

        // Rebuilds layoutEngine_ against the owner's own current
        // getClientBounds() (width/height) and multiline_ (wordWrap) if
        // anything actually changed since the last call - a cheap no-op
        // otherwise (TextLayoutEngine::update()'s own memoization, text.h).
        // Each owning Control's own paint() calls this itself before
        // drawing (a View's paint() is the only place clientBounds is
        // authoritatively known "now"); every mouse/keyboard handler
        // below that hit-tests calls it first too, so hit-testing/
        // measurement stay correct even before this control has ever
        // actually been painted (a ScrollView asking for contentSize()
        // before hosting it, e.g. - see TextControl::handleQueryContentSize(),
        // controls.cpp).
        void ensureLayoutUpToDate();

        // Where the text goes within the owner: its client bounds, less any margin a subclass
        // keeps (TextFoldingController's gutter). Layout, hit-testing and drawing all use it.
        virtual Rect textArea() const;

        // Where a single-line text sits in the owner (a TextField): the area above shifts so the text block lands left / centre / right and
        // top / middle / bottom of the client bounds. Top and Left, the defaults, change nothing. Multi-line text ignores both.
        TextAlignment textAlignment() const { return textAlignment_; }
        void setTextAlignment(TextAlignment value);
        VerticalTextAlignment verticalTextAlignment() const { return verticalTextAlignment_; }
        void setVerticalTextAlignment(VerticalTextAlignment value);

        // The full height layoutEngine_'s current content actually needs
        // - see TextLayoutEngine::contentHeight()'s own doc comment
        // (text.h) for what "actually needs" means here (can exceed the
        // owner's own bounds). Callers that need this fresh should call
        // ensureLayoutUpToDate() first - this just reads whatever
        // layoutEngine_'s last update() produced, same as
        // TextLayoutEngine::contentHeight() itself.
        float contentHeight() const { return layoutEngine_.contentHeight(); }

        // The vertical scroll position drawSelection()/drawCaret()/
        // whoever renders this control's own text (via its own
        // TextRenderer) use - see this class's own comment on why this
        // is a plain member here, and setScrollOffsetY() below for the
        // only place it's ever written.
        float scrollOffsetY() const { return scrollOffsetY_; }
        // How far the text is scrolled sideways (only ever non-zero with wordWrap() off): the layout
        // keeps its own coordinates and the whole text area is drawn this far to the left.
        float scrollOffsetX() const { return scrollOffsetX_; }
        void setScrollOffsetX(float x);
        void setScrollOffsetY(float y);

        // caret_'s own current on-screen rect, in layoutEngine_'s native
        // (document/unscrolled) coordinate space - the same space
        // contentSize() (view.h) reports in. Height 0 if no layout has
        // been built yet or caret_'s own position is invalid - callers
        // (TextControl::paint(), controls.cpp) should check before
        // acting on it, same as TextLayoutEngine::hitTestPosition()'s
        // own "leaves outputs at default" contract this wraps.
        Rect caretDocumentRect() const;
        // The same for a caret at any offset.
        Rect documentRectAt(std::size_t offset) const;

        // The two pieces of "paint this control's text" that are
        // genuinely identical between TextField/TextControl regardless
        // of line mode or hosting - selection_'s highlight rects (a
        // no-op if selection_.isEmpty()) and caret_ itself (a no-op if
        // !caret_.isVisible()) - both shifted up by scrollOffsetY_ the
        // same way TextRenderer::render()'s own scrollOffsetY parameter
        // is (text.h). Deliberately two separate calls, not one combined
        // "drawSelectionAndCaret()" - each owning Control's own paint()
        // calls drawSelection() before its own TextRenderer::render()
        // call and drawCaret() after, matching the original "chrome
        // first, content on top, caret on top of that" order this class
        // used when it still owned paint() itself (see HANDOFF.md). ctx
        // must already be translated to (0,0) at the owner's own
        // clientBounds top-left, matching what layoutEngine_'s own
        // coordinates assume.
        void drawSelection(BLContext& ctx) const;
        // Whether the selection is on show: there is one, and the owner has the keyboard focus. An unfocused field keeps its selection (it is there again when
        // the focus comes back, as in a native edit control) but does not highlight it, so only the field being typed into looks selected.
        bool showsSelection() const;
        void drawCaret(BLContext& ctx) const;
        // The caret's own line, tinted faintly across the FULL width of textArea() - not just the
        // text's own extent, which is what makes this a dedicated draw call rather than a
        // Background TextDecoration (see highlightsCurrentLine()'s own comment). A no-op if
        // highlightsCurrentLine() is off or there's no laid-out caret position yet - NOT suppressed
        // by an active selection (e.g. a double-click word-select still keeps it). Call before
        // drawSelection() (same "chrome first"
        // ordering every other draw* method here follows) so selection/text/decorations all still
        // read clearly on top of it.
        void drawCurrentLineHighlight(BLContext& ctx) const;
        // backgrounds: the Background decorations (drawn under the selection and text); otherwise
        // every other kind (drawn over the text).
        void drawDecorations(BLContext& ctx, bool backgrounds) const;
        // lineAnnotations()' tints: the whole line, behind the text (before the selection too).
        void drawLineBackgrounds(BLContext& ctx, float visibleWidth, float visibleHeight) const;
        // inlays()' backgrounds, under the selection and text.
        void drawInlayBackgrounds(BLContext& ctx, float visibleHeight) const;
        // lineAnnotations()' messages: each in a smaller italic after its line's last character, over
        // the text.
        // visibleWidth/visibleHeight: the text area, to skip what's off it.
        static constexpr float kAnnotationGap = 24.0f;       // between the line's text and its annotation
        static constexpr float kAnnotationFontScale = 0.9f;  // of the control's font size
        void drawLineAnnotations(BLContext& ctx, float visibleWidth, float visibleHeight) const;
        static constexpr float kBadgePadding = 7.0f;           // around a badge's text, and from the view's edge
        static constexpr double kBadgeRadius = 3.0;
        static constexpr std::uint32_t kBadgeOutlineAlpha = 90;   // of its text's color
        std::u16string copiedText(const text::TextRange& range);
        Font annotationFont(bool badge) const;
        static std::string shownAnnotation(const text::LineAnnotation& annotation);   // its first line
        // The message in layout space; empty before there is a layout.
        Rect annotationBounds(const text::LineAnnotation& annotation, BLFont& font, float visibleWidth) const;
        // Marks for spaces, tabs and line endings (showsWhitespace()), faintly over the text.
        void drawWhitespace(BLContext& ctx, float visibleHeight) const;

        // Every one of these mirrors the identically-named View delegate
        // (minus the View& sender parameter, which this class has no use
        // for - control_ already identifies it) - the owning Control's own
        // constructor wires onGotFocus/onMouseDown/etc. to a thin
        // forwarding method that calls straight into these (see
        // TextField::TextField()/TextControl::TextControl()). Virtual so
        // a custom TextController subclass (see setController(), TextField/
        // TextControl) can actually override input behavior - a non-
        // virtual override would silently never be reached, since these
        // are always called through the owning Control's own
        // std::unique_ptr<TextController> (base-typed).
        virtual SyncReturn handleGotFocus();
        virtual SyncReturn handleLostFocus();
        virtual SyncReturn handleMouseDown(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        virtual SyncReturn handleMouseMove(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        virtual SyncReturn handleMouseUp(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        virtual SyncReturn handleMouseLeft(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // Windows has no triple-click message of its own (WM_LBUTTONDBLCLK
        // only ever covers a *second* click) - handleMouseDown() tracks
        // clickCount_/lastClickTime_/lastClickPos_ itself (using
        // ::GetDoubleClickTime()/::GetSystemMetrics(SM_CXDOUBLECLK/
        // SM_CYDOUBLECLK), the same timing/distance Windows' own
        // double-click detection uses) to recognize a third rapid click
        // as "select everything" - see its own definition (controls.cpp).
        virtual SyncReturn handleMouseDblClick(const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        virtual SyncReturn handleKeyPress(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
        // vkReturn only inserts a newline when isMultiline() - a
        // non-multiline caller (TextField) gets SyncReturn::Ignored back
        // for it instead, leaving the key entirely for that caller's own
        // onReturnPressed-style hook to react to.
        virtual SyncReturn handleKeyDown(std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);

        // Selects the whole text, caret at the end (handleMouseDown()'s
        // triple-click; also for callers that want a field ready to type over).
        void selectAll();

        // Undo/redo through the model (a HistoryTextModel remembers edits; the plain TextModel
        // has none, so these are false). Ctrl+Z undoes, Ctrl+Y and Ctrl+Shift+Z redo. On success
        // the caret moves to the end of the text that was put back, with no selection.
        bool canUndo() const { return model().canUndo(); }
        bool canRedo() const { return model().canRedo(); }
        bool undo();
        bool redo();

        // Plain-text clipboard. copy() puts the selection on it (false with no selection, and never
        // for a secure-entry field); cut() also removes it (false for a read-only field); paste()
        // replaces the selection - or inserts at the caret - with what's on it (false when there's
        // no text there). A single-line control turns line breaks in pasted text into spaces.
        // Ctrl+C / X / V / A, Ctrl+Insert, Shift+Insert and Shift+Delete do these.
        bool copy();
        bool cut();
        bool paste();
        // Where the platform has a primary selection (ClipboardManager::hasPrimarySelection(): Linux), the
        // selection of a focused control becomes it (not for a secure-entry field), and a middle click puts it
        // at the click point (not in a read-only field), as other programs there do.
        bool pastePrimaryAt(const Point& pt);

        // Page Up / Page Down: every caret goes a view's height, less one row, up or down in its column (to the first or last
        // line at most), and the view goes along, so a caret in it stays where it is on screen.
        void movePage(bool up, bool extendSelection);

    protected:
        Control& control() const { return control_; }

        // Folds laid out by ensureLayoutUpToDate() - none here; TextFoldingController has them.
        virtual const std::vector<text::TextFold>& layoutFolds() const;

        // Called once model is attached (setModel()), for a subclass to subscribe to it too.
        virtual void modelAttached(text::TextModel& model) {}

        // Maps a point in the owner's own local space (as delivered by
        // onMouseDown/onMouseMove/onMouseUp/onMouseDblClick) into
        // layoutEngine_'s own coordinate space, anchored at
        // control_.getClientBounds()'s own top-left - see paint()'s own
        // ctx.translate(clientBounds.left(), clientBounds.top()) - plus
        // scrollOffsetY_, since layoutEngine_'s own coordinates are
        // always in absolute, unscrolled document space (y=0 is the very
        // top of the document, not the top of whatever's currently
        // visible).
        Point toLayoutSpace(const Point& localPt) const;

        // Moves caret_ to newOffset. extendSelection false (a plain
        // click, or Left/Right/Home/End/Up/Down without Shift) clears
        // any selection_/selectionAnchor_ first, the ordinary "just move
        // the caret" case. true (Shift+Left/Right/Home/End/Up/Down, or
        // every onMouseMove of an in-progress drag) extends selection_
        // from selectionAnchor_ instead - set to caret_'s own pre-move
        // position the first time an extend gesture starts (when
        // selectionAnchor_ is still invalid) and left alone on every
        // later call within that same gesture, so a multi-key Shift+
        // Arrow sequence or a whole drag's worth of onMouseMove calls
        // all extend from the same fixed anchor rather than from
        // wherever the caret last was. resetPreferredColumn defaults
        // true - moveCaretVertically() below passes false so a run of
        // consecutive Up/Down presses keeps targeting the same on-screen
        // column instead of drifting to whatever column each individual
        // move happened to land on (matches every real text editor).
        // Always repaints immediately - see handleGotFocus()'s own
        // comment (controls.cpp) on why that's needed here rather than
        // relying on some other event to do it.
        void moveCaret(size_t newOffset, bool extendSelection, bool resetPreferredColumn = true);

    private:
        void detachModel();

        // To the model's onBeforeChar/onAfterChar/range events; the model may be shared, so they go with it.
        std::vector<Connection> modelConnections_;

        // vkUpArrow/vkDownArrow - hit-tests one line above/below the
        // caret's current on-screen position (via two existing
        // TextLayoutEngine queries, hitTestPosition() then
        // hitTestPoint() - no new layout-engine API needed) rather than
        // walking TextStorage character-by-character, so it lands at the
        // right horizontal column even across lines of different length
        // - see its own definition (controls.cpp).
        void moveCaretVertically(bool up, bool extendSelection, std::size_t rows = 1);

        // selection_.clear() alone doesn't reset selectionAnchor_ - every
        // caller wanting a genuinely fresh, non-mid-gesture selection
        // state goes through this instead of calling selection_.clear()
        // directly.
        void clearSelection();

        // paste()'s and pastePrimaryAt()'s insertion: pasted replaces the selection, or goes in at the caret (line
        // breaks become spaces in a single-line control). False if nothing changed (a listener vetoed it).
        bool insertPasted(std::u16string pasted);

        // The start (backward) or end (forward) of the next word from `from`, for word-wise movement.
        std::size_t wordBoundary(std::size_t from, bool forward);

        // Carries out a platform's word/line/document editing keystroke.
        void handleEditKey(detail::TextEditKey edit, bool extend);

        // The caret's steps: over one character as the reader sees it (TextLayoutEngine::nextCluster()), or over a word and
        // the spaces after it.
        std::size_t nextCharacter(std::size_t offset);
        std::size_t previousCharacter(std::size_t offset);
        std::size_t nextWord(std::size_t offset);
        std::size_t previousWord(std::size_t offset);
        // Where the text Backspace removes at offset starts: a whole emoji sequence, otherwise the last code point only
        // (an accent goes before its letter).
        std::size_t backspaceStart(std::size_t offset);

        // handleMouseDblClick()'s own behavior - selects the word under
        // localPt (a contiguous run of letters, digits and underscores), or
        // just repositions the caret there with no selection if localPt
        // lands on a non-word character.
        void selectWordAt(const Point& localPt);

        // caret_'s blink timer flips isVisible() on its own schedule,
        // independent of any Windows message - without this, that new
        // state never reaches the screen until something else incidentally
        // repaints the owner too; confirmed live in an early TextField-
        // only version of this class (the caret only visibly blinked
        // while the mouse was moving). See Caret::onVisibilityChanged's
        // own doc comment.
        SyncReturn handleCaretVisibilityChanged(text::Caret& sender);
        SyncReturn handleCaretPositionChanged(text::Caret& sender);
        SyncReturn handleModelAfterChar(text::TextModel& sender, size_t offset, char16_t ch, text::CharChangeKind kind);
        SyncReturn handleModelAfterRangeChanged(text::TextModel& sender, const text::TextRange& range, const std::u16string& replacement);
        // Moves colorRuns_, fontRuns_ and decorations_ through an edit replacing removed characters
        // at start with inserted ones: after it they shift, one it lands inside grows or shrinks,
        // one it swallows goes.
        void adjustRunsForEdit(std::size_t start, std::size_t removed, std::size_t inserted);
        SyncReturn handleSelectionChanged(text::TextSelection& sender, const text::TextRange& range);

        // Multi-cursor helpers (see setCursors()). The primary cursor as a TextCursor.
        text::TextCursor primaryCursor() const;
        // Sorts and merges cursors (keeping which one is primary), then makes them current.
        void applyCursors(std::vector<text::TextCursor> cursors, std::size_t primary);
        // One edit per cursor: replace `range` with `text` and put the caret `caretInText` into it.
        struct CursorEdit {
            text::TextRange range;
            std::u16string text;
            std::size_t caretInText = 0;
        };
        // Applies makeEdit(cursor, index) at every cursor (index: its place in document order), last in the
        // document first, as one undo step, and
        // moves each cursor to its edit's caret. False (nothing changed) when read-only.
        bool editAtCursors(const std::function<CursorEdit(const text::TextCursor&, std::size_t)>& makeEdit);
        // Moves every cursor's caret to target(caret) - extending its selection with extend.
        void moveCursors(const std::function<std::size_t(std::size_t)>& target, bool extend);
        // The offset a line up / down from offset at the same x (offset itself at the first / last line).
        std::size_t verticalTarget(std::size_t offset, bool up, std::size_t rows = 1) const;
        // Handles a key at all cursors while there are extra ones; Ignored for keys it leaves alone.
        SyncReturn handleKeyDownAtCursors(std::uint32_t keyMask, std::uint32_t VKeyCode);

        // traits_ enforcement lives here, not in the key handlers above -
        // subscribing to model_'s own vetoable Before events means every
        // mutation path (typed input, a future paste, even a direct
        // programmatic setText()/insert() call) respects isReadOnly()/
        // maxLength() uniformly, not just the keyboard path. Matches this
        // toolkit's existing "veto in a Before handler" convention (see
        // TextModel::onBeforeChar/onBeforeRangeChanged's own doc comment).
        SyncReturn handleModelBeforeChar(text::TextModel& sender, size_t offset, char16_t ch, text::CharChangeKind kind, bool& canChange);
        SyncReturn handleModelBeforeRangeChanged(text::TextModel& sender, const text::TextRange& range, const std::u16string& replacement, bool& canChange);

        Control& control_;
        bool multiline_ = false;
        bool wordWrap_ = true;
        TextAlignment textAlignment_ = TextAlignment::Left;
        VerticalTextAlignment verticalTextAlignment_ = VerticalTextAlignment::Top;
        float scrollOffsetX_ = 0.0f;

        // This control's own current scroll position, in document
        // (unscrolled, layoutEngine_-native) coordinates - see this
        // class's own comment for the whole picture: written only via
        // setScrollOffsetY(), which TextField never calls (stays 0
        // forever) and TextControl's own handleScrollOffsetChanged()
        // (controls.cpp) is the only real caller of.
        float scrollOffsetY_ = 0.0f;

        text::TextLayoutEngine layoutEngine_;

        text::TextSelection selection_;
        text::Caret caret_;
        text::TextInputTraits traits_;

        // Selection-gesture state - see moveCaret()'s own doc comment for
        // selectionAnchor_, and handleMouseDown()'s for the rest.
        text::TextPosition selectionAnchor_;
        bool dragging_ = false;
        int clickCount_ = 0;
        std::chrono::steady_clock::time_point lastClickTime_;
        Point lastClickPos_;

        // moveCaretVertically()'s own "remember my column across a run
        // of Up/Down presses" state - see moveCaret()'s own doc comment.
        float preferredColumnX_ = 0.0f;
        bool hasPreferredColumnX_ = false;


        Font font_;
        mutable Font uiFont_;   // resolvedFont() of an automatic font_
        Color textColor_;
        std::string textRole_;
        bool textColorFromRole_ = true;   // false once setTextColor() gave it a color of its own
        text::EditedRuns<text::TextColorRun> colorRuns_;
        text::EditedRuns<text::TextFontRun> fontRuns_;
        text::EditedRuns<text::TextDecoration> decorations_;
        std::vector<text::LineAnnotation> lineAnnotations_;
        text::LineAnnotation lineNote_;
        // A secure entry's text as laid out: every character a fold shown as a dot.
        const std::vector<text::TextFold>& secureFolds();
        std::vector<text::TextFold> secureFolds_;
        // Indices into lineAnnotations_ by offset; edits shift offsets in order, so it stays sorted.
        std::vector<std::size_t> annotationOrder_;
        // Indices of the annotations on layout lines [firstLine, lastLine], in list order.
        std::vector<std::size_t> annotationsOnLines(std::size_t firstLine, std::size_t lastLine) const;
        std::vector<text::TextInlay> inlays_;
        std::vector<text::TextCursor> extraCursors_;   // in document order; the primary is caret_ / selection_
        bool editingAtCursors_ = false;   // editAtCursors() is placing the cursors itself
        bool nextMatchWholeWord_ = false; // the Ctrl+D run began by selecting a word
        std::size_t hoveredAnnotation_ = npos;
        bool overwriteMode_ = false;
        std::size_t tabWidth_ = 4;
        bool showsWhitespace_ = false;
        bool highlightsCurrentLine_ = false;
    };

    // A single-line text editing control - a thin View-integration shim
    // around one TextController (controller_, above), which owns the
    // shared editing state/behavior (model/selection/caret/traits, every
    // mouse/keyboard handler, hit-testing) - see text-plan.md at the
    // repo root for the phase-by-phase history of how that came
    // together. Rendering is this class's own, deliberately not shared
    // with TextControl (see TextController's own class comment for why):
    // owns its own TextRenderer (renderer_) and its own paint() override,
    // laying out via controller_->ensureLayoutUpToDate() with wordWrap
    // false (TextController::isMultiline() stays false here, never set) -
    // a real single-line layout (DWRITE_WORD_WRAPPING_NO_WRAP), not a
    // wrapping one that just happens not to wrap for short-enough text.
    // Never scrolls - scrollOffsetY() stays 0 forever, since nothing
    // here ever calls controller_->setScrollOffsetY() and this class
    // doesn't hook onScrollOffsetChanged/onQueryContentSize (view.h) at
    // all; text that overflows the field's own width simply clips (no
    // horizontal scroll-follow-caret yet - a known, deliberately deferred
    // gap, not a bug - see HANDOFF.md).
    //
    // style() defaults to ThemedEditStyle (EDIT/EP_EDITTEXT) for the
    // native background/border chrome, same "chrome now, real content on
    // top" split Button/Label already draw between their own native/
    // LabelStyle background and their own separately-drawn text -
    // ThemedEditStyle's own class comment (viewstyle.h) documents this
    // split explicitly ("pair with a client/subview that draws its own
    // text"). Real keyboard focus arrives via RootView::setFocusedSubView()
    // (rootview.cpp) automatically selecting whichever SubView a click
    // hit-tests to - this class only reacts to the resulting onGotFocus/
    // onLostFocus, it doesn't request focus itself.
    // @reflect category=textinput
    class TextField : public Control {
    public:
        TextField();
        virtual ~TextField() {}

        // Like Button: the height is always the font's (Font::controlHeight()); only the width can be set.
        Size desiredSize() const override;

        // Direct access to the owned TextController itself - most callers
        // want the narrower model()/selection()/caret()/inputTraits()/
        // font()/textColor() forwarders below instead; this is for
        // anything TextController offers that this class doesn't already
        // forward (e.g. ensureLayoutUpToDate(), caretDocumentRect()).
        TextController& controller() { return *controller_; }
        const TextController& controller() const { return *controller_; }

        // Hands the theme change on to the controller, which holds the text color.
        void themeChanged() override;

        // Swaps in a different TextController - e.g. a custom subclass overriding one of its handleXxx()/moveCaret()-style
        // hooks - built against this field: setController(new MyTextController(*field)). A controller nobody owns becomes
        // this field's (addComponent()); the one it replaces is freed if this field owned it. A no-op for nullptr or the
        // current one.
        void setController(TextController* controller);

        text::TextModel& model() { return controller_->model(); }
        const text::TextModel& model() const { return controller_->model(); }

        // Swaps in a different TextModel (e.g. a custom subclass) - see
        // TextController::setModel()'s own doc comment (a no-op for
        // nullptr; tears down/rewires the old and new model's
        // registration and subscriptions for you).
        void setModel(text::TextModel* model) { controller_->setModel(model); }

        // Convenience forwarders to model() - text()/setText() are the
        // common case; reach model() directly for insert()/remove()/
        // replace(), or to subscribe to its onBeforeChar/onAfterChar/
        // onBeforeRangeChanged/onAfterRangeChanged/onChanged events.
        const std::u16string& text() const { return controller_->model().text(); }
        void setText(const std::u16string& text) { controller_->model().setText(text); }
        // Where the text sits in the field. Left and Top by default (the field has always been top-left); the placeholder stays where it was.
        TextAlignment textAlignment() const { return controller_->textAlignment(); }
        void setTextAlignment(TextAlignment value) { controller_->setTextAlignment(value); }
        VerticalTextAlignment verticalTextAlignment() const { return controller_->verticalTextAlignment(); }
        void setVerticalTextAlignment(VerticalTextAlignment value) { controller_->setVerticalTextAlignment(value); }

        bool canUndo() const { return controller_->canUndo(); }
        bool canRedo() const { return controller_->canRedo(); }
        bool undo() { return controller_->undo(); }
        bool redo() { return controller_->redo(); }
        bool copy() { return controller_->copy(); }
        bool cut() { return controller_->cut(); }
        bool paste() { return controller_->paste(); }
        // Selects the whole text with the caret at the end - a field ready to type over (what a triple click does; see TextController::selectAll()).
        void selectAll() { controller_->selectAll(); }

        text::TextSelection& selection() { return controller_->selection(); }
        const text::TextSelection& selection() const { return controller_->selection(); }

        text::Caret& caret() { return controller_->caret(); }
        const text::Caret& caret() const { return controller_->caret(); }

        text::TextInputTraits& inputTraits() { return controller_->inputTraits(); }
        const text::TextInputTraits& inputTraits() const { return controller_->inputTraits(); }

        const Font& font() const { return controller_->font(); }
        void setFont(const Font& font) { controller_->setFont(font); }
        //@reflect ignore=true
        const Font& resolvedFont() const { return controller_->resolvedFont(); }

        Color textColor() const { return controller_->textColor(); }
        void setTextColor(const Color& color) { controller_->setTextColor(color); }
        const std::string& textRole() const { return controller_->textRole(); }
        void setTextRole(const std::string& role) { controller_->setTextRole(role); }

        typedef Delegate<TextField> ReturnPressedDelegate;
        // Fired when Enter/Return is pressed while this TextField has
        // focus - this class's own equivalent of UIKit's
        // UITextFieldDelegate.textField(_:shouldReturn:), minus the
        // veto: TextField has no built-in "submit" action of its own to
        // gate, so this is purely a notification hook for the owning app
        // to react to (trigger a search, submit a form, ...). Never
        // inserts a newline into model() - that's TextControl's own
        // behavior for the same key.
        ReturnPressedDelegate onReturnPressed;
        // Every key press, before the field handles it (keyMask, char, repeat count, virtual key): a listener that
        // returns Handled takes the key. For a list shown under the field (completions) that Up/Down move through.
        Delegate<TextField, std::uint32_t, int, int, std::uint32_t> onKeyPreview;

        // A hint drawn ghosted (the theme's disabled-text color) while the field is empty - "Search",
        // say. Gone as soon as there's text; back if it's cleared. Never part of text().
        const std::string& placeholder() const { return placeholder_; }
        void setPlaceholder(const std::string& placeholder) { placeholder_ = placeholder; style().markDirty(); }

        // Draws into getClientBounds(), on top of whatever paintStyle()
        // already drew for editStyle_'s own native background/border -
        // selection_'s highlight, then this control's own single-line
        // text (renderer_.render(), wordWrap false), then the caret on
        // top - see this class's own comment on why rendering (unlike
        // the rest of controller_) isn't shared with TextControl.
        void paint(BLContext& ctx) override;

    private:
        // Phase 5 - Win32 message loop interop. RootView already routes
        // real keyboard/mouse/focus messages down to whichever SubView
        // is focusedSubView_/hit-tested (see RootView::keyEvent()/
        // mouseDown(), rootview.cpp) - these just subscribe to the
        // View-level delegates that dispatch already reaches (the same
        // way every other Control in this file wires its own onMouseDown/
        // onMouseUp, see Control::Control()) and forward straight into
        // controller_. handleKeyDown() is the one with real logic of its
        // own here (not just a forward) - vkReturn fires onReturnPressed
        // instead of going to controller_ at all, since TextController
        // only knows "insert a newline or ignore it", not "notify the
        // owner" (see ReturnPressedDelegate's own doc comment above).
        SyncReturn handleGotFocus(View& sender) { return controller_->handleGotFocus(); }
        SyncReturn handleLostFocus(View& sender) { return controller_->handleLostFocus(); }
        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseDown(pt, btnMask, keyMask); }
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseMove(pt, btnMask, keyMask); }
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseUp(pt, btnMask, keyMask); }
        SyncReturn handleMouseDblClick(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseDblClick(pt, btnMask, keyMask); }
        SyncReturn handleKeyPress(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) { return controller_->handleKeyPress(keyMask, keyCharVal, repeatCount, VKeyCode); }
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
        SyncReturn handleModelChanged(Model& sender);

        TextController* controller_ = nullptr;
        text::TextRenderer renderer_;
        ThemedEditStyle* editStyle_ = nullptr;
        std::string placeholder_;
    };

    // A multi-line text editing control - TextField's own class comment
    // (above) covers everything shared between the two: both are thin
    // View-integration shims around one TextController, which owns the
    // shared editing state/behavior (see its own class comment for
    // exactly what's shared vs. different between single- and multi-line
    // use). Real behavioral differences from TextField: Enter inserts a
    // newline (TextController::setMultiline(true), set in this class's
    // own constructor) instead of firing a shouldReturn-style hook;
    // paint() word-wraps (ensureLayoutUpToDate() with multiline_ true);
    // and this class - unlike TextField - hooks View::onQueryContentSize/
    // onScrollOffsetChanged/onContentSizeChanged (view.h, all inherited
    // from View directly, no need to reach through owner_ the way an
    // earlier version of this split did - see HANDOFF.md) so a hosting
    // ScrollView can provide a real scrollbar - see this class's own
    // constructor and handleQueryContentSize()/handleScrollOffsetChanged()/
    // handleModelChanged() (controls.cpp). Owns its own TextRenderer
    // (renderer_, separate from TextField's own instance) and scrollOffsetY
    // state (via controller_->scrollOffsetY()/setScrollOffsetY() - a plain
    // member on TextController, but this class is the only thing that
    // ever writes to it).
    //
    // Owns no scrollbar of its own, by design - standalone (no hosting
    // ScrollView), content taller than its own bounds just clips;
    // typing/navigating the caret past the visible area fires
    // onRequestScrollIntoView (view.h) every paint(), same as always, but
    // it's a no-op with nothing listening. Only once hosted inside a real
    // ScrollView does that request (and onScrollOffsetChanged/
    // onQueryContentSize) reach an actual scrollbar - see ScrollView's
    // own class comment (controls.h) for how it detects and drives a
    // virtualized child.
    // @reflect category=textinput
    class TextControl : public Control {
    public:
        TextControl();
        virtual ~TextControl() { modelChangedConnection_.disconnect(); }

        // Direct access to the owned TextController itself - see
        // TextField::controller()'s own doc comment (same idea).
        TextController& controller() { return *controller_; }
        const TextController& controller() const { return *controller_; }

        // Hands the theme change on to the controller, which holds the text color.
        void themeChanged() override;

        // Swaps in a different TextController - the same contract as TextField::setController(). Also makes it multi-line
        // and subscribes handleModelChanged (below) to its model.
        void setController(TextController* controller);

        text::TextModel& model() { return controller_->model(); }
        const text::TextModel& model() const { return controller_->model(); }

        // Swaps in a different TextModel - see TextController::setModel() for the contract. Also moves
        // this control's own model().onChanged subscription (handleModelChanged, below) to the new model.
        void setModel(text::TextModel* model);

        const std::u16string& text() const { return controller_->model().text(); }
        void setText(const std::u16string& text) { controller_->model().setText(text); }
        bool canUndo() const { return controller_->canUndo(); }
        bool canRedo() const { return controller_->canRedo(); }
        bool undo() { return controller_->undo(); }
        bool redo() { return controller_->redo(); }
        bool copy() { return controller_->copy(); }
        bool cut() { return controller_->cut(); }
        bool paste() { return controller_->paste(); }
        // Selects the whole text with the caret at the end (what a triple click does; see TextController::selectAll()).
        void selectAll() { controller_->selectAll(); }

        text::TextSelection& selection() { return controller_->selection(); }
        const text::TextSelection& selection() const { return controller_->selection(); }

        text::Caret& caret() { return controller_->caret(); }
        const text::Caret& caret() const { return controller_->caret(); }

        text::TextInputTraits& inputTraits() { return controller_->inputTraits(); }
        const text::TextInputTraits& inputTraits() const { return controller_->inputTraits(); }

        const Font& font() const { return controller_->font(); }
        // Fires onContentSizeChanged (view.h) too - a different font can
        // change wrapped height at the same text/width, and a hosting
        // ScrollView needs to know, same reasoning handleModelChanged()'s
        // own doc comment (controls.cpp) gives for the same firing on a
        // text change.
        void setFont(const Font& font) { controller_->setFont(font); onContentSizeChanged(*this); }
        //@reflect ignore=true
        const Font& resolvedFont() const { return controller_->resolvedFont(); }
        // An automatic font follows the control size and the UI scale: the wrapped height changes as setFont()'s does.
        void uiFontChanged() override { Control::uiFontChanged(); onContentSizeChanged(*this); }

        // See TextController::showsWhitespace().
        bool showsWhitespace() const { return controller_->showsWhitespace(); }
        void setShowsWhitespace(bool shows) { controller_->setShowsWhitespace(shows); }

        // See TextController::highlightsCurrentLine().
        bool highlightsCurrentLine() const { return controller_->highlightsCurrentLine(); }
        void setHighlightsCurrentLine(bool highlight) { controller_->setHighlightsCurrentLine(highlight); }

        // See TextController::tabWidth().
        std::size_t tabWidth() const { return controller_->tabWidth(); }
        void setTabWidth(std::size_t width) { controller_->setTabWidth(width); onContentSizeChanged(*this); }

        Color textColor() const { return controller_->textColor(); }
        void setTextColor(const Color& color) { controller_->setTextColor(color); }
        const std::string& textRole() const { return controller_->textRole(); }
        void setTextRole(const std::string& role) { controller_->setTextRole(role); }

        // See TextController::setColorRuns(). With colored styled ranges (below), theirs: that list is made when asked for.
        //@reflect ignore=true
        const std::vector<text::TextColorRun>& colorRuns() const;
        //@reflect ignore=true
        void setColorRuns(std::vector<text::TextColorRun> runs);
        // What to draw the lines visible in `visibleHeight` with: the color runs reaching them, the styled ranges' overlays
        // there composited over them. Up to date layout assumed.
        //@reflect ignore=true
        std::vector<text::TextColorRun> visibleColorRuns(float visibleHeight) const;

        // See TextController::setFontRuns().
        //@reflect ignore=true
        const std::vector<text::TextFontRun>& fontRuns() const { return controller_->fontRuns(); }
        //@reflect ignore=true
        void setFontRuns(std::vector<text::TextFontRun> runs) { controller_->setFontRuns(std::move(runs)); onContentSizeChanged(*this); }

        // Styling by name instead of raw runs: ranges name TextStyles in the sheet, and are
        // expanded into color runs, font runs and decorations (text::expandTextStyles()), replacing
        // whatever those held. Swapping the sheet (a light/dark theme, say) restyles the same
        // ranges; so does restyle() after editing a style in place. An unowned sheet is adopted; one owned elsewhere is only
        // used (its owner keeps it until this control is gone or set another); a replaced sheet this control owns is freed.
        //
        // The ranges are kept in layers, drawn as if listed one after another in layer order. Each
        // layer's expansion is cached, so replacing one layer only rebuilds the kinds of runs it
        // touches: a few occurrence tints don't re-expand a million syntax colors. Colors are looked up
        // when drawn, for the visible lines only. Edits move the layers' ranges along with the text.
        //@reflect ignore=true
        void setStyleSheet(TextStyleSheet* sheet);
        //@reflect ignore=true
        const TextStyleSheet* styleSheet() const { return styleSheet_; }
        // Replaces every layer with one holding `ranges`.
        //@reflect ignore=true
        void setStyledRanges(std::vector<text::TextStyleRange> ranges);
        // Every layer's ranges, in order (a copy).
        //@reflect ignore=true
        std::vector<text::TextStyleRange> styledRanges() const;
        // Replaces one layer (adding empty ones before it as needed).
        //@reflect ignore=true
        void setStyleLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges);
        // The same with `expanded` already built from `ranges` (on a worker, say; its colors need not be listed)
        // with `expandedWith`; expanded again here if that is no longer the sheet.
        //@reflect ignore=true
        void setStyleLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges,
                           text::ExpandedStyleLayer expanded, const TextStyleSheet* expandedWith);
        //@reflect ignore=true
        const std::vector<text::TextStyleRange>& styleLayer(std::size_t layer) const;
        // The layer's ranges that cover offset, as edits have moved them. Cheap to ask on every key:
        // unlike styleLayer(), it does not move the whole layer first.
        //@reflect ignore=true
        std::vector<text::TextStyleRange> styleRangesAt(std::size_t layer, std::size_t offset) const;
        std::size_t styleLayerCount() const { return styleLayers_.size(); }
        void restyle();

        // The looks of a large text's words (a lexer's millions of tokens), drawn under the style layers: a token's kind is
        // an index into `names`, styles in the sheet ("" or one it does not have: none). Only a style's color and its font
        // (bold, italic, ...) count. Kept small, and not part of styledRanges(); edits move them along with the text.
        // There are two sets, each with its own names. The second is for what a parse knows of the words: its looks take the
        // place of the first's, a token whose kind has none leaves the first's as it is, and an edit drops a token it touches.
        static constexpr std::size_t kLexerTokens = 0;
        static constexpr std::size_t kParserTokens = 1;
        static constexpr std::size_t kTokenSets = 2;
        //@reflect ignore=true
        void setTokenStyles(std::vector<std::string> names, std::size_t set = kLexerTokens);
        // Replaces the tokens in [from, to), offsets in the text as it is now; tokens' own are in there too. The rest stay as
        // they are, so what an edit did not change costs nothing.
        //@reflect ignore=true
        void setTokens(std::size_t from, std::size_t to, text::TokenRuns tokens, std::size_t set = kLexerTokens);
        //@reflect ignore=true
        void clearTokens(std::size_t set = kLexerTokens);
        //@reflect ignore=true
        const text::TokenRuns& tokens(std::size_t set = kLexerTokens) const { return tokens_[set].runs; }
        // The style of the set's token that covers offset; "" when none does.
        //@reflect ignore=true
        std::string tokenStyleAt(std::size_t offset, std::size_t set = kLexerTokens) const;

        // See TextController::setDecorations().
        //@reflect ignore=true
        const std::vector<text::TextDecoration>& decorations() const { return controller_->decorations(); }
        //@reflect ignore=true
        void setDecorations(std::vector<text::TextDecoration> decorations) { controller_->setDecorations(std::move(decorations)); }

        // See TextController::setLineAnnotations(); setStyledRanges() fills them from the ranges'
        // annotations.
        //@reflect ignore=true
        const std::vector<text::LineAnnotation>& lineAnnotations() const { return controller_->lineAnnotations(); }
        //@reflect ignore=true
        void setLineAnnotations(std::vector<text::LineAnnotation> annotations) { controller_->setLineAnnotations(std::move(annotations)); }

        // See TextController::setInlays().
        //@reflect ignore=true
        const std::vector<text::TextInlay>& inlays() const { return controller_->inlays(); }
        //@reflect ignore=true
        void setInlays(std::vector<text::TextInlay> inlays) { controller_->setInlays(std::move(inlays)); }

        // Wrapping at the control's width (the default), or - off - one row per line with the view
        // scrolling sideways when hosted in a ScrollView: it reports the longest line's width as its
        // content width, and draws itself shifted by the horizontal scroll offset it is given. See
        // TextController::setWordWrap().
        static constexpr float kNoWrapRightMargin = 24.0f;   // room past the longest line for the caret
        bool wordWrap() const { return controller_->wordWrap(); }
        void setWordWrap(bool wrap) { controller_->setWordWrap(wrap); }

        // The next paint leaves the scroll position alone instead of bringing the caret into view: for a caller that has just
        // placed both (a restored document).
        void keepScrollPosition() { keepScroll_ = true; }

        // Draws into getClientBounds(): selection_'s highlight, then
        // this control's own word-wrapped text (renderer_.render(),
        // wordWrap true, at controller_->scrollOffsetY()), then the caret
        // on top - see TextController's own class comment on why
        // rendering isn't shared with TextField. Also where
        // onRequestScrollIntoView fires (once per call, with caret_'s
        // current document-space rect) and where ensureLayoutUpToDate()
        // is called, so layoutEngine_ (and therefore contentSize()) stays
        // current every repaint, not just when something else happens to
        // trigger it.
        void paint(BLContext& ctx) override;

    private:
        SyncReturn handleGotFocus(View& sender) { return controller_->handleGotFocus(); }
        SyncReturn handleLostFocus(View& sender) { return controller_->handleLostFocus(); }
        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseDown(pt, btnMask, keyMask); }
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseMove(pt, btnMask, keyMask); }
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseUp(pt, btnMask, keyMask); }
        SyncReturn handleMouseLeft(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseLeft(pt, btnMask, keyMask); }
        SyncReturn handleMouseDblClick(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask) { return controller_->handleMouseDblClick(pt, btnMask, keyMask); }
        SyncReturn handleKeyPress(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
            // The character of a key onKeyDownFirst took (Tab, Enter, Escape) is not typed either.
            const int swallow = swallowChar_;
            swallowChar_ = 0;
            if (swallow != 0 && keyCharVal == swallow) {
                return SyncReturn::Handled;
            }
            const SyncReturn typed = controller_->handleKeyPress(keyMask, keyCharVal, repeatCount, VKeyCode);
            if (typed.handled()) {
                if (keyCharVal >= 0x10000) {   // one call per UTF-16 unit
                    onCharTyped.syncCall(*this, static_cast<char16_t>(0xD800 + ((keyCharVal - 0x10000) >> 10)));
                    onCharTyped.syncCall(*this, static_cast<char16_t>(0xDC00 + ((keyCharVal - 0x10000) & 0x3FF)));
                } else {
                    onCharTyped.syncCall(*this, static_cast<char16_t>(keyCharVal));
                }
            }
            return typed;
        }
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) {
            swallowChar_ = 0;
            if (onKeyDownFirst.syncCallFirst(*this, keyMask, VKeyCode).handled()) {
                swallowChar_ = VKeyCode == vkTab ? '\t' : VKeyCode == vkReturn ? '\r' : VKeyCode == vkEscape ? 27 : 0;
                return SyncReturn::Handled;
            }
            if (VKeyCode == vkReturn && onReturnPressed.syncCallFirst(*this, keyMask).handled()) {
                return SyncReturn::Handled;
            }
            return controller_->handleKeyDown(keyMask, keyCharVal, repeatCount, VKeyCode);
        }

    public:
        // A key going down (modifiers, virtual key), before the control handles it. A listener returning Handled takes
        // the key: a completion list above the text taking Up, Down and Escape.
        typedef Delegate<TextControl, std::uint32_t, std::uint32_t> KeyDownFirstDelegate;
        KeyDownFirstDelegate onKeyDownFirst;

    private:
        int swallowChar_ = 0;   // the character message of a key onKeyDownFirst took

    public:
        // Enter, with the modifiers held (KeyboardMasks). A listener returning Handled takes the key: no newline is
        // inserted (a chat box sending on Enter, a dialog accepting on Ctrl+Enter).
        typedef Delegate<TextControl, std::uint32_t> ReturnPressedDelegate;
        ReturnPressedDelegate onReturnPressed;

        // A character was typed into the text (after the edit, the caret past it): an editor reindenting a typed }.
        typedef Delegate<TextControl, char16_t> CharTypedDelegate;
        CharTypedDelegate onCharTyped;

    private:
        // Answers this control's own onQueryContentSize (view.h) - see
        // TextController::ensureLayoutUpToDate()'s own doc comment for
        // why calling it here (not just relying on a prior paint()) is
        // both correct and cheap.
        SyncReturn handleQueryContentSize(View& sender, Size& outSize);
        // Answers this control's own onScrollOffsetChanged (view.h),
        // driven by a hosting ScrollView - the only place
        // controller_->setScrollOffsetY() is ever called.
        SyncReturn handleScrollOffsetChanged(View& sender, const Point& offset);
        // Subscribed to controller_->model().onChanged in this class's own
        // constructor (TextModel::notifyChanged() fires it at the end of
        // every real mutation - see its own doc comment, text.h) - fires
        // this control's own onContentSizeChanged (view.h) so a hosting
        // ScrollView knows to re-run its own layout; without it, typing
        // more text than fits (or deleting back down) would never reach
        // a ScrollView that already finished its initial layout before
        // this control had this much (or this little) content.
        SyncReturn handleModelChanged(Model& sender);
        void subscribeToModel();

        TextController* controller_ = nullptr;
        Connection modelChangedConnection_;  // to controller_->model().onChanged; moved on a model or controller swap
        void notification(Component& component, Operation operation) override;
        void freeOwnedComponent(Component& component) override;

        // Moves the style layers through an edit, lazily: logged here, applied when a layer is next read.
        SyncReturn handleRunsAdjusted(TextController& sender, std::size_t start, std::size_t removed, std::size_t inserted);

        struct StyleLayer {
            std::vector<text::TextStyleRange> ranges;
            text::ExpandedStyleLayer expanded;   // without its colors
            std::size_t editsSeen = 0;   // absolute index into the edit log
            // For rangesTouching(): whether ranges are in order of start, and no range is longer than this.
            bool sorted = false;
            std::size_t longest = 0;
        };
        // Which of the controller's run lists a layer feeds.
        static constexpr unsigned kColorKind = 1;
        static constexpr unsigned kFontKind = 2;
        static constexpr unsigned kDecorationKind = 4;
        static constexpr unsigned kAnnotationKind = 8;
        static constexpr unsigned kAllKinds = 15;
        static constexpr std::size_t kMaxLoggedEdits = 256;   // past this every layer catches up
        static constexpr std::size_t kFreeInBackgroundSize = 50000;   // a replaced layer this big is freed on a thread
        static unsigned kindsOf(const text::ExpandedStyleLayer& expanded);
        std::size_t editLogEnd() const { return styleEditsBase_ + styleEdits_.size(); }
        void catchUp(StyleLayer& layer) const;
        static void indexRanges(StyleLayer& layer);   // sets sorted and longest
        // The layer's ranges that share a character with [from, to), as edits have moved them, in its order.
        std::vector<text::TextStyleRange> rangesTouching(const StyleLayer& layer, std::size_t from, std::size_t to) const;
        void trimEditLog();
        void replaceLayer(std::size_t layer, std::vector<text::TextStyleRange> ranges, text::ExpandedStyleLayer expanded);
        // Rebuilds the controller's run lists named by `kinds` from every layer.
        void rebuildStyles(unsigned kinds);
        // The token kinds' styles in the sheet; null for one it does not have.
        std::vector<const TextStyle*> tokenLooks(std::size_t set) const;
        void appendTokenColors(std::size_t from, std::size_t to, std::vector<text::TextColorRun>& runs) const;
        std::vector<text::TextFontRun> tokenFontRuns(std::size_t from, std::size_t to) const;
        void colorFromLayers();

        TextStyleSheet* styleSheet_ = nullptr;
        mutable std::vector<StyleLayer> styleLayers_;
        mutable std::vector<text::TextEdit> styleEdits_;
        mutable std::size_t styleEditsBase_ = 0;
        bool colorsFromLayers_ = false;   // else from setColorRuns()
        mutable std::optional<std::vector<text::TextColorRun>> layerColors_;   // colorRuns(), once asked for
        struct TokenSet {
            text::TokenRuns runs;
            std::vector<std::string> styles;
        };
        TokenSet tokens_[kTokenSets];
        text::TextRenderer renderer_;
        ThemedEditStyle* editStyle_ = nullptr;

        // What paint() last fired onRequestScrollIntoView() for - same
        // "only fire on a real change, not every paint()" fix as
        // ListView/TreeView's own pair (controls.h) - see ListView::
        // paint()'s own doc comment (controls.cpp) for the real,
        // confirmed live bug this guards against (scrolling this
        // TextControl's own hosting ScrollView away from the caret via
        // its scrollbar got immediately undone by the very next repaint,
        // which paint() firing unconditionally caused on its own).
        std::optional<Rect> lastScrolledIntoViewCaretRect_;
        bool keepScroll_ = false;   // keepScrollPosition()
    };

    // The first real consumer of the Item/Controller foundation (items.h/
    // controllers.h) - a Control that paints/scrolls a Model's rows via a
    // recycled ListItem, one per visible row, never held onto across
    // paint() calls (ListController::createItem()/releaseItem(), same
    // pool items-plan.md describes). Owns no per-row SubViews at all -
    // unlike everything else in this file, a row is just a Rect this
    // class hands a pooled ListItem to paint into, not a real child in
    // childViews(); hit-testing a click is a plain (y / rowHeight())
    // divide, not View::hitTestChildren().
    //
    // Hosting/virtualization is the same ScrollView contract TextControl
    // (above) already uses: onQueryContentSize answers with itemCount()*
    // rowHeight() and onScrollOffsetChanged drives scrollOffsetY_ - see
    // ScrollView's own class comment (this file) for the mechanism.
    //
    // controller_/model() follow the same "heap-owned, swappable via
    // setController()" convention TextField/TextControl established for
    // TextController - see setController()'s own doc comment. Unlike
    // TextController, this class does NOT construct a default Model of
    // its own (there's no sensible generic "default list data") -
    // itemCount() (ListController::itemCount(), forwarding to the new
    // Model::size(), models.h) stays 0 until setModel() is called.
    //
    // A real trap worth calling out explicitly, confirmed live building
    // examples/mvc1.cpp: ListController::createItem() (controllers.h)
    // constructs a ListItem via reflection (reflection::classinfo(...)->
    // createInstance()), which requires the generated registerReflectionData()
    // (reflection.md's "Automatic CMake integration" - compiled straight
    // into newui.lib, but calling it is still up to application startup
    // code, same as src/main.cpp/examples/shapes1.cpp/shapes2.cpp already
    // do) to have run first. Skip that call and every row silently comes
    // back null - ListView::paint() just as silently skips a null Item,
    // so the whole list renders as nothing at all: no crash, no thrown
    // error, no visible clue why. Call `extern void registerReflectionData();
    // registerReflectionData();` once at application startup (before
    // constructing any ListView) if nothing else in the app already does.
    // @reflect category=data
    class ListView : public Control {
    public:
        ListView();
        virtual ~ListView();

        ListController& controller() { return *controller_; }
        const ListController& controller() const { return *controller_; }

        // Swaps in a different ListController (e.g. a custom subclass overriding createItem() to pick a different Item class
        // per index) - a no-op for nullptr or the current one. A controller nobody owns becomes this view's
        // (addComponent()); one that is already owned is only used, so several views can show the same
        // controller (a DropDownList and its popup list do) while it outlives them. The one it replaces is freed if this
        // view owned it.
        void setController(ListController* controller);

        ListModel* model() const { return controller_->model(); }

        // Hands model to this view's controller (Controller::setModel()'s ownership rule: a model
        // nobody owns becomes the controller's). ListModel specifically, not plain Model - see
        // ListController::model()/setModel() (controllers.h) for why. Fires onContentSizeChanged
        // (view.h) - itemCount() almost certainly just changed - and repaints.
        void setModel(ListModel* model);

        // Whether the row currently under the mouse gets a lighter
        // highlight (Item::setHighlighted(), items.h) - on by default,
        // matching a normal list view. handleMouseMove()/handleMouseLeft()
        // (controls.cpp) track which row that is; turning this off
        // clears any currently-hovered row's highlight immediately.
        bool hoverHighlightEnabled() const { return hoverHighlightEnabled_; }
        void setHoverHighlightEnabled(bool value);

        // A second, independent highlight - same lighter-fill look as
        // hoverHighlightEnabled()'s own (Item::setHighlighted(), items.h;
        // a row highlighted either way just OR's together in paint()), but
        // driven by keyboard navigation rather than the mouse, and never
        // cleared by mouse movement. Kept entirely separate from
        // hoveredIndex_ (not reused for this) - conflating the two would
        // mean an incidental mouse move while arrowing through the list
        // silently cancels the keyboard highlight. Not wired to any
        // onKeyDown handling in this class itself - ListView has no
        // reliable way to ever hold real keyboard focus when hosted inside
        // a non-activating PopupFrame (WS_EX_NOACTIVATE), so
        // DropDownList::handleKeyDown() (controls.cpp) drives this
        // directly instead. Clamped to a valid index (or cleared if
        // itemCount() is 0) - never left pointing past the end.
        std::optional<std::size_t> keyboardHighlightedIndex() const { return keyboardHighlightedIndex_; }
        void setKeyboardHighlightedIndex(std::optional<std::size_t> index);

        // Thin forwarders to controller_->defaultItemHeight()/
        // setDefaultItemHeight() (controllers.h) - the real, per-row
        // height a custom ListController subclass can vary lives there
        // now (ListController::itemHeight()), not as a fixed member of
        // this class; these two exist purely so the common "one uniform
        // row height" case doesn't need to reach through controller()
        // itself. setRowHeight() fires onContentSizeChanged/repaints,
        // same as setModel(). rowHeight() is the height as set (0, the
        // default, is automatic and follows the control size);
        // resolvedRowHeight() is the height rows are laid out at.
        float rowHeight() const { return controller_->defaultItemHeight(); }
        void setRowHeight(float height);
        //@reflect ignore=true
        float resolvedRowHeight() const { return controller_->resolvedItemHeight(); }
        void uiFontChanged() override;

        // Multi-selection: selectedIndices() is the real source of truth
        // (a set, not just one index) - handleMouseDown() (controls.cpp)
        // drives it the standard listbox/Explorer way: a plain click
        // replaces the whole selection with just the clicked row
        // (setSelectedIndex()); Ctrl+click toggles one row in/out without
        // disturbing the rest (toggleSelection()); Shift+click selects
        // every row between the last plain/Ctrl+click and the one just
        // clicked (selectRange()), same kmShift/kmCtrl keyMask check
        // TextController::handleKeyDown() already uses (controls.cpp) for
        // its own Shift+Arrow extension.
        const std::set<std::size_t>& selectedIndices() const { return selectedIndices_; }
        bool isSelected(std::size_t index) const { return selectedIndices_.count(index) != 0; }

        // The "primary" selected index for the common single-selection
        // case (onRequestScrollIntoView's own target in paint(), e.g.) -
        // selectionAnchor_ if it's still actually selected, otherwise the
        // smallest selected index, otherwise std::nullopt (selectedIndices()
        // is empty). Not itself a second source of truth - always derived
        // from selectedIndices()/selectionAnchor_ below.
        std::optional<std::size_t> selectedIndex() const;

        // Replaces the whole selection with just index (or clears it
        // entirely for std::nullopt) - a plain, no-modifier click's
        // behavior. A no-op if the resulting set wouldn't actually
        // change. Marks dirty and fires onSelectionChanged when it does;
        // does not itself validate index against itemCount() -
        // handleMouseDown() (controls.cpp) is the one real caller that
        // needs that check and already does it before calling this.
        void setSelectedIndex(std::optional<std::size_t> index);

        // Adds/removes/toggles index in the current selection without
        // disturbing the rest of it - Ctrl+click's behavior. A no-op if
        // index's membership wouldn't actually change (add when already
        // selected, remove when not).
        void addToSelection(std::size_t index);
        void removeFromSelection(std::size_t index);
        void toggleSelection(std::size_t index);

        // Selects every index in [first, last] (inclusive, regardless of
        // which is numerically larger) - Shift+click's behavior,
        // replacing the current selection entirely (matches standard
        // listbox/Explorer Shift+click, not an additive range).
        void selectRange(std::size_t first, std::size_t last);

        // Empties the selection entirely - a no-op if already empty.
        void clearSelection();

        typedef Delegate<ListView> SelectionChangedDelegate;
        SelectionChangedDelegate onSelectionChanged;

        // Row dragging, off by default. With it on, a plain press on a row followed by a move of more than kRowDragThreshold pixels drags
        // that row: a line marks the gap it would go to, and releasing over another gap fires onRowMoved(from, to), `to` being the row's
        // index once moved. The view moves nothing itself (the listener changes the model); the moved row becomes the selection.
        bool rowDragEnabled() const { return rowDragEnabled_; }
        void setRowDragEnabled(bool value);
        // While a row is dragged: the gap it would land in (0 above the first row, itemCount() below the last).
        //@reflect ignore=true
        std::optional<std::size_t> rowDropGap() const { return dropGap_; }
        static constexpr float kRowDragThreshold = 4.0f;

        typedef Delegate<ListView, std::size_t, std::size_t> RowMovedDelegate;
        RowMovedDelegate onRowMoved;

        // Draws into getClientBounds(), translated further by
        // -scrollOffsetY_ (same two-step TextControl::paint() already
        // does) - for each row currently within the viewport (found via
        // controller_->indexAt()/itemOffset()/itemHeight(), not a fixed
        // row height - a row's own rect can vary per index, see
        // ListController::itemHeight()'s own doc comment), pools a
        // ListItem (controller_->createItem()), sets its
        // selected/enabled (Item::setSelected()/setEnabled(), items.h)
        // from this ListView's own state, paints it, then immediately
        // controller_->releaseItem()s it back to the pool - no ListItem
        // is ever held onto past a single row's paint. Also fires
        // onRequestScrollIntoView once per call with the primary selected
        // row's rect (selectedIndex()), if any - same "fire every paint()
        // with the current rect" pattern TextControl::paint() already
        // established for its own caret.
        void paint(BLContext& ctx) override;

    private:
        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // Tracks hoveredIndex_ - the row (if any) currently under the
        // mouse - for hoverHighlightEnabled()'s own effect above. A
        // no-op (does not clear hoveredIndex_) while
        // !hoverHighlightEnabled(), so nothing to undo when it's turned
        // back on mid-hover.
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // Ends a row drag (rowDragEnabled()): fires onRowMoved when the row lands in another gap.
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // The gap (0..itemCount()) nearest a point in the view: above a row's middle is the gap before it.
        std::size_t gapAt(const Point& pt) const;
        // Up/Down/Home/End move/extend/preview selection the same way
        // handleMouseDown()'s own Shift/Ctrl handling does, just relative
        // to whichever row is "current" (keyboardHighlightedIndex_ if a
        // Ctrl-Arrow preview is in progress, else selectionAnchor_, else
        // selectedIndex(), else row 0) instead of a clicked row:
        //  - plain: replaces selectedIndices_ with just the new row
        //    (setSelectedIndex()) and moves selectionAnchor_ to it - same
        //    as a plain click.
        //  - Shift: extends from selectionAnchor_ to the new row
        //    (selectRange()) - same as Shift+click; repeated presses keep
        //    extending from the new row (tracked via
        //    keyboardHighlightedIndex_), not resetting to the anchor.
        //  - Ctrl: moves keyboardHighlightedIndex_ only - real selection
        //    is untouched until Ctrl+Space toggles it (see below) - same
        //    "move a preview highlight, not the real selection" contract
        //    DropDownList::moveKeyboardHighlight() already established for
        //    its own popup ListView, just driven by this ListView's own
        //    real keyboard focus instead of a synthetic one.
        // Ctrl+Space toggles selection at keyboardHighlightedIndex_ (a
        // no-op if nothing's currently highlighted) - the other half of
        // classic Win32 listbox keyboard multi-select.
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
        // Clears hoveredIndex_ - the cursor has left this control
        // entirely, so no row is hovered regardless of where it last was.
        SyncReturn handleMouseLeft(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // Answers this control's own onQueryContentSize (view.h) - see
        // TextControl::handleQueryContentSize()'s own doc comment (this
        // file) for the same reasoning (a hosting ScrollView may ask
        // before this control has ever painted).
        SyncReturn handleQueryContentSize(View& sender, Size& outSize);
        // Answers this control's own onScrollOffsetChanged (view.h),
        // driven by a hosting ScrollView.
        SyncReturn handleScrollOffsetChanged(View& sender, const Point& offset);
        // Subscribed to controller_->onDataChanged in this class's own
        // constructor (and re-subscribed in setController()) - a model
        // mutation can change itemCount(), so a hosting ScrollView needs
        // to re-run its own layout, same reasoning
        // TextControl::handleModelChanged() already documents for a text
        // edit.
        SyncReturn handleDataChanged(ListController& sender);
        // Keeps editStyle_->focused (ThemedEditStyle, viewstyle.h) in sync
        // with real keyboard focus, the same way TextController::
        // handleGotFocus()/handleLostFocus() (controls.cpp) already does
        // for TextField/TextControl - this class has no TextController to
        // share that fix with, so it gets its own pair instead.
        SyncReturn handleGotFocus(View& sender);
        SyncReturn handleLostFocus(View& sender);

        // Common "did this actually change the selection" tail shared by
        // setSelectedIndex()/addToSelection()/removeFromSelection()/
        // selectRange()/clearSelection() (controls.cpp): replaces
        // selectedIndices_ with newSelection, no-ops if it wouldn't
        // actually change, otherwise marks dirty and fires
        // onSelectionChanged.
        void replaceSelection(std::set<std::size_t> newSelection);

        // The row Up/Down/Home/End in handleKeyDown() treats as "here
        // right now" before applying a move - keyboardHighlightedIndex_ if
        // a Ctrl-Arrow preview is already in progress, else
        // selectionAnchor_, else selectedIndex(), else row 0 (never
        // itemCount(), by construction - handleKeyDown() already returns
        // early when itemCount() == 0).
        std::size_t currentKeyboardLead() const;

        ListController* controller_ = nullptr;
        Connection dataChangedConnection_;  // to controller_->onDataChanged; removed on swap/destroy
        float scrollOffsetY_ = 0.0f;
        std::set<std::size_t> selectedIndices_;

        // Shift+click's range start - the last index a plain or
        // Ctrl+click landed on (handleMouseDown(), controls.cpp), fixed
        // across a run of Shift+clicks so each one ranges from the same
        // original point rather than the previous Shift+click's own
        // target, matching standard listbox/Explorer Shift+click
        // behavior.
        std::optional<std::size_t> selectionAnchor_;

        bool hoverHighlightEnabled_ = true;
        std::optional<std::size_t> hoveredIndex_;
        std::optional<std::size_t> keyboardHighlightedIndex_;

        bool rowDragEnabled_ = false;
        std::optional<std::size_t> dragRow_;   // the row a plain press landed on, while the button is down
        float pressY_ = 0.0f;
        std::optional<std::size_t> dropGap_;   // set once the press moved past kRowDragThreshold

        // What paint() last fired onRequestScrollIntoView() for - a real,
        // confirmed live bug otherwise: paint() used to fire it every
        // single call whenever selectedIndex()/keyboardHighlightedIndex_
        // had a value at all, not just when either one actually *changed*
        // since the last paint(). Since dragging this ListView's own
        // hosting ScrollView's scrollbar triggers a repaint itself
        // (ScrollBar::onValueChanged -> handleScrollOffsetChanged() ->
        // style().markDirty()), that unconditional firing meant every
        // drag attempt to scroll the selected row *out* of view
        // immediately snapped straight back to it on the very next
        // paint() - the user could never actually scroll away from a
        // selected row at all. paint() now only fires again when
        // selectedIndex()/keyboardHighlightedIndex_ no longer matches
        // what's stored here.
        std::optional<std::size_t> lastScrolledIntoViewSelectedIndex_;
        std::optional<std::size_t> lastScrolledIntoViewHighlightedIndex_;

        // Captured from style() at construction (ListView::ListView()) -
        // see handleGotFocus()/handleLostFocus() above.
        ThemedEditStyle* editStyle_ = nullptr;
    };

    // The hierarchical counterpart to ListView (above) - same overall
    // shape (heap-owned/swappable controller_, ScrollView virtualization,
    // pooled Item painting, multi-selection, hover highlighting, per-row
    // variable height), built on TreeController/TreeItem instead of
    // ListController/ListItem, with tree paths (std::vector<std::size_t>)
    // in place of flat indices throughout. See TreeController's own class
    // comment (controllers.h) for the one genuinely new piece a tree
    // needs beyond what ListView already had: flattening "which nodes are
    // currently visible" (real hierarchy + expand/collapse state) into
    // the same indexable row space ListView could already virtualize/
    // scroll/hit-test for free.
    //
    // Not class TreeView : public ListView - ListView is tightly typed to
    // ListController/ListItem/integer indices throughout; sharing a real
    // base would mean extracting the selection/hover/scroll machinery out
    // of ListView first, a refactor of already-shipped, tested code this
    // phase doesn't need. This class duplicates that machinery's *shape*
    // with tree-appropriate types instead.
    //
    // Same registerReflectionData() trap ListView's own class comment
    // documents applies here too - TreeController::createItem() also
    // constructs its Item via reflection.
    // @reflect category=data
    class TreeView : public Control {
    public:
        TreeView();
        virtual ~TreeView();

        TreeController& controller() { return *controller_; }
        const TreeController& controller() const { return *controller_; }

        // Swaps in a different TreeController (e.g. a custom subclass overriding createItem() or itemHeight()) - the same
        // contract as ListView::setController().
        void setController(TreeController* controller);

        TreeModel* model() const { return controller_->model(); }

        // Same as ListView::setModel(), TreeModel in place of ListModel.
        void setModel(TreeModel* model);

        bool hoverHighlightEnabled() const { return hoverHighlightEnabled_; }
        void setHoverHighlightEnabled(bool value);

        // A second, independent highlight driven by Ctrl+Arrow (see
        // handleKeyDown(), controls.cpp) - same "moved but not yet
        // selected" contract as ListView::keyboardHighlightedIndex(), a
        // visible-row index (controller_->pathAt()'s own index space, not
        // a tree path) for the same reason paint() already needs one to
        // look up itemOffset()/itemHeight(). Clamped to a valid index (or
        // cleared if visibleCount() is 0) - never left pointing past the
        // end.
        std::optional<std::size_t> keyboardHighlightedIndex() const { return keyboardHighlightedIndex_; }
        void setKeyboardHighlightedIndex(std::optional<std::size_t> index);

        // As ListView: the height as set (0 automatic), and the one rows are laid out at.
        float rowHeight() const { return controller_->defaultItemHeight(); }
        void setRowHeight(float height);
        //@reflect ignore=true
        float resolvedRowHeight() const { return controller_->resolvedItemHeight(); }
        void uiFontChanged() override;

        // Multi-selection over tree paths - same shape as ListView's own
        // selectedIndices()/isSelected()/selectedIndex()/setSelectedIndex()/
        // addToSelection()/removeFromSelection()/toggleSelection()/
        // selectRange()/clearSelection() (see each of those doc comments),
        // just keyed by std::vector<std::size_t> path instead of
        // std::size_t index. selectRange() is the one real behavioral
        // difference: paths aren't linearly orderable the way indices
        // are, so it resolves both endpoints to their current visible row
        // index first (controller_->visibleIndexOf()) and selects every
        // path in that row range - a no-op if either endpoint isn't
        // currently visible (collapsed away).
        const std::set<std::vector<std::size_t>>& selectedPaths() const { return selectedPaths_; }
        bool isSelected(const std::vector<std::size_t>& path) const { return selectedPaths_.count(path) != 0; }
        std::optional<std::vector<std::size_t>> selectedPath() const;
        void setSelectedPath(std::optional<std::vector<std::size_t>> path);
        void addToSelection(const std::vector<std::size_t>& path);
        void removeFromSelection(const std::vector<std::size_t>& path);
        void toggleSelection(const std::vector<std::size_t>& path);
        void selectRange(const std::vector<std::size_t>& first, const std::vector<std::size_t>& last);
        void clearSelection();

        typedef Delegate<TreeView> SelectionChangedDelegate;
        SelectionChangedDelegate onSelectionChanged;

        // A query, asked on a mouse press over a row (not over its expand
        // glyph) before the press changes the selection: the path, the
        // press relative to the row's top-left (rectForPath()), the key
        // mask, and `claimed`, false on entry. A listener that sets it to
        // true takes the press (a button drawn in the row, such as an eye
        // or a lock) and the selection stays as it is.
        typedef Delegate<TreeView, const std::vector<std::size_t>&, const Point&, std::uint32_t, bool&> RowPressedDelegate;
        RowPressedDelegate onRowPressed;

        // Same overall shape as ListView::paint() - visible rows found
        // via controller_->indexAt()/itemOffset()/itemHeight(), each
        // pooled from controller_->createItem(controller_->pathAt(i))
        // (a path, not the visible row index directly - see
        // TreeController::pathAt()'s own doc comment), selected/enabled/
        // highlighted set the same way, released immediately after.
        void paint(BLContext& ctx) override;

        // Where visible row path is drawn right now, in this TreeView's
        // own local coordinate space - the same space a live child SubView
        // added directly to it (addChild()/setBounds()) would expect,
        // already accounting for the current scroll offset the same way
        // paint()'s own per-row loop does (see handleScrollOffsetChanged()).
        // std::nullopt if path isn't currently visible (collapsed away,
        // doesn't exist, or this TreeView currently has degenerate client
        // bounds) - same "not visible right now" contract as
        // TreeController::visibleIndexOf(). A real, generically useful
        // query - any TreeView consumer wanting "where is row X right now"
        // (a live editor widget overlaid on a selected row, a tooltip, a
        // drag indicator) needs exactly this, not anything specific to one
        // particular caller.
        std::optional<Rect> rectForPath(const std::vector<std::size_t>& path) const;

    private:
        // Row index + path for whatever visible row pt's Y lands on -
        // shared by handleMouseDown()/handleMouseMove() so the same
        // (localY -> indexAt() -> pathAt()) sequence isn't duplicated
        // between them. std::nullopt if pt.y is above the first row or
        // past the last one.
        std::optional<std::size_t> visibleIndexAtY(float localY) const;

        // Whether localX falls within the glyph hit-box for a node at
        // this depth - the same kTreeIndentWidth/kTreeGlyphWidth geometry
        // TreeItem::paint() (items.cpp) used to actually draw it, so a
        // click only toggles expand when it's genuinely over the glyph
        // itself, not the row's label text.
        bool isOverGlyph(float localX, std::size_t depth) const;

        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseLeft(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        // Up/Down move/extend/preview selection the same way ListView::
        // handleKeyDown() does (see its own doc comment, controls.h) -
        // plain replaces, Shift extends from selectionAnchorPath_, Ctrl
        // moves keyboardHighlightedIndex_ only (Ctrl+Space toggles it into
        // the real selection) - all keyed by visible row index, converted
        // to/from a tree path via controller_->pathAt()/visibleIndexOf().
        // Left/Right add the classic tree-specific pair on top: collapse
        // (if expanded) or go to the parent path (if not); expand (if
        // collapsed and has children) or go to the first child path (if
        // already expanded) - see TreeController::isExpanded()/
        // hasChildren().
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
        SyncReturn handleQueryContentSize(View& sender, Size& outSize);
        SyncReturn handleScrollOffsetChanged(View& sender, const Point& offset);
        SyncReturn handleDataChanged(TreeController& sender);
        // Same "no shared TextController to fix this in once" reasoning
        // as ListView's own pair (controls.h) - see
        // TextController::handleGotFocus()/handleLostFocus() (controls.cpp)
        // for the original fix these mirror.
        SyncReturn handleGotFocus(View& sender);
        SyncReturn handleLostFocus(View& sender);

        void replaceSelection(std::set<std::vector<std::size_t>> newSelection);

        // The visible row handleKeyDown()'s Up/Down treats as "here right
        // now" before applying a move - same shape as ListView::
        // currentKeyboardLead(), just resolving selectionAnchorPath_/
        // selectedPath() to a visible index via controller_->
        // visibleIndexOf() first (a path can't be compared/offset
        // directly the way a flat index can). Falls back to row 0 if
        // nothing resolves to a currently-visible row (e.g. the anchor
        // path got collapsed away) - never visibleCount(), by
        // construction (handleKeyDown() already returns early when
        // visibleCount() == 0).
        std::size_t currentKeyboardLead() const;

        TreeController* controller_ = nullptr;
        Connection dataChangedConnection_;  // to controller_->onDataChanged; removed on swap/destroy
        float scrollOffsetY_ = 0.0f;
        std::set<std::vector<std::size_t>> selectedPaths_;
        std::optional<std::vector<std::size_t>> selectionAnchorPath_;
        bool hoverHighlightEnabled_ = true;
        std::optional<std::size_t> hoveredVisibleIndex_;
        std::optional<std::size_t> keyboardHighlightedIndex_;

        // Same "only fire onRequestScrollIntoView() on a real change, not
        // every paint()" fix as ListView's own pair (controls.h) - see
        // its own doc comment for the full reasoning (same scrollbar-
        // fighting-the-user bug, same fix shape).
        std::optional<std::vector<std::size_t>> lastScrolledIntoViewSelectedPath_;
        std::optional<std::size_t> lastScrolledIntoViewHighlightedIndex_;

        // Captured from style() at construction (TreeView::TreeView()) -
        // see handleGotFocus()/handleLostFocus() above.
        ThemedEditStyle* editStyle_ = nullptr;
    };

    // A rectangular block of cells, both corners inclusive - what TableView::selectedRange()
    // reports (normalized, so firstRow <= lastRow and firstColumn <= lastColumn).
    struct CellRange {
        std::size_t firstRow = 0;
        std::size_t firstColumn = 0;
        std::size_t lastRow = 0;
        std::size_t lastColumn = 0;

        bool contains(std::size_t row, std::size_t column) const {
            return row >= firstRow && row <= lastRow && column >= firstColumn && column <= lastColumn;
        }
        std::size_t rowCount() const { return lastRow - firstRow + 1; }
        std::size_t columnCount() const { return lastColumn - firstColumn + 1; }
    };

    // The (row, column) counterpart to ListView - a spreadsheet-style grid driven by a
    // TableModel/TableController/TableItem (models.h/controllers.h/items.h), meant to be hosted
    // in a ScrollView exactly like ListView (it answers onQueryContentSize, so the ScrollView
    // pins it to the viewport and supplies the scrollbars).
    //
    // Virtualized in both directions: paint() asks the controller for a TableItem only for the
    // cells currently on screen, so a TableModel with a million rows costs the same to show as
    // one with fifty. Row <-> y is O(1) arithmetic (uniform row height, see TableController),
    // never a scan.
    //
    // Chrome painted by the view itself, pinned while the cells scroll underneath: a column
    // header strip (TableModel::columnTitle(), or spreadsheet-style A, B, ... AA when empty) and
    // a row-number gutter. Dragging the right edge of a column header resizes that column
    // (TableController::setColumnWidth()).
    //
    // Selection is one active cell plus a rectangular range that extends from an anchor, as in a
    // spreadsheet: click selects a cell, shift+click/shift+arrow extends the range, drag
    // selects a range, a click on a column/row header selects the whole column/row, Ctrl+A
    // selects everything. Arrows, Tab/Shift+Tab, Home/End, Ctrl+Home/End and PgUp/PgDn move
    // the active cell (Ctrl+arrow jumps to the edge of the table).
    //
    // Scroll offsets are floats (the ScrollView protocol), exact only up to about 16.7 million
    // pixels - with the default 22px row that is ~760,000 rows; past that the scroll position
    // snaps to a couple of pixels, which TableView absorbs by deriving the first visible row from
    // the offset rather than accumulating it. Not editable itself: an application edits through
    // the model (TableModel::setValueAt()) and reacts to onSelectionChanged.
    // @reflect category=basic
    class TableView : public Control {
    public:
        TableView();
        virtual ~TableView();

        TableController& controller() { return *controller_; }
        const TableController& controller() const { return *controller_; }

        // The same contract as ListView::setController(), except that null throws.
        void setController(TableController* controller);

        TableModel* model() const { return controller_->model(); }

        // Same contract as ListView::setModel().
        void setModel(TableModel* model);

        // Automatic row and header heights follow the control size: the content size changes with it.
        void uiFontChanged() override;

        // Selection is transient UI state, not document data - none of these is a reflected
        // property (activeRow()/activeColumn() would also throw with no active cell, which a
        // reflection write must never do).
        // @reflect ignore=true
        bool hasActiveCell() const { return activeRow_.has_value(); }
        // Both throw std::runtime_error when there is no active cell - check hasActiveCell().
        // @reflect ignore=true
        std::size_t activeRow() const;
        // @reflect ignore=true
        std::size_t activeColumn() const;

        // Where a cell is, in this view's coordinates (scrolled, so it may lie outside the visible area).
        // @reflect ignore=true
        Rect cellBounds(std::size_t row, std::size_t column) const;

        // The normalized selected block, or nullopt when nothing is selected.
        std::optional<CellRange> selectedRange() const;
        bool isCellSelected(std::size_t row, std::size_t column) const;

        // Makes (row, column) the active cell and resets the selection to just it - or, with
        // extend true, keeps the anchor and extends the range to it. Out-of-range cells clamp.
        // Scrolls the cell into view and fires onSelectionChanged.
        void setActiveCell(std::size_t row, std::size_t column, bool extend = false);
        // Scrolls the cell into view without touching the selection. Out-of-range cells clamp; no-op when empty.
        void scrollCellIntoView(std::size_t row, std::size_t column);
        void selectAll();
        void clearSelection();

        // Whether the header strip / row-number gutter are painted at all - see
        // TableController::headerHeight()/rowHeaderWidth(), which they are sized by.
        bool headersVisible() const { return headersVisible_; }
        void setHeadersVisible(bool value);

        typedef Delegate<TableView> SelectionChangedDelegate;
        // Fired whenever the active cell or the selected range actually changes.
        SelectionChangedDelegate onSelectionChanged;

        typedef Delegate<TableView, std::size_t, std::uint32_t> ColumnHeaderClickedDelegate;
        // Fired after a click on a column header has selected that column, with the column's index and the
        // keyboard modifiers (KeyboardMasks: kmShift, kmCtrl, kmAlt) held at the click. A resize drag on a header
        // edge is not a click. An application can sort by the column, for instance - selection has already moved.
        ColumnHeaderClickedDelegate onColumnHeaderClicked;

        typedef Delegate<TableView, std::size_t, std::size_t, const Point&> CellContextMenuDelegate;
        // Fired when the right (secondary) button goes down on a cell, after the table has made that cell the active
        // one, with its row, its column and the point in this view's coordinates. An application shows its context
        // menu from it (a ContextMenu at localToScreen(point)). The right button does not start a selection drag.
        CellContextMenuDelegate onCellContextMenu;

        typedef Delegate<TableView, std::size_t> ColumnResizedDelegate;
        // Fired after a header drag changed a column's width, with that column's index.
        ColumnResizedDelegate onColumnResized;

        void paint(BLContext& ctx) override;

    private:
        // Where a mouse position lands - the cell area, a header (column/row), the select-all
        // corner, a column border (resize grip), or outside everything.
        enum class HitKind { None, Cell, ColumnHeader, RowHeader, Corner, ColumnBorder };
        struct Hit {
            HitKind kind = HitKind::None;
            std::size_t row = 0;
            std::size_t column = 0;
        };

        Hit hitTest(const Point& pt) const;

        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseMove(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
        SyncReturn handleQueryContentSize(View& sender, Size& outSize);
        SyncReturn handleScrollOffsetChanged(View& sender, const Point& offset);
        SyncReturn handleDataChanged(TableController& sender);

        void selectColumn(std::size_t column, bool extend);
        void selectRow(std::size_t row, bool extend);
        void requestCellVisible(std::size_t row, std::size_t column);
        void moveActiveCell(std::size_t row, std::size_t column, bool extend);
        float gutterWidth() const;
        float headerHeight() const;

        TableController* controller_ = nullptr;
        Connection dataChangedConnection_;  // to controller_->onDataChanged; removed on swap/destroy
        Point scrollOffset_;

        std::optional<std::size_t> activeRow_;
        std::size_t activeColumn_ = 0;
        std::size_t anchorRow_ = 0;
        std::size_t anchorColumn_ = 0;
        // Set by a whole-column/whole-row header click - the range then spans the full table in
        // the other dimension, whatever the anchor says.
        bool columnSelection_ = false;
        bool rowSelection_ = false;

        bool headersVisible_ = true;
        bool selecting_ = false;                       // a mouse-drag range selection is in progress
        std::optional<std::size_t> resizingColumn_;    // a column-border drag is in progress
        float resizeStartX_ = 0.0f;
        float resizeStartWidth_ = 0.0f;
        bool overColumnBorder_ = false;                // the resize cursor is currently showing

        ThemedEditStyle* editStyle_ = nullptr;
    };

    class PopupFrame;

    // Displays a single selected item from a ListModel, with a button on
    // the right that drops down a ListView (hosted in a PopupFrame,
    // popupframe.h) showing every item - the classic combo-box shape.
    // Reuses ListController/ListModel/ListItem/ListView entirely
    // unmodified: the popup's own content is a real ListView, wired to
    // this DropDownList's own model, exactly the way any other ListView
    // would be used.
    //
    // popup_ is created lazily on first open, not in the constructor -
    // PopupFrame::initialize() needs a real owner HWND
    // (rootView()->windowHandle()), which only exists once this control is
    // actually attached under a live Frame/RootView (the same constraint
    // ThemedViewStyle already has - see items.h's own doc comment on
    // Item::setStyle()). Persistent afterward (see PopupFrame's own class
    // comment) - opening/closing repeatedly just shows/hides the same
    // window rather than recreating it.
    // @reflect category=textinput
    class DropDownList : public Control {
    public:
        DropDownList();
        ~DropDownList() override;

        // Like Button: the height is always the UI font's (Font::controlHeight()); only the width can be set.
        Size desiredSize() const override;

        // The same controller the popup list uses (shared, not a copy) - so this is where to
        // customize the rows: controller().setDefaultItemClassName("MyItem"), a custom subclass via
        // setController(), row height, ... all apply to the popup too.
        ListController& controller() { return *controller_; }
        const ListController& controller() const { return *controller_; }
        // Swaps the controller, including in the popup list if it already exists (which only uses it). The same ownership
        // as ListView::setController(). Clears selectedIndex() if it's no longer valid against the new controller's model.
        void setController(ListController* controller);

        ListModel* model() const { return controller_->model(); }
        // Same ownership as ListView::setModel(), through the controller the popup list shares.
        // Clears selectedIndex() if it's no longer valid against the new model's size().
        void setModel(ListModel* model);

        std::optional<std::size_t> selectedIndex() const { return selectedIndex_; }
        // A no-op if unchanged. Does not itself validate index against
        // model()->size() - callers (this class's own popup-selection
        // handler) already only ever pass an index the popup's own
        // ListView just reported as selected, which is by construction
        // always in range.
        void setSelectedIndex(std::optional<std::size_t> index);

        typedef Delegate<DropDownList> SelectionChangedDelegate;
        SelectionChangedDelegate onSelectionChanged;


        bool isOpen() const;

        // This control's own chrome (style()) first, then the selected
        // item's text (controller_->model()->value(*selectedIndex_), left-
        // aligned/vertically centered - empty if nothing's selected) in
        // the area left of buttonRect(), then a small hand-drawn filled-
        // triangle arrow glyph inside buttonRect() - same BLPath triangle
        // technique TreeItem's own expand/collapse glyph uses (items.cpp),
        // consistent with this codebase's "hand-drawn, not themed" small
        // glyphs convention.
        void paint(BLContext& ctx) override;

    protected:
        // Fixed-width region on the right - same "one Control, two hit-
        // regions" shape Stepper::upRect()/downRect() already use.
        // Protected (not private) purely for testability - a test-local
        // subclass exposes it via a using-declaration, same pattern
        // TestableThemedButtonStyle (test_viewstyle.cpp) already uses for
        // partId()/stateId() - lets tests check real, theme/DPI-dependent
        // geometry (getClientBounds()'s own border inset) instead of
        // hardcoding an assumed pixel inset.
        Rect buttonRect() const;

    private:
        void openPopup();
        void closePopup();

        SyncReturn handleMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handlePopupListSelectionChanged(ListView& sender);
        // Closes the popup on any click that lands on a real row - not
        // wired through onSelectionChanged above, which only fires when
        // the selected *value* actually changes (ListView::
        // setSelectedIndex() is a no-op otherwise) - re-clicking the
        // already-selected row is a real, confirmed live case where that
        // left the popup stuck open (a combo box's popup should close on
        // any row click, not just a value-changing one).
        SyncReturn handlePopupListMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handlePopupDismissed(PopupFrame& sender);

        // Up/Down arrows behave differently depending on isOpen() (per
        // user direction): closed - directly move the committed selection
        // to the prev/next item. Open - move popupListView_'s own
        // keyboardHighlightedIndex() (a preview, not yet committed) via
        // moveKeyboardHighlight() below; Enter commits whatever's
        // currently highlighted and closes the popup, Escape closes it
        // without changing the selection. Reachable at all only because
        // clicking this Control already focuses it via RootView::
        // mouseDown()'s own setFocusedSubView() call (rootview.cpp) - no
        // extra focus-handling needed here.
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);

        // Same "no shared TextController to fix this in once" reasoning
        // as ListView/TreeView's own pairs (controls.h) - see
        // TextController::handleGotFocus()/handleLostFocus() (controls.cpp)
        // for the original fix these mirror. This is the outer combo box
        // control itself, not popupListView_ - see moveKeyboardHighlight()'s
        // own comment above for why popupListView_ never reliably holds
        // real keyboard focus at all.
        SyncReturn handleGotFocus(View& sender);
        SyncReturn handleLostFocus(View& sender);

        // Moves popupListView_'s keyboardHighlightedIndex() by delta
        // (clamped to a valid row, never wrapping) - starts from
        // selectedIndex_ the first time (seeded in openPopup()), so the
        // first arrow press while dropped down moves relative to the
        // already-selected row rather than an arbitrary one.
        void moveKeyboardHighlight(int delta);

        // Clears popup_ when the popup frees itself (its window went with the one that owned it).
        void notification(Component& component, Operation operation) override;

        ListController* controller_ = nullptr;  // popupListView_ uses it too
        PopupFrame* popup_ = nullptr;           // owned by this
        // popupListView_ is wrapped in popupScroll_ (a real ScrollView, not the plain FlexLayout
        // arrangement this used before) so a popup taller than kMaxPopupHeight's worth of rows
        // (openPopup(), controls.cpp) gets a real vertical scrollbar and responds to the mouse
        // wheel - ListView already answers onQueryContentSize (its own constructor), so it needs
        // no LayoutParams of its own once it's ScrollView's content child; only popupScroll_ does
        // (to fill popup_->rootView()'s own vertical FlexLayout). Both owned by popup_->rootView()'s
        // normal addChild() chain, not by this class directly - and both go with the popup's window,
        // which Windows destroys along with the window that owned it. Cleared from popupListView_->onFreeing().
        ScrollView* popupScroll_ = nullptr;
        ListView* popupListView_ = nullptr;
        std::optional<std::size_t> selectedIndex_;

        // Captured from style() at construction (DropDownList::DropDownList()) -
        // see handleGotFocus()/handleLostFocus() above.
        ThemedEditStyle* editStyle_ = nullptr;

        // Guards openPopup()'s own restore of the popup ListView's
        // selection (to match selectedIndex_ on reopen) from being
        // mistaken for a real user click - without this, that restore
        // would fire handlePopupListSelectionChanged(), which calls
        // closePopup(), closing the popup in the middle of opening it.
        bool restoringPopupSelection_ = false;
    };

    class TabControl;

    // A TabControl page that carries its own tab label, so the label is saved and loaded with
    // the page (a tab button itself is rebuilt, never serialized). Setting title() on an
    // attached page relabels its button. Any SubView still works as a page - TabPage is what
    // the designer creates, and what a saved file's tabs come back as.
    // @reflect
    class TabPage : public SubView {
    public:
        TabPage();

        std::string title() const { return title_; }
        void setTitle(const std::string& title);

        static constexpr float kIconSize = 16.0f;
        static constexpr float kIconGap = 6.0f;   // after each
        // Bundle resources drawn before the title, left to right. Not saved with the page.
        // @reflect ignore=true
        const std::vector<std::string>& icons() const { return icons_; }
        // @reflect ignore=true
        void setIcons(std::vector<std::string> icons);

    private:
        friend class TabControl;
        std::string title_;
        std::vector<std::string> icons_;
    };

    // A TabControl's pages area: a plain SubView, except that attaching, detaching or reordering a
    // page here - by TabControl::addTab()/removeTab(), or by anything that reaches it through
    // childViews (a file being loaded, a designer) - keeps the owning TabControl's tab buttons in
    // step. Internal to TabControl; reflected only so a saved TabControl reads back into it.
    // @reflect
    class TabPageContainer : public SubView {
    public:
        void addChild(SubView* child) override;
        void removeChild(SubView* child) override;
        void reorderChild(SubView* child, std::size_t newIndex) override;

    private:
        friend class TabControl;
        friend class TabPage;
        TabControl* owner_ = nullptr;
    };

    // A themed tab strip (ThemedTabItemStyle buttons) plus a
    // CardLayout-driven content area (one page per tab, all but the
    // selected one hidden) combined into a single composite control -
    // same "SubView owning a themed strip of button-like children" shape
    // MenuBar (menus.h) already established. Unlike MenuBar's buttons
    // (which have to open a native ContextMenu popup), a tab click just
    // switches which already-built page is visible - no live window
    // needed at all for that, so (unlike MenuBar/ContextMenu) TabControl
    // is fully headlessly testable.
    //
    // Heap-only, like every other SubView (see View's class comment) -
    // construct with new TabControl(...), add into your own tree via
    // addChild() exactly like any other SubView.
    // @reflect category=containers
    class TabControl : public Control {
    public:
        explicit TabControl(ThemedTabItemStyle::TabAlignment alignment = ThemedTabItemStyle::TabAlignment::Top);

        // Appends one tab: a themed ThemedTabItemStyle button labeled
        // text in the strip, and page (already heap-allocated - same
        // caller-builds/TabControl-takes-ownership-via-addChild()
        // convention as every other SubView tree in this codebase, not a
        // unique_ptr) as its matching content - both index-aligned. The
        // first tab added auto-selects (a tab control should never show
        // nothing). Returns page.
        SubView* addTab(const std::string& text, SubView* page);

        // Inverse of addTab(): destroys the Nth tab's button and detaches
        // (does not destroy) its page, returning it - the caller now owns
        // it (destroy()+delete it, or hand it back to addTab() to
        // restore the tab). nullptr, changing nothing, if index is out of
        // range. Selection follows the tabs: removing a tab before the
        // selected one keeps the same tab selected, removing the selected
        // one selects its successor (or the new last tab).
        SubView* removeTab(std::size_t index);

        std::size_t tabCount() const;

        // The Nth tab's own button/page SubView (addTab() order),
        // nullptr if index is out of range - e.g. to wire up further
        // customization (a tooltip, an icon) after the fact, or (tests)
        // to drive the button's already-wired onMouseDown directly
        // without a real HWND/message pump.
        SubView* tabButton(std::size_t index) const;
        SubView* page(std::size_t index) const;

        std::size_t selectedIndex() const {
            return selectedIndex_;
        }

        // No-op if index is out of range.
        void selectTab(std::size_t index);

        ThemedTabItemStyle::TabAlignment alignment() const {
            return alignment_;
        }

        typedef Delegate<TabControl, std::size_t> TabChangedDelegate;
        TabChangedDelegate onTabChanged;  // fires from selectTab() (including from a tab click)

        // Swaps the pane and every tab (existing and future) between the uxtheme parts (default) and the
        // role-colored Fluent ones.
        void useFluentStyle(bool fluent);
        bool usesFluentStyle() const { return fluent_; }

    private:
        bool fluent_ = false;
        std::unique_ptr<ThemedTabItemStyle> makeTabStyle() const;

        ThemedTabItemStyle::TabAlignment alignment_;
        friend class TabPage;
        friend class TabPageContainer;

        std::size_t selectedIndex_ = 0;
        SubView* stripRow_;   // the row/column of tab-item buttons
        TabPageContainer* pagesArea_;  // CardLayout container - one page per tab

        // The one place a tab button is built, removed or moved - reached from pagesArea_'s own
        // addChild()/removeChild()/reorderChild(), so every way a page can come or go (addTab(),
        // removeTab(), a file being loaded, a designer) keeps buttons and pages index-aligned.
        void pageAdded(SubView* page);
        void pageRemoved(std::size_t index);
        void pageMoved(std::size_t from, std::size_t to);
        void refreshTabTitle(const TabPage* page);

        // addTab()'s label for the page it is attaching, consumed by pageAdded().
        std::string pendingTabText_;
        bool hasPendingTabText_ = false;

        // Recomputes every tab button's ThemedTabItemStyle::position
        // (Left/Right/Middle/Only) from scratch - has to re-run on every
        // addTab() call, since which button is first/last changes.
        void updateTabPositions();

        // Left/Right (Top/Bottom alignment - a horizontal strip) or
        // Up/Down (Left/Right alignment - a vertical strip) switches the
        // selected tab, wrapping at either end - matching native Win32
        // tab control behavior once the strip itself has focus (see the
        // constructor's own comment on why the whole strip, not each
        // button, is the one Tab stop). Any other key is ignored, not
        // consumed.
        SyncReturn handleKeyDown(View& sender, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode);
    };
}
