#pragma once
#include <newui/newui.h>
#include <blend2d/blend2d.h>
#include <newui/font.h>
#include <newui/geometry.h>
#include <newui/color.h>
#include <newui/graphics.h>

// <newui/newui.h> already transitively includes <windows.h> with
// NOMINMAX defined first - see the feedback_no_std_minmax memory if this
// file ever needs std::min/std::max; use a ternary instead.
// <uxtheme.h>/<vssym32.h> need windows.h already included, which by this
// point it is.
#include <uxtheme.h>
#include <vssym32.h>

#include <string>

namespace newui {
    class View;
    // Classic 3D beveled edge look, as used for raised buttons, pressed/
    // sunken controls, and grooved/ridged separators. See paintEdge3D().
    enum class Edge3DStyle {
        Raised,  // light top/left, dark bottom/right - sticking up
        Sunken,  // dark top/left, light bottom/right - pressed in
        Etched,  // sunken outer ring + raised inner ring - a groove
        Bump     // raised outer ring + sunken inner ring - a ridge
    };

    // Draws a classic 3D bevel into the (0,0)-(size.width,size.height) rect
    // of ctx's current coordinate space, using width-thick solid edges
    // (filled rects, not stroked lines, so corners come out crisp with no
    // cap/join artifacts). highlightColor/shadowColor may be left null to
    // skip that side of the bevel. Etched/Bump draw two nested bevels of
    // opposite orientation, offset inward by width.
    inline void paintEdge3D(BLContext& ctx, const Size& size, Edge3DStyle style,
            const BLVar& highlightColor, const BLVar& shadowColor, float width = 1.0f) noexcept {
        auto bevel = [&ctx](float x0, float y0, float x1, float y1, float w,
                const BLVar& hi, const BLVar& sh) noexcept {
            if (x1 <= x0 || y1 <= y0) {
                return;
            }
            if (!hi.is_null()) {
                ctx.set_fill_style(hi);
                ctx.fill_rect(BLRect(x0, y0, x1 - x0, w));  // top
                ctx.fill_rect(BLRect(x0, y0, w, y1 - y0));  // left
            }
            if (!sh.is_null()) {
                ctx.set_fill_style(sh);
                ctx.fill_rect(BLRect(x0, y1 - w, x1 - x0, w));  // bottom
                ctx.fill_rect(BLRect(x1 - w, y0, w, y1 - y0));  // right
            }
        };

        switch (style) {
            case Edge3DStyle::Raised:
                bevel(0.0f, 0.0f, size.width, size.height, width, highlightColor, shadowColor);
                break;
            case Edge3DStyle::Sunken:
                bevel(0.0f, 0.0f, size.width, size.height, width, shadowColor, highlightColor);
                break;
            case Edge3DStyle::Etched:
                bevel(0.0f, 0.0f, size.width, size.height, width, shadowColor, highlightColor);
                bevel(width, width, size.width - width, size.height - width, width, highlightColor, shadowColor);
                break;
            case Edge3DStyle::Bump:
                bevel(0.0f, 0.0f, size.width, size.height, width, highlightColor, shadowColor);
                bevel(width, width, size.width - width, size.height - width, width, shadowColor, highlightColor);
                break;
        }
    }


    enum StrokeStyle {
        StrokeNone = 0,
        StrokeColor,
        StrokeImage,
        StrokeGradient
    };

    // How an image fill (gfx::PaintKind::Image, on backgroundFill) maps its BLImage onto the
    // shape being filled -
    // Tile repeats the image at its own natural size (the only behavior
    // ViewStyle::paint() had before this enum existed); Stretch scales it
    // to exactly cover the fill rect, ignoring the image's own aspect
    // ratio; Align draws it once, unscaled, anchored within the fill rect
    // per imageAlignment below (Center is just one of that enum's nine
    // anchor points) - the area of the fill rect the image doesn't cover
    // is left unpainted rather than smeared with the image's own edge
    // pixels, so e.g. a small centered logo doesn't bleed a stretched-looking
    // border into the rest of the view.
    enum class ImageFillMode {
        Tile,
        Stretch,
        Align
    };

    // The nine-way anchor grid ImageFillMode::Align positions an unscaled
    // image at within the fill rect - same layout a docking UI or CSS's
    // background-position keywords use.
    enum class ImageAlignment {
        TopLeft, Top, TopRight,
        Left, Center, Right,
        BottomLeft, Bottom, BottomRight
    };

    //map these to BLCompOp, they could have been different but want to keep these separate
    enum CompositingFlag {
        CompNone = 0,
        CompSrcOver = 101,        
        CompSrcopy,        
        CompSrcIn,        
        CompSrcOut,        
        CompSrcAtop,
        CompDstOver,
        CompDstCopy,
        CompDstIn,
        CompDstOut,
        CompDstAtop,
        CompXOR,
        CompClear,
        CompPlus,
        CompMinus,
        CompModulate,
        CompMultiply,
        CompScreen,
        CompOverlay,
        CompDarken,
        CompLighten,
        CompColorDodge,
        CompColorBurn,
        CompLinearBurn,
        CompLinearLight,
        CompPinLight,
        CompHardLight,
        CompSoftLight,
        CompDifference,
        CompExclusion
    };


    BLCompOp toBLCompOp(CompositingFlag f);
    CompositingFlag toCompositingFlag(BLCompOp f);

    // Convenient, doc-matched starting points for ViewStyle::setElevation()
    // (below) - Fluent's own named elevation scale (learn.microsoft.com/
    // windows/apps/design/signature-experiences/layering) publishes these
    // names/relative magnitudes, not a concrete blur/offset formula (see
    // viewstyle.cpp's own elevationBlurRadius()/
    // elevationShadowOffsetMagnitude() for the bounded approximation that
    // actually turns a value from here into pixels). setElevation() itself
    // takes any float - these are just recognizable reference points, not
    // an enum a caller is restricted to. "Control" is spelled out in full
    // (not just Control) to avoid colliding with newui::Control
    // (controls.h) for anyone who brings this whole namespace in scope.
    namespace ElevationLevel {
        constexpr float Layer = 1.0f;
        constexpr float ControlLevel = 2.0f;
        constexpr float Card = 8.0f;
        constexpr float Tooltip = 16.0f;
        constexpr float Flyout = 32.0f;
        constexpr float Dialog = 128.0f;
    }

    // Common appearance drawn by View::paintStyle() before a view's own
    // paint() runs. backgroundFill/borderFill/highlightFill are gfx::Fill
    // (graphics.h), so each can independently hold a solid color, a
    // gradient, or an image - a default-constructed Fill (kind() ==
    // gfx::PaintKind::None) means "don't draw that part", resolved to
    // whatever set_fill_style()/set_stroke_style() actually accepts via
    // Fill::toBLVar() at paint time. Was raw BLVar until this class's own
    // "properties panel" story (cpp_codetools) needed these reflectable -
    // BLVar itself can't be (reflection.h - writes silently drop it,
    // property.h's IsPodLike check fails it for animation too), same
    // reasoning ShapeStyle's own fill()/stroke() (shapes.h) already
    // migrated to Fill/Stroke for.
    //
    // Polymorphic so a View can be handed a ButtonStyle/CheckBoxStyle/
    // custom subclass via View::setStyle() to draw widget-specific chrome
    // (a 3D edge, a checkmark, ...) - paint() is the extension point;
    // override it, call ViewStyle::paint() first for the background/
    // border, then add whatever's specific to that widget kind.
    class ViewStyle {
    protected:
        gfx::Fill backgroundFill_;
    public:
        // Explicit, not relying on the implicit compiler-generated one -
        // reflectgen's constructor collection only ever sees a
        // user-declared CONSTRUCTOR cursor; an implicit default
        // constructor is invisible to it, so this class would otherwise
        // never get a registered .constructor<>() at all and could never
        // be reconstructed from a saved "type": "ViewStyle" tag (e.g.
        // behind a View::style() slot - see FlexLayout's own comment,
        // layout.h, for the fuller reasoning behind this same fix applied
        // there first).
        ViewStyle() = default;
        virtual ~ViewStyle() = default;

        
        // Both const and non-const, same pair-shape as View::style() (view.h) - the *real* reason
        // this pairing matters here, not just symmetry: reflection.h's own property() addressability
        // rule explicitly requires a non-const lvalue reference with no setter to treat a getter as
        // addressable (see ClassBuilder::property()'s own `constexpr bool addressable` check) - a
        // const-only accessor would make PropertiesModel::classifyProperty() fall through to
        // Kind::PropertyUnsupported even though gfx::Fill itself is a real, reflectable Class (a
        // real bug caught live: this was true throughout this whole migration until here). Safe to
        // expose mutably despite the "only ever set via setBackgroundColor/Gradient/Image()"
        // framing elsewhere in this class - see bkgFillStyle's own removal, below, which was the
        // real reason a raw mutable reference used to be unsafe (a Properties-panel edit through
        // this reference would have silently desynced it from backgroundFill_.kind() otherwise).
        const gfx::Fill& backgroundFill() const { return backgroundFill_;  }
        gfx::Fill& backgroundFill() { return backgroundFill_;  }

        // Getter/setter pairs, not plain public fields, for every one of these - reflectgen only
        // ever registers a plain public field as a Class::Field (see reflection.h's own Field/
        // Property distinction), and cpp_codetools's PropertiesModel (the Designer's own Properties
        // panel) only ever walks Class::allProperties(), never Class::allFields() - a real,
        // previously-invisible gap: every one of these was completely absent from the Properties
        // panel despite being real, meaningful, design-time-editable state. Getter/setter pairs
        // register as real Properties instead, matching backgroundFill's own const/non-const-pair
        // treatment above (though these are simpler - plain by-value getter+setter, no addressable-
        // reference concerns, since none of them need in-place nested editing the way a Fill does).
        const Color& borderFill() const { return borderFill_; }
        void setBorderFill(const Color& color) { borderFill_ = color; }

        // A UIColorRole name ("ControlBackground", "TitleBackground", ...; empty = none) the background or the border follows:
        // the colour is read from UIColorManager when the role is set and again in every themeChanged(). While a role is set
        // it wins over a colour set directly; set it to "" to drop it.
        // Whether the default postPaint() draws the keyboard focus ring while the view is focused. A view that is always focused
        // (a drawing canvas) turns it off.
        bool focusRing() const { return focusRing_; }
        void setFocusRing(bool show) { focusRing_ = show; }

        const std::string& backgroundRole() const { return backgroundRole_; }
        void setBackgroundRole(const std::string& role) {
            backgroundRole_ = role;
            applyRoles();
        }

        const std::string& borderRole() const { return borderRole_; }
        void setBorderRole(const std::string& role) {
            borderRole_ = role;
            applyRoles();
        }

        float borderWidth() const { return borderWidth_; }
        void setBorderWidth(float width) { borderWidth_ = width; }

        const Color& highlightFill() const { return highlightFill_; }
        void setHighlightFill(const Color& color) { highlightFill_ = color; }

        StrokeStyle strokeStyle() const { return strokeStyle_; }
        void setStrokeStyle(StrokeStyle style) { strokeStyle_ = style; }

