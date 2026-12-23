// The Fluent* styles: drawn entirely with Blend2D from UIColorManager's roles, so they are shared by every platform.
// (The Themed* family they derive from is uxtheme-backed on Windows - src/win32/themedstyles.cpp - and plain state holders elsewhere.)
#include "newui/viewstyle.h"
#include "newui/themedstyles.h"
#include "newui/view.h"
#include "newui/color.h"
#include "newui/themedata.h"
#include "newui/utils.h"
#include "newui/uicolormanager.h"

#include "newui/shapes.h"

#include <algorithm>
#include <array>
#include <cassert>
#include <cmath>
#include <vector>

namespace {

	// Fluent's own "state layer" convention (see FluentButtonStyle::paint()'s
	// own comment, below) - a translucent WindowText overlay whose alpha
	// alone signals hover/pressed, shared across every Fluent* style that
	// needs the same two-level feedback (FluentButtonStyle/
	// FluentCheckBoxStyle/FluentRadioButtonStyle/FluentToolbarButtonStyle).
	float fluentStateOverlayAlpha(bool pressed, bool highlighted) {
		return pressed ? 0.15f : (highlighted ? 0.08f : 0.0f);
	}

}

namespace newui {

	void FluentButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A loaded theme file's colours for this part and state win; the role-based look below is the fallback.
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		constexpr float kCornerRadius = 4.0f;  // Fluent's own "in-page control" standard - see class comment (viewstyle.h)

		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kCornerRadius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());

		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
		ctx.fill_path(path);

		if (enabled) {
			// Fluent's own "state layer" convention for hover/pressed
			// feedback - a translucent overlay in the text color, not a
			// hand-tuned per-mode brightness multiplier. WindowText is
			// already dark/light-mode-correct (near-black in light mode,
			// near-white in dark), so a low-alpha overlay of it darkens a
			// light fill and lightens a dark one automatically, in
			// whichever direction each mode actually needs - a fixed
			// brightness multiplier can't do that (it would barely
			// register against an already-near-black dark-mode fill).
			float overlayAlpha = fluentStateOverlayAlpha(pressed, highlighted);
			if (overlayAlpha > 0.0f) {
				Color overlay = UIColorManager::colorFor(UIColorRole::WindowText);
				ctx.set_fill_style(Color(overlay.r, overlay.g, overlay.b, overlayAlpha).toBLRgba32());
				ctx.fill_path(path);
			}
		}

		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.set_stroke_width(1.0f);
		ctx.stroke_path(path);

		ctx.restore();
	}

	void FluentCheckBoxStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A loaded theme file's colours for this part and state win; the role-based look below is the fallback.
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		// Toggle has no separate label - this glyph fills the View's whole
		// given size (see class comment, viewstyle.h) - min(width,height)
		// keeps the corner radius/checkmark proportions sane even if a
		// caller ever sizes the box non-square.
		float minDim = size.width < size.height ? size.width : size.height;
		float cornerRadius = minDim * 0.2f;

		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, cornerRadius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			// A flat 50% dim over the whole glyph - same "disabled fades,
			// doesn't recolor" convention ToolbarButton::paint() already
			// uses for its own icon (0.4 there; a filled/checked glyph
			// reads better a bit less faded).
			ctx.set_global_alpha(0.5);
		}

		if (checked) {
			ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
			ctx.fill_path(path);
		} else {
			ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
			ctx.fill_path(path);
			ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
			ctx.set_stroke_width(1.0f);
			ctx.stroke_path(path);
		}

		if (enabled) {
			float overlayAlpha = fluentStateOverlayAlpha(pressed, highlighted);
			if (overlayAlpha > 0.0f) {
				Color overlay = UIColorManager::colorFor(UIColorRole::WindowText);
				ctx.set_fill_style(Color(overlay.r, overlay.g, overlay.b, overlayAlpha).toBLRgba32());
				ctx.fill_path(path);
			}
		}

		if (checked) {
			BLPath check;
			check.move_to(size.width * 0.22f, size.height * 0.52f);
			check.line_to(size.width * 0.42f, size.height * 0.72f);
			check.line_to(size.width * 0.78f, size.height * 0.28f);

			ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::HighlightText).toBLRgba32());
			ctx.set_stroke_width(minDim * 0.12f);
			ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
			ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
			ctx.stroke_path(check);
		}

		ctx.restore();
	}

	void FluentRadioButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A loaded theme file's colours for this part and state win; the role-based look below is the fallback.
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		float minDim = size.width < size.height ? size.width : size.height;
		float cx = size.width * 0.5f;
		float cy = size.height * 0.5f;
		float outerR = minDim * 0.5f - 1.0f;  // -1 so a 1px stroke stays fully inside the given bounds
		if (outerR <= 0.0f) {
			return;
		}

		BLPath path;
		path.add_circle(BLCircle(cx, cy, outerR));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			ctx.set_global_alpha(0.5);
		}

		if (checked) {
			ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
			ctx.fill_path(path);
		} else {
			ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
			ctx.fill_path(path);
			ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
			ctx.set_stroke_width(1.0f);
			ctx.stroke_path(path);
		}

		if (enabled) {
			float overlayAlpha = fluentStateOverlayAlpha(pressed, highlighted);
			if (overlayAlpha > 0.0f) {
				Color overlay = UIColorManager::colorFor(UIColorRole::WindowText);
				ctx.set_fill_style(Color(overlay.r, overlay.g, overlay.b, overlayAlpha).toBLRgba32());
				ctx.fill_path(path);
			}
		}

		if (checked) {
			// The classic radio "bullseye" - a smaller solid dot in the
			// selection-text color, concentric with the outer accent-filled
			// circle above.
			BLPath dot;
			dot.add_circle(BLCircle(cx, cy, outerR * 0.4f));
			ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightText).toBLRgba32());
			ctx.fill_path(dot);
		}

		ctx.restore();
	}

	void FluentToolbarButtonStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A loaded theme file's colours for this part and state win; the role-based look below is the fallback.
		if (paintFromThemeData(ctx, size, highlighted)) {
			return;
		}

		// Fluent command-bar convention: a toggled-on ("checked") command
		// gets a persistent light accent tint even at rest; hover/pressed
		// each additionally layer the same WindowText state-overlay every
		// other Fluent* style uses. Nothing painted at all when neither
		// applies - matches the native TS_NORMAL "fully flat at rest" look
		// this style replaces (see class comment).
		float baseAlpha = checked ? (pressed || highlighted ? 0.20f : 0.15f) : 0.0f;
		float overlayAlpha = enabled ? fluentStateOverlayAlpha(pressed, highlighted) : 0.0f;
		if (baseAlpha <= 0.0f && overlayAlpha <= 0.0f) {
			return;
		}

		constexpr float kCornerRadius = 4.0f;
		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kCornerRadius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			ctx.set_global_alpha(0.5);
		}

		if (baseAlpha > 0.0f) {
			Color accent = UIColorManager::colorFor(UIColorRole::HighlightBackground);
			ctx.set_fill_style(Color(accent.r, accent.g, accent.b, baseAlpha).toBLRgba32());
			ctx.fill_path(path);
		}

		if (overlayAlpha > 0.0f) {
			Color overlay = UIColorManager::colorFor(UIColorRole::WindowText);
			ctx.set_fill_style(Color(overlay.r, overlay.g, overlay.b, overlayAlpha).toBLRgba32());
			ctx.fill_path(path);
		}

		ctx.restore();
	}

	Rect FluentEditStyle::computeClientBounds(const Size& size) const {
		Rect full(0.0f, 0.0f, size.width, size.height);
		// Horizontal/top padding for the rounded border plus a comfortable
		// text inset; the extra 2px at the bottom is reserved for the
		// focused-state underline (paint(), below) so caret/text never
		// visually collides with it even while focused.
		return full.deflate(6.0f, 4.0f, 6.0f, 6.0f);
	}

	bool ThemedEditStyle::paintCodeBackground(BLContext& ctx, const Size& size, Rect& clientBounds) const {
		if (codeBackground_.isNull()) {
			return false;
		}
		clientBounds = computeClientBounds(size);   // the same text area as with the chrome
		if (size.width > 0.0f && size.height > 0.0f) {
			ctx.set_fill_style(codeBackground_.toBLRgba32());
			ctx.fill_rect(BLRect(0.0, 0.0, size.width, size.height));
		}
		return true;
	}

	void FluentEditStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		if (paintCodeBackground(ctx, size, clientBounds)) {
			return;
		}
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		constexpr float kCornerRadius = 4.0f;  // Fluent's own "in-page control" standard - see FluentButtonStyle's own comment
		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kCornerRadius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			ctx.set_global_alpha(0.5);
		}

		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
		ctx.fill_path(path);

		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.set_stroke_width(1.0f);
		ctx.stroke_path(path);

		if (focused && enabled) {
			// WinUI TextBox's own distinctive signature - see class
			// comment. Inset by the corner radius so the underline never
			// runs past the rounded corners it sits just inside of.
			constexpr float kUnderlineWidth = 2.0f;
			ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
			ctx.set_stroke_width(kUnderlineWidth);
			ctx.set_stroke_caps(BL_STROKE_CAP_BUTT);
			ctx.stroke_line(kCornerRadius, size.height - kUnderlineWidth * 0.5f,
				size.width - kCornerRadius, size.height - kUnderlineWidth * 0.5f);
		}

		ctx.restore();
	}

	void FluentGroupBoxStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		constexpr float kCornerRadius = 8.0f;  // matches FluentCardStyle's own "overlay/grouping frame" radius, not an in-page control's 4px
		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, kCornerRadius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			ctx.set_global_alpha(0.5);
		}

		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.set_stroke_width(1.0f);
		ctx.stroke_path(path);

		ctx.restore();
	}

	FluentCardStyle::FluentCardStyle() {
		setRectRadius(8.0f);  // Fluent's own overlay/card-level corner radius convention - larger than an in-page control's 4px (see FluentButtonStyle's own comment)
		setElevation(ElevationLevel::Card);
	}

	void FluentCardStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, rectRadius()));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());

		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
		ctx.fill_path(path);

		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.set_stroke_width(1.0f);
		ctx.stroke_path(path);

		ctx.restore();
	}

	void FluentTrackbarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A thin rounded "pill" groove, centered in whatever cross-axis
		// room the given size actually has - Slider hands this style the
		// *full* trackRect() (controls.cpp), typically much taller/wider
		// than a real groove, same as the native TKP_TRACK part it
		// replaces draws a thin line within.
		constexpr float kThickness = 4.0f;
		BLPath path;
		if (horizontal) {
			float t = kThickness < size.height ? kThickness : size.height;
			float y = (size.height - t) * 0.5f;
			path.add_round_rect(BLRoundRect(0.0f, y, size.width, t, t * 0.5f));
		} else {
			float t = kThickness < size.width ? kThickness : size.width;
			float x = (size.width - t) * 0.5f;
			path.add_round_rect(BLRoundRect(x, 0.0f, t, size.height, t * 0.5f));
		}

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.fill_path(path);
		ctx.restore();
	}

	void FluentTrackbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		float minDim = size.width < size.height ? size.width : size.height;
		float cx = size.width * 0.5f;
		float cy = size.height * 0.5f;
		float outerR = minDim * 0.5f - 1.0f;
		if (outerR <= 0.0f) {
			return;
		}

		BLPath path;
		path.add_circle(BLCircle(cx, cy, outerR));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		if (!enabled) {
			ctx.set_global_alpha(0.5);
		}

		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
		ctx.fill_path(path);

		if (enabled) {
			float overlayAlpha = fluentStateOverlayAlpha(pressed, highlighted);
			if (overlayAlpha > 0.0f) {
				Color overlay = UIColorManager::colorFor(UIColorRole::WindowText);
				ctx.set_fill_style(Color(overlay.r, overlay.g, overlay.b, overlayAlpha).toBLRgba32());
				ctx.fill_path(path);
			}
		}

		// A thin light ring for definition against a same-tone
		// background - matches WinUI's own slider thumb (a solid disc
		// with a subtle outline, not a flat edgeless blob). Centered on
		// outerR's own boundary, same as every other stroked shape in
		// this file - the 1px margin outerR already reserves keeps the
		// outer half of this 2px stroke from clipping against size's own
		// edge.
		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32());
		ctx.set_stroke_width(2.0f);
		ctx.stroke_path(path);

		ctx.restore();
	}

	// The largest corner radius of a progress bar's track and fill (chosen by eye, 2026-12-15: 4 looked too square).
	constexpr float kFluentProgressRadius = 6.0f;

	void FluentProgressBarTrackStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A thin bar (Fluent's own are 3px) is a pill; a thicker one gets kFluentProgressRadius corners, not ends
		// half its thickness across - the same for track and fill, so the fill keeps the track's corners.
		float shortSide = size.width < size.height ? size.width : size.height;
		float radius = std::min(shortSide * 0.5f, kFluentProgressRadius);

		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, radius));

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::ControlBackground).toBLRgba32());
		ctx.fill_path(path);
		ctx.set_stroke_style(UIColorManager::colorFor(UIColorRole::ControlBorder).toBLRgba32());
		ctx.set_stroke_width(1.0f);
		ctx.stroke_path(path);
		ctx.restore();
	}

	void FluentProgressBarFillStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);

		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		// A thin bar (Fluent's own are 3px) is a pill; a thicker one gets kFluentProgressRadius corners, not ends
		// half its thickness across - the same for track and fill, so the fill keeps the track's corners.
		float shortSide = size.width < size.height ? size.width : size.height;
		float radius = std::min(shortSide * 0.5f, kFluentProgressRadius);

		BLPath path;
		path.add_round_rect(BLRoundRect(0.0f, 0.0f, size.width, size.height, radius));

		BLRgba32 fillColor;
		switch (state) {
			case FillState::Error:
				// Fluent's own SystemFillColorCritical (light theme) -
				// no UIColorRole maps to a semantic error/warning color
				// (uicolormanager.h), so this is a fixed value rather
				// than a theme-reactive lookup, same trim this class's
				// own base (ThemedProgressBarFillStyle, above) already
				// accepts for marquee/PBFS_PARTIAL.
				fillColor = BLRgba32(0xC4, 0x2B, 0x1C, 0xFF);
				break;
			case FillState::Paused:
				// Fluent's own SystemFillColorCaution.
				fillColor = BLRgba32(0xFF, 0xB9, 0x00, 0xFF);
				break;
			case FillState::Normal:
			default:
				fillColor = UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32();
				break;
		}

		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		ctx.set_fill_style(fillColor);
		ctx.fill_path(path);
		ctx.restore();
	}

	void FluentTabItemStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		Color text = UIColorManager::colorFor(UIColorRole::WindowText);
		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());

		if (enabled && !selected) {
			float overlayAlpha = fluentStateOverlayAlpha(false, highlighted);
			if (overlayAlpha > 0.0f) {
				ctx.set_fill_style(Color(text.r, text.g, text.b, overlayAlpha).toBLRgba32());
				ctx.fill_rect(BLRect(0.0, 0.0, size.width, size.height));
			}
		}

		if (selected) {
			constexpr float kBar = 2.0f;      // thickness of the accent bar
			constexpr float kInset = 6.0f;    // keeps it short of the tab's ends
			const float w = size.width;
			const float h = size.height;
			BLRect bar;
			switch (alignment) {
				case TabAlignment::Top: bar = BLRect(kInset, h - kBar, w - 2.0f * kInset, kBar); break;
				case TabAlignment::Bottom: bar = BLRect(kInset, 0.0, w - 2.0f * kInset, kBar); break;
				case TabAlignment::Left: bar = BLRect(w - kBar, kInset, kBar, h - 2.0f * kInset); break;
				case TabAlignment::Right: bar = BLRect(0.0, kInset, kBar, h - 2.0f * kInset); break;
			}
			ctx.set_fill_style(UIColorManager::colorFor(enabled ? UIColorRole::HighlightBackground : UIColorRole::ControlBorder).toBLRgba32());
			BLPath path;
			path.add_round_rect(BLRoundRect(bar.x, bar.y, bar.w, bar.h, kBar * 0.5f));
			ctx.fill_path(path);
		}
		ctx.restore();
	}

	void FluentTabPaneStyle::paint(BLContext& ctx, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}
		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::WindowBackground).toBLRgba32());
		ctx.fill_rect(BLRect(0.0, 0.0, size.width, size.height));
		ctx.restore();
	}

	void FluentScrollbarTrackStyle::paint(BLContext& /*ctx*/, const Size& size, bool /*highlighted*/, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);   // nothing drawn: the parent shows through
	}

	void FluentScrollbarThumbStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		constexpr float kThickness = 6.0f;
		constexpr float kInset = 1.0f;   // keeps the pill off the edge of the bar
		BLPath path;
		if (horizontal) {
			float t = kThickness < size.height ? kThickness : size.height;
			path.add_round_rect(BLRoundRect(kInset, (size.height - t) * 0.5f, size.width - 2.0f * kInset, t, t * 0.5f));
		} else {
			float t = kThickness < size.width ? kThickness : size.width;
			path.add_round_rect(BLRoundRect((size.width - t) * 0.5f, kInset, t, size.height - 2.0f * kInset, t * 0.5f));
		}

		float alpha = !enabled ? 0.15f : (pressed ? 0.7f : (highlighted ? 0.55f : 0.35f));
		Color base = UIColorManager::colorFor(UIColorRole::WindowText);
		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());
		ctx.set_fill_style(Color(base.r, base.g, base.b, alpha).toBLRgba32());
		ctx.fill_path(path);
		ctx.restore();
	}

	void FluentScrollbarArrowStyle::paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const {
		clientBounds = computeClientBounds(size);
		if (size.width <= 0.0f || size.height <= 0.0f) {
			return;
		}

		Color base = UIColorManager::colorFor(UIColorRole::WindowText);
		ctx.save();
		ctx.set_comp_op(toBLCompOp(compositingOp()));
		ctx.set_fill_alpha(opacity());

		if (enabled) {
			float overlayAlpha = fluentStateOverlayAlpha(pressed, highlighted);
			if (overlayAlpha > 0.0f) {
				ctx.set_fill_style(Color(base.r, base.g, base.b, overlayAlpha).toBLRgba32());
				ctx.fill_rect(BLRect(0.0, 0.0, size.width, size.height));
			}
		}

		// A chevron pointing the way the arrow scrolls.
		float cx = size.width * 0.5f;
		float cy = size.height * 0.5f;
		float half = (size.width < size.height ? size.width : size.height) * 0.16f;   // half the chevron's extent
		float dx = 0.0f;
		float dy = 0.0f;
		switch (direction) {
			case Direction::Up: dy = -1.0f; break;
			case Direction::Down: dy = 1.0f; break;
			case Direction::Left: dx = -1.0f; break;
			case Direction::Right: dx = 1.0f; break;
		}
		// (dx,dy) is forward, (-dy,dx) across; the tip leads and the tails sit behind it
		const float px = -dy;
		const float py = dx;
		BLPath chevron;
		chevron.move_to(cx - dx * half + px * half * 2.0f, cy - dy * half + py * half * 2.0f);
		chevron.line_to(cx + dx * half, cy + dy * half);
		chevron.line_to(cx - dx * half - px * half * 2.0f, cy - dy * half - py * half * 2.0f);
		ctx.set_stroke_style(Color(base.r, base.g, base.b, enabled ? 0.65f : 0.25f).toBLRgba32());
		ctx.set_stroke_width(1.5f);
		ctx.stroke_path(chevron);
		ctx.restore();
	}

}
