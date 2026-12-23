// The Apple Themed* styles: the macOS look (Big Sur and later: flat, rounded, hairline borders, system blue accent), drawn with
// Blend2D from UIColorManager's roles. The Windows ones ask uxtheme for the real native control; there is no such thing to
// ask here, so this is the next best: the same proportions, radii and colours as AppKit's controls.
// TODO(macport): iOS variants (switches, larger hit areas); the real NSAppearance colours; the accent colour from the system.
#include "newui/themedstyles.h"
#include "newui/color.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cmath>

namespace newui {

    namespace {

        bool dark() { return UIColorManager::isDarkMode(); }

        Color accent() { return UIColorManager::colorFor(UIColorRole::HighlightBackground); }

        Color withAlpha(const Color& c, float a) { return Color(c.r, c.g, c.b, a); }

        // A translucent "ink" over whatever is behind: black in light mode, white in dark (what AppKit's separator, fill and
        // shadow colours are made of).
        BLRgba32 ink(float alpha) {
            return (dark() ? Color(1.0f, 1.0f, 1.0f, alpha) : Color(0.0f, 0.0f, 0.0f, alpha)).toBLRgba32();
        }

        BLRgba32 rgba(const Color& c) { return c.toBLRgba32(); }

        // The state every paint starts from: the style's own compositing and opacity, and a disabled control faded as a whole.
        struct Scope {
            BLContext& ctx;
            Scope(BLContext& c, BLCompOp op, float opacity, bool enabled) : ctx(c) {
                ctx.save();
                ctx.set_comp_op(op);
                ctx.set_fill_alpha(opacity);
                if (!enabled) { ctx.set_global_alpha(0.45); }
            }
            ~Scope() { ctx.restore(); }
        };

        // A stroked/filled rounded rect whose 1px border sits fully inside (x, y, w, h).
        BLRoundRect inner(float x, float y, float w, float h, float r, float inset) {
            return BLRoundRect(x + inset, y + inset, std::max(0.0f, w - 2.0f * inset), std::max(0.0f, h - 2.0f * inset), std::max(0.0f, r - inset));
        }

        // A chevron (an open ">" rotated to point where dir says: 0 right, 1 down, 2 left, 3 up) centred on (cx, cy).
        void chevron(BLContext& ctx, float cx, float cy, float size, int dir, BLRgba32 color, float width) {
            const float h = size * 0.5f, w = size * 0.3f;
            BLPath p;
            switch (dir) {
                case 0: p.move_to(cx - w * 0.5, cy - h); p.line_to(cx + w * 0.5, cy); p.line_to(cx - w * 0.5, cy + h); break;
                case 1: p.move_to(cx - h, cy - w * 0.5); p.line_to(cx, cy + w * 0.5); p.line_to(cx + h, cy - w * 0.5); break;
                case 2: p.move_to(cx + w * 0.5, cy - h); p.line_to(cx - w * 0.5, cy); p.line_to(cx + w * 0.5, cy + h); break;
                default: p.move_to(cx - h, cy + w * 0.5); p.line_to(cx, cy - w * 0.5); p.line_to(cx + h, cy + w * 0.5); break;
            }
            ctx.save();
            ctx.set_stroke_style(color);
            ctx.set_stroke_width(width);
            ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
            ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
            ctx.stroke_path(p);
            ctx.restore();
        }

        Color pressedAccent() {
            const Color a = accent();
            return Color(a.r * 0.82f, a.g * 0.82f, a.b * 0.82f, a.a);
        }

        // The face of a bezeled control (push button, stepper): white, or a lifted grey in dark mode.
        Color bezelFace(bool pressed) {
            if (dark()) { return pressed ? Color(0x777777u, false) : Color(0x636363u, false); }
            return pressed ? Color(0xE6E6E6u, false) : Color(0xFFFFFFu, false);
        }

