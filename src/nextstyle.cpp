#include "newui/nextstyle.h"
#include "newui/uicolormanager.h"

#include <cmath>

namespace {

	using newui::Color;
	using newui::NextPalette;

	constexpr double kPi = 3.14159265358979323846;

	Color rgb(int r, int g, int b) {
		return Color(r / 255.0f, g / 255.0f, b / 255.0f, 1.0f);
	}

	Color white(float a) { return Color(1.0f, 1.0f, 1.0f, a); }
	Color black(float a) { return Color(0.0f, 0.0f, 0.0f, a); }

	Color withAlpha(const Color& c, float a) { return Color(c.r, c.g, c.b, a); }

	Color mix(const Color& a, const Color& b, float t) {
		return Color(a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t, a.b + (b.b - a.b) * t, a.a + (b.a - a.a) * t);
	}

	float clampRadius(float radius, double w, double h) {
		double maxR = (w < h ? w : h) * 0.5;
		return radius < 0.0f ? 0.0f : (radius > maxR ? float(maxR) : radius);
	}

	// One-pixel open paths along the top/left or bottom/right of a rounded
	// rect, centred on half pixels so a 1px stroke lands on exactly one
	// pixel row/column. inset moves the path inward (0 = outermost pixel).
	BLPath topLeftEdge(const BLRect& r, float radius, double inset) {
		const double x0 = r.x + inset + 0.5, y0 = r.y + inset + 0.5;
		const double x1 = r.x + r.w - inset - 0.5, y1 = r.y + r.h - inset - 0.5;
		double rad = double(radius) - inset - 0.5;
		if (rad < 0.0) rad = 0.0;

		BLPath path;
		path.move_to(x0, y1 - rad);
		path.line_to(x0, y0 + rad);
		if (rad > 0.0) {
			path.arc_quadrant_to(BLPoint(x0, y0), BLPoint(x0 + rad, y0));
		}
		path.line_to(x1 - rad, y0);
		return path;
	}

	BLPath bottomRightEdge(const BLRect& r, float radius, double inset) {
		const double x0 = r.x + inset + 0.5, y0 = r.y + inset + 0.5;
		const double x1 = r.x + r.w - inset - 0.5, y1 = r.y + r.h - inset - 0.5;
		double rad = double(radius) - inset - 0.5;
		if (rad < 0.0) rad = 0.0;

		BLPath path;
		path.move_to(x1, y0 + rad);
		path.line_to(x1, y1 - rad);
		if (rad > 0.0) {
			path.arc_quadrant_to(BLPoint(x1, y1), BLPoint(x1 - rad, y1));
		}
		path.line_to(x0 + rad, y1);
		return path;
	}

	// Daily-strength bevel: one horizontal line inset from the top or bottom,
	// stopping short of the rounded corners.
	BLPath horizontalEdge(const BLRect& r, float radius, bool top, double inset) {
		const double y = top ? r.y + inset + 0.5 : r.y + r.h - inset - 0.5;
		const double rad = radius > 0.0f ? double(radius) : 0.0;
		BLPath path;
		path.move_to(r.x + rad, y);
		path.line_to(r.x + r.w - rad, y);
		return path;
	}

	void strokeLine(BLContext& ctx, const BLPath& path, const Color& c, double width = 1.0) {
		if (c.a <= 0.0f) {
			return;
		}
		ctx.set_stroke_style(c.toBLRgba32());
		ctx.set_stroke_width(width);
		ctx.stroke_path(path);
	}

	void fillRound(BLContext& ctx, const BLRect& r, float radius, const Color& c) {
		ctx.set_fill_style(c.toBLRgba32());
		ctx.fill_round_rect(BLRoundRect(r.x, r.y, r.w, r.h, radius));
	}

	BLRect inflated(const BLRect& r, double by) {
		return BLRect(r.x - by, r.y - by, r.w + 2.0 * by, r.h + 2.0 * by);
	}

	// Same "state layer" idea as the Fluent styles: a faint overlay in the
	// text colour, so hover/press feedback goes the right way in both modes.
	void paintStateLayer(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p, float alpha) {
		if (alpha <= 0.0f) {
			return;
		}
		fillRound(ctx, inflated(r, -1.0), radius > 1.0f ? radius - 1.0f : 0.0f, withAlpha(p.text, alpha));
	}

