// The Windows half of controls.cpp's native-window touchpoints (see src/controls_platform.h). The drawing hooks are shared
// with Linux: src/generic/controls_fluent.cpp.
#include "../controls_platform.h"
#include "newui/rootview.h"
#include "newui/frame.h"
#include "newui/win32/nativehandles.h"
#include "newui/win32/winheaders.h"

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

}
