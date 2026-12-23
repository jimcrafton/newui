// The Linux Themed* styles: the Fluent look (docs/linux-wayland-port-plan.md 4.1 item 4). There is no native control
// theme to ask, so a Themed* part that has a Fluent* twin paints through it (src/fluentstyles.cpp, shared with Windows);
// the rest are drawn here in the same idiom: role colours from UIColorManager, a translucent WindowText "state layer"
// for hover/pressed, 4px radii, the accent for selection.
#include "newui/themedstyles.h"
#include "newui/color.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cmath>

namespace newui {

    namespace {

        // Paints self through its Fluent twin F: F adds no state, so a copy of self's fields is all it needs.
        template <class F, class T>
        void paintAs(const T& self, BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) {
            F fluent;
            static_cast<T&>(fluent) = self;
            fluent.paint(ctx, size, highlighted, clientBounds);
        }

        Color role(UIColorRole r) { return UIColorManager::colorFor(r); }

        Color accent() { return role(UIColorRole::HighlightBackground); }

        // The state layer: WindowText at a low alpha, which darkens a light surface and lightens a dark one.
        BLRgba32 ink(float alpha) {
            const Color t = role(UIColorRole::WindowText);
            return Color(t.r, t.g, t.b, alpha).toBLRgba32();
        }

        float stateAlpha(bool pressed, bool highlighted) {
            return pressed ? 0.15f : (highlighted ? 0.08f : 0.0f);
        }

        // The state every paint starts from: the style's own compositing and opacity, and a disabled part faded as a whole.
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

        constexpr float kRadius = 4.0f;

        // A rounded rect whose 1px border sits fully inside (x, y, w, h).
        BLRoundRect inner(float x, float y, float w, float h, float r, float inset) {
            return BLRoundRect(x + inset, y + inset, std::max(0.0f, w - 2.0f * inset), std::max(0.0f, h - 2.0f * inset), std::max(0.0f, r - inset));
        }

        // A chevron pointing where dir says (0 right, 1 down, 2 left, 3 up), centred on (cx, cy).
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

        // A flat part's face: nothing at rest, the state layer under the pointer or while pressed / checked.
        void stateFace(BLContext& ctx, const Size& size, bool highlighted, bool pressed, bool checked, bool enabled) {
            if (!enabled) { return; }
            float a = stateAlpha(pressed, highlighted);
            if (checked) { a = std::max(a, 0.12f); }
            if (a <= 0.0f) { return; }
            ctx.set_fill_style(ink(a));
            ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        }

        // A list or tree row: the accent tint when selected (with Fluent's accent pill at the start), the state layer when hot.
        void rowFace(BLContext& ctx, const Size& size, bool highlighted, bool selected) {
            const BLRoundRect face(2.0f, 1.0f, std::max(0.0f, size.width - 4.0f), std::max(0.0f, size.height - 2.0f), kRadius);
            if (selected) {
                const Color a = accent();
                ctx.set_fill_style(Color(a.r, a.g, a.b, 0.20f).toBLRgba32());
                ctx.fill_round_rect(face);
                const float pill = std::min(16.0f, size.height * 0.5f);
                ctx.set_fill_style(a.toBLRgba32());
                ctx.fill_round_rect(BLRoundRect(2.0f, (size.height - pill) * 0.5f, 3.0f, pill, 1.5f));
            } else if (highlighted) {
                ctx.set_fill_style(ink(0.06f));
                ctx.fill_round_rect(face);
            }
        }

    }

    // ---------------------------------------------------------------- parts with a Fluent twin