	const NextPalette* g_override = nullptr;
	bool g_classic = false;

	// Begins a Next* paint: save, apply the style's compositing/opacity, dim when disabled.
	struct PaintScope {
		BLContext& ctx;
		PaintScope(BLContext& c, const newui::ViewStyle& style, bool enabled) : ctx(c) {
			ctx.save();
			ctx.set_comp_op(newui::toBLCompOp(style.compositingOp()));
			ctx.set_fill_alpha(style.opacity());
			if (!enabled) {
				ctx.set_global_alpha(NextPalette::current().disabledAlpha);
			}
		}
		~PaintScope() { ctx.restore(); }
	};

}

namespace newui {

	// ---------------------------------------------------------------- palette

	NextPalette NextPalette::light() {
		NextPalette p;
		p.window = rgb(0xEC, 0xEC, 0xEE);
		p.face = rgb(0xF7, 0xF7, 0xF8);
		p.well = rgb(0xFF, 0xFF, 0xFF);
		p.trough = rgb(0xD9, 0xD9, 0xDD);
		p.text = rgb(0x1C, 0x1C, 0x1E);
		p.mutedText = rgb(0x60, 0x60, 0x66);
		p.emphasis = rgb(0x2C, 0x2C, 0x2E);
		p.emphasisText = rgb(0xFF, 0xFF, 0xFF);
		p.focus = rgb(0x3A, 0x7B, 0xD5);

		p.outline = black(0.20f);
		p.highlight = white(0.90f);
		p.shade = black(0.07f);
		p.wellShadow = black(0.20f);
		p.wellLight = white(0.0f);
		p.wellInnerShadow = black(0.06f);
		p.emphasisOutline = black(0.60f);
		p.emphasisHighlight = white(0.15f);
		p.emphasisShade = black(0.25f);
		p.etchDark = black(0.12f);
		p.etchLight = white(0.0f);
		p.dimpleDark = black(0.25f);
		p.dimpleLight = white(0.90f);
		p.defaultRing = black(0.32f);
		p.scrollThumb = black(0.28f);
		p.classicBevel = false;
		return p;
	}

	NextPalette NextPalette::dark() {
		NextPalette p;
		p.window = rgb(0x2F, 0x2F, 0x33);
		p.face = rgb(0x42, 0x42, 0x47);
		p.well = rgb(0x23, 0x23, 0x26);
		p.trough = rgb(0x23, 0x23, 0x26);
		p.text = rgb(0xEC, 0xEC, 0xEE);
		p.mutedText = rgb(0xA6, 0xA6, 0xAC);
		p.emphasis = rgb(0xE4, 0xE4, 0xE6);
		p.emphasisText = rgb(0x1C, 0x1C, 0x1E);
		p.focus = rgb(0x5B, 0x9B, 0xF0);

		p.outline = black(0.55f);
		p.highlight = white(0.08f);
		p.shade = black(0.20f);
		p.wellShadow = black(0.50f);
		p.wellLight = white(0.0f);
		p.wellInnerShadow = black(0.15f);
		p.emphasisOutline = black(0.80f);
		p.emphasisHighlight = white(0.60f);
		p.emphasisShade = black(0.15f);
		p.etchDark = white(0.08f);
		p.etchLight = white(0.0f);
		p.dimpleDark = black(0.45f);
		p.dimpleLight = white(0.18f);
		p.defaultRing = white(0.30f);
		p.scrollThumb = white(0.28f);
		p.classicBevel = false;
		return p;
	}