        // How an image fill is drawn - see ImageFillMode's own comment. Only ever meaningful for
        // backgroundFill (gfx::PaintKind::Image) - highlightFill is solid-color-only, see its own
        // comment above.
        ImageFillMode imageFillMode() const { return imageFillMode_; }
        void setImageFillMode(ImageFillMode mode) { imageFillMode_ = mode; }

        // Anchor ImageFillMode::Align positions an unscaled image fill
        // at - ignored by Tile/Stretch.
        ImageAlignment imageAlignment() const { return imageAlignment_; }
        void setImageAlignment(ImageAlignment alignment) { imageAlignment_ = alignment; }

        float rectRadius() const { return rectRadius_; }
        void setRectRadius(float radius) { rectRadius_ = radius; }

        // Multiplies the alpha of whatever's set above (works uniformly for
        // colors, gradients and images) - separate from any alpha already
        // baked into a color/image itself.
        float opacity() const { return opacity_; }
        void setOpacity(float value) { opacity_ = value; }

        // How background/border blend with whatever's already in the
        // buffer; see BLCompOp. Defaults to normal alpha-blended painting.
        CompositingFlag compositingOp() const { return compositingOp_; }
        void setCompositingOp(CompositingFlag op) { compositingOp_ = op; }

        // Font available for this style's own text-drawing needs - e.g. a
        // LabelStyle subclass that draws text in its paint() override. See
        // FontManager::createFont() to load one, by system font name or by
        // file path. Default-constructed (invalid/empty) until set; the
        // base ViewStyle::paint() doesn't draw text itself (this toolkit
        // has no automatic text layout/drawing yet), so this is just
        // storage for whoever paints text for this view.
        // font() is what was set (and what a file saves); an automatic font (no name, Font::isAutomatic(), the default) means
        // "the UI font at this view's control size". Draw and measure with resolvedFont().
        const Font& font() const { return font_; }
        void setFont(const Font& value) { font_ = value; }

        // font(), or for an automatic one FontManager::resolveAutomatic() at view()'s effectiveControlSize() (Regular without a
        // view): the UI font, its size relative to 12, keeping bold, italic, underline and strike-through.
        //@reflect ignore=true
        const Font& resolvedFont() const;

        // Sets backgroundFill to path's image (PNG/BMP/JPEG/QOI - decoded
        // via BLImage::read_from_file(), same codecs Bundle::loadImage()
        // uses) - backgroundFill's own setImagePath() (gfx::Fill,
        // graphics.h) does the actual lazy load/cache; this is just the
        // convenient "load one from disk and mark this fill as an image"
        // one-call wrapper (setImagePath() + setKind(Image)), matching
        // setBackgroundColor()/setBackgroundGradient()'s own shape below.
        // Returns false (backgroundFill left unchanged) if the file can't
        // be read/decoded - checked eagerly here (unlike setImagePath()
        // itself, which only ever discovers a bad path lazily, the next
        // toBLVar() call) since a caller of *this* method is specifically
        // asking "did this succeed", not just "remember this path".
        //
        // Deliberately takes a path/BLImage, not a newui::Image
        // (graphics.h) - Image::blImage() wraps a Win32 DIB section's
        // own memory with no internal copy (meant for a live GDI mem-DC
        // you draw into and keep alive), so handing one to a BLPattern
        // directly would leave the fill referencing memory that's freed
        // the moment the Image is destroyed. A plain BLImage (what this
        // reads into internally, and what the overload below expects)
        // owns its pixel data the normal blend2d COW way instead, so
        // there's no such hazard.
        bool setBackgroundImage(const std::string& path);

        // Sets backgroundFill directly from an already-decoded BLImage -
        // gfx::Fill::setImage() (graphics.h) bypasses its own path-based
        // lazy load for exactly this "already have real pixels in memory,
        // no file to reflect a path to" case; see the path-based overload
        // above for why this takes a plain BLImage rather than a
        // newui::Image.
        void setBackgroundImage(const BLImage& image);

        // Converts the given raw blend2d BLGradient into backgroundFill's
        // own reflectable gfx::Gradient representation (viewstyle.cpp) -
        // BLGradient itself isn't reflectable (same reason BLVar wasn't),
        // so this is a real, lossy-only-in-the-ways-gfx::Gradient itself
        // already is (a radial gradient's second radius, r1, is never
        // preserved - gfx::Gradient's own model has no field for it,
        // matching Gradient::toBLGradient()'s own reverse direction) one-
        // time conversion, not a live reference to gradient.
        void setBackgroundGradient(const BLGradient& gradient);

        void setBackgroundColor(const Color& color);
        void setBackgroundColor(const BLRgba32& color);

        void setHilightColor(const Color& color);
        
		float elevation() const { return elevation_; }        
		void setElevation(float value) { elevation_ = value; }
        

        // The rect (local to a view of this size, (0,0) at its top-left) a
        // client should paint its own content/children in without
        // overlapping whatever chrome this style's paint() draws - the
        // paint-free equivalent of paint()'s clientBounds out-parameter
        // below, safe to call without a BLContext or an actual paint pass
        // (e.g. from View::getClientBounds(), or a Layout arranging
        // children). paint() delegates to this (see its comment) so the
        // two can never drift apart. Subclasses that paint additional
        // chrome on top of the base background/border (a 3D edge, a
        // checkbox glyph, ...) override this the same way they override
        // paint() - chain to the base first, then deflate further by
        // whatever they add; see ButtonStyle/CheckBoxStyle.
        virtual Rect computeClientBounds(const Size& size) const;

        // Phase 1 of 3 - draws an effect that needs to extend *outside*
        // this View's own bounds (a drop shadow, a glow, ...), before
        // paint() below even runs. Called by View::prePaintStyle()
        // (view.h), with ctx translated to this View's own origin but
        // deliberately *not* clipped to its bounds the way paint() is -
        // View::paintChildren() (view.cpp) opens a separate, unclipped
        // save()/restore() scope around this call specifically so an
        // override has real room to paint beyond (0,0)-(size.width,
        // size.height) without anything cutting it off.
        //
        // Base implementation: no-op - nothing in this codebase needs a
        // pre-paint effect yet (YAGNI), this is purely the hook a future
        // one would override. See postPaint() below for the same shape
        // on the other side of paint(), which does have a real user
        // already (the focus ring).
        virtual void prePaint(BLContext& /*ctx*/, const Size& /*size*/, bool /*highlighted*/) const;

        // Phase 2 of 3 - paints this style into ctx, which is already
        // translated/clipped to (0,0)-(size.width,size.height) for the
        // view being styled; highlighted mirrors the view's
        // isHighlighted() at paint time. Base implementation: background
        // (backgroundFill, or highlightFill when highlighted and set)
        // then border.
        //
        // clientBounds is an out parameter, set to computeClientBounds(size)
        // above - since that call is unqualified, it dispatches virtually
        // on this object's real (possibly derived) type even when reached
        // via a subclass's paint() chaining to this base paint() first, so
        // clientBounds already comes out fully correct for the actual
        // style before a subclass's own paint() override has drawn
        // anything further - see ButtonStyle/CheckBoxStyle, which rely on
        // this and don't need to touch clientBounds again themselves.
        virtual void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const;

        // Phase 3 of 3 - draws an effect that, like prePaint() above,
        // needs to extend outside this View's own bounds - called by
        // View::postPaintStyle() (view.h) in its own separate unclipped
        // scope, same shape as prePaint() but on the other side of
        // paint(). clientBounds is computeClientBounds(size) recomputed
        // fresh (paint()'s own out-parameter copy doesn't survive past
        // the clipped scope it was produced in), not necessarily the
        // exact same BLContext state paint() left behind.
        //
        // Called unconditionally, every paint pass - unlike this
        // method's predecessor (paintFocusRing(), gated by the *caller*
        // on View::isFocused() before ever calling in) this is called
        // regardless of focus state, so an override stays free to draw
        // something else here too (a hover glow, say) without fighting a
        // caller-side gate that assumed "post-paint == focus ring only".
        // The default implementation below does its own view()->
        // isFocused() check internally instead, for exactly that reason.
        //
        // Base implementation: when the owning View is focused, a solid
        // rounded-rect outline inset from clientBounds in
        // UIColorRole::HighlightBackground (uicolormanager.h - the
        // user's accent color, same role selection highlights already
        // use). Solid, not the classic dashed DrawFocusRect() look, on
        // purpose - see this method's own definition (viewstyle.cpp) for
        // why (this vendored Blend2D build's path stroker doesn't
        // actually implement dashing at all, confirmed live). Inset, not
        // Fluent's own real outward-offset convention - tried outward
        // and confirmed live to render invisibly: View::paintChildren()
        // clips every child strictly to its own bounds (zero margin)
        // during phase 2, but that constraint is exactly what this
        // 3-phase split (and this method's own unclipped calling scope)
        // now removes - an outward ring is worth retrying here.
        //
        // Override to suppress or customize where the default would look
        // wrong for a specific style. ThemedEditStyle (below) was tried as
        // exactly such an override once - relying on ETS_FOCUSED's own
        // native border instead - and confirmed live to be the wrong call:
        // that border renders pixel-identical to unfocused on at least one
        // real Windows theme, so it now keeps this default instead. Treat
        // that as a cautionary precedent, not a template, before adding
        // another override here.
        virtual void postPaint(BLContext& ctx, const Size& size, bool highlighted, const Rect& clientBounds) const;


        virtual void computePrePaintBounds(Rect& outDirtyBounds) const;

        // Non-owning upward back-reference to the owning View (View owns
        // *this via its own std::unique_ptr<ViewStyle> style_) - reachable
        // downward already via that View's own "style" property, so
        // registering this as a Property too would recurse straight back
        // into the same View ObjectReader/ObjectWriter are already walking
        // to reach this ViewStyle in the first place. Same reasoning
        // View::rootView() (view.h) is ignore-annotated for.
        //@reflect ignore=true
        View* view() {
            return view_;
        }

        // Same ignore reasoning as the non-const overload just above - a
        // reflectgen "@reflect ignore=true" comment only applies to the one
        // declaration it's directly attached to, not to sibling overloads,
        // so the const overload needs its own.
        //@reflect ignore=true
        const View* view() const {
            return view_;
        }

        void setView(View* v) {
            view_ = v;
        }

        void markDirty();

        // The theme changed (View::themeChanged()): drop whatever was derived from it. Painting asks UIColorManager each
        // time, so the default only repaints; a style that caches theme data overrides it.
        virtual void themeChanged() {
            applyRoles();
            markDirty();
        }

    private:
        void applyRoles();

        std::string backgroundRole_;
        std::string borderRole_;
        bool focusRing_ = true;
        Color borderFill_ = Color::null();
        float borderWidth_ = 0.0f;
        Color highlightFill_ = Color::null();
        StrokeStyle strokeStyle_ = StrokeStyle::StrokeColor;
        ImageFillMode imageFillMode_ = ImageFillMode::Tile;
        ImageAlignment imageAlignment_ = ImageAlignment::Center;
        float rectRadius_ = 0.0f;
        float opacity_ = 1.0f;
        CompositingFlag compositingOp_ = CompSrcOver;
        Font font_;
        mutable Font uiFont_;   // resolvedFont() of an automatic font_; updated in place so its BLFont stays cached
		float elevation_ = 0.0f;  // for drop shadow, etc.

