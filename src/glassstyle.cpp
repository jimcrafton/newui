#include "newui/glassstyle.h"
#include "newui/uicolormanager.h"

#include <algorithm>
#include <cmath>
#include <vector>

namespace {

	using newui::Color;
	using newui::GlassPalette;

	Color rgba(int r, int g, int b, float a) { return Color(r / 255.0f, g / 255.0f, b / 255.0f, a); }
	Color white(float a) { return Color(1.0f, 1.0f, 1.0f, a); }
	Color black(float a) { return Color(0.0f, 0.0f, 0.0f, a); }
	Color withAlpha(const Color& c, float a) { return Color(c.r, c.g, c.b, a); }

	const GlassPalette* g_override = nullptr;
	bool g_reduced = false;
	thread_local const newui::Rect* t_repaintRegion = nullptr;

	struct PaintScope {
		BLContext& ctx;
		PaintScope(BLContext& c, const newui::ViewStyle& style, bool enabled) : ctx(c) {
			ctx.save();
			ctx.set_comp_op(newui::toBLCompOp(style.compositingOp()));
			ctx.set_fill_alpha(style.opacity());
			if (!enabled) {
				ctx.set_global_alpha(GlassPalette::current().disabledAlpha);
			}
		}
		~PaintScope() { ctx.restore(); }
	};

	double minDim(double w, double h) { return w < h ? w : h; }

	BLRoundRect capsule(const BLRect& r) {
		return BLRoundRect(r.x, r.y, r.w, r.h, minDim(r.w, r.h) * 0.5);
	}

	void fillRound(BLContext& ctx, const BLRoundRect& r, const Color& c) {
		if (c.a <= 0.0f) {
			return;
		}
		ctx.set_fill_style(c.toBLRgba32());
		ctx.fill_round_rect(r);
	}

	// Small soft shadow kept inside the caller's bounds (for knobs/pressed
	// controls - panels use ViewStyle elevation instead).
	void innerSoftShadow(BLContext& ctx, const BLRoundRect& r, double dy, double spread, float alpha) {
		const int n = 4;
		for (int i = 0; i < n; ++i) {
			const double e = spread * (i + 1) / n;
			ctx.set_fill_style(black(alpha / n).toBLRgba32());
			ctx.fill_round_rect(BLRoundRect(r.x - e, r.y - e + dy, r.w + 2 * e, r.h + 2 * e, r.rx + e));
		}
	}