    void ThemedButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        if (defaulted && enabled && !highlighted && !pressed && size.width > 0.0f && size.height > 0.0f) {
            // The window's default button: Fluent's accent button.
            clientBounds = computeClientBounds(size);
            Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
            ctx.set_fill_style(accent().toBLRgba32());
            ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
            return;
        }
        paintAs<FluentButtonStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    // The box is a square of at most 16px centred in whatever the view gives it, as Windows' native box (13px) and the Mac's
    // (14pt) are: FluentCheckBoxStyle fills its whole size, so a Toggle stretched by its row came out a tall rectangle. Drawn
    // half a pixel in, one smaller, so Fluent's 1px border lands inside the box instead of half clipped at its edge.
    void ThemedCheckBoxStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        const float side = std::min({ size.width, size.height, 16.0f });
        if (side <= 1.0f) {
            return;
        }
        const float x = std::floor((size.width - side) * 0.5f), y = std::floor((size.height - side) * 0.5f);
        ctx.save();
        ctx.translate(x + 0.5f, y + 0.5f);
        Rect ignored;
        paintAs<FluentCheckBoxStyle>(*this, ctx, Size(side - 1.0f, side - 1.0f), highlighted, ignored);
        ctx.restore();
    }

    void ThemedRadioButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentRadioButtonStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    Rect ThemedGroupBoxStyle::computeClientBounds(const Size& size) const {
        // Room for the caption GroupBox::paint() draws inside the top-left corner.
        return Rect(0.0f, 0.0f, size.width, size.height).deflate(10.0f, 26.0f, 10.0f, 10.0f);
    }

    void ThemedGroupBoxStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        Rect ignored;
        paintAs<FluentGroupBoxStyle>(*this, ctx, size, highlighted, ignored);
        clientBounds = computeClientBounds(size);
    }

    void ThemedToolbarButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentToolbarButtonStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    // As on Windows (whose themed edit doesn't override it): lists and tables share this style and lay out to its edge;
    // text controls add their own padding.
    // Text sits in the Fluent field's own padding (FluentEditStyle: clear of the border and the focus underline); a list's rows
    // run to the 1px border.
    Rect ThemedEditStyle::computeClientBounds(const Size& size) const {
        if (listLike) {
            return Rect(0.0f, 0.0f, size.width, size.height).deflate(1.0f, 1.0f, 1.0f, 1.0f);
        }
        return FluentEditStyle().computeClientBounds(size);
    }

    void ThemedEditStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        if (paintCodeBackground(ctx, size, clientBounds)) { return; }
        Rect ignored;
        paintAs<FluentEditStyle>(*this, ctx, size, highlighted, ignored);
        clientBounds = computeClientBounds(size);
    }

    void ThemedTabItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentTabItemStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    Rect ThemedTabPaneStyle::computeClientBounds(const Size& size) const {
        return ViewStyle::computeClientBounds(size);
    }

    void ThemedTabPaneStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentTabPaneStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    void ThemedTrackbarTrackStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentTrackbarTrackStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    Size ThemedTrackbarThumbStyle::partSize(const Size&) const { return Size(20.0f, 20.0f); }

    void ThemedTrackbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentTrackbarThumbStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    void ThemedProgressBarTrackStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentProgressBarTrackStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    void ThemedProgressBarFillStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentProgressBarFillStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    void ThemedScrollbarTrackStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentScrollbarTrackStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    void ThemedScrollbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentScrollbarThumbStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    Size ThemedScrollbarArrowStyle::partSize(const Size& fallback) const { return fallback; }

    void ThemedScrollbarArrowStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        paintAs<FluentScrollbarArrowStyle>(*this, ctx, size, highlighted, clientBounds);
    }

    // ---------------------------------------------------------------- toolbar

    void ThemedToolbarDropDownButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        stateFace(ctx, size, highlighted, pressed, checked, enabled);
    }

    void ThemedToolbarDropDownButtonGlyphStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), 1, ink(0.75f), 1.25f);
    }

    void ThemedToolbarSplitButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        stateFace(ctx, size, highlighted, pressed, checked, enabled);
    }

    void ThemedToolbarSplitButtonDropDownStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        stateFace(ctx, size, highlighted, pressed, checked, enabled);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), 1, ink(enabled ? 0.75f : 0.30f), 1.25f);
    }

    void ThemedToolbarSeparatorStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(role(UIColorRole::ControlBorder).toBLRgba32());
        if (horizontal) {
            const double x = std::floor(size.width * 0.5) + 0.5;
            ctx.stroke_line(x, size.height * 0.2, x, size.height * 0.8);
        } else {
            const double y = std::floor(size.height * 0.5) + 0.5;
            ctx.stroke_line(size.width * 0.1, y, size.width * 0.9, y);
        }
    }

    // ---------------------------------------------------------------- bars and tooltips

    void ThemedStatusPaneStyle::paint(BLContext& /*ctx*/, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);   // flat: the window shows through
    }

    void ThemedRebarBandStyle::paint(BLContext& /*ctx*/, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
    }

    void ThemedRebarChevronStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        stateFace(ctx, size, highlighted, pressed, false, true);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), horizontal ? 0 : 1, ink(0.75f), 1.25f);
    }

    void ThemedTooltipStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        ctx.set_fill_style(role(UIColorRole::ControlBackground).toBLRgba32());
        ctx.fill_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kRadius));
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(role(UIColorRole::ControlBorder).toBLRgba32());
        ctx.stroke_round_rect(inner(0.0f, 0.0f, size.width, size.height, kRadius, 0.5f));
    }

    // ---------------------------------------------------------------- spin button

    void ThemedSpinButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        // Each half is one half of a single rounded button: draw the whole thing, twice as tall, and clip to this half.
        ctx.clip_to_rect(BLRect(0.0, 0.0, size.width, size.height));
        const float y = isUpButton ? 0.0f : -size.height;
        ctx.set_fill_style(role(UIColorRole::ControlBackground).toBLRgba32());
        ctx.fill_round_rect(BLRoundRect(0.0f, y, size.width, size.height * 2.0f, kRadius));
        if (const float a = enabled ? stateAlpha(pressed, highlighted) : 0.0f; a > 0.0f) {
            ctx.set_fill_style(ink(a));
            ctx.fill_rect(0.0, 0.0, size.width, size.height);
        }
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(role(UIColorRole::ControlBorder).toBLRgba32());
        ctx.stroke_round_rect(inner(0.0f, y, size.width, size.height * 2.0f, kRadius, 0.5f));
        const double seamY = isUpButton ? size.height - 0.5 : 0.5;
        ctx.stroke_line(0.0, seamY, size.width, seamY);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f + (isUpButton ? 0.5f : -0.5f), std::min(size.width * 0.5f, 6.0f), isUpButton ? 3 : 1,
            ink(0.75f), 1.25f);
    }

    // ---------------------------------------------------------------- list / tree / header

    void ThemedListItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        rowFace(ctx, size, highlighted, selected);
    }

    void ThemedTreeItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), enabled);
        rowFace(ctx, size, highlighted, selected);
    }

    void ThemedTreeGlyphStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 9.0f }), expanded ? 1 : 0, ink(0.65f), 1.25f);
    }

    void ThemedHeaderItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        if (const float a = stateAlpha(pressed, highlighted); a > 0.0f) {
            ctx.set_fill_style(ink(a * 0.6f));
            ctx.fill_rect(0.0, 0.0, size.width, size.height);
        }
        // A hairline under the header and between its columns.
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(role(UIColorRole::ControlBorder).toBLRgba32());
        ctx.stroke_line(0.0, size.height - 0.5, size.width, size.height - 0.5);
        ctx.stroke_line(size.width - 0.5, size.height * 0.25, size.width - 0.5, size.height * 0.75);
    }

    void ThemedHeaderSortArrowStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        chevron(ctx, size.width * 0.5f, size.height * 0.5f, std::min({ size.width, size.height, 8.0f }), sortedAscending ? 3 : 1, ink(0.65f), 1.25f);
    }

    // ---------------------------------------------------------------- slider ticks

    void ThemedTrackbarTicksStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f || tickCount < 2) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        ctx.set_stroke_width(1.0);
        ctx.set_stroke_style(ink(0.45f));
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

    // ---------------------------------------------------------------- menu bar

    void ThemedMenuBarBackgroundStyle::paint(BLContext& /*ctx*/, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
        clientBounds = Rect(0.0f, 0.0f, size.width, size.height);
    }

    void ThemedMenuBarItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
        clientBounds = computeClientBounds(size);
        if (size.width <= 0.0f || size.height <= 0.0f || !enabled) { return; }
        Scope scope(ctx, toBLCompOp(compositingOp()), opacity(), true);
        if (const float a = stateAlpha(pressed, highlighted); a > 0.0f) {
            ctx.set_fill_style(ink(a));
            ctx.fill_round_rect(BLRoundRect(highlightInset, highlightInset, std::max(0.0f, size.width - 2.0f * highlightInset),
                std::max(0.0f, size.height - 2.0f * highlightInset), highlightCornerRadius));
        }
    }

}
