#pragma once
#include <newui/viewstyle.h>

// "NeXT, modernized" control styles.
//
// NeXTSTEP's depth model - a light edge on the top/left, a dark edge on the
// bottom/right, an outer line around the whole control - kept intact, with
// the parts that read as dated today changed:
//
//   - bevels are translucent white/black over the face colour rather than
//     pure #fff/#000/#555, so the same recipe works over any face colour and
//     in dark mode;
//   - 3px corners (round enough to stop looking like 1989, square enough to
//     still look machined);
//   - a lighter neutral face, with a charcoal "default" button standing in
//     for NeXT's black title bars - and it keeps NeXT's return-key glyph;
//   - wells (edit fields, tracks, troughs) use the same bevel inverted;
//   - a real 2px focus ring, which NeXTSTEP never had.
//
// Nothing here needs blur, filters or per-pixel work: every control is a
// handful of fill_round_rect / stroke_path calls with flat colours, which is
// exactly what Blend2D is fastest at, and it stays crisp because the 1px
// lines sit on half-pixel centres.
//
// Same opt-in shape as the Fluent* styles: each Next*Style subclasses the
// matching Themed*Style, so Button/Toggle/etc. keep pushing pressed/
// checked/enabled into it unchanged, e.g.
//
//     button->setStyle(std::make_unique<newui::NextButtonStyle>());
//
// A loaded theme file still wins for the parts paintFromThemeData() covers
// (push button, check box, radio button), same as the Fluent styles.
//
// Colours come from NextPalette::current(), which follows
// UIColorManager::isDarkMode() and takes the focus colour from the
// HighlightBackground role. Override NextPalette::setOverride() for a host
// palette.

namespace newui {

    struct NextPalette {
        Color window;          // window/panel background
        Color face;            // raised control face
        Color well;            // edit field interior
        Color trough;          // slider/progress/scroller track
        Color text;
        Color mutedText;
        Color emphasis;        // default button face, checkmark, radio dot, slider/progress fill
        Color emphasisText;    // text/glyph on emphasis
        Color focus;           // focus ring

        // Bevel recipe - all translucent, laid over whatever face sits below.
        Color outline;         // 1px line around raised controls
        Color highlight;       // top/left inner edge of raised controls
        Color shade;           // bottom/right inner edge of raised controls
        Color wellShadow;      // top/left outer edge of sunken controls
        Color wellLight;       // bottom/right outer edge of sunken controls
        Color wellInnerShadow; // second top/left line inside sunken controls
        Color emphasisOutline;
        Color emphasisHighlight;
        Color emphasisShade;
        Color etchDark;        // group box groove (classic) / frame hairline (daily)
        Color etchLight;
        Color dimpleDark;
        Color dimpleLight;
        Color defaultRing;     // second ring inside the default button
        Color scrollThumb;     // daily-mode scroller pill

        float cornerRadius = 3.0f;
        float disabledAlpha = 0.5f;

        // false (the default): "daily" strength - raised controls get only a
        // top highlight and a bottom shade line, wells only an outline plus a
        // faint top inner shadow, scrollers are thin pills, and outlines are
        // about half as dark. true: the full NeXT L-shaped bevels, troughs and
        // dimples everywhere.
        bool classicBevel = false;

        static NextPalette light();
        static NextPalette dark();
        static NextPalette classicLight();
        static NextPalette classicDark();

        // The palette for the current light/dark mode (or the override, if one is set).
        static const NextPalette& current();
        static void setOverride(const NextPalette* palette);   // nullptr goes back to the built-in palettes
        static void setClassic(bool classic);                  // pick daily (default) or classic built-in palettes
    };

    // Low-level painters shared by every Next*Style - usable directly from a
    // custom View::paint() too. All draw into (x, y, w, h) in ctx's current
    // coordinate space.
    namespace next {
        void paintRaised(BLContext& ctx, const BLRect& r, float radius, const Color& face,
                const Color& outline, const Color& highlight, const Color& shade);
        void paintRaised(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p);
        void paintSunken(BLContext& ctx, const BLRect& r, float radius, const Color& fill, const NextPalette& p);
        void paintEtched(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p);
        void paintDimple(BLContext& ctx, double cx, double cy, double radius, const NextPalette& p);
        void paintFocusRing(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p);
        void paintReturnGlyph(BLContext& ctx, double x, double cy, const Color& color);
    }

    // The default button (defaulted == true) keeps the normal face and gets a
    // heavier outline plus NeXT's return glyph, so Button's own text colour
    // (ControlText) stays legible with no extra wiring. Set charcoalDefault
    // for the solid emphasis-coloured default button from the mockup - Button
    // draws its own text, so the caller must then also call
    // button->setTextColor(NextPalette::current().emphasisText.toBLRgba32())
    // for that button.
    class NextButtonStyle : public ThemedButtonStyle {
    public:
        bool charcoalDefault = false;

        // The default button reserves room on the right for the return glyph.
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextCheckBoxStyle : public ThemedCheckBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextRadioButtonStyle : public ThemedRadioButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextGroupBoxStyle : public ThemedGroupBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // The focus ring is drawn inside the view's own bounds (the well is inset
    // by its width at all times), so focusing never changes layout or needs
    // a dirty rect larger than the view.
    class NextEditStyle : public ThemedEditStyle {
    public:
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextTrackbarTrackStyle : public ThemedTrackbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Raised rectangular knob with NeXT's dimple.
    class NextTrackbarThumbStyle : public ThemedTrackbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextProgressBarTrackStyle : public ThemedProgressBarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextProgressBarFillStyle : public ThemedProgressBarFillStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Scroller parts. Note ScrollBar::useFluentStyle() only knows Fluent/
    // Themed today; using these needs a matching ScrollBar::useNextStyle()
    // (or a style-factory hook) that installs all three.
    class NextScrollbarTrackStyle : public ThemedScrollbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextScrollbarThumbStyle : public ThemedScrollbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class NextScrollbarArrowStyle : public ThemedScrollbarArrowStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

}