	void controlBorder(BLContext& ctx, const BLRoundRect& r, const GlassPalette& p) {
		ctx.set_stroke_width(1.0);
		ctx.set_stroke_style(p.controlBorder.toBLRgba32());
		ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, std::max(0.0, r.rx - 0.5)));
	}

	// A light gradient over the top half of an accent fill, so it reads as
	// the same material as the glass rather than a flat sticker.
	void accentSheen(BLContext& ctx, const BLRoundRect& r) {
		BLGradient g(BLLinearGradientValues(0.0, r.y, 0.0, r.y + r.h));
		g.add_stop(0.0, white(0.28f).toBLRgba32());
		g.add_stop(0.5, white(0.0f).toBLRgba32());
		ctx.set_fill_style(g);
		ctx.fill_round_rect(r);
	}

	// Rim for solid accent surfaces: a brighter, simpler highlight.
	void accentRim(BLContext& ctx, const BLRoundRect& r) {
		GlassPalette p = GlassPalette::current();
		p.rimHighlight = white(0.55f);
		p.rimMid = white(0.0f);
		p.rimLowlight = white(0.20f);
		newui::glass::paintRim(ctx, r, p);
	}

	// Exact 2x (or back up) bilinear scale - each downscale is a 2x2 box average.
	BLImage scaledCopy(const BLImage& src, int w, int h) {
		BLImage dst(w, h, BL_FORMAT_PRGB32);
		BLContext c(dst);
		c.set_comp_op(BL_COMP_OP_SRC_COPY);
		c.set_pattern_quality(BL_PATTERN_QUALITY_BILINEAR);
		c.blit_image(BLRect(0.0, 0.0, double(w), double(h)), src);
		c.end();
		return dst;
	}

	void boostSaturation(BLImage& img, float k) {
		if (std::fabs(k - 1.0f) < 0.001f) {
			return;
		}
		BLImageData d;
		if (img.make_mutable(&d) != BL_SUCCESS) {
			return;
		}
		for (int y = 0; y < d.size.h; ++y) {
			uint32_t* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(d.pixel_data) + intptr_t(y) * d.stride);
			for (int x = 0; x < d.size.w; ++x) {
				const uint32_t px = row[x];
				const int a = int(px >> 24), r = int((px >> 16) & 255), g = int((px >> 8) & 255), b = int(px & 255);
				const float l = 0.2126f * r + 0.7152f * g + 0.0722f * b;
				// Premultiplied: each channel must stay <= alpha.
				auto f = [&](int c) { return std::clamp(int(std::lround(l + (c - l) * k)), 0, a); };
				row[x] = (uint32_t(a) << 24) | (uint32_t(f(r)) << 16) | (uint32_t(f(g)) << 8) | uint32_t(f(b));
			}
		}
	}

	bool rectContains(const newui::Rect& outer, const BLRectI& inner) {
		return float(inner.x) >= outer.left() && float(inner.y) >= outer.top() &&
		       float(inner.x + inner.w) <= outer.right() && float(inner.y + inner.h) <= outer.bottom();
	}

	bool sameRect(const BLRectI& a, const BLRectI& b) {
		return a.x == b.x && a.y == b.y && a.w == b.w && a.h == b.h;
	}

}

namespace newui {

	// ---------------------------------------------------------------- palette

	GlassPalette GlassPalette::light() {
		GlassPalette p;
		p.panelTint = white(0.52f);
		p.opaqueSurface = rgba(0xF6, 0xF6, 0xF8, 1.0f);
		p.controlFill = white(0.42f);
		p.controlFillHover = white(0.62f);
		p.controlFillPressed = black(0.06f);
		p.controlBorder = black(0.24f);
		p.fieldFill = black(0.05f);
		p.accent = rgba(0x0A, 0x84, 0xFF, 1.0f);
		p.accentTint = rgba(0x0A, 0x84, 0xFF, 0.16f);
		p.onAccent = white(1.0f);
		p.track = black(0.12f);
		p.knob = white(1.0f);
		p.scrollThumb = black(0.30f);
		p.mutedGlyph = rgba(60, 60, 67, 0.62f);
		p.rimHighlight = white(0.95f);
		p.rimMid = white(0.15f);
		p.rimLowlight = white(0.55f);
		p.outerLine = black(0.10f);
		return p;
	}

	GlassPalette GlassPalette::dark() {
		GlassPalette p;
		p.panelTint = rgba(28, 28, 32, 0.55f);
		p.opaqueSurface = rgba(0x24, 0x24, 0x28, 1.0f);
		p.controlFill = white(0.10f);
		p.controlFillHover = white(0.16f);
		p.controlFillPressed = white(0.05f);
		p.controlBorder = white(0.28f);
		p.fieldFill = black(0.18f);
		p.accent = rgba(0x0A, 0x84, 0xFF, 1.0f);
		p.accentTint = rgba(0x0A, 0x84, 0xFF, 0.30f);
		p.onAccent = white(1.0f);
		p.track = white(0.16f);
		p.knob = white(1.0f);
		p.scrollThumb = white(0.30f);
		p.mutedGlyph = rgba(235, 235, 245, 0.6f);
		p.rimHighlight = white(0.45f);
		p.rimMid = white(0.05f);
		p.rimLowlight = white(0.22f);
		p.outerLine = black(0.45f);
		return p;
	}

