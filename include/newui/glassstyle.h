#pragma once
#include <newui/viewstyle.h>

// "Glass" control styles - inspired by Apple's Liquid Glass, toned down for
// daily use, and drawn with plain Blend2D (no GPU, no platform compositor).
//
// How a style can see what is behind it: RootView paints the whole tree into
// one CPU BLImage (RootView::paintTree), back to front. By the time a glass
// View's style paints, everything behind it is already in that image, so
// GlassMaterial reads it straight from ctx.target_image(), blurs it, and
// fills the View's shape with the result as a BLPattern (the pattern fill
// is also the rounded-shape clip, which Blend2D's rect-only clipping
// can't do otherwise).
//
// Blur: a mip chain of exact 2x bilinear downscales (each is a 2x2 box
// average), back up the same way - a dual/Kawase-style filter built only
// from blit_image(). 4 levels ~ a 16px soft blur; the cost is dominated by
// the first, full-size step. Saturation is boosted on the smallest mip
// only (a few hundred pixels), which gives the vivid "vibrancy" look for
// next to nothing.
//
// The cache: each GlassMaterial keeps its last blurred backdrop. It is
// rebuilt only when the View's whole device rect is being repainted this
// pass - otherwise the pixels under the glass in the target image are the
// glass's own output from last frame, and blurring those would feed back
// into themselves. RootView::paintTree() publishes the region it is
// repainting through glass::RepaintRegionScope (one line, see rootview.cpp);
// without it (e.g. a PopupTool, which renders into its own buffer) the
// cache is rebuilt on every paint, which is always correct for a full
// repaint. Call GlassMaterial::invalidate() (via the style) if something
// behind the glass changes in a repaint that doesn't cover the glass.
//
// Popups render into their own, blank buffer, so there's nothing behind
// them to blur: use GlassPanelStyle::opaque = true (or reduced
// transparency) for menus and popovers, or put them on a DWM system
// backdrop window - that's outside what a Blend2D style can do.
//
// Same opt-in shape as the Fluent* and Next* styles:
//
//     sidebar->setStyle(std::make_unique<newui::GlassPanelStyle>());
//     ok->setStyle(std::make_unique<newui::GlassButtonStyle>());
//
// Text is still drawn by the controls themselves in their own text colour
// (ControlText) - the glass tints are chosen so that stays legible.
//
// Accessibility: GlassPalette::setReducedTransparency(true) swaps every
// glass surface for an opaque one, with the same geometry, so nothing
// moves. Wire it to the OS "transparency effects" setting.

namespace newui {

    struct GlassPalette {
        Color panelTint;          // glass surfaces (panels, sidebars, toolbars, group boxes)
        Color opaqueSurface;      // used instead of glass under reduced transparency / when no backdrop is available
        Color controlFill;        // buttons, unchecked boxes on glass
        Color controlFillHover;
        Color controlFillPressed;
        Color controlBorder;      // edge of unchecked check boxes/radios (the glass rim alone is too faint at 16-18px)
        Color fieldFill;          // edit fields
        Color accent;             // checked boxes/radios, slider/progress fill, default button
        Color accentTint;         // default button face (tinted, so its dark text stays legible)
        Color onAccent;           // check mark / radio dot on accent
        Color track;              // slider/progress track
        Color knob;               // slider thumb
        Color scrollThumb;
        Color mutedGlyph;         // scroll arrows

        // The lit rim: bright top-left, nearly gone mid-way, a softer catch light bottom-right.
        Color rimHighlight;
        Color rimMid;
        Color rimLowlight;
        Color outerLine;          // hairline just outside glass, separating it from busy content

        int blurLevels = 4;
        float saturation = 1.35f;
        float lensScale = 0.975f;     // < 1 magnifies the backdrop in the edge band; 1 turns lensing off
        float lensBand = 4.0f;        // px
        float disabledAlpha = 0.45f;
        bool reducedTransparency = false;

        static GlassPalette light();
        static GlassPalette dark();

