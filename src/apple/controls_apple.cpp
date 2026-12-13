// The drawing half of controls.cpp's platform hooks on Apple (see src/controls_platform.h). The native-window hooks are in
// src/macos/controls_macos.mm and controls_ios_stub.cpp.
#include "../controls_platform.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/uicolormanager.h"

#include <algorithm>

namespace newui::detail {

    BLRgba32 buttonLabelColor(const ThemedButtonStyle* style, BLRgba32 normal) {
        return style != nullptr && style->defaulted && style->enabled ? BLRgba32(0xFFFFFFFFu) : normal;
    }

    bool groupCaptionHasBackdrop() { return false; }

    namespace {
        void stroke(BLContext& ctx, BLPath& path, BLRgba32 color, double width) {
            ctx.save();
            ctx.set_stroke_style(color);
            ctx.set_stroke_width(width);
            ctx.set_stroke_caps(BL_STROKE_CAP_ROUND);
            ctx.set_stroke_join(BL_STROKE_JOIN_ROUND);
            ctx.stroke_path(path);
            ctx.restore();
        }
    }

    // A disclosure chevron: right when collapsed, down when expanded, in the row's text colour at a softer weight.
    void paintExpandGlyph(BLContext& ctx, double cx, double cy, double size, bool expanded, BLRgba32 color) {
        const double h = size * 0.42, w = size * 0.26;
        BLPath path;
        if (expanded) {
            path.move_to(cx - h, cy - w * 0.5);
            path.line_to(cx, cy + w * 0.5 + 0.5);
            path.line_to(cx + h, cy - w * 0.5);
        } else {
            path.move_to(cx - w * 0.5, cy - h);
            path.line_to(cx + w * 0.5 + 0.5, cy);
            path.line_to(cx - w * 0.5, cy + h);
        }
        BLRgba32 soft(color.r(), color.g(), color.b(), static_cast<uint32_t>(color.a() * 0.65));
        stroke(ctx, path, soft, 1.5);
    }

    // The pop-up button's end cap: an accent-coloured rounded square holding white up and down chevrons.
    void paintDropDownArrow(BLContext& ctx, const Rect& button, bool /*open*/, bool enabled) {
        const double side = std::min<double>(button.size().width, button.size().height) - 4.0;
        if (side <= 0.0) { return; }
        const double cx = button.left() + button.size().width * 0.5, cy = button.top() + button.size().height * 0.5;
        ctx.save();
        if (enabled) {
            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
        } else {
            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::DisabledText).toBLRgba32());
        }
        ctx.fill_round_rect(BLRoundRect(cx - side * 0.5, cy - side * 0.5, side, side, 4.0));
        ctx.restore();
        const double h = side * 0.17, w = side * 0.12, gap = side * 0.13;
        BLPath up, down;
        up.move_to(cx - h, cy - gap + w * 0.3);
        up.line_to(cx, cy - gap - w * 0.7);
        up.line_to(cx + h, cy - gap + w * 0.3);
        down.move_to(cx - h, cy + gap - w * 0.3);
        down.line_to(cx, cy + gap + w * 0.7);
        down.line_to(cx + h, cy + gap - w * 0.3);
        stroke(ctx, up, BLRgba32(0xFFFFFFFFu), 1.4);
        stroke(ctx, down, BLRgba32(0xFFFFFFFFu), 1.4);
    }

    void styleAsListEdit(ThemedEditStyle& style) { style.listLike = true; }

    // Option moves by word and paragraph, Command to the ends of the line and the document; Control-A, E and K are the
    // Emacs keys every Mac text field has.
    TextEditKey textEditKey(std::uint32_t VKeyCode, std::uint32_t keyMask) {
        const std::uint32_t modifiers = keyMask & (kmCtrl | kmAlt | kmMacControl);
        if (modifiers == kmAlt) {
            switch (VKeyCode) {
                case vkLeftArrow: return TextEditKey::WordLeft;
                case vkRightArrow: return TextEditKey::WordRight;
                case vkUpArrow: return TextEditKey::ParagraphStart;
                case vkDownArrow: return TextEditKey::ParagraphEnd;
                case vkBackSpace: return TextEditKey::DeleteWordBackward;
                case vkDelete: return TextEditKey::DeleteWordForward;
                default: break;
            }
        } else if (modifiers == kmCtrl) {
            switch (VKeyCode) {
                case vkLeftArrow: return TextEditKey::LineStart;
                case vkRightArrow: return TextEditKey::LineEnd;
                case vkUpArrow: return TextEditKey::DocumentStart;
                case vkDownArrow: return TextEditKey::DocumentEnd;
                case vkBackSpace: return TextEditKey::DeleteToLineStart;
                default: break;
            }
        } else if (modifiers == kmMacControl) {
            switch (VKeyCode) {
                case vkLetterA: return TextEditKey::ThisParagraphStart;
                case vkLetterE: return TextEditKey::ThisParagraphEnd;
                case vkLetterK: return TextEditKey::DeleteToParagraphEnd;
                default: break;
            }
        }
        return TextEditKey::None;
    }

}