        View* view_ = nullptr;
    };

    // ViewStyle plus a classic 3D beveled edge (e.g. a raised look for a
    // button's resting state). This class only draws whichever edgeStyle
    // is currently set - swap it (e.g. to Edge3DStyle::Sunken) from an
    // onMouseDown/onMouseUp pair for a "pressed in" look, and pair with
    // View::setHighlighted() for a separate hover/focus tint via
    // ViewStyle::highlightFill.
    class ButtonStyle : public ViewStyle {
    public:
        // Explicit, not relying on the implicit compiler-generated one -
        // see ViewStyle's own comment above for why.
        ButtonStyle() = default;

        Edge3DStyle edgeStyle() const { return edgeStyle_; }
        void setEdgeStyle(Edge3DStyle style) { edgeStyle_ = style; }

        float edgeWidth() const { return edgeWidth_; }
        void setEdgeWidth(float width) { edgeWidth_ = width; }

        // Off (Color::null()) by default, not Color's own usual opaque-black default - see
        // Color::isNull()'s own comment for why.
        const Color& edgeHighlightColor() const { return edgeHighlightColor_; }
        void setEdgeHighlightColor(const Color& color) { edgeHighlightColor_ = color; }

        const Color& edgeShadowColor() const { return edgeShadowColor_; }
        void setEdgeShadowColor(const Color& color) { edgeShadowColor_ = color; }

        // Etched/Bump are two nested bevels, so they occupy 2x edgeWidth
        // inward from the outer edge; Raised/Sunken are just the one.
        Rect computeClientBounds(const Size& size) const override {
            Rect bounds = ViewStyle::computeClientBounds(size);
            if (edgeWidth_ <= 0.0f || (edgeHighlightColor_.isNull() && edgeShadowColor_.isNull())) {
                return bounds;
            }
            bool doubled = (edgeStyle_ == Edge3DStyle::Etched || edgeStyle_ == Edge3DStyle::Bump);
            return bounds.deflate(doubled ? edgeWidth_ * 2.0f : edgeWidth_);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override {
            ViewStyle::paint(ctx, size, highlighted, clientBounds);

            if (edgeWidth_ <= 0.0f || (edgeHighlightColor_.isNull() && edgeShadowColor_.isNull())) {
                return;
            }

            ctx.save();
            ctx.set_comp_op(toBLCompOp(compositingOp()));
            paintEdge3D(ctx, size, edgeStyle_, BLVar(edgeHighlightColor_.toBLRgba32()), BLVar(edgeShadowColor_.toBLRgba32()), edgeWidth_);
            ctx.restore();
        }

    private:
        Edge3DStyle edgeStyle_ = Edge3DStyle::Raised;
        float edgeWidth_ = 2.0f;
        Color edgeHighlightColor_ = Color::null();
        Color edgeShadowColor_ = Color::null();
    };

    // ViewStyle plus a single line of text (background/border only besides
    // that), centered both horizontally and vertically within clientBounds.
    // ViewStyle::font resolves the BLFont to draw with (see FontManager);
    // textColor is null (nothing drawn) by default, like the other
    // optional fills in this file - set it to actually see text.
    //
    // No backgroundFill is needed for the text to render cleanly: every
    // RootView::repaint() starts from a blank buffer and redraws the whole
    // tree, so this view's anti-aliased glyph edges always land on a fresh
    // backdrop and reproduce the same pixels each time. (That wasn't always
    // so - repaint() used to fill the root background only inside the dirty
    // rect while still redrawing every child over the whole window, so a
    // transparent text view had its glyph edges re-blended onto themselves
    // on every unrelated repaint and thickened visibly - which is why this
    // comment used to recommend an opaque backgroundFill as a workaround.
    // Set one only if you actually want that look.)
    // Where a Label's text sits across its width.
    enum class TextAlignment { Left, Center, Right };
    // Where a Label's text block sits down its height. Middle is the original behaviour.
    enum class VerticalTextAlignment { Top, Middle, Bottom };

    class LabelStyle : public ViewStyle {
    public:
        const std::string& text() const { return text_; }
        void setText(const std::string& value) { text_ = value; }

        // Off (Color::null()) by default, not Color's own usual opaque-black default - see
        // Color::isNull()'s own comment for why.
        const Color& textColor() const { return textColor_; }
        void setTextColor(const Color& color) { textColor_ = color; }

        // A UIColorRole name the text follows (see ViewStyle::backgroundRole()); while set it wins over setTextColor().
        const std::string& textRole() const { return textRole_; }
        void setTextRole(const std::string& role) {
            textRole_ = role;
            applyTextRole();
        }
        void themeChanged() override {
            applyTextRole();
            ViewStyle::themeChanged();
        }

        // Off by default - the original, single-line-centered behavior
        // every existing Label still gets unchanged. When on, paint()
        // (viewstyle.cpp) greedily breaks text() across as many lines as
        // needed to fit clientBounds' own width (breaking only at a
        // space, never mid-word), vertically centering the whole block
        // instead of just one line.
        bool wordWrap() const { return wordWrap_; }
        void setWordWrap(bool value) { wordWrap_ = value; }

        // Centered by default.
        TextAlignment textAlignment() const { return textAlignment_; }
        void setTextAlignment(TextAlignment value) { textAlignment_ = value; }

        // Middle by default.
        VerticalTextAlignment verticalTextAlignment() const { return verticalTextAlignment_; }
        void setVerticalTextAlignment(VerticalTextAlignment value) { verticalTextAlignment_ = value; }

        LabelStyle() = default;

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    private:
        void applyTextRole() {
            Color color;
            if (!textRole_.empty() && Color::fromUIColorRoleName(textRole_, color)) {
                textColor_ = color;
            }
        }

        std::string text_;
        std::string textRole_;
        Color textColor_ = Color::null();
        bool wordWrap_ = false;
        TextAlignment textAlignment_ = TextAlignment::Center;
        VerticalTextAlignment verticalTextAlignment_ = VerticalTextAlignment::Middle;
    };

    // ViewStyle plus a small sunken-look box (classic checkbox chrome),
    // left-aligned and vertically centered within the view, and a
    // checkmark drawn inside it when checked is true.
    class CheckBoxStyle : public ViewStyle {
    public:
        // Explicit, not relying on the implicit compiler-generated one -
        // see ViewStyle's own comment above for why.
        CheckBoxStyle() = default;

        bool isChecked() const { return checked_; }
        void setChecked(bool value) { checked_ = value; }

        float boxSize() const { return boxSize_; }
        void setBoxSize(float size) { boxSize_ = size; }

        Edge3DStyle boxEdgeStyle() const { return boxEdgeStyle_; }
        void setBoxEdgeStyle(Edge3DStyle style) { boxEdgeStyle_ = style; }

        float boxEdgeWidth() const { return boxEdgeWidth_; }
        void setBoxEdgeWidth(float width) { boxEdgeWidth_ = width; }

        // Off (Color::null()) by default, not Color's own usual opaque-black default - see
        // Color::isNull()'s own comment for why.
        const Color& boxFill() const { return boxFill_; }
        void setBoxFill(const Color& color) { boxFill_ = color; }

        const Color& boxEdgeHighlightColor() const { return boxEdgeHighlightColor_; }
        void setBoxEdgeHighlightColor(const Color& color) { boxEdgeHighlightColor_ = color; }

        const Color& boxEdgeShadowColor() const { return boxEdgeShadowColor_; }
        void setBoxEdgeShadowColor(const Color& color) { boxEdgeShadowColor_ = color; }

        const Color& checkColor() const { return checkColor_; }
        void setCheckColor(const Color& color) { checkColor_ = color; }

        float checkWidth() const { return checkWidth_; }
        void setCheckWidth(float width) { checkWidth_ = width; }

        // Gap left between the box and clientBounds, e.g. for a label
        // drawn by the client to the right of the box.
        float boxLabelSpacing() const { return boxLabelSpacing_; }
        void setBoxLabelSpacing(float spacing) { boxLabelSpacing_ = spacing; }

        // The box occupies the left boxSize + boxLabelSpacing of whatever
        // the border already left clientBounds with; a label drawn by the
        // client goes to the right of that.
        Rect computeClientBounds(const Size& size) const override {
            Rect bounds = ViewStyle::computeClientBounds(size);
            if (boxSize_ <= 0.0f) {
                return bounds;
            }
            return bounds.deflate(boxSize_ + boxLabelSpacing_, 0.0f, 0.0f, 0.0f);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override {
            ViewStyle::paint(ctx, size, highlighted, clientBounds);

            if (boxSize_ <= 0.0f) {
                return;
            }

            float boxTop = (size.height - boxSize_) * 0.5f;
            Size boxViewSize(boxSize_, boxSize_);

            ctx.save();
            ctx.set_comp_op(toBLCompOp(compositingOp()));
            ctx.translate(0.0, boxTop);

            if (!boxFill_.isNull()) {
                ctx.set_fill_style(boxFill_.toBLRgba32());
                ctx.fill_rect(BLRect(0, 0, boxSize_, boxSize_));
            }

            if (boxEdgeWidth_ > 0.0f) {
                paintEdge3D(ctx, boxViewSize, boxEdgeStyle_, BLVar(boxEdgeHighlightColor_.toBLRgba32()), BLVar(boxEdgeShadowColor_.toBLRgba32()), boxEdgeWidth_);
            }

            if (checked_ && !checkColor_.isNull()) {
                ctx.set_stroke_style(checkColor_.toBLRgba32());
                ctx.set_stroke_width(checkWidth_);
                float inset = boxSize_ * 0.2f;
                ctx.stroke_line(inset, boxSize_ * 0.5f, boxSize_ * 0.45f, boxSize_ - inset);
                ctx.stroke_line(boxSize_ * 0.45f, boxSize_ - inset, boxSize_ - inset, inset);
            }

            ctx.restore();
        }

    private:
        bool checked_ = false;
        float boxSize_ = 13.0f;
        Edge3DStyle boxEdgeStyle_ = Edge3DStyle::Sunken;
        float boxEdgeWidth_ = 2.0f;
        Color boxFill_ = Color::null();
        Color boxEdgeHighlightColor_ = Color::null();
        Color boxEdgeShadowColor_ = Color::null();
        Color checkColor_ = Color::null();
        float checkWidth_ = 2.0f;
        float boxLabelSpacing_ = 4.0f;
    };

    // ViewStyle plus a checkerboard backdrop drawn behind an image fill
    // that actually carries an alpha channel (BL_FORMAT_PRGB32 - see
    // blend2d's PNG decoder, pngcodec.cpp, which only ever picks that
    // over BL_FORMAT_XRGB32 when the source file's own PNG color type
    // carries alpha/palette-transparency/grayscale-alpha; a plain RGB PNG
    // decodes as BL_FORMAT_XRGB32 and gets no checkerboard) - the classic
    // image-editor convention (Photoshop, GIMP, ...) for making "this
    // pixel is actually transparent" visually distinct from "this pixel
    // just happens to be whatever plain color is behind the view",
    // especially relevant for ImageFillMode::Align (viewstyle.h), which
    // often only covers part of its own view to begin with. Used by
    // controls::Image (controls.h) as its default style; nothing else in
    // this codebase currently opts into it, so no other image fill
    // anywhere else grows an unexpected checkerboard.
    //
    // Only ever draws anything when not highlighted (highlightFill is solid-color-only, never
    // Image) and backgroundFill().kind() is gfx::PaintKind::Image with an actual alpha channel -
    // every other fill kind (solid color, gradient, no fill at all, or an opaque XRGB32 image)
    // falls straight through to the base paint() unchanged, drawing nothing extra.
    class ImageFillStyle : public ViewStyle {
    public:
        ImageFillStyle() = default;