	const GlassPalette& GlassPalette::current() {
		if (g_override) {
			return *g_override;
		}
		// Rebuilt per call (a few dozen floats) so a light/dark switch or an
		// accent change is picked up on the next paint with no notification plumbing.
		static GlassPalette palette;
		const bool dark = UIColorManager::isDarkMode();
		palette = dark ? GlassPalette::dark() : GlassPalette::light();
		const Color accent = UIColorManager::colorFor(UIColorRole::HighlightBackground);
		palette.accent = withAlpha(accent, 1.0f);
		palette.accentTint = withAlpha(accent, dark ? 0.30f : 0.16f);
		if (g_reduced) {
			// Opaque surfaces: controls need their own fill and a visible edge.
			palette.reducedTransparency = true;
			palette.controlFill = dark ? white(0.10f) : black(0.05f);
			palette.controlFillHover = dark ? white(0.15f) : black(0.08f);
			palette.rimHighlight = dark ? white(0.18f) : black(0.12f);
			palette.rimMid = palette.rimHighlight;
			palette.rimLowlight = palette.rimHighlight;
		}
		return palette;
	}

	void GlassPalette::setOverride(const GlassPalette* palette) { g_override = palette; }
	void GlassPalette::setReducedTransparency(bool reduced) { g_reduced = reduced; }

	// ---------------------------------------------------------------- helpers

	namespace glass {

		RepaintRegionScope::RepaintRegionScope(const Rect& region) : previous_(t_repaintRegion), region_(region) {
			t_repaintRegion = &region_;
		}

		RepaintRegionScope::~RepaintRegionScope() {
			t_repaintRegion = previous_;
		}

		const Rect* currentRepaintRegion() {
			return t_repaintRegion;
		}

		BLImage blurImage(const BLImage& src, int levels, float saturation) {
			if (src.is_empty()) {
				return BLImage();
			}
			std::vector<BLImage> chain;
			chain.push_back(src);
			for (int i = 0; i < levels; ++i) {
				const BLImage& c = chain.back();
				if (c.width() <= 1 && c.height() <= 1) {
					break;
				}
				chain.push_back(scaledCopy(c, std::max(1, (c.width() + 1) / 2), std::max(1, (c.height() + 1) / 2)));
			}
			BLImage cur = chain.size() > 1 ? chain.back() : scaledCopy(src, src.width(), src.height());
			boostSaturation(cur, saturation);
			for (int i = int(chain.size()) - 2; i >= 0; --i) {
				cur = scaledCopy(cur, chain[size_t(i)].width(), chain[size_t(i)].height());
			}
			return cur;
		}

		void paintRim(BLContext& ctx, const BLRoundRect& r, const GlassPalette& p, double width) {
			BLGradient g(BLLinearGradientValues(r.x, r.y, r.x + r.w * 0.35, r.y + r.h));
			g.add_stop(0.0, p.rimHighlight.toBLRgba32());
			g.add_stop(0.45, p.rimMid.toBLRgba32());
			g.add_stop(1.0, p.rimLowlight.toBLRgba32());
			ctx.set_stroke_width(width);
			ctx.set_stroke_style(g);
			const double h = width * 0.5;
			ctx.stroke_round_rect(BLRoundRect(r.x + h, r.y + h, r.w - width, r.h - width, std::max(0.0, r.rx - h)));
		}

		void paintOuterLine(BLContext& ctx, const BLRoundRect& r, const GlassPalette& p) {
			// Kept inside the shape's own bounds (paint() is clipped to them): the
			// outermost pixel ring, under the rim.
			ctx.set_stroke_width(1.0);
			ctx.set_stroke_style(p.outerLine.toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, std::max(0.0, r.rx - 0.5)));
		}

