// The drawing half of controls.cpp's platform hooks (see src/controls_platform.h) in the Fluent look, plain Blend2D:
// shared by Windows and Linux. The Mac draws its own (src/apple/controls_apple.cpp); the native-window hooks are in
// src/win32/controls_win32.cpp and src/common/controls_stub.cpp.
#include "../controls_platform.h"
#include "newui/uicolormanager.h"

namespace newui::detail {

    BLRgba32 buttonLabelColor(const ThemedButtonStyle*, BLRgba32 normal) { return normal; }

    bool groupCaptionHasBackdrop() { return true; }

    // Hand-drawn (BLPath), not a themed TVP_GLYPH part - see TreeItem::paint()'s own doc comment (items.h) for why.
    void paintExpandGlyph(BLContext& ctx, double centerX, double centerY, double size, bool expanded, BLRgba32 color) {
        double half = size * 0.5;
        BLPath path;
        if (expanded) {
            path.move_to(centerX - half, centerY - half * 0.6);
            path.line_to(centerX + half, centerY - half * 0.6);
            path.line_to(centerX, centerY + half * 0.6);
        } else {
            path.move_to(centerX - half * 0.6, centerY - half);
            path.line_to(centerX - half * 0.6, centerY + half);
            path.line_to(centerX + half * 0.6, centerY);
        }
        path.close();

        ctx.save();
        ctx.set_fill_style(color);
        ctx.fill_path(path);
        ctx.restore();
    }

    // Small hand-drawn filled-triangle arrow glyph inside the button - same BLPath technique paintExpandGlyph() uses:
    // down when closed, up when the popup is currently showing.
    void paintDropDownArrow(BLContext& ctx, const Rect& button, bool open, bool enabled) {
        double cx = button.left() + button.size().width * 0.5;
        double cy = button.top() + button.size().height * 0.5;
        double glyphSize = (button.size().width < button.size().height ? button.size().width : button.size().height) * 0.4;
        double half = glyphSize * 0.5;

        BLPath path;
        if (open) {
            path.move_to(cx - half, cy + half * 0.6);
            path.line_to(cx + half, cy + half * 0.6);
            path.line_to(cx, cy - half * 0.6);
        } else {
            path.move_to(cx - half, cy - half * 0.6);
            path.line_to(cx + half, cy - half * 0.6);
            path.line_to(cx, cy + half * 0.6);
        }
        path.close();

        ctx.save();
        ctx.set_fill_style(UIColorManager::colorFor(enabled ? UIColorRole::ControlText : UIColorRole::DisabledText).toBLRgba32());
        ctx.fill_path(path);
        ctx.restore();
    }

    // Linux's Fluent styles read listLike (src/linux/themedstyles_fluent.cpp); Windows' ThemedEditStyle has no such field.
    void styleAsListEdit([[maybe_unused]] ThemedEditStyle& style) {
#if !defined(_WIN32)
        style.listLike = true;
#endif
    }

    TextEditKey textEditKey(std::uint32_t, std::uint32_t) { return TextEditKey::None; }

}
