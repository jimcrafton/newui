#pragma once
// The few places where shared controllers.cpp touches the native window system. Implemented in src/win32/controllers_win32.cpp and
// src/generic/controllers_generic.cpp. Internal: not installed with the public headers.
#include "newui/platform.h"

namespace newui {

    namespace detail {

        // The window that currently has the keyboard focus in this app: the owner for a dialog shown with no better parent.
        // May be null.
        NativeWindowHandle activeNativeWindow();

        // Asks the running app to exit with exitCode once control returns to its event loop (Windows: PostQuitMessage).
        void postQuit(int exitCode);

    }

}
