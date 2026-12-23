#pragma once
// The places where shared uiinputmanager.cpp has to touch the native window system: which top-level window a view is in, which
// window owns another, and the mouse pointer. Implemented in src/win32/uiinputmanager_win32.cpp,
// src/macos/uiinputmanager_macos.mm, src/linux/wayland/uiinputmanager_wayland.cpp and src/common/uiinputmanager_stub.cpp
// (iOS, headless Linux). Internal: not installed with the public headers.
#include "newui/geometry.h"
#include "newui/platform.h"

namespace newui {

    namespace detail {

        // The top-level window that window (a RootView's windowHandle()) is in: window itself if it is one. Null for null.
        NativeWindowHandle topLevelWindowOf(NativeWindowHandle window);

        // The top-level window that owns topLevel (a popup's or tool window's frame, a sheet's window), or null.
        NativeWindowHandle ownerWindowOf(NativeWindowHandle topLevel);

        // The system counts these; UIInputManager calls each only when the state changes, so they stay balanced.
        void hidePointer();
        void showPointer();

        // The pointer in screen pixels (newui's screen coordinates: device pixels from the primary screen's top-left).
        // False when the system can't say.
        bool pointerScreenPosition(Point& screen);
        bool setPointerScreenPosition(const Point& screen);

    }

}