	NextPalette NextPalette::classicLight() {
		NextPalette p;
		p.window = rgb(0xD6, 0xD6, 0xD8);
		p.face = rgb(0xE4, 0xE4, 0xE6);
		p.well = rgb(0xFA, 0xFA, 0xFA);
		p.trough = rgb(0xBD, 0xBD, 0xC1);
		p.text = rgb(0x1C, 0x1C, 0x1E);
		p.mutedText = rgb(0x5C, 0x5C, 0x61);
		p.emphasis = rgb(0x2C, 0x2C, 0x2E);
		p.emphasisText = rgb(0xFF, 0xFF, 0xFF);
		p.focus = rgb(0x3A, 0x7B, 0xD5);

		p.outline = black(0.45f);
		p.highlight = white(0.85f);
		p.shade = black(0.16f);
		p.wellShadow = black(0.45f);
		p.wellLight = white(0.95f);
		p.wellInnerShadow = black(0.10f);
		p.emphasisOutline = black(0.70f);
		p.emphasisHighlight = white(0.20f);
		p.emphasisShade = black(0.35f);
		p.etchDark = black(0.22f);
		p.etchLight = white(0.90f);
		p.dimpleDark = black(0.40f);
		p.dimpleLight = white(0.95f);
		p.defaultRing = black(0.55f);
		p.scrollThumb = black(0.28f);
		p.classicBevel = true;
		return p;
	}

	NextPalette NextPalette::classicDark() {
		NextPalette p;
		p.window = rgb(0x3A, 0x3A, 0x3E);
		p.face = rgb(0x4A, 0x4A, 0x4F);
		p.well = rgb(0x26, 0x26, 0x2A);
		p.trough = rgb(0x28, 0x28, 0x2B);
		p.text = rgb(0xEC, 0xEC, 0xEE);
		p.mutedText = rgb(0xA6, 0xA6, 0xAC);
		p.emphasis = rgb(0xE4, 0xE4, 0xE6);      // inverts in dark mode: a light default button
		p.emphasisText = rgb(0x1C, 0x1C, 0x1E);
		p.focus = rgb(0x5B, 0x9B, 0xF0);

		p.outline = black(0.80f);
		p.highlight = white(0.16f);
		p.shade = black(0.30f);
		p.wellShadow = black(0.70f);
		p.wellLight = white(0.12f);
		p.wellInnerShadow = black(0.25f);
		p.emphasisOutline = black(0.85f);
		p.emphasisHighlight = white(0.70f);
		p.emphasisShade = black(0.20f);
		p.etchDark = black(0.50f);
		p.etchLight = white(0.08f);
		p.dimpleDark = black(0.55f);
		p.dimpleLight = white(0.22f);
		p.defaultRing = white(0.55f);
		p.scrollThumb = white(0.28f);
		p.classicBevel = true;
		return p;
	}

	const NextPalette& NextPalette::current() {
		if (g_override) {
			return *g_override;
		}
		// Rebuilt per call (a couple of dozen floats) so a light/dark switch
		// or a HighlightBackground override is picked up on the next paint
		// with no notification plumbing.
		static NextPalette palette;
		const bool darkMode = UIColorManager::isDarkMode();
		if (g_classic) {
			palette = darkMode ? classicDark() : classicLight();
		} else {
			palette = darkMode ? dark() : light();
		}
		palette.focus = UIColorManager::colorFor(UIColorRole::HighlightBackground);
		return palette;
	}

	void NextPalette::setOverride(const NextPalette* palette) {
		g_override = palette;
	}

	void NextPalette::setClassic(bool classic) {
		g_classic = classic;
	}

	// ---------------------------------------------------------------- painters

	namespace next {

		void paintRaised(BLContext& ctx, const BLRect& r, float radius, const Color& face,
				const Color& outline, const Color& highlight, const Color& shade) {
			radius = clampRadius(radius, r.w, r.h);
			fillRound(ctx, r, radius, face);

			ctx.set_stroke_style(outline.toBLRgba32());
			ctx.set_stroke_width(1.0);
			ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, radius > 0.5f ? radius - 0.5f : 0.0f));

