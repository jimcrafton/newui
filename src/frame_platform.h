#pragma once
// The few places where shared frame.cpp touches the native window system. Implemented in src/win32/frame_win32.cpp and
// src/generic/frame_stub.cpp (and src/macos). Internal: not installed with the public headers.
#include <string>

#include "newui/geometry.h"
#include "newui/platform.h"

namespace newui {

    namespace detail {

        // Sets the title bar text of the top-level window.
        void setNativeTitle(NativeWindowHandle window, const std::string& title);

        // The size of window's client area, in the Frame's own units. False if there is no live window to ask.
        bool nativeClientSize(NativeWindowHandle window, Size& out);

    }

}