        // Current light/dark mode (UIColorManager::isDarkMode()), accent from
        // HighlightBackground, reduced transparency applied - or the override.
        static const GlassPalette& current();
        static void setOverride(const GlassPalette* palette);
        static void setReducedTransparency(bool reduced);
    };

    namespace glass {

        // Published by RootView::paintTree() for the duration of a repaint:
        // the region (target-image pixels) being redrawn this pass.
        class RepaintRegionScope {
        public:
            explicit RepaintRegionScope(const Rect& region);
            ~RepaintRegionScope();
            RepaintRegionScope(const RepaintRegionScope&) = delete;
            RepaintRegionScope& operator=(const RepaintRegionScope&) = delete;
        private:
            const Rect* previous_;
            Rect region_;
        };
        const Rect* currentRepaintRegion();

        // Blurs src (see the header comment); levels 0 returns a copy.
        BLImage blurImage(const BLImage& src, int levels, float saturation);

        void paintRim(BLContext& ctx, const BLRoundRect& r, const GlassPalette& p, double width = 1.0);
        void paintOuterLine(BLContext& ctx, const BLRoundRect& r, const GlassPalette& p);
        // White capsule with a small soft shadow, kept inside r (pass the full thumb bounds).
        void paintKnob(BLContext& ctx, const BLRect& r, bool pressed, const GlassPalette& p);
    }

    // The blurred-backdrop surface. One per style instance (a style belongs to one View).
    class GlassMaterial {
    public:
        // Fills (0,0,size) rounded by radius: blurred backdrop + edge lens + tint, then
        // outer line and rim. Falls back to p.opaqueSurface with no backdrop.
        void paint(BLContext& ctx, const Size& size, float radius, const Color& tint, const GlassPalette& p) const;
        void invalidate() const { valid_ = false; }

    private:
        bool refresh(BLContext& ctx, const BLRectI& deviceRect, const BLRectI& sampleRect, const GlassPalette& p) const;

        mutable BLImage cache_;
        mutable BLRectI cacheRect_;
        mutable int cacheLevels_ = -1;
        mutable bool valid_ = false;
    };

    // Sidebars, toolbars, inspectors, cards: a floating glass surface. Uses
    // ViewStyle's own elevation for the drop shadow (drawn by the base
    // prePaint(), with the room it needs already reserved).
    class GlassPanelStyle : public ViewStyle {
    public:
        GlassPanelStyle();

        bool opaque = false;          // force the opaque surface (popups - see the header comment)
        bool useCustomTint = false;
        Color customTint;

        void invalidateBackdrop() const { material_.invalidate(); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    private:
        GlassMaterial material_;
    };

    // Group box as an inset glass panel (no elevation).
    class GlassGroupBoxStyle : public ThemedGroupBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void invalidateBackdrop() const { material_.invalidate(); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    private:
        GlassMaterial material_;
    };

    // Capsule button. The default button is accent-tinted with an accent
    // ring, so Button's own ControlText stays legible. filledDefault gives the
    // solid accent default button instead - Button draws its own text, so
    // the caller must then also call button->setTextColor(white) for it.
    class GlassButtonStyle : public ThemedButtonStyle {
    public:
        bool filledDefault = false;
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassCheckBoxStyle : public ThemedCheckBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassRadioButtonStyle : public ThemedRadioButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Rounded field; the 2px focus ring is drawn inside the View's bounds
    // (reserved at all times), so focusing never shifts text.
    class GlassEditStyle : public ThemedEditStyle {
    public:
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassTrackbarTrackStyle : public ThemedTrackbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassTrackbarThumbStyle : public ThemedTrackbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassProgressBarTrackStyle : public ThemedProgressBarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassProgressBarFillStyle : public ThemedProgressBarFillStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Scroller parts: no trough, a thin floating pill. Like the Next* ones,
    // these need a ScrollBar hook (ScrollBar::useFluentStyle() only knows
    // Fluent/Themed today) that installs all three.
    class GlassScrollbarTrackStyle : public ThemedScrollbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassScrollbarThumbStyle : public ThemedScrollbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    class GlassScrollbarArrowStyle : public ThemedScrollbarArrowStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

}