			if (NextPalette::current().classicBevel) {
				strokeLine(ctx, topLeftEdge(r, radius, 1.0), highlight);
				strokeLine(ctx, bottomRightEdge(r, radius, 1.0), shade);
			} else {
				strokeLine(ctx, horizontalEdge(r, radius, true, 1.0), highlight);
				strokeLine(ctx, horizontalEdge(r, radius, false, 1.0), shade);
			}
		}

		void paintRaised(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p) {
			paintRaised(ctx, r, radius, p.face, p.outline, p.highlight, p.shade);
		}

		void paintSunken(BLContext& ctx, const BLRect& r, float radius, const Color& fill, const NextPalette& p) {
			radius = clampRadius(radius, r.w, r.h);
			fillRound(ctx, r, radius, fill);
			if (p.classicBevel) {
				strokeLine(ctx, topLeftEdge(r, radius, 0.0), p.wellShadow);
				strokeLine(ctx, bottomRightEdge(r, radius, 0.0), p.wellLight);
				strokeLine(ctx, topLeftEdge(r, radius, 1.0), p.wellInnerShadow);
			} else {
				// Plain outline plus a faint inner shadow under the top edge.
				ctx.set_stroke_style(p.wellShadow.toBLRgba32());
				ctx.set_stroke_width(1.0);
				ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, radius > 0.5f ? radius - 0.5f : 0.0f));
				if (r.h > 4.0) {
					strokeLine(ctx, horizontalEdge(r, radius, true, 1.0), p.wellInnerShadow);
				}
			}
		}

		void paintEtched(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p) {
			// A groove: dark line, then a light line one pixel down/right. Both
			// fit inside r (each is 1px narrower than r).
			radius = clampRadius(radius, r.w - 1.0, r.h - 1.0);
			const double rr = radius > 0.5f ? radius - 0.5f : 0.0;
			ctx.set_stroke_width(1.0);
			if (!p.classicBevel) {
				// Daily: a single hairline frame, no groove.
				ctx.set_stroke_style(p.etchDark.toBLRgba32());
				ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, rr));
				return;
			}
			ctx.set_stroke_style(p.etchLight.toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(r.x + 1.5, r.y + 1.5, r.w - 2.0, r.h - 2.0, rr));
			ctx.set_stroke_style(p.etchDark.toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 2.0, r.h - 2.0, rr));
		}

		void paintDimple(BLContext& ctx, double cx, double cy, double radius, const NextPalette& p) {
			// Shadowed top-left half, lit bottom-right half - a small pit.
			BLPath dark;
			dark.add_arc(BLArc(cx, cy, radius, radius, kPi * 0.75, kPi));
			BLPath lit;
			lit.add_arc(BLArc(cx, cy, radius, radius, kPi * 1.75, kPi));
			strokeLine(ctx, dark, p.dimpleDark);
			strokeLine(ctx, lit, p.dimpleLight);
		}

		void paintFocusRing(BLContext& ctx, const BLRect& r, float radius, const NextPalette& p) {
			// 2px ring occupying the outermost two pixels of r.
			ctx.set_stroke_style(p.focus.toBLRgba32());
			ctx.set_stroke_width(2.0);
			ctx.stroke_round_rect(BLRoundRect(r.x + 1.0, r.y + 1.0, r.w - 2.0, r.h - 2.0, radius + 1.0f));
		}

		void paintReturnGlyph(BLContext& ctx, double x, double cy, const Color& color) {
			BLPath path;
			path.move_to(x + 8.0, cy - 4.0);
			path.line_to(x + 8.0, cy + 2.0);
			path.line_to(x, cy + 2.0);
			path.move_to(x + 3.0, cy - 1.0);
			path.line_to(x, cy + 2.0);
			path.line_to(x + 3.0, cy + 5.0);
			strokeLine(ctx, path, color, 1.25);
		}

	}

	// ---------------------------------------------------------------- button

	namespace {
		constexpr float kReturnGlyphSpace = 18.0f;
	}

	Rect NextButtonStyle::computeClientBounds(const Size& size) const {
		Rect bounds = ViewStyle::computeClientBounds(size);
		if (defaulted) {
			bounds = bounds.deflate(0.0f, 0.0f, kReturnGlyphSpace, 0.0f);
		}
		return bounds;
	}

	void NextButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRect r(0.0, 0.0, size.width, size.height);
		const bool solid = defaulted && charcoalDefault;

		if (pressed) {
			// NeXT's pressed look: the bevel inverts and the face sinks a shade.
			Color face = solid ? mix(p.emphasis, black(1.0f), 0.15f) : mix(p.face, black(1.0f), 0.06f);
			next::paintSunken(ctx, r, p.cornerRadius, face, p);
		} else if (solid) {
			next::paintRaised(ctx, r, p.cornerRadius, p.emphasis, p.emphasisOutline, p.emphasisHighlight, p.emphasisShade);
		} else {
			next::paintRaised(ctx, r, p.cornerRadius, p);
			if (defaulted) {
				// Heavier ring for the default button - a second outline 1px in.
				ctx.set_stroke_style(p.defaultRing.toBLRgba32());
				ctx.set_stroke_width(1.0);
				ctx.stroke_round_rect(BLRoundRect(1.5, 1.5, size.width - 3.0, size.height - 3.0, p.cornerRadius - 1.5f));
			}
		}

		if (enabled && highlighted && !pressed) {
			paintStateLayer(ctx, r, p.cornerRadius, p, 0.05f);
		}

		if (defaulted) {
			next::paintReturnGlyph(ctx, size.width - kReturnGlyphSpace + 2.0, size.height * 0.5,
					solid ? p.emphasisText : (p.classicBevel ? p.text : p.mutedText));
		}
	}

	// ---------------------------------------------------------------- check box / radio

	void NextCheckBoxStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const double d = size.width < size.height ? size.width : size.height;
		const BLRect r((size.width - d) * 0.5, (size.height - d) * 0.5, d, d);

		if (pressed) {
			next::paintSunken(ctx, r, p.cornerRadius, mix(p.face, black(1.0f), 0.06f), p);
		} else {
			next::paintRaised(ctx, r, p.cornerRadius, p);
			if (enabled && highlighted) {
				paintStateLayer(ctx, r, p.cornerRadius, p, 0.05f);
			}
		}

		if (checked) {
			const double k = d / 16.0;   // the check is designed on a 16px box
			BLPath check;
			check.move_to(r.x + 3.5 * k, r.y + 7.5 * k);
			check.line_to(r.x + 6.5 * k, r.y + 10.5 * k);
			check.line_to(r.x + 12.0 * k, r.y + 4.5 * k);
			ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
			ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
			strokeLine(ctx, check, p.emphasis, 1.8 * k);
		}
	}

	void NextRadioButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const double d = size.width < size.height ? size.width : size.height;
		const double cx = size.width * 0.5, cy = size.height * 0.5, rad = d * 0.5;

		Color face = pressed ? mix(p.face, black(1.0f), 0.06f) : p.face;
		ctx.set_fill_style(face.toBLRgba32());
		ctx.fill_circle(BLCircle(cx, cy, rad));
		ctx.set_stroke_style(p.outline.toBLRgba32());
		ctx.set_stroke_width(1.0);
		ctx.stroke_circle(BLCircle(cx, cy, rad - 0.5));

		// Same bevel recipe as the rectangular controls, as two half-arcs - inverted while pressed.
		BLPath upperLeft;
		upperLeft.add_arc(BLArc(cx, cy, rad - 1.5, rad - 1.5, kPi * 0.75, kPi));
		BLPath lowerRight;
		lowerRight.add_arc(BLArc(cx, cy, rad - 1.5, rad - 1.5, kPi * 1.75, kPi));
		if (p.classicBevel) {
			strokeLine(ctx, upperLeft, pressed ? p.wellInnerShadow : p.highlight);
			strokeLine(ctx, lowerRight, pressed ? p.wellLight : p.shade);
		} else if (!pressed) {
			BLPath top;   // just a short lit arc across the top
			top.add_arc(BLArc(cx, cy, rad - 1.5, rad - 1.5, kPi * 1.15, kPi * 0.7));
			strokeLine(ctx, top, p.highlight);
		}

		if (enabled && highlighted && !pressed) {
			ctx.set_fill_style(withAlpha(p.text, 0.05f).toBLRgba32());
			ctx.fill_circle(BLCircle(cx, cy, rad - 1.0));
		}

		if (checked) {
			ctx.set_fill_style(p.emphasis.toBLRgba32());
			ctx.fill_circle(BLCircle(cx, cy, d * 0.21));
		}
	}

	// ---------------------------------------------------------------- group box

	void NextGroupBoxStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		next::paintEtched(ctx, BLRect(0.0, 0.0, size.width, size.height), p.cornerRadius + 1.0f, p);
	}

	// ---------------------------------------------------------------- edit

	namespace {
		constexpr float kFocusRingWidth = 2.0f;
	}

	Rect NextEditStyle::computeClientBounds(const Size& size) const {
		Rect full(0.0f, 0.0f, size.width, size.height);
		// Focus ring (always reserved, so focusing never shifts text) + bevel + text inset.
		const float h = kFocusRingWidth + 2.0f + 4.0f;
		const float v = kFocusRingWidth + 2.0f + 1.0f;
		return full.deflate(h, v, h, v);
	}

	void NextEditStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRect full(0.0, 0.0, size.width, size.height);
		const BLRect well = inflated(full, -kFocusRingWidth);

		Color fill = readOnly ? mix(p.well, p.window, 0.6f) : p.well;
		next::paintSunken(ctx, well, p.cornerRadius, fill, p);

		if (focused && enabled) {
			next::paintFocusRing(ctx, full, p.cornerRadius, p);
		} else if (enabled && highlighted && !readOnly) {
			// Hover: firm up the well's outer edge instead of tinting the text area.
			strokeLine(ctx, topLeftEdge(well, p.cornerRadius, 0.0), withAlpha(p.text, 0.35f));
		}
	}

	// ---------------------------------------------------------------- trackbar

	void NextTrackbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, true);

		constexpr double kThickness = 6.0;
		BLRect r;
		if (horizontal) {
			const double t = kThickness < size.height ? kThickness : size.height;
			r = BLRect(0.0, std::floor((size.height - t) * 0.5), size.width, t);
		} else {
			const double t = kThickness < size.width ? kThickness : size.width;
			r = BLRect(std::floor((size.width - t) * 0.5), 0.0, t, size.height);
		}
		next::paintSunken(ctx, r, float((horizontal ? r.h : r.w) * 0.5), p.trough, p);
	}

	void NextTrackbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRect r(0.0, 0.0, size.width, size.height);

		if (pressed) {
			next::paintSunken(ctx, r, p.cornerRadius, mix(p.face, black(1.0f), 0.06f), p);
		} else {
			next::paintRaised(ctx, r, p.cornerRadius, p);
			if (enabled && highlighted) {
				paintStateLayer(ctx, r, p.cornerRadius, p, 0.05f);
			}
		}
		const double minDim = size.width < size.height ? size.width : size.height;
		const double maxDimple = p.classicBevel ? 3.0 : 2.0;
		next::paintDimple(ctx, size.width * 0.5, size.height * 0.5, minDim * 0.2 < maxDimple ? minDim * 0.2 : maxDimple, p);
	}

	// ---------------------------------------------------------------- progress bar

	void NextProgressBarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, true);
		next::paintSunken(ctx, BLRect(0.0, 0.0, size.width, size.height), p.cornerRadius, p.trough, p);
	}

	void NextProgressBarFillStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, true);

		Color fill;
		switch (state) {
			case FillState::Error: fill = rgb(0xC4, 0x2B, 0x1C); break;
			case FillState::Paused: fill = rgb(0xD9, 0x9A, 0x00); break;
			case FillState::Normal: default: fill = p.emphasis; break;
		}

		// Sits inside the track's 1px bevel; a faint highlight along the lit edge keeps it reading as a solid bar.
		const BLRect r(1.0, 1.0, size.width - 2.0, size.height - 2.0);
		if (r.w <= 0.0 || r.h <= 0.0) {
			return;
		}
		const float radius = clampRadius(p.cornerRadius - 1.0f, r.w, r.h);
		fillRound(ctx, r, radius, fill);
		BLPath lit;
		if (horizontal) {
			lit.move_to(r.x + radius, r.y + 0.5);
			lit.line_to(r.x + r.w - radius, r.y + 0.5);
		} else {
			lit.move_to(r.x + 0.5, r.y + radius);
			lit.line_to(r.x + 0.5, r.y + r.h - radius);
		}
		strokeLine(ctx, lit, white(UIColorManager::isDarkMode() ? 0.5f : 0.18f));
	}

	// ---------------------------------------------------------------- scroller

	void NextScrollbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		if (!p.classicBevel) {
			return;   // daily: no trough - the thumb floats over the content's own background
		}
		PaintScope scope(ctx, *this, enabled);

		ctx.set_fill_style((pressed ? mix(p.trough, black(1.0f), 0.08f) : p.trough).toBLRgba32());
		ctx.fill_rect(BLRect(0.0, 0.0, size.width, size.height));

		// Inner shadow along the edge the content side casts onto the trough.
		ctx.set_fill_style(p.wellInnerShadow.toBLRgba32());
		if (horizontal) {
			ctx.fill_rect(BLRect(0.0, 0.0, size.width, 1.0));
		} else {
			ctx.fill_rect(BLRect(0.0, 0.0, 1.0, size.height));
		}
	}

	void NextScrollbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);

		if (!p.classicBevel) {
			// Daily: a thin rounded pill that firms up on hover/drag.
			constexpr double kThickness = 5.0;
			BLRect pill;
			if (horizontal) {
				const double t = kThickness < size.height ? kThickness : size.height;
				pill = BLRect(2.0, (size.height - t) * 0.5, size.width - 4.0, t);
			} else {
				const double t = kThickness < size.width ? kThickness : size.width;
				pill = BLRect((size.width - t) * 0.5, 2.0, t, size.height - 4.0);
			}
			if (pill.w <= 0.0 || pill.h <= 0.0) {
				return;
			}
			const float a = pressed ? 1.8f : (highlighted ? 1.4f : 1.0f);
			const float alpha = p.scrollThumb.a * a > 1.0f ? 1.0f : p.scrollThumb.a * a;
			fillRound(ctx, pill, float((horizontal ? pill.h : pill.w) * 0.5), withAlpha(p.scrollThumb, alpha));
			return;
		}

		// 1px clear of the trough on the long sides, so the bevel reads.
		const BLRect r = horizontal ? BLRect(0.0, 1.0, size.width, size.height - 2.0)
		                            : BLRect(1.0, 0.0, size.width - 2.0, size.height);
		if (r.w <= 2.0 || r.h <= 2.0) {
			return;
		}
		next::paintRaised(ctx, r, p.cornerRadius, p);
		if (enabled && (highlighted || pressed)) {
			paintStateLayer(ctx, r, p.cornerRadius, p, pressed ? 0.10f : 0.05f);
		}
		const double minDim = r.w < r.h ? r.w : r.h;
		if ((horizontal ? r.w : r.h) >= minDim * 2.0) {
			next::paintDimple(ctx, r.x + r.w * 0.5, r.y + r.h * 0.5, minDim * 0.25 < 3.0 ? minDim * 0.25 : 3.0, p);
		}
	}

	void NextScrollbarArrowStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const NextPalette& p = NextPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRect r(0.0, 0.0, size.width, size.height);

		if (p.classicBevel) {
			if (pressed) {
				next::paintSunken(ctx, r, p.cornerRadius - 1.0f, mix(p.face, black(1.0f), 0.06f), p);
			} else {
				next::paintRaised(ctx, r, p.cornerRadius - 1.0f, p);
				if (enabled && highlighted) {
					paintStateLayer(ctx, r, p.cornerRadius - 1.0f, p, 0.05f);
				}
			}
		} else if (enabled && (highlighted || pressed)) {
			// Daily: no button chrome, just hover/press feedback behind the triangle.
			paintStateLayer(ctx, inflated(r, 1.0), p.cornerRadius, p, pressed ? 0.12f : 0.06f);
		}

		// Solid triangle, NeXT-style (not a chevron).
		const double cx = size.width * 0.5, cy = size.height * 0.5;
		const double s = (size.width < size.height ? size.width : size.height) * 0.22;
		BLPath tri;
		switch (direction) {
			case Direction::Up:
				tri.move_to(cx - s, cy + s * 0.5); tri.line_to(cx, cy - s); tri.line_to(cx + s, cy + s * 0.5); break;
			case Direction::Down:
				tri.move_to(cx - s, cy - s * 0.5); tri.line_to(cx, cy + s); tri.line_to(cx + s, cy - s * 0.5); break;
			case Direction::Left:
				tri.move_to(cx + s * 0.5, cy - s); tri.line_to(cx - s, cy); tri.line_to(cx + s * 0.5, cy + s); break;
			case Direction::Right:
				tri.move_to(cx - s * 0.5, cy - s); tri.line_to(cx + s, cy); tri.line_to(cx - s * 0.5, cy + s); break;
		}
		tri.close();
		ctx.set_fill_style(p.mutedText.toBLRgba32());
		ctx.fill_path(tri);
	}

}