        // Soft fill + hairline of a bezel: the 1px edge and the faint shadow under it.
        void bezel(BLContext& ctx, float w, float h, float radius, const Color& face, bool shadow) {
            BLRoundRect full(0.0f, 0.0f, w, h, radius);
            ctx.set_fill_style(rgba(face));
            ctx.fill_round_rect(full);
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(dark() ? 0.18f : 0.16f));
            ctx.stroke_round_rect(inner(0.0f, 0.0f, w, h, radius, 0.5f));
            if (shadow && !dark()) {
                ctx.set_stroke_style(ink(0.10f));
                ctx.stroke_line(radius, h - 0.5, w - radius, h - 0.5);
            }
        }

    }

    // ---------------------------------------------------------------- push button

    void ThemedButtonStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        constexpr float kRadius = 5.0f;
        if (defaulted && enabled) {
            // The window's default button: solid accent, white label.
            BLRoundRect full(0.0f, 0.0f, size.width, size.height, kRadius);
            ctx.set_fill_style(rgba(pressed ? pressedAccent() : accent()));
            ctx.fill_round_rect(full);
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(0.10f));
            ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
        } else {
            bezel(ctx, size.width, size.height, kRadius, bezelFace(pressed), true);
        }
    }

    // ---------------------------------------------------------------- check box / radio button

    void ThemedCheckBoxStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        // The glyph is a 14pt square, centred in whatever the view gives it.
        const float s = std::min({ size.width, size.height, 14.0f });
        const float x = std::floor((size.width - s) * 0.5f), y = std::floor((size.height - s) * 0.5f);
        ctx.translate(x, y);
        constexpr float kRadius = 3.5f;
        if (checked) {
            ctx.set_fill_style(rgba(pressed ? pressedAccent() : accent()));
            ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, s, s, kRadius));
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(0.10f));
            ctx.stroke_round_rect(inner(0.0f, 0.0f, s, s, kRadius, 0.5f));
            // The tick: two strokes, white, round-capped.
            BLPath tick;
            tick.move_to(s * 0.26, s * 0.53);
            tick.line_to(s * 0.43, s * 0.71);
            tick.line_to(s * 0.75, s * 0.29);
            ctx.set_stroke_style(BLRgba32(0xFFFFFFFFu));
            ctx.set_stroke_width(std::max(1.4f, s * 0.13f));
            ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
            ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
            ctx.stroke_path(tick);
        } else {
            bezel(ctx, s, s, kRadius, pressed ? bezelFace(true) : (dark() ? Color(0x3A3A3Au, false) : Color(0xFFFFFFu, false)), false);
        }
    }

    void ThemedRadioButtonStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        const float s = std::min({ size.width, size.height, 14.0f });
        const float cx = size.width * 0.5f, cy = size.height * 0.5f, r = s * 0.5f;
        if (checked) {
            ctx.set_fill_style(rgba(pressed ? pressedAccent() : accent()));
            ctx.fill_circle(cx, cy, r);
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(0.10f));
            ctx.stroke_circle(cx, cy, r - 0.5f);
            ctx.set_fill_style(BLRgba32(0xFFFFFFFFu));
            ctx.fill_circle(cx, cy, s * 0.19f);
        } else {
            ctx.set_fill_style(rgba(pressed ? bezelFace(true) : (dark() ? Color(0x3A3A3Au, false) : Color(0xFFFFFFu, false))));
            ctx.fill_circle(cx, cy, r);
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(dark() ? 0.22f : 0.25f));
            ctx.stroke_circle(cx, cy, r - 0.5f);
        }
    }

    // ---------------------------------------------------------------- group box

    Rect ThemedGroupBoxStyle::computeClientBounds(const Size& size) const {
        // Room for the caption GroupBox::paint() draws inside the top-left corner.
        return Rect(0.0f, 0.0f, size.width, size.height).deflate(10.0f, 26.0f, 10.0f, 10.0f);
    }

    void ThemedGroupBoxStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        constexpr float kRadius = 6.0f;
        ctx.set_fill_style(ink(dark() ? 0.06f : 0.045f));
        ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(dark() ? 0.10f : 0.10f));
        ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
    }

    // ---------------------------------------------------------------- text field

    Rect ThemedEditStyle::computeClientBounds(const Size& size) const {
        const float px = listLike ? 3.0f : 6.0f, py = listLike ? 1.0f : 3.0f;
        return Rect(0.0f, 0.0f, size.width, size.height).deflate(px, py, px, py);
    }

    void ThemedEditStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        if (paintCodeBackground(ctx, size, clientBounds)) { return; }
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        constexpr float kRadius = 5.0f;
        ctx.set_fill_style(rgba(UIColorManager::colorFor(UIColorRole::ControlBackground)));
        ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(rgba(UIColorManager::colorFor(UIColorRole::ControlBorder)));
        ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
        if (!dark()) {   // the faint inset shadow along the top edge
            ctx.set_stroke_style(ink(0.05f));
            ctx.stroke_line(kRadius, 1.5, size.width - kRadius, 1.5);
        }
        if (focused && enabled && !readOnly) {
            // The keyboard focus ring: AppKit draws it outside the field; here it hugs the inside edge.
            ctx.set_stroke_width(3.0);
            ctx.set_stroke_style(rgba(withAlpha(accent(), 0.45f)));
            ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 1.5f));
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(rgba(accent()));
            ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
        }
    }

    // ---------------------------------------------------------------- progress

    void ThemedProgressBarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        // A 6pt capsule centred across the bar.
        const float t = std::min(6.0f, horizontal ? size.height : size.width);
        const float x = horizontal ? 0.0f : (size.width - t) * 0.5f, y = horizontal ? (size.height - t) * 0.5f : 0.0f;
        const float w = horizontal ? size.width : t, h = horizontal ? t : size.height;
        ctx.set_fill_style(ink(dark() ? 0.16f : 0.12f));
        ctx.fill_round_rect(BLRoundRect(x, y, w, h, t * 0.5f));
    }

    void ThemedProgressBarFillStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        Color c = accent();
        if (state == FillState::Error) { c = dark() ? Color(0xFF453Au, false) : Color(0xFF3B30u, false); }
        if (state == FillState::Paused) { c = dark() ? Color(0xFFD60Au, false) : Color(0xFFCC00u, false); }
        const float t = std::min(6.0f, horizontal ? size.height : size.width);
        const float x = horizontal ? 0.0f : (size.width - t) * 0.5f, y = horizontal ? (size.height - t) * 0.5f : 0.0f;
        const float w = horizontal ? size.width : t, h = horizontal ? t : size.height;
        ctx.set_fill_style(rgba(c));
        ctx.fill_round_rect(BLRoundRect(x, y, w, h, t * 0.5f));
    }

    // ---------------------------------------------------------------- slider

    void ThemedTrackbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        const float t = std::min(4.0f, horizontal ? size.height : size.width);
        const float x = horizontal ? 0.0f : (size.width - t) * 0.5f, y = horizontal ? (size.height - t) * 0.5f : 0.0f;
        const float w = horizontal ? size.width : t, h = horizontal ? t : size.height;
        ctx.set_fill_style(ink(dark() ? 0.22f : 0.14f));
        ctx.fill_round_rect(BLRoundRect(x, y, w, h, t * 0.5f));
        if (fillFraction >= 0.0f) {
            // The part up to the thumb is the accent colour (from the bottom up on a vertical slider).
            constexpr float kThumb = 20.0f;
            ctx.clip_to_rect(horizontal
                ? BLRect(0.0, 0.0, fillFraction * (size.width - kThumb) + kThumb * 0.5f, size.height)
                : BLRect(0.0, size.height - (fillFraction * (size.height - kThumb) + kThumb * 0.5f), size.width, size.height));
            ctx.set_fill_style(rgba(accent()));
            ctx.fill_round_rect(BLRoundRect(x, y, w, h, t * 0.5f));
        }
    }

    Size ThemedTrackbarThumbStyle::partSize(const Size&) const { return Size(20.0f, 20.0f); }

    void ThemedTrackbarThumbStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        const float d = std::min(size.width, size.height) - 2.0f;
        const float cx = size.width * 0.5f, cy = size.height * 0.5f;
        // A white knob with a soft drop shadow and a hairline.
        ctx.set_fill_style(ink(0.10f));
        ctx.fill_circle(cx, cy + 0.8f, d * 0.5f + 0.4f);
        ctx.set_fill_style(rgba(pressed ? bezelFace(true) : (dark() ? Color(0xD8D8D8u, false) : Color(0xFFFFFFu, false))));
        ctx.fill_circle(cx, cy, d * 0.5f);
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(dark() ? 0.30f : 0.18f));
        ctx.stroke_circle(cx, cy, d * 0.5f - 0.5f);
    }

    void ThemedTrackbarTicksStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f || tickCount < 2) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(dark() ? 0.35f : 0.30f));
        const float len = 4.0f;
        for (int i = 0; i < tickCount; ++i) {
            const float f = static_cast<float>(i) / static_cast<float>(tickCount - 1);
            if (horizontal) {
                const float x = std::floor(f * (size.width - 1.0f)) + 0.5f;
                ctx.stroke_line(x, (size.height - len) * 0.5f, x, (size.height + len) * 0.5f);
            } else {
                const float y = std::floor(f * (size.height - 1.0f)) + 0.5f;
                ctx.stroke_line((size.width - len) * 0.5f, y, (size.width + len) * 0.5f, y);
            }
        }
    }

    // ---------------------------------------------------------------- scroll bar (the legacy always-visible style)

    Size ThemedScrollbarArrowStyle::partSize(const Size&) const { return Size(0.0f, 0.0f); }   // no arrow buttons

    void ThemedScrollbarArrowStyle::paint(BLContext&, const Size&, bool, Rect& clientBounds) const {
        clientBounds = Rect();
    }

    void ThemedScrollbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        // A hairline along the content side, as AppKit's legacy scrollers have.
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(dark() ? 0.12f : 0.10f));
        if (horizontal) { ctx.stroke_line(0.0, 0.5, size.width, 0.5); } else { ctx.stroke_line(0.5, 0.0, 0.5, size.height); }
    }

    void ThemedScrollbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f || !enabled) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        // A capsule, inset from the bar's edges; darker while hovered or dragged.
        const float inset = 3.0f;
        const float x = horizontal ? 0.0f : inset, y = horizontal ? inset : 0.0f;
        const float w = horizontal ? size.width : std::max(1.0f, size.width - 2.0f * inset);
        const float h = horizontal ? std::max(1.0f, size.height - 2.0f * inset) : size.height;
        ctx.set_fill_style(ink((pressed || highlighted) ? 0.50f : 0.34f));
        ctx.fill_round_rect(BLRoundRect(x, y, w, h, std::min(w, h) * 0.5f));
    }

    // ---------------------------------------------------------------- stepper

    void ThemedSpinButtonStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        // Each half is one half of a single rounded bezel: draw the whole capsule, twice as tall, and clip to this half.
        constexpr float kRadius = 5.0f;
        ctx.clip_to_rect(BLRect(0.0, 0.0, size.width, size.height));
        ctx.save();
        if (!isUpButton) { ctx.translate(0.0, -size.height); }
        bezel(ctx, size.width, size.height * 2.0f, kRadius, bezelFace(false), true);
        ctx.restore();
        if (pressed) {
            ctx.set_fill_style(ink(0.10f));
            ctx.fill_rect(0.0, 0.0, size.width, size.height);
        }
        // The seam between the halves.
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.14f));
        const double seamY = isUpButton ? size.height - 0.5 : 0.5;
        ctx.stroke_line(0.0, seamY, size.width, seamY);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f + (isUpButton ? 0.5f : -0.5f), std::min(size.width * 0.5f, 5.0f), isUpButton ? 3 : 1,
            ink(0.70f), 1.4f);
    }

    // ---------------------------------------------------------------- tabs

    void ThemedTabPaneStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        constexpr float kRadius = 6.0f;
        ctx.set_fill_style(ink(dark() ? 0.06f : 0.04f));
        ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.10f));
        ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
    }

    Rect ThemedTabPaneStyle::computeClientBounds(const Size& size) const {
        return Rect(0.0f, 0.0f, size.width, size.height).deflate(6.0f, 6.0f, 6.0f, 6.0f);
    }

    void ThemedTabItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        // Segments of one capsule (a segmented control): the outer ends are rounded, the inside ones square.
        constexpr float kRadius = 6.0f;
        const bool roundBefore = position == Position::Left || position == Position::Only;
        const bool roundAfter = position == Position::Right || position == Position::Only;
        const bool vertical = alignment == TabAlignment::Left || alignment == TabAlignment::Right;
        // A rect overshooting the squared sides, clipped back to this segment.
        const float over = kRadius * 2.0f;
        const float x0 = (!vertical && !roundBefore) ? -over : 0.0f, x1 = size.width + ((!vertical && !roundAfter) ? over : 0.0f);
        const float y0 = (vertical && !roundBefore) ? -over : 0.0f, y1 = size.height + ((vertical && !roundAfter) ? over : 0.0f);
        ctx.clip_to_rect(BLRect(0.0, 0.0, size.width, size.height));
        auto shape = [&](float inset) { return inner(x0, y0, x1 - x0, y1 - y0, kRadius, inset); };
        // The trough every segment shares.
        ctx.set_fill_style(ink(dark() ? 0.10f : 0.06f));
        ctx.fill_round_rect(shape(0.0f));
        if (selected) {
            ctx.set_fill_style(rgba(dark() ? Color(0x6A6A6Au, false) : Color(0xFFFFFFu, false)));
            ctx.fill_round_rect(shape(1.5f));
            ctx.set_stroke_width(1.0);
            ctx.set_stroke_style(ink(0.14f));
            ctx.stroke_round_rect(shape(1.5f));
        } else if (highlighted) {
            ctx.set_fill_style(ink(0.06f));
            ctx.fill_round_rect(shape(1.5f));
        }
    }

    // ---------------------------------------------------------------- list / tree / header

    void ThemedListItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        if (selected) {
            ctx.set_fill_style(rgba(accent()));
            ctx.fill_round_rect(BLRoundRect(2.0f, 0.0f, std::max(0.0f, size.width - 4.0f), size.height, 5.0f));
        } else if (highlighted) {
            ctx.set_fill_style(ink(0.06f));
            ctx.fill_round_rect(BLRoundRect(2.0f, 0.0f, std::max(0.0f, size.width - 4.0f), size.height, 5.0f));
        }
    }

    void ThemedTreeItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        if (selected) {
            ctx.set_fill_style(rgba(accent()));
            ctx.fill_round_rect(BLRoundRect(2.0f, 0.0f, std::max(0.0f, size.width - 4.0f), size.height, 5.0f));
        } else if (highlighted) {
            ctx.set_fill_style(ink(0.06f));
            ctx.fill_round_rect(BLRoundRect(2.0f, 0.0f, std::max(0.0f, size.width - 4.0f), size.height, 5.0f));
        }
    }

    void ThemedTreeGlyphStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        // The disclosure triangle's modern form: a small chevron, right when collapsed, down when open.
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 9.0f }), expanded ? 1 : 0, ink(0.55f), 1.5f);
    }

    void ThemedHeaderItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        if (pressed || highlighted) {
            ctx.set_fill_style(ink(pressed ? 0.08f : 0.04f));
            ctx.fill_rect(0.0, 0.0, size.width, size.height);
        }
        // A hairline under the header and between its columns.
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.12f));
        ctx.stroke_line(0.0, size.height - 0.5, size.width, size.height - 0.5);
        ctx.stroke_line(size.width - 0.5, size.height * 0.25, size.width - 0.5, size.height * 0.75);
    }

    void ThemedHeaderSortArrowStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), sortedAscending ? 3 : 1, ink(0.55f), 1.5f);
    }

    // ---------------------------------------------------------------- toolbar

    namespace {
        // A toolbar button's face: nothing at rest, a faint rounded fill under the pointer, firmer when pressed or checked.
        void toolbarFace(BLContext& ctx, const Size& size, bool highlighted, bool pressed, bool checked, bool enabled) {
            if (!enabled) { return; }
            float a = 0.0f;
            if (pressed) { a = 0.14f; } else if (checked) { a = highlighted ? 0.16f : 0.12f; } else if (highlighted) { a = 0.07f; }
            if (a <= 0.0f) { return; }
            ctx.set_fill_style(ink(a));
            ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, 5.0f));
        }
    }

    void ThemedToolbarButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        toolbarFace(ctx, size, highlighted, pressed, checked, enabled);
    }

    void ThemedToolbarDropDownButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        toolbarFace(ctx, size, highlighted, pressed, checked, enabled);
    }

    void ThemedToolbarDropDownButtonGlyphStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), 1, ink(0.60f), 1.5f);
    }

    void ThemedToolbarSplitButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        toolbarFace(ctx, size, highlighted, pressed, checked, enabled);
    }

    void ThemedToolbarSplitButtonDropDownStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        toolbarFace(ctx, size, highlighted, pressed, checked, enabled);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), 1, ink(enabled ? 0.60f : 0.25f), 1.5f);
    }

    void ThemedToolbarSeparatorStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.16f));
        if (horizontal) {
            ctx.stroke_line(std::floor(size.width * 0.5) + 0.5, size.height * 0.2, std::floor(size.width * 0.5) + 0.5, size.height * 0.8);
        } else {
            ctx.stroke_line(size.width * 0.1, std::floor(size.height * 0.5) + 0.5, size.width * 0.9, std::floor(size.height * 0.5) + 0.5);
        }
    }

    // ---------------------------------------------------------------- bars and tooltips

    void ThemedStatusPaneStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        (void)ctx;   // the window shows through; the status bar draws its own top hairline
    }

    void ThemedRebarBandStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        (void)ctx;
    }

    void ThemedRebarChevronStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        if (pressed || highlighted) {
            ctx.set_fill_style(ink(pressed ? 0.14f : 0.07f));
            ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, 5.0f));
        }
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), horizontal ? 0 : 1, ink(0.60f), 1.5f);
    }

    void ThemedTooltipStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        constexpr float kRadius = 5.0f;
        ctx.set_fill_style(rgba(dark() ? Color(0x3B3B3Bu, false) : Color(0xF6F6F6u, false)));
        ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.18f));
        ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
    }

    // ---------------------------------------------------------------- menu bar

    void ThemedMenuBarBackgroundStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = Rect(0.0f, 0.0f, size.width, size.height);
        (void)ctx;
    }

    void ThemedMenuBarItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f || !enabled) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        if (pressed || highlighted) {
            ctx.set_fill_style(ink(pressed ? 0.16f : 0.09f));
            ctx.fill_round_rect(BLRoundRect(highlightInset, highlightInset, std::max(0.0f, size.width - 2.0f * highlightInset),
                std::max(0.0f, size.height - 2.0f * highlightInset), highlightCornerRadius));
        }
    }

}