        // Checkerboard square size, in device pixels - the same rough
        // ballpark image editors use.
        float checkerSize() const { return checkerSize_; }
        void setCheckerSize(float size) { checkerSize_ = size; }

        // Photoshop/GIMP-style light-gray/white pair by default - always
        // drawn fully opaque, regardless of this style's own opacity (see
        // paint()'s own comment): fading the image should reveal more of
        // the checkerboard, not fade the checkerboard itself away too.
        const Color& checkerColorA() const { return checkerColorA_; }
        void setCheckerColorA(const Color& color) { checkerColorA_ = color; }

        const Color& checkerColorB() const { return checkerColorB_; }
        void setCheckerColorB(const Color& color) { checkerColorB_ = color; }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    private:
        float checkerSize_ = 8.0f;
        Color checkerColorA_ = Color(0xd0d0d0u, false);
        Color checkerColorB_ = Color(0xffffffu, false);
    };

    // Base for a second family of styles alongside ViewStyle/ButtonStyle/
    // CheckBoxStyle above - instead of hand-drawing chrome with Blend2D,
    // these ask Windows itself to draw a real native "visual styles"
    // control via uxtheme.dll, so a themed View looks exactly like a real
    // Win32 control under whatever visual style is active.
    //
    // uxtheme's DrawThemeBackground() draws into a GDI HDC, not a
    // BLContext - paint() (defined in viewstyle.cpp) bridges the two via
    // the modern "buffered paint" pattern (BeginBufferedPaint/
    // DrawThemeBackground/GetBufferedPaintBits/EndBufferedPaint), which is
    // what correctly extracts a real per-pixel alpha channel for theme
    // parts that aren't fully opaque (a hover glow, a focus highlight,
    // ...) - a raw DrawThemeBackground into a plain memory DC would
    // silently drop that. GetBufferedPaintBits() hands back top-down,
    // premultiplied-alpha BGRA pixels - exactly BL_FORMAT_PRGB32, so no
    // conversion is needed before wrapping them in a BLImage and blitting
    // into ctx. opacity is deliberately NOT applied to that blit (unlike
    // ViewStyle::paint()'s fills) - Blend2D's blit_image() has no
    // set_fill_alpha()-equivalent global-alpha knob, and a native control
    // faded via alpha isn't an obviously-wanted look; out of scope for v1.
    //
    // A subclass names the theme "class" (themeClassName, e.g. L"BUTTON",
    // passed to the constructor) and which part/state to draw
    // (partId()/stateId(), pure virtual - each concrete widget knows its
    // own vssym32.h constants and how highlighted/its own state fields map
    // to them - see ThemedButtonStyle/ThemedCheckBoxStyle). The HTHEME
    // handle is opened lazily (needs a live HWND, only available once this
    // style is attached to a View with an already-initialize()'d RootView
    // - see View::rootView()/RootView::windowHandle()) and cached;
    // closeTheme() drops it so the next paint() reopens it (e.g. after a
    // WM_THEMECHANGED - not wired up automatically in v1).
    //
    // Non-copyable: owns a Win32 HTHEME handle.
    class ThemedViewStyle : public ViewStyle {
    public:
        explicit ThemedViewStyle(std::wstring themeClassName) : themeClassName_(std::move(themeClassName)) {}
        ~ThemedViewStyle() override;

        ThemedViewStyle(const ThemedViewStyle&) = delete;
        ThemedViewStyle& operator=(const ThemedViewStyle&) = delete;

        void closeTheme();

        void themeChanged() override {
            closeTheme();
            ViewStyle::themeChanged();
        }

        // Queries GetThemeBackgroundContentRect() for the real deflation
        // this theme part's chrome needs - but only if a theme is already
        // cached (see paint()'s comment); otherwise falls back to "no
        // deflation" (matches ViewStyle's own no-border default) rather
        // than guessing. A paint-free caller (e.g. Layout::arrange()
        // before this View has ever been painted) can therefore see a
        // too-generous clientBounds the very first time - resolves itself
        // once paint() has run once and cached the theme.
        Rect computeClientBounds(const Size& size) const override;

        // Queries GetThemePartSize() (TS_TRUE - the size the current
        // visual style actually draws this part/state at, not TS_MIN's
        // smallest-legible-size or TS_DRAW's needs-a-real-rect variant)
        // for partId()/stateId(false)'s own natural size - e.g.
        // ThemedTrackbarThumbStyle's real thumb dimensions, or
        // ThemedTrackbarTicksStyle's real strip thickness, instead of a
        // guessed fixed pixel constant. Same "only if a theme is already
        // cached" fallback computeClientBounds() above already has, for
        // the same reason - returns fallback unchanged if nothing has
        // painted this style through a live HWND yet (resolves itself
        // once paint() has run once).
        Size partSize(const Size& fallback) const;

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    protected:
        // Which vssym32.h part/state to draw - highlighted mirrors the
        // view's isHighlighted() at paint time, same as every other
        // paint() in this file.
        virtual int partId() const = 0;
        virtual int stateId(bool highlighted) const = 0;

        // Draws this part from the loaded ThemeData's colours (fill/edgeFill, border, text) for its exact state instead of asking
        // uxtheme - what makes an app's theme file win over Windows' own look. Covers push buttons, toolbar buttons, check boxes and
        // radio buttons; returns false (and paint() goes native) for any other part, or when no theme is loaded or it has no colours
        // for this part and state.
        virtual bool paintFromThemeData(BLContext& ctx, const Size& size, bool highlighted) const;

    private:
        std::wstring themeClassName_;
        mutable HTHEME theme_ = nullptr;
    };

    // ThemedViewStyle plus a native "push button" (BUTTON/BP_PUSHBUTTON).
    // pressed mirrors an explicit "mouse currently down on this view"
    // signal the caller has to track itself - this toolkit has no
    // built-in press-tracking (the same convention ButtonStyle's own
    // edge-swap-on-mouse-down demo already relies on); highlighted
    // (passed into paint()) already covers hover/focus.
    class ThemedButtonStyle : public ThemedViewStyle {
    public:
        ThemedButtonStyle() : ThemedViewStyle(L"BUTTON") {}

        bool pressed = false;
        bool enabled = true;
        bool defaulted = false;   // the window's default button (Control::isDefaultControl()): drawn emphasised until hovered or pressed


    protected:
        int partId() const override { return BP_PUSHBUTTON; }

        int stateId(bool highlighted) const override {
            if (!enabled) return PBS_DISABLED;
            if (pressed) return PBS_PRESSED;
            if (highlighted) return PBS_HOT;
            if (defaulted) return PBS_DEFAULTED;
            return PBS_NORMAL;
        }
    };

    // Experimental: a Fluent-style rounded-corner Button chrome, custom-
    // drawn with Blend2D instead of ThemedButtonStyle's native
    // DrawThemeBackground(BP_PUSHBUTTON) - confirmed live that the native
    // path still renders the classic square-cornered look even on
    // Windows 11 (DrawThemeBackground has no rounded-corner Win11 visual
    // data to draw; that's a WinUI3/XAML-only rendering, not something
    // classic UxTheme exposes to a raw Win32 app), so matching Fluent's
    // own 4px corner-radius convention for in-page controls (see
    // learn.microsoft.com/windows/apps/design/signature-experiences/
    // geometry) means not using DrawThemeBackground for this one at all.
    //
    // Deliberately a *subclass* of ThemedButtonStyle, not a ViewStyle
    // sibling - Button (controls.h) holds `buttonStyle_` as a concrete
    // `ThemedButtonStyle*` and reads `.pressed`/`.enabled`/`.font()`/
    // `.compositingOp()`/`.opacity()` off it directly, all inherited
    // unchanged here; only paint()/computeClientBounds() are overridden,
    // to a genuinely different rendering path rather than routing back
    // through ThemedViewStyle::paint()'s theme machinery at all - no
    // uxtheme calls happen for this style, ever.
    //
    // Opt-in only, today - `Button::Button()` still defaults to
    // `ThemedButtonStyle` (the native look); a caller previews this by
    // `button->setStyle(std::make_unique<FluentButtonStyle>())` after
    // construction. Not yet decided whether this becomes Button's new
    // default - a deliberate visual-philosophy departure from this
    // codebase's usual "look exactly like a native Win32 control"
    // approach elsewhere, worth seeing live before committing to it
    // more broadly.
    class FluentButtonStyle : public ThemedButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            // ViewStyle::computeClientBounds(), not ThemedViewStyle's own
            // override two levels up - that one queries
            // GetThemeBackgroundContentRect(), meaningless here since
            // paint() below never opens a theme at all. No native chrome
            // to deflate for - the 1px border below is thin enough that
            // text laid out at the full bounds still looks right.
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a native checkbox (BUTTON/BP_CHECKBOX).
    class ThemedCheckBoxStyle : public ThemedViewStyle {
    public:
        ThemedCheckBoxStyle() : ThemedViewStyle(L"BUTTON") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return BP_CHECKBOX; }

        int stateId(bool highlighted) const override {
            if (!enabled) return checked ? CBS_CHECKEDDISABLED : CBS_UNCHECKEDDISABLED;
            if (pressed) return checked ? CBS_CHECKEDPRESSED : CBS_UNCHECKEDPRESSED;
            if (highlighted) return checked ? CBS_CHECKEDHOT : CBS_UNCHECKEDHOT;
            return checked ? CBS_CHECKEDNORMAL : CBS_UNCHECKEDNORMAL;
        }
    };

    // Fluent-style checkbox glyph, custom-drawn instead of
    // ThemedCheckBoxStyle's native DrawThemeBackground(BP_CHECKBOX) - same
    // rationale/precedent as FluentButtonStyle above (classic UxTheme has
    // no Windows 11 visual data for this either). A subclass of
    // ThemedCheckBoxStyle, not a ViewStyle sibling, for the same reason
    // FluentButtonStyle is a ThemedButtonStyle subclass: Toggle
    // (controls.h) dynamic_casts style() to ThemedCheckBoxStyle* to push
    // checked/pressed/enabled into it (Toggle::updateStyleFields()) - this
    // stays a valid target for that cast unchanged, opted into via
    // `toggle->setStyle(std::make_unique<FluentCheckBoxStyle>())` after
    // construction (Toggle::rebuildStyle() still defaults to the native
    // ThemedCheckBoxStyle/ThemedRadioButtonStyle pair).
    //
    // Fills its whole given size (Toggle has no separate label - the
    // glyph View's own bounds *are* the whole control, same as a native
    // BP_CHECKBOX part), so a caller sizes the Toggle itself to whatever
    // glyph size they want rather than this style centering a fixed-size
    // glyph inside a larger box.
    class FluentCheckBoxStyle : public ThemedCheckBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a native radio button (BUTTON/BP_RADIOBUTTON) -
    // same field/state shape as ThemedCheckBoxStyle above, just a
    // different part.
    class ThemedRadioButtonStyle : public ThemedViewStyle {
    public:
        ThemedRadioButtonStyle() : ThemedViewStyle(L"BUTTON") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return BP_RADIOBUTTON; }

