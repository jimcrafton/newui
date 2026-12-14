// The Windows half of controls.cpp's native-window touchpoints (see src/controls_platform.h).
#include "../controls_platform.h"
#include "newui/rootview.h"
#include "newui/frame.h"
#include "newui/win32/nativehandles.h"
#include "newui/win32/winheaders.h"
#include "newui/uicolormanager.h"

namespace newui::detail {

    unsigned doubleClickMilliseconds() { return ::GetDoubleClickTime(); }
    float doubleClickSlopX() { return ::GetSystemMetrics(SM_CXDOUBLECLK) / 2.0f; }
    float doubleClickSlopY() { return ::GetSystemMetrics(SM_CYDOUBLECLK) / 2.0f; }

    void destroyPopupWindow(NativeWindowHandle window) {
        if (win32::toHWND(window) != nullptr) {
            ::DestroyWindow(win32::toHWND(window));
        }
    }

    NativeWindowHandle popupOwnerWindow(RootView& root) {
        if (win32::toHWND(root.windowHandle()) == nullptr) {
            return nullptr;
        }
        // A Frame-owned RootView's owner is its Frame. A standalone RootView (no Application/Frame, e.g. one hosted in another
        // process's window - see RootView's HWND-parent constructor) has no Frame, so fall back to the top-level window its own
        // HWND lives under; returning null there meant the popup silently never opened.
        HWND owner = root.getFrame() != nullptr ? win32::toHWND(root.getFrame()->frameHandle()) : nullptr;
        if (owner == nullptr) {
            owner = ::GetAncestor(win32::toHWND(root.windowHandle()), GA_ROOT);
        }
        return static_cast<NativeWindowHandle>(owner);
    }

    bool workAreaAround(NativeWindowHandle owner, float& top, float& bottom) {
        HMONITOR monitor = ::MonitorFromWindow(win32::toHWND(owner), MONITOR_DEFAULTTONEAREST);
        MONITORINFO info = {};
        info.cbSize = sizeof(info);
        if (monitor == nullptr || !::GetMonitorInfo(monitor, &info)) {
            return false;
        }
        top = static_cast<float>(info.rcWork.top);
        bottom = static_cast<float>(info.rcWork.bottom);
        return true;
    }

    void focusNativeWindow(RootView& root) {
        if (win32::toHWND(root.windowHandle()) != nullptr) {
            ::SetFocus(win32::toHWND(root.windowHandle()));
        }
    }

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

    void styleAsListEdit(ThemedEditStyle&) {}

    TextEditKey textEditKey(std::uint32_t, std::uint32_t) { return TextEditKey::None; }

}
