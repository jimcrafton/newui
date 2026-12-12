#pragma once
// The places where shared controls.cpp touches the native window system. Implemented in src/win32/controls_win32.cpp and
// src/apple/controls_apple.cpp. Internal: not installed with the public headers.
#include "newui/platform.h"

namespace newui {

    class RootView;

    namespace detail {

        // The system's multi-click window: its time, and how far (each way, in pixels) a click may stray from the last.
        unsigned doubleClickMilliseconds();
        float doubleClickSlopX();
        float doubleClickSlopY();

        // Tears down a popup's native window immediately (DropDownList's destructor); null or already gone: nothing.
        void destroyPopupWindow(NativeWindowHandle window);

        // The top-level native window a popup over root should be owned by: root's Frame, else the top-level window root's own
        // window lives under. Null when root has no live native window.
        NativeWindowHandle popupOwnerWindow(RootView& root);

        // The usable screen area (top/bottom, screen pixels) of the display owner is on. False if unknown.
        bool workAreaAround(NativeWindowHandle owner, float& top, float& bottom);

        // Gives keyboard focus back to root's native window.
        void focusNativeWindow(RootView& root);

    }

}