        int stateId(bool highlighted) const override {
            if (!enabled) return checked ? RBS_CHECKEDDISABLED : RBS_UNCHECKEDDISABLED;
            if (pressed) return checked ? RBS_CHECKEDPRESSED : RBS_UNCHECKEDPRESSED;
            if (highlighted) return checked ? RBS_CHECKEDHOT : RBS_UNCHECKEDHOT;
            return checked ? RBS_CHECKEDNORMAL : RBS_UNCHECKEDNORMAL;
        }
    };

    // Fluent-style radio glyph - same rationale/opt-in shape as
    // FluentCheckBoxStyle just above (a ThemedRadioButtonStyle subclass,
    // so Toggle's own dynamic_cast<ThemedRadioButtonStyle*> still finds
    // it), just a circle instead of a rounded square.
    class FluentRadioButtonStyle : public ThemedRadioButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a native group box frame (BUTTON/BP_GROUPBOX) -
    // typically drawn behind/around a set of related controls. The real
    // control also leaves a caption gap in the top border for a label,
    // which this style doesn't draw (same "chrome only, no text" split as
    // ButtonStyle not drawing a button's own label) -
    // GetThemeBackgroundContentRect() (via computeClientBounds(), see
    // ThemedViewStyle) already accounts for the frame's own border
    // thickness regardless.
    class ThemedGroupBoxStyle : public ThemedViewStyle {
    public:
        ThemedGroupBoxStyle() : ThemedViewStyle(L"BUTTON") {}

        bool enabled = true;


    protected:
        int partId() const override { return BP_GROUPBOX; }

        int stateId(bool /*highlighted*/) const override {
            return enabled ? GBS_NORMAL : GBS_DISABLED;
        }
    };

    // Fluent-style group box frame - custom-drawn instead of
    // ThemedGroupBoxStyle's native DrawThemeBackground(BP_GROUPBOX), same
    // ThemedGroupBoxStyle-subclass opt-in shape as every other Fluent*
    // style (GroupBox::handleStateChanged(), controls.cpp, dynamic_casts
    // style() to ThemedGroupBoxStyle&, which this still satisfies). A
    // plain rounded-rect stroke, no fill - a GroupBox is a grouping frame
    // around already-laid-out sibling content, not a clickable/elevated
    // surface, so unlike FluentCardStyle this has no background fill or
    // shadow of its own. GroupBox::paint()'s own caption backdrop/text
    // (controls.cpp) draws on top of this identically regardless of
    // which border style is active - see its own comment.
    class FluentGroupBoxStyle : public ThemedGroupBoxStyle {
    public:
        // Same "1px border is thin enough that content laid out at the
        // full bounds still looks right" call FluentButtonStyle's own
        // comment makes - a caller wanting real breathing room between
        // this frame and its own child content adds that via its own
        // Layout padding, the same way the bordered focus-scope panel in
        // examples/uiinputmanager1.cpp already does for an unrelated
        // bordered SubView.
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // A Fluent-style elevated "Card" surface - a plain rounded-rect panel
    // background/border for grouping in-page content, with a Card-level
    // drop shadow (ElevationLevel::Card above) on by default. Unlike
    // every other Fluent* style in this file, this one is a direct
    // ViewStyle subclass, not a Themed*Style subclass - there's no native
    // uxtheme part this replaces (no existing GroupBox/Card control class
    // in this codebase to stay cast-compatible with either, unlike
    // FluentButtonStyle/FluentCheckBoxStyle/etc. - see each of their own
    // comments). rectRadius()/elevation() are real, freely overridable
    // ViewStyle properties, set to sensible defaults by the constructor;
    // paint() is still overridden (rather than leaving background/border
    // painting to the inherited ViewStyle::paint()) purely so the
    // fill/border colors stay live UIColorManager::colorFor() lookups,
    // matching every other Fluent* style's own dark/light-mode-reactive
    // approach - ViewStyle::backgroundFill()/borderFill() only ever hold
    // a static snapshot color, which would go stale across a live theme
    // switch the way this codebase's other Fluent styles deliberately
    // don't.
    class FluentCardStyle : public ViewStyle {
    public:
        FluentCardStyle();

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a native toolbar button (TOOLBAR/TP_BUTTON) -
    // checked is a toggle-button state (e.g. a pressed-in "bold" button
    // in a formatting toolbar), independent of pressed (the transient
    // "mouse currently down on this button right now" state).
    class ThemedToolbarButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarButtonStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return TP_BUTTON; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TS_DISABLED;
            if (pressed) return TS_PRESSED;
            if (checked) return highlighted ? TS_HOTCHECKED : TS_CHECKED;
            if (highlighted) return TS_HOT;
            return TS_NORMAL;
        }
    };