		void paintKnob(BLContext& ctx, const BLRect& r, bool pressed, const GlassPalette& p) {
			// 2px of room for the shadow inside the thumb's own bounds.
			const BLRect k(r.x + 2.0, r.y + 1.5, r.w - 4.0, r.h - 4.0);
			if (k.w <= 0.0 || k.h <= 0.0) {
				return;
			}
			const BLRoundRect rr = capsule(k);
			innerSoftShadow(ctx, rr, 1.0, 1.5, UIColorManager::isDarkMode() ? 0.5f : 0.22f);
			fillRound(ctx, rr, pressed ? Color(0.95f, 0.95f, 0.96f, p.knob.a) : p.knob);
			ctx.set_stroke_width(0.5);
			ctx.set_stroke_style(black(0.10f).toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(rr.x + 0.25, rr.y + 0.25, rr.w - 0.5, rr.h - 0.5, rr.rx));
		}

	}

	// ---------------------------------------------------------------- material

	bool GlassMaterial::refresh(BLContext& ctx, const BLRectI& deviceRect, const BLRectI& sampleRect, const GlassPalette& p) const {
		const Rect* region = glass::currentRepaintRegion();
		// Rebuild only when every pixel under the glass is fresh this pass (see
		// the header comment). Unknown region (no RootView hook): assume a full repaint.
		const bool fresh = region == nullptr || rectContains(*region, deviceRect);
		const bool usable = valid_ && sameRect(cacheRect_, sampleRect) && cacheLevels_ == p.blurLevels;
		if (usable && !fresh) {
			return true;
		}
		if (!fresh && valid_) {
			return true;   // moved/resized during a partial repaint: last blur is closer than our own pixels
		}

		BLImage* target = ctx.target_image();
		if (target == nullptr) {
			return false;
		}
		ctx.flush(BL_CONTEXT_FLUSH_SYNC);

		BLImage crop(sampleRect.w, sampleRect.h, BL_FORMAT_PRGB32);
		{
			BLContext c(crop);
			c.set_comp_op(BL_COMP_OP_SRC_COPY);
			c.blit_image(BLPointI(0, 0), *target, sampleRect);
			c.end();
		}
		cache_ = glass::blurImage(crop, p.blurLevels, p.saturation);
		cacheRect_ = sampleRect;
		cacheLevels_ = p.blurLevels;
		valid_ = !cache_.is_empty();
		return valid_;
	}

	void GlassMaterial::paint(BLContext& ctx, const Size& size, float radius, const Color& tint, const GlassPalette& p) const {
		const double w = size.width, h = size.height;
		const BLRoundRect shape(0.0, 0.0, w, h, std::min<double>(radius, minDim(w, h) * 0.5));

		bool blurred = false;
		BLImage* target = p.reducedTransparency ? nullptr : ctx.target_image();
		const BLMatrix2D& m = ctx.final_transform();
		// Axis-aligned translate/scale only (what View::paintChildren and DPI scaling produce).
		const bool axisAligned = std::fabs(m.m01) < 1e-9 && std::fabs(m.m10) < 1e-9 && m.m00 > 0.0 && m.m11 > 0.0;

		if (target != nullptr && axisAligned) {
			const BLSizeI tsize = target->size();
			const int x0 = int(std::floor(m.m20)), y0 = int(std::floor(m.m21));
			const int x1 = int(std::ceil(m.m20 + w * m.m00)), y1 = int(std::ceil(m.m21 + h * m.m11));
			const int margin = 2 << std::max(0, p.blurLevels);   // ~2x the blur radius
			const int sx0 = std::max(0, x0 - margin), sy0 = std::max(0, y0 - margin);
			const int sx1 = std::min(tsize.w, x1 + margin), sy1 = std::min(tsize.h, y1 + margin);

			if (sx1 > sx0 && sy1 > sy0 && x1 > x0 && y1 > y0 &&
			    refresh(ctx, BLRectI(x0, y0, x1 - x0, y1 - y0), BLRectI(sx0, sy0, sx1 - sx0, sy1 - sy0), p)) {
				// Pattern pixel (u, v) is target pixel (cacheRect_.x + u, ...); map that back into user space.
				const double ax = 1.0 / m.m00, ay = 1.0 / m.m11;
				const double bx = (cacheRect_.x - m.m20) * ax, by = (cacheRect_.y - m.m21) * ay;
				ctx.set_fill_style(BLPattern(cache_, BL_EXTEND_MODE_PAD, BLMatrix2D(ax, 0.0, 0.0, ay, bx, by)));
				ctx.fill_round_rect(shape);

				// Edge lensing: in a thin band along the rim, show the backdrop magnified toward the centre.
				const double band = std::min<double>(p.lensBand, minDim(w, h) * 0.15);
				if (p.lensScale < 0.999f && band >= 1.0) {
					const double k = p.lensScale, cx = w * 0.5, cy = h * 0.5;
					BLMatrix2D lens(ax / k, 0.0, 0.0, ay / k, (bx - cx) / k + cx, (by - cy) / k + cy);
					ctx.set_stroke_style(BLPattern(cache_, BL_EXTEND_MODE_PAD, lens));
					ctx.set_stroke_width(band);
					ctx.stroke_round_rect(BLRoundRect(band * 0.5, band * 0.5, w - band, h - band, std::max(0.0, shape.rx - band * 0.5)));
				}
				blurred = true;
			}
		}

		fillRound(ctx, shape, blurred ? tint : p.opaqueSurface);
		glass::paintOuterLine(ctx, shape, p);
		glass::paintRim(ctx, shape, p);
	}

	// ---------------------------------------------------------------- panel / group box

	GlassPanelStyle::GlassPanelStyle() {
		setRectRadius(18.0f);
		setElevation(ElevationLevel::Card);
	}

	void GlassPanelStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& current = GlassPalette::current();
		PaintScope scope(ctx, *this, true);
		if (opaque && !current.reducedTransparency) {
			GlassPalette p = current;
			p.reducedTransparency = true;
			material_.paint(ctx, size, rectRadius(), p.opaqueSurface, p);
		} else {
			material_.paint(ctx, size, rectRadius(), useCustomTint ? customTint : current.panelTint, current);
		}
	}

	void GlassGroupBoxStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		material_.paint(ctx, size, 14.0f, p.panelTint, p);
	}

	// ---------------------------------------------------------------- button

	Rect GlassButtonStyle::computeClientBounds(const Size& size) const {
		// Capsule ends eat into the label area; keep text clear of the curve.
		const float pad = std::min(size.height * 0.5f, 12.0f) * 0.5f;
		return ViewStyle::computeClientBounds(size).deflate(pad, 0.0f, pad, 0.0f);
	}

	void GlassButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRoundRect r = capsule(BLRect(0.0, 0.0, size.width, size.height));
		const bool hover = enabled && highlighted && !pressed;

		if (defaulted && filledDefault) {
			Color face = p.accent;
			if (pressed) face = Color(face.r * 0.85f, face.g * 0.85f, face.b * 0.85f, face.a);
			fillRound(ctx, r, face);
			if (!pressed) accentSheen(ctx, r);
			if (hover) fillRound(ctx, r, white(0.08f));
			accentRim(ctx, r);
			return;
		}

		if (defaulted) {
			fillRound(ctx, r, p.controlFill);
			fillRound(ctx, r, p.accentTint);
		} else {
			fillRound(ctx, r, hover ? p.controlFillHover : p.controlFill);
		}
		if (pressed) {
			fillRound(ctx, r, p.controlFillPressed);
		}
		glass::paintRim(ctx, r, p);
		if (defaulted) {
			ctx.set_stroke_width(1.0);
			ctx.set_stroke_style(withAlpha(p.accent, hover ? 0.85f : 0.65f).toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(r.x + 0.5, r.y + 0.5, r.w - 1.0, r.h - 1.0, r.rx - 0.5));
		}
	}

	// ---------------------------------------------------------------- check box / radio

	void GlassCheckBoxStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const double d = minDim(size.width, size.height);
		const BLRoundRect r((size.width - d) * 0.5, (size.height - d) * 0.5, d, d, d * 0.28);
		const bool hover = enabled && highlighted && !pressed;

		if (checked) {
			fillRound(ctx, r, p.accent);
			accentSheen(ctx, r);
			if (pressed) fillRound(ctx, r, black(0.12f));
			else if (hover) fillRound(ctx, r, white(0.08f));
			accentRim(ctx, r);

			const double k = d / 16.0;
			BLPath check;
			check.move_to(r.x + 4.0 * k, r.y + 8.2 * k);
			check.line_to(r.x + 6.9 * k, r.y + 11.0 * k);
			check.line_to(r.x + 12.0 * k, r.y + 5.0 * k);
			ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
			ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
			ctx.set_stroke_width(1.9 * k);
			ctx.set_stroke_style(p.onAccent.toBLRgba32());
			ctx.stroke_path(check);
		} else {
			fillRound(ctx, r, hover ? p.controlFillHover : p.controlFill);
			if (pressed) fillRound(ctx, r, p.controlFillPressed);
			glass::paintRim(ctx, r, p);
			controlBorder(ctx, r, p);
		}
	}

	void GlassRadioButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const double d = minDim(size.width, size.height);
		const BLRoundRect r((size.width - d) * 0.5, (size.height - d) * 0.5, d, d, d * 0.5);
		const bool hover = enabled && highlighted && !pressed;

		if (checked) {
			fillRound(ctx, r, p.accent);
			accentSheen(ctx, r);
			if (pressed) fillRound(ctx, r, black(0.12f));
			else if (hover) fillRound(ctx, r, white(0.08f));
			accentRim(ctx, r);
			ctx.set_fill_style(p.onAccent.toBLRgba32());
			ctx.fill_circle(BLCircle(r.x + d * 0.5, r.y + d * 0.5, d * 0.19));
		} else {
			fillRound(ctx, r, hover ? p.controlFillHover : p.controlFill);
			if (pressed) fillRound(ctx, r, p.controlFillPressed);
			glass::paintRim(ctx, r, p);
			controlBorder(ctx, r, p);
		}
	}

	// ---------------------------------------------------------------- edit

	namespace {
		constexpr float kFocusRing = 2.0f;
	}

	Rect GlassEditStyle::computeClientBounds(const Size& size) const {
		const Rect full(0.0f, 0.0f, size.width, size.height);
		const float corner = std::min((size.height - 2.0f * kFocusRing) * 0.5f, 9.0f);
		const float hpad = kFocusRing + std::max(6.0f, corner * 0.7f) + 2.0f;
		const float vpad = kFocusRing + 3.0f;
		return full.deflate(hpad, vpad, hpad, vpad);
	}

	void GlassEditStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const BLRect fieldRect(kFocusRing, kFocusRing, size.width - 2.0 * kFocusRing, size.height - 2.0 * kFocusRing);
		if (fieldRect.w <= 0.0 || fieldRect.h <= 0.0) {
			return;
		}
		const double corner = std::min(fieldRect.h * 0.5, 9.0);
		const BLRoundRect r(fieldRect.x, fieldRect.y, fieldRect.w, fieldRect.h, corner);

		fillRound(ctx, r, p.reducedTransparency ? p.opaqueSurface : p.controlFill);
		fillRound(ctx, r, readOnly ? withAlpha(p.fieldFill, p.fieldFill.a * 0.5f) : p.fieldFill);
		if (enabled && highlighted && !focused && !readOnly) {
			fillRound(ctx, r, black(0.02f));
		}
		glass::paintOuterLine(ctx, r, p);
		glass::paintRim(ctx, r, p);

		if (focused && enabled) {
			ctx.set_stroke_width(kFocusRing);
			ctx.set_stroke_style(withAlpha(p.accent, 0.85f).toBLRgba32());
			ctx.stroke_round_rect(BLRoundRect(1.0, 1.0, size.width - 2.0, size.height - 2.0, corner + 1.0));
		}
	}

	// ---------------------------------------------------------------- trackbar

	void GlassTrackbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, true);
		constexpr double kThickness = 5.0;
		BLRect r;
		if (horizontal) {
			const double t = std::min<double>(kThickness, size.height);
			r = BLRect(0.0, (size.height - t) * 0.5, size.width, t);
		} else {
			const double t = std::min<double>(kThickness, size.width);
			r = BLRect((size.width - t) * 0.5, 0.0, t, size.height);
		}
		fillRound(ctx, capsule(r), p.track);
	}

	void GlassTrackbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		(void)highlighted;
		glass::paintKnob(ctx, BLRect(0.0, 0.0, size.width, size.height), pressed, p);
	}

	// ---------------------------------------------------------------- progress bar

	void GlassProgressBarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, true);
		fillRound(ctx, capsule(BLRect(0.0, 0.0, size.width, size.height)), p.track);
	}

	void GlassProgressBarFillStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, true);
		Color fill;
		switch (state) {
			case FillState::Error: fill = rgba(0xFF, 0x45, 0x3A, 1.0f); break;
			case FillState::Paused: fill = rgba(0xFF, 0x9F, 0x0A, 1.0f); break;
			case FillState::Normal: default: fill = p.accent; break;
		}
		const BLRoundRect r = capsule(BLRect(0.0, 0.0, size.width, size.height));
		fillRound(ctx, r, fill);
		accentSheen(ctx, r);
	}

	// ---------------------------------------------------------------- scroller

	void GlassScrollbarTrackStyle::paint(BLContext& /*ctx*/, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		// No trough: the thumb floats over the content's own background.
		clientBounds = computeClientBounds(size);
	}

	void GlassScrollbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		const double t = (pressed || highlighted) ? 7.0 : 5.0;   // widens under the pointer
		BLRect pill;
		if (horizontal) {
			const double th = std::min<double>(t, size.height);
			pill = BLRect(2.0, (size.height - th) * 0.5, size.width - 4.0, th);
		} else {
			const double tw = std::min<double>(t, size.width);
			pill = BLRect((size.width - tw) * 0.5, 2.0, tw, size.height - 4.0);
		}
		if (pill.w <= 0.0 || pill.h <= 0.0) {
			return;
		}
		const float a = std::min(1.0f, p.scrollThumb.a * (pressed ? 1.8f : (highlighted ? 1.4f : 1.0f)));
		fillRound(ctx, capsule(pill), withAlpha(p.scrollThumb, a));
	}

	void GlassScrollbarArrowStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		const GlassPalette& p = GlassPalette::current();
		PaintScope scope(ctx, *this, enabled);
		if (enabled && (highlighted || pressed)) {
			fillRound(ctx, capsule(BLRect(1.0, 1.0, size.width - 2.0, size.height - 2.0)), p.controlFillHover);
		}
		const double cx = size.width * 0.5, cy = size.height * 0.5;
		const double s = minDim(size.width, size.height) * 0.2;
		BLPath tri;
		switch (direction) {
			case Direction::Up:    tri.move_to(cx - s, cy + s * 0.5); tri.line_to(cx, cy - s); tri.line_to(cx + s, cy + s * 0.5); break;
			case Direction::Down:  tri.move_to(cx - s, cy - s * 0.5); tri.line_to(cx, cy + s); tri.line_to(cx + s, cy - s * 0.5); break;
			case Direction::Left:  tri.move_to(cx + s * 0.5, cy - s); tri.line_to(cx - s, cy); tri.line_to(cx + s * 0.5, cy + s); break;
			case Direction::Right: tri.move_to(cx - s * 0.5, cy - s); tri.line_to(cx + s, cy); tri.line_to(cx - s * 0.5, cy + s); break;
		}
		tri.close();
		ctx.set_fill_style(p.mutedGlyph.toBLRgba32());
		ctx.fill_path(tri);
	}

}