    // Fluent-style toolbar/command-bar button - custom-drawn, no border
    // ever (matching Fluent's own flat command-bar convention - see
    // ToolbarButton::paint()'s own "a flat toolbar button shows no visible
    // border/fill at rest either way" comment, controls.cpp), just a
    // rounded-rect highlight fill that appears for hover/pressed/checked.
    // Same ThemedToolbarButtonStyle-subclass opt-in shape as
    // FluentButtonStyle/FluentCheckBoxStyle above (ToolbarButton::
    // updatePressedVisual() dynamic_casts style() to
    // ThemedToolbarButtonStyle&, which this still satisfies).
    class FluentToolbarButtonStyle : public ThemedToolbarButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a native toolbar drop-down button (TOOLBAR/
    // TP_DROPDOWNBUTTON) - the chrome for a button whose entire face opens
    // a dropdown (as opposed to a split button, below, where only part of
    // the face does). Every TOOLBARPARTS part shares one state enum
    // (TOOLBARSTYLESTATES) - same checked/pressed/enabled shape and
    // precedence as ThemedToolbarButtonStyle above, just a different part.
    class ThemedToolbarDropDownButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarDropDownButtonStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return TP_DROPDOWNBUTTON; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TS_DISABLED;
            if (pressed) return TS_PRESSED;
            if (checked) return highlighted ? TS_HOTCHECKED : TS_CHECKED;
            if (highlighted) return TS_HOT;
            return TS_NORMAL;
        }
    };

    // ThemedViewStyle plus the small dropdown-arrow glyph on a plain
    // drop-down button (TOOLBAR/TP_DROPDOWNBUTTONGLYPH) - a separate part
    // from TP_DROPDOWNBUTTON itself (same "chrome + glyph drawn as two
    // Views" division as ThemedHeaderItemStyle/ThemedHeaderSortArrowStyle) -
    // shares the same TOOLBARSTYLESTATES enum, so same fields/precedence.
    class ThemedToolbarDropDownButtonGlyphStyle : public ThemedViewStyle {
    public:
        ThemedToolbarDropDownButtonGlyphStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return TP_DROPDOWNBUTTONGLYPH; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TS_DISABLED;
            if (pressed) return TS_PRESSED;
            if (highlighted) return TS_HOT;
            return TS_NORMAL;
        }
    };

    // ThemedViewStyle plus a native toolbar split button's main face
    // (TOOLBAR/TP_SPLITBUTTON) - the clickable-on-its-own part; pair with
    // ThemedToolbarSplitButtonDropDownStyle below for the separate
    // dropdown-arrow part next to it (two Views side by side, same
    // division as the plain drop-down button's chrome/glyph split above).
    class ThemedToolbarSplitButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSplitButtonStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return TP_SPLITBUTTON; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TS_DISABLED;
            if (pressed) return TS_PRESSED;
            if (checked) return highlighted ? TS_HOTCHECKED : TS_CHECKED;
            if (highlighted) return TS_HOT;
            return TS_NORMAL;
        }
    };

    // ThemedViewStyle plus a native toolbar split button's own dropdown-
    // arrow part (TOOLBAR/TP_SPLITBUTTONDROPDOWN) - see
    // ThemedToolbarSplitButtonStyle above.
    class ThemedToolbarSplitButtonDropDownStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSplitButtonDropDownStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool checked = false;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return TP_SPLITBUTTONDROPDOWN; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TS_DISABLED;
            if (pressed) return TS_PRESSED;
            if (checked) return highlighted ? TS_HOTCHECKED : TS_CHECKED;
            if (highlighted) return TS_HOT;
            return TS_NORMAL;
        }
    };

    // ThemedViewStyle plus a toolbar separator (TOOLBAR/TP_SEPARATOR or
    // TP_SEPARATORVERT) - horizontal picks which of the two theme parts
    // (a vertical toolbar's separator is itself a horizontal line, and
    // vice versa - same orientation-picks-the-part shape as
    // ThemedTrackbarTrackStyle). A separator doesn't respond to
    // hot/pressed/disabled in practice even though it formally shares
    // TOOLBARSTYLESTATES with every other TOOLBAR part, so stateId()
    // ignores highlighted and always returns TS_NORMAL - same "hardcode
    // the one sensible value" shape as ThemedTabPaneStyle.
    class ThemedToolbarSeparatorStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSeparatorStyle() : ThemedViewStyle(L"TOOLBAR") {}

        bool horizontal = true;


    protected:
        int partId() const override { return horizontal ? TP_SEPARATOR : TP_SEPARATORVERT; }
        int stateId(bool /*highlighted*/) const override { return TS_NORMAL; }
    };

    // ThemedViewStyle plus a native status bar pane background (STATUS/
    // SP_PANE). This part has no state variants at all - stateId()
    // always returns 0 (same for ThemedRebarBandStyle below).
    //
    // Real, expected uxtheme behavior worth knowing if this ever looks
    // "wrong": DrawThemeBackground() draws SP_PANE as just a thin one-
    // sided divider line (typically only the right edge), not a full box
    // border - a real status bar's own background/edge already frames
    // the whole strip, and each individual pane only needs a divider
    // between itself and its neighbor. Shown as a single standalone View
    // (as in examples/layout1.cpp's sidebar demo) this reads as "only
    // has a border on one side" - that's correct/native, not a bug; it
    // looks like a normal status bar once multiple panes actually sit
    // side by side in a real strip.
    class ThemedStatusPaneStyle : public ThemedViewStyle {
    public:
        ThemedStatusPaneStyle() : ThemedViewStyle(L"STATUS") {}

    protected:
        int partId() const override { return SP_PANE; }
        int stateId(bool /*highlighted*/) const override { return 0; }
    };

    // ThemedViewStyle plus a native rebar band background (REBAR/
    // RP_BAND) - no state variants either, see ThemedStatusPaneStyle
    // above (same reasoning, same no-fields/no-serialization-override
    // shape).
    class ThemedRebarBandStyle : public ThemedViewStyle {
    public:
        ThemedRebarBandStyle() : ThemedViewStyle(L"REBAR") {}

    protected:
        int partId() const override { return RP_BAND; }
        int stateId(bool /*highlighted*/) const override { return 0; }
    };

    // ThemedViewStyle plus a rebar/toolbar overflow chevron (REBAR/
    // RP_CHEVRON or RP_CHEVRONVERT) - the "»" button that appears when a
    // toolbar's items don't all fit and opens a dropdown of the
    // overflowed ones. horizontal picks the part (same orientation-picks-
    // the-part shape as ThemedTrackbarTrackStyle/ThemedToolbarSeparatorStyle).
    // CHEVRONSTATES/CHEVRONVERTSTATES have no disabled variant (a chevron
    // that isn't needed just isn't shown at all, rather than shown
    // disabled), so there's no enabled field here, unlike the toolbar
    // button styles above.
    class ThemedRebarChevronStyle : public ThemedViewStyle {
    public:
        ThemedRebarChevronStyle() : ThemedViewStyle(L"REBAR") {}

        bool horizontal = true;
        bool pressed = false;


    protected:
        int partId() const override { return horizontal ? RP_CHEVRON : RP_CHEVRONVERT; }

        int stateId(bool highlighted) const override {
            if (horizontal) {
                if (pressed) return CHEVS_PRESSED;
                if (highlighted) return CHEVS_HOT;
                return CHEVS_NORMAL;
            }
            if (pressed) return CHEVSV_PRESSED;
            if (highlighted) return CHEVSV_HOT;
            return CHEVSV_NORMAL;
        }
    };

    // ThemedViewStyle plus a native tooltip balloon background (TOOLTIP/
    // TTP_STANDARD). linked selects the "this tooltip is itself
    // clickable" visual (TTSS_LINK) - most tooltips just want the
    // default (false, TTSS_NORMAL).
    class ThemedTooltipStyle : public ThemedViewStyle {
    public:
        ThemedTooltipStyle() : ThemedViewStyle(L"TOOLTIP") {}

        bool linked = false;


    protected:
        int partId() const override { return TTP_STANDARD; }
        int stateId(bool /*highlighted*/) const override { return linked ? TTSS_LINK : TTSS_NORMAL; }
    };

    // ThemedViewStyle plus one native spin-button arrow (SPIN/SPNP_UP or
    // SPNP_DOWN). Up and down are two entirely separate theme parts, not
    // a state variant of a single part the way pressed/highlighted are -
    // which one this style draws is its own field (isUpButton) rather
    // than derived from anything else. A real up/down spinner control
    // pairs two Views, one of each.
    class ThemedSpinButtonStyle : public ThemedViewStyle {
    public:
        ThemedSpinButtonStyle() : ThemedViewStyle(L"SPIN") {}

        bool isUpButton = true;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return isUpButton ? SPNP_UP : SPNP_DOWN; }

        int stateId(bool highlighted) const override {
            if (isUpButton) {
                if (!enabled) return UPS_DISABLED;
                if (pressed) return UPS_PRESSED;
                if (highlighted) return UPS_HOT;
                return UPS_NORMAL;
            }
            if (!enabled) return DNS_DISABLED;
            if (pressed) return DNS_PRESSED;
            if (highlighted) return DNS_HOT;
            return DNS_NORMAL;
        }
    };

    // ThemedViewStyle plus a native edit control's background/border
    // chrome (EDIT/EP_EDITTEXT) - the text itself isn't drawn by this
    // style (same "chrome only" split ButtonStyle/ThemedButtonStyle
    // already have from a button's own label - see LabelStyle for actual
    // text drawing); pair with a client/subview that draws its own text
    // into getClientBounds().
    class ThemedEditStyle : public ThemedViewStyle {
    public:
        ThemedEditStyle() : ThemedViewStyle(L"EDIT") {}

        // A code editor's own colors. Each is off (Color::null()) by default: the native edit chrome, the theme's
        // selection highlight, the faint current-line tint and the muted line numbers.
        // codeBackground fills the whole control in place of the native chrome.
        const Color& codeBackground() const { return codeBackground_; }
        void setCodeBackground(const Color& color) { codeBackground_ = color; }
        const Color& selectionColor() const { return selectionColor_; }
        void setSelectionColor(const Color& color) { selectionColor_ = color; }
        const Color& currentLineColor() const { return currentLineColor_; }
        void setCurrentLineColor(const Color& color) { currentLineColor_ = color; }
        // The gutter's numbers (TextFoldingControl); its background follows codeBackground.
        const Color& lineNumberColor() const { return lineNumberColor_; }
        void setLineNumberColor(const Color& color) { lineNumberColor_ = color; }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

        bool focused = false;
        bool readOnly = false;
        bool enabled = true;

        // Deliberately does NOT override paintFocusRing() - an earlier
        // version of this class did, on the assumption that stateId()'s
        // own ETS_FOCUSED (above) would draw a visibly distinct native
        // border once focused is true, making the generic dashed ring
        // redundant. Confirmed live to be wrong: on at least one real
        // Windows install/theme, ETS_FOCUSED renders pixel-identical to
        // ETS_NORMAL for EP_EDITTEXT - the only real difference a focused
        // TextField/TextControl had was the blinking caret itself (see
        // TextController::drawCaret(), controls.cpp), easy to miss and
        // not present at all for ListView/TreeView/DropDownList (no
        // caret there). So this now falls through to ViewStyle's own
        // default ring like every other control - see
        // TextController::handleGotFocus()/handleLostFocus() (controls.cpp)
        // and ListView/TreeView/DropDownList's own handleGotFocus()/
        // handleLostFocus() for what keeps `focused` above in sync with
        // real keyboard focus regardless.

    protected:
        int partId() const override { return EP_EDITTEXT; }
        // Fills with codeBackground() when it is set; false (nothing drawn) otherwise.
        bool paintCodeBackground(BLContext& ctx, const Size& size, Rect& clientBounds) const;

        int stateId(bool highlighted) const override {
            if (!enabled) return ETS_DISABLED;
            if (readOnly) return ETS_READONLY;
            if (focused) return ETS_FOCUSED;
            if (highlighted) return ETS_HOT;
            return ETS_NORMAL;
        }

    private:
        Color codeBackground_ = Color::null();
        Color selectionColor_ = Color::null();
        Color currentLineColor_ = Color::null();
        Color lineNumberColor_ = Color::null();
    };

    // Fluent-style text field chrome - custom-drawn instead of
    // ThemedEditStyle's native DrawThemeBackground(EP_EDITTEXT), same
    // ThemedEditStyle-subclass opt-in shape as the other Fluent* styles
    // above (TextField/TextControl dynamic_cast style() to
    // ThemedEditStyle* - TextController::handleGotFocus()/
    // handleLostFocus(), controls.cpp - which this still satisfies).
    // Rounded border, plus WinUI TextBox's own distinctive visual
    // signature: a plain 1px border at rest that becomes a thicker,
    // accent-colored underline along just the bottom edge once focused
    // (see paint()'s own definition, viewstyle.cpp, for why this stays
    // additive rather than replacing ViewStyle::postPaint()'s generic
    // ring - unlike the native EP_EDITTEXT part, ETS_FOCUSED here would
    // be trivially distinguishable from ETS_NORMAL, but the ring stays on
    // anyway for consistency with every other Fluent* style, none of
    // which suppress it either).
    class FluentEditStyle : public ThemedEditStyle {
    public:
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // --- Batch 2 --------------------------------------------------------
    // ThemedViewStyle only ever draws chrome (a rect at a given part/
    // state) - it never handles input or real widget logic (same
    // division of labor ButtonStyle already has: clicks are the View's
    // job, not the style's). Everything below fits that shape once an
    // extra field picks which theme part to use (same trick
    // ThemedSpinButtonStyle's isUpButton already established) - real
    // interactive behavior (scrolling, dragging a thumb, selecting a
    // tab) is still out of scope, same as everywhere else in this file.

    // ThemedViewStyle plus one native ListView row background (LISTVIEW/
    // LVP_LISTITEM). "Explorer::ListView" - not the plain "LISTVIEW"
    // class - is deliberate: OpenThemeData()'s pszClassList parameter
    // accepts an "AppName::ClassName" form, and "Explorer::ListView" is
    // Microsoft's own documented way to get the modern Explorer-style
    // selection highlight (the blue/accent rectangle real Windows file
    // lists show) for a custom-drawn list row - the plain "LISTVIEW"
    // class renders LISS_SELECTED nearly indistinguishable from
    // LISS_NORMAL on current Windows, a real, confirmed-live gap (a
    // ListView, controls.h, whose rows painted fine but never visibly
    // highlighted when selected).
    class ThemedListItemStyle : public ThemedViewStyle {
    public:
        ThemedListItemStyle() : ThemedViewStyle(L"Explorer::ListView") {}

        bool selected = false;
        bool enabled = true;


    protected:
        int partId() const override { return LVP_LISTITEM; }

        int stateId(bool highlighted) const override {
            if (!enabled) return LISS_DISABLED;
            if (selected) return highlighted ? LISS_HOTSELECTED : LISS_SELECTED;
            if (highlighted) return LISS_HOT;
            return LISS_NORMAL;
        }
    };

    // ThemedViewStyle plus one native list/tree column header item
    // (HEADER/HP_HEADERITEM). sorted selects the "this column is the
    // current sort column" visual (HIS_SORTED*) - pair with
    // ThemedHeaderSortArrowStyle below for the actual up/down arrow
    // glyph, drawn as a separate small View over/inside this one (real
    // header controls draw the two separately too).
    class ThemedHeaderItemStyle : public ThemedViewStyle {
    public:
        ThemedHeaderItemStyle() : ThemedViewStyle(L"HEADER") {}

        bool pressed = false;
        bool sorted = false;


    protected:
        int partId() const override { return HP_HEADERITEM; }

        int stateId(bool highlighted) const override {
            if (pressed) return sorted ? HIS_SORTEDPRESSED : HIS_PRESSED;
            if (highlighted) return sorted ? HIS_SORTEDHOT : HIS_HOT;
            return sorted ? HIS_SORTEDNORMAL : HIS_NORMAL;
        }
    };

    // ThemedViewStyle plus the small sort-direction arrow glyph a header
    // item shows for whichever column is currently sorted (HEADER/
    // HP_HEADERSORTARROW) - no hot/pressed/normal state variants exist
    // for this part at all (just which way the arrow points), so
    // stateId() ignores highlighted, same as ThemedStatusPaneStyle/
    // ThemedRebarBandStyle ignoring it entirely (those have no state
    // variants either; this one has exactly two, selected by
    // sortedAscending rather than by highlighted).
    class ThemedHeaderSortArrowStyle : public ThemedViewStyle {
    public:
        ThemedHeaderSortArrowStyle() : ThemedViewStyle(L"HEADER") {}

        bool sortedAscending = true;


    protected:
        int partId() const override { return HP_HEADERSORTARROW; }

        int stateId(bool /*highlighted*/) const override {
            return sortedAscending ? HSAS_SORTEDUP : HSAS_SORTEDDOWN;
        }
    };

    // ThemedViewStyle plus one native TreeView row background (TREEVIEW/
    // TVP_TREEITEM) - same field/state shape as ThemedListItemStyle
    // above, just a different theme class/part. "Explorer::TreeView" for
    // the same reason ThemedListItemStyle uses "Explorer::ListView" - see
    // its own doc comment.
    class ThemedTreeItemStyle : public ThemedViewStyle {
    public:
        ThemedTreeItemStyle() : ThemedViewStyle(L"Explorer::TreeView") {}

        bool selected = false;
        bool enabled = true;


    protected:
        int partId() const override { return TVP_TREEITEM; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TREIS_DISABLED;
            if (selected) return highlighted ? TREIS_HOTSELECTED : TREIS_SELECTED;
            if (highlighted) return TREIS_HOT;
            return TREIS_NORMAL;
        }
    };

    // ThemedViewStyle plus a TreeView item's expand/collapse "+/-" glyph
    // (TREEVIEW/TVP_GLYPH) - expanded (open vs. closed) is the real state
    // (GLPS_OPENED/GLPS_CLOSED). uxtheme also defines a wholly separate
    // TVP_HOTGLYPH *part* (not a state of TVP_GLYPH) for a "hot"
    // appearance, but ThemedViewStyle::paint() only ever calls partId()
    // with no arguments at all (only stateId() receives highlighted -
    // see viewstyle.cpp) - there's no highlighted-dependent part
    // selection available without changing that base-class signature,
    // which would ripple through every other Themed*Style in this file.
    // Deliberately left as a known trim rather than doing that: this
    // style just never shows the separate hot-glyph look, same "keep it
    // simple" scope-trim as ThemedTabItemStyle's top-aligned-only choice
    // and ThemedTrackbarThumbStyle's plain-shape-only choice elsewhere in
    // this file.
    class ThemedTreeGlyphStyle : public ThemedViewStyle {
    public:
        ThemedTreeGlyphStyle() : ThemedViewStyle(L"TREEVIEW") {}

        bool expanded = false;


    protected:
        int partId() const override { return TVP_GLYPH; }

        int stateId(bool /*highlighted*/) const override {
            return expanded ? GLPS_OPENED : GLPS_CLOSED;
        }
    };

    // ThemedViewStyle plus one native tab strip item (TAB/TABP_TABITEM or
    // TABP_TOPTABITEM, each with its own LEFTEDGE/RIGHTEDGE/BOTHEDGE
    // siblings - 8 parts total). Two independent selectors:
    //   - alignment picks which theme-part *group* - verified against the
    //     real SDK header rather than assumed: uxtheme only has a
    //     dedicated look for a tab strip along the *top* of its content
    //     (TABP_TOPTABITEM*); Bottom/Left/Right all render through the
    //     same plain TABP_TABITEM* group Windows itself uses for
    //     "anywhere but the top" - there's no separate per-edge rendering
    //     beyond that top/not-top split in the real theme data.
    //   - position picks which of the four parts *within* that group (a
    //     tab strip's outer items get rounded outer corners the middle
    //     ones don't).
    // All 8 resulting parts' state enums (TABITEMSTATES/TOPTABITEMSTATES/
    // TABITEMLEFTEDGESTATES/TOPTABITEMLEFTEDGESTATES/...) share the exact
    // same numeric values, so stateId() below doesn't need to switch on
    // either alignment or position at all, just partId() does.
    class ThemedTabItemStyle : public ThemedViewStyle {
    public:
        enum class Position {
            Middle,  // has neighbors on both sides
            Left,    // leftmost of the strip
            Right,   // rightmost of the strip
            Only     // the only tab in the strip
        };

        // Which edge of the tab *control* the whole strip sits along -
        // see the class comment for why only Top gets its own theme-part
        // group; Bottom/Left/Right all map to the same plain parts.
        enum class TabAlignment {
            Top,
            Bottom,
            Left,
            Right
        };

        ThemedTabItemStyle() : ThemedViewStyle(L"TAB") {}

        TabAlignment alignment = TabAlignment::Top;
        Position position = Position::Middle;
        bool selected = false;
        bool enabled = true;


    protected:
        int partId() const override {
            if (alignment == TabAlignment::Top) {
                switch (position) {
                    case Position::Left: return TABP_TOPTABITEMLEFTEDGE;
                    case Position::Right: return TABP_TOPTABITEMRIGHTEDGE;
                    case Position::Only: return TABP_TOPTABITEMBOTHEDGE;
                    case Position::Middle: default: return TABP_TOPTABITEM;
                }
            }
            switch (position) {
                case Position::Left: return TABP_TABITEMLEFTEDGE;
                case Position::Right: return TABP_TABITEMRIGHTEDGE;
                case Position::Only: return TABP_TABITEMBOTHEDGE;
                case Position::Middle: default: return TABP_TABITEM;
            }
        }

        int stateId(bool highlighted) const override {
            if (!enabled) return TIS_DISABLED;
            if (selected) return TIS_SELECTED;
            if (highlighted) return TIS_HOT;
            return TIS_NORMAL;
        }
    };

    // ThemedViewStyle plus a tab control's content pane background (TAB/
    // TABP_PANE) - no state variants, no extra fields, same
    // no-serialization-override shape as ThemedStatusPaneStyle/
    // ThemedRebarBandStyle.
    class ThemedTabPaneStyle : public ThemedViewStyle {
    public:
        ThemedTabPaneStyle() : ThemedViewStyle(L"TAB") {}

    protected:
        int partId() const override { return TABP_PANE; }
        int stateId(bool /*highlighted*/) const override { return 0; }
    };

    // Fluent tab strip item, painted from the role colors: a hover/pressed state layer and, on the selected tab, an
    // accent bar along the edge that faces the content. position is ignored (no rounded outer corners).
    // Opt in with TabControl::useFluentStyle().
    class FluentTabItemStyle : public ThemedTabItemStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // The pane behind a Fluent tab control: a flat window-background fill.
    class FluentTabPaneStyle : public ThemedTabPaneStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a trackbar/slider's track groove (TRACKBAR/
    // TKP_TRACK or TKP_TRACKVERT) - horizontal/vertical are two entirely
    // separate theme parts (same "orientation picks the part" shape as
    // ThemedTrackbarThumbStyle below); neither has any real state
    // variants (TRACKSTATES/TRACKVERTSTATES each define only *_NORMAL),
    // so stateId() ignores highlighted and just returns the one defined
    // "normal" value for whichever orientation.
    class ThemedTrackbarTrackStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarTrackStyle() : ThemedViewStyle(L"TRACKBAR") {}

        bool horizontal = true;


    protected:
        int partId() const override { return horizontal ? TKP_TRACK : TKP_TRACKVERT; }
        int stateId(bool /*highlighted*/) const override { return horizontal ? TRS_NORMAL : TRVS_NORMAL; }
    };

    // Fluent-style slider groove - custom-drawn instead of
    // ThemedTrackbarTrackStyle's native DrawThemeBackground(TKP_TRACK),
    // same ThemedTrackbarTrackStyle-subclass opt-in shape as every other
    // Fluent* style (Slider::setHorizontal(), controls.cpp, dynamic_casts
    // style() to ThemedTrackbarTrackStyle&, which this still satisfies).
    // A thin rounded "pill" groove - no filled/unfilled split, same scope
    // as the native part it replaces (the real *value*-driven fill this
    // codebase's architecture has no concept of yet - Slider only ever
    // positions a separate thumb child along an otherwise-uniform groove;
    // adding a filled portion would need real new plumbing, out of scope
    // here).
    class FluentTrackbarTrackStyle : public ThemedTrackbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a trackbar/slider's draggable thumb (TRACKBAR/
    // TKP_THUMB or TKP_THUMBVERT) - only the plain horizontal/vertical
    // thumb shapes are supported (uxtheme also has THUMBTOP/THUMBBOTTOM/
    // THUMBLEFT/THUMBRIGHT variants for a trackbar with tick marks only
    // on one side - out of scope, same trim as ThemedTabItemStyle's
    // top-aligned-only choice above). Positioning the thumb along the
    // track (the actual "value") is the caller's job via ordinary
    // bounds/Layout, same as everywhere else - this only draws the
    // thumb's own chrome wherever it's placed.
    class ThemedTrackbarThumbStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarThumbStyle() : ThemedViewStyle(L"TRACKBAR") {}

        bool horizontal = true;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return horizontal ? TKP_THUMB : TKP_THUMBVERT; }

        int stateId(bool highlighted) const override {
            if (!enabled) return TUS_DISABLED;
            if (pressed) return TUS_PRESSED;
            if (highlighted) return TUS_HOT;
            return TUS_NORMAL;
        }
    };

    // Fluent-style slider thumb - a filled circle (WinUI's own look: a
    // solid accent-colored disc, not an outlined/donut shape like
    // FluentRadioButtonStyle's checked glyph - the thumb has no
    // "unchecked" state to distinguish from). Same ThemedTrackbarThumbStyle-
    // subclass opt-in shape as FluentTrackbarTrackStyle above. Inherits
    // partSize() unchanged (ThemedViewStyle, viewstyle.cpp) - Slider::
    // resolvedThumbSize() (controls.cpp) still queries the *native*
    // TKP_THUMB/TKP_THUMBVERT part's natural size for layout even when
    // this style is opted into, which is a perfectly reasonable resting
    // footprint for a custom-drawn circle too, and keeps this from
    // needing its own hardcoded size that could drift from real DPI/
    // theme-driven scaling.
    class FluentTrackbarThumbStyle : public ThemedTrackbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a trackbar/slider's tick marks (TRACKBAR/
    // TKP_TICS or TKP_TICSVERT) - same "orientation picks the part" shape
    // as ThemedTrackbarTrackStyle/ThemedTrackbarThumbStyle above, and
    // like ThemedTrackbarTrackStyle, neither part has any real state
    // variants (TICSSTATES/TICSVERTSTATES each define only *_NORMAL), so
    // stateId() ignores highlighted. uxtheme draws the *whole* row/column
    // of tick marks as one part (there's no per-tick theme part, and no
    // tickCount/spacing this style tracks) - positioning this style's own
    // bounds alongside the track (typically a thin strip the track's full
    // length) is the caller's job via ordinary bounds/Layout, same as
    // ThemedTrackbarThumbStyle's thumb positioning.
    class ThemedTrackbarTicksStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarTicksStyle() : ThemedViewStyle(L"TRACKBAR") {}

        bool horizontal = true;

        // Number of tick *intervals* to draw (tickCount+1 marks, including
        // both ends) - Slider keeps this in sync with its own range/step
        // (see Slider::updateTickCount(), controls.cpp). 0 draws nothing.
        int tickCount = 10;


        // TKP_TICS/TKP_TICSVERT's own theme asset draws as a flat,
        // featureless fill in current Windows visual styles - real
        // trackbar tick *marks* are drawn by comctl32's own non-themed
        // control code, not by uxtheme (confirmed empirically: sampling
        // DrawThemeBackground's output pixels for this part showed zero
        // variation across the whole strip - a solid color, no lines).
        // This draws the actual tick lines itself with Blend2D on top of
        // that (harmless, still-themed) background fill.
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    protected:
        int partId() const override { return horizontal ? TKP_TICS : TKP_TICSVERT; }
        int stateId(bool /*highlighted*/) const override { return horizontal ? TSS_NORMAL : TSVS_NORMAL; }
    };

    // ThemedViewStyle plus a progress bar's track/background (PROGRESS/
    // PP_BAR or PP_BARVERT) - horizontal/vertical are two entirely
    // separate theme parts (same "orientation picks the part" shape as
    // ThemedTrackbarTrackStyle above). Unlike PP_TRANSPARENTBAR/
    // PP_TRANSPARENTBARVERT (a different, out-of-scope part with its own
    // TRANSPARENTBARSTATES: PBBS_NORMAL/PBBS_PARTIAL), the plain PP_BAR/
    // PP_BARVERT parts this class uses have no state enum in the real
    // theme data at all, so stateId() always returns 0 - same shape as
    // ThemedTabPaneStyle.
    class ThemedProgressBarTrackStyle : public ThemedViewStyle {
    public:
        ThemedProgressBarTrackStyle() : ThemedViewStyle(L"PROGRESS") {}

        bool horizontal = true;


    protected:
        int partId() const override { return horizontal ? PP_BAR : PP_BARVERT; }
        int stateId(bool /*highlighted*/) const override { return 0; }
    };

    // Fluent-style progress bar track - custom-drawn instead of
    // ThemedProgressBarTrackStyle's native DrawThemeBackground(PP_BAR),
    // same subclass opt-in shape as every other Fluent* style (Progress::
    // setHorizontal(), controls.cpp, dynamic_casts style() to
    // ThemedProgressBarTrackStyle&, which this still satisfies). A fully-
    // rounded "pill" bar (Fluent's own ProgressBar shape), muted so the
    // FluentProgressBarFillStyle fill (below) reads clearly on top of it.
    class FluentProgressBarTrackStyle : public ThemedProgressBarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a progress bar's fill (PROGRESS/PP_FILL or
    // PP_FILLVERT). How much of the bar is filled isn't a field here -
    // that's the caller's job via ordinary bounds/Layout (a narrower
    // SubView than the track, same as ThemedTrackbarThumbStyle's thumb
    // positioning). What this tracks instead is the fill's *state* - maps
    // to FILLSTATES/FILLVERTSTATES' PBFS_NORMAL/ERROR/PAUSED, the same
    // green/red/yellow coloring a real Win32 progress bar control shows
    // for PBM_SETSTATE(PBST_NORMAL/PBST_ERROR/PBST_PAUSED). highlighted
    // has no effect here, unlike most other Themed*Style classes - a
    // progress bar isn't interactive, so stateId() ignores it. Two things
    // deliberately out of scope, same "no real animation logic" trim as
    // ThemedSpinButtonStyle: PBFS_PARTIAL (an indeterminate-marquee-only
    // state), and the animated PP_PULSEOVERLAY/PP_MOVEOVERLAY parts
    // (marquee mode itself, which needs a timer to look right).
    class ThemedProgressBarFillStyle : public ThemedViewStyle {
    public:
        enum class FillState {
            Normal,
            Error,
            Paused
        };

        ThemedProgressBarFillStyle() : ThemedViewStyle(L"PROGRESS") {}

        bool horizontal = true;
        FillState state = FillState::Normal;


    protected:
        int partId() const override { return horizontal ? PP_FILL : PP_FILLVERT; }

        int stateId(bool /*highlighted*/) const override {
            if (horizontal) {
                switch (state) {
                    case FillState::Error: return PBFS_ERROR;
                    case FillState::Paused: return PBFS_PAUSED;
                    case FillState::Normal: default: return PBFS_NORMAL;
                }
            }
            switch (state) {
                case FillState::Error: return PBFVS_ERROR;
                case FillState::Paused: return PBFVS_PAUSED;
                case FillState::Normal: default: return PBFVS_NORMAL;
            }
        }
    };

    // Fluent-style progress bar fill - same rounded "pill" shape as
    // FluentProgressBarTrackStyle above, colored by `state` (accent for
    // Normal, matching Fluent's own severe-red/caution-amber for Error/
    // Paused - there's no UIColorRole for either, unlike Normal's
    // HighlightBackground, so these two are fixed colors rather than a
    // theme-reactive lookup, same trim ThemedProgressBarFillStyle's own
    // class comment already accepts for marquee/PBFS_PARTIAL).
    class FluentProgressBarFillStyle : public ThemedProgressBarFillStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }

        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus a scrollbar's draggable thumb (SCROLLBAR/
    // SBP_THUMBBTNHORZ or SBP_THUMBBTNVERT) - same shape as
    // ThemedTrackbarThumbStyle above, different theme class/parts.
    class ThemedScrollbarThumbStyle : public ThemedViewStyle {
    public:
        ThemedScrollbarThumbStyle() : ThemedViewStyle(L"SCROLLBAR") {}

        bool horizontal = true;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return horizontal ? SBP_THUMBBTNHORZ : SBP_THUMBBTNVERT; }

        int stateId(bool highlighted) const override {
            if (!enabled) return SCRBS_DISABLED;
            if (pressed) return SCRBS_PRESSED;
            if (highlighted) return SCRBS_HOT;
            return SCRBS_NORMAL;
        }
    };

    // ThemedViewStyle plus a scrollbar's directional arrow button
    // (SCROLLBAR/SBP_ARROWBTN - a single part covering all four
    // directions; which one is a *state* here, not a separate part,
    // unlike everything else oriented in this file) - direction picks
    // one of four NORMAL/HOT/PRESSED/DISABLED state blocks
    // (ARROWBTNSTATES), each exactly 4 states apart in the same order,
    // so stateId() computes an offset from each direction's own *NORMAL
    // constant rather than a long per-direction/per-state switch.
    class ThemedScrollbarArrowStyle : public ThemedViewStyle {
    public:
        enum class Direction { Up, Down, Left, Right };

        ThemedScrollbarArrowStyle() : ThemedViewStyle(L"SCROLLBAR") {}

        Direction direction = Direction::Up;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override { return SBP_ARROWBTN; }

        int stateId(bool highlighted) const override {
            int normalState;
            switch (direction) {
                case Direction::Down: normalState = ABS_DOWNNORMAL; break;
                case Direction::Left: normalState = ABS_LEFTNORMAL; break;
                case Direction::Right: normalState = ABS_RIGHTNORMAL; break;
                case Direction::Up: default: normalState = ABS_UPNORMAL; break;
            }
            if (!enabled) return normalState + 3;   // *_DISABLED
            if (pressed) return normalState + 2;    // *_PRESSED
            if (highlighted) return normalState + 1;  // *_HOT
            return normalState;
        }
    };

    // ThemedViewStyle plus a scrollbar's track (the groove a thumb slides
    // along, SCROLLBAR/SBP_*TRACK*) - both orientation (horizontal(Vert)
    // and which side of the thumb (lower/upper, i.e. before/after it)
    // pick between four separate theme parts.
    class ThemedScrollbarTrackStyle : public ThemedViewStyle {
    public:
        enum class Position { Lower, Upper };

        ThemedScrollbarTrackStyle() : ThemedViewStyle(L"SCROLLBAR") {}

        bool horizontal = true;
        Position position = Position::Lower;
        bool pressed = false;
        bool enabled = true;


    protected:
        int partId() const override {
            if (horizontal) {
                return position == Position::Lower ? SBP_LOWERTRACKHORZ : SBP_UPPERTRACKHORZ;
            }
            return position == Position::Lower ? SBP_LOWERTRACKVERT : SBP_UPPERTRACKVERT;
        }

        int stateId(bool highlighted) const override {
            if (!enabled) return SCRBS_DISABLED;
            if (pressed) return SCRBS_PRESSED;
            if (highlighted) return SCRBS_HOT;
            return SCRBS_NORMAL;
        }
    };

    // Fluent scrollbar parts, painted from the role colors (no uxtheme bitmaps), so a host palette reaches them.
    // Subclasses of the Themed parts so ScrollBar can hold either; opt in with ScrollBar::useFluentStyle().
    // Track: transparent, the parent shows through.
    class FluentScrollbarTrackStyle : public ThemedScrollbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Thumb: a slim pill, stronger when hot or pressed.
    class FluentScrollbarThumbStyle : public ThemedScrollbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Arrow: a chevron, with a state-layer square behind it when hot or pressed.
    class FluentScrollbarArrowStyle : public ThemedScrollbarArrowStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // ThemedViewStyle plus one top-level menu-bar entry's own chrome
    // (MENU/MENU_BARITEM) - used by MenuBar's own SubView-tree menu bar
    // (menus.h) instead of a native Win32 HMENU bar, whose row height is
    // fixed by system metrics and can't be resized (confirmed live -
    // WM_MEASUREITEM's itemHeight is silently ignored for a window's own
    // top-level bar entries, unlike a dropdown/popup item). Same
    // pressed/enabled shape and disabled>pressed>hot>normal precedence as
    // ThemedButtonStyle - verified against the real SDK header
    // (vsstyle.h's BARITEMSTATES) rather than trusting memory, same
    // practice as every other batch in this file.
    class ThemedMenuBarItemStyle : public ThemedViewStyle {
    public:
        ThemedMenuBarItemStyle() : ThemedViewStyle(L"MENU") {}

        bool pressed = false;
        bool enabled = true;

        // Hot/pressed highlight geometry - see paint()'s own comment
        // (viewstyle.cpp) for why this is hand-drawn instead of relying
        // on DrawThemeBackground's plain square MBI_HOT/MBI_PUSHED fill.
        float highlightInset = 2.0f;
        float highlightCornerRadius = 4.0f;


        // Overrides the base ThemedViewStyle::paint() entirely (no native
        // DrawThemeBackground call at all for this style) - see its own
        // doc comment in viewstyle.cpp.
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;

    protected:
        int partId() const override { return MENU_BARITEM; }

        int stateId(bool highlighted) const override {
            if (!enabled) return MBI_DISABLED;
            if (pressed) return MBI_PUSHED;
            if (highlighted) return MBI_HOT;
            return MBI_NORMAL;
        }
    };

    // ThemedViewStyle plus the menu bar row's own background strip
    // (MENU/MENU_BARBACKGROUND) - no real state to track (this toolkit
    // has no "inactive window" concept modeled anywhere), so stateId()
    // just hardcodes MB_ACTIVE - same "one sensible fixed value" shape as
    // ThemedTabPaneStyle/ThemedStatusPaneStyle.
    class ThemedMenuBarBackgroundStyle : public ThemedViewStyle {
    public:
        ThemedMenuBarBackgroundStyle() : ThemedViewStyle(L"MENU") {}

        // Always the full rect - overrides ThemedViewStyle's own
        // computeClientBounds() rather than inheriting it. That base
        // version is deliberately paint-order-dependent (returns the full
        // rect until this style's HTHEME is cached by a first real
        // paint(), then GetThemeBackgroundContentRect()'s real deflation
        // from then on - see its own comment) - fine for a leaf control,
        // but MenuBar (menus.h) is a container that arranges its own
        // button children via FlexLayout using getClientBounds(), so that
        // shift-after-first-paint was visible as the whole bar's buttons
        // (and their text) getting a few pixels shorter after any relayout
        // following the first paint (e.g. a window resize) - reported and
        // confirmed live. MENU_BARBACKGROUND is a pure background fill,
        // not a bordered content container in the first place, so there's
        // no real content-rect deflation worth deferring to here anyway.
        Rect computeClientBounds(const Size& size) const override {
            return Rect(0.0f, 0.0f, size.width, size.height);
        }

    protected:
        int partId() const override { return MENU_BARBACKGROUND; }
        int stateId(bool /*highlighted*/) const override { return MB_ACTIVE; }
    };

}
