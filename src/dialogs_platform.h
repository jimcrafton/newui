#pragma once
// The two places where shared dialogs.cpp touches the native window system. Implemented in src/win32/dialogs_win32.cpp and
// src/generic/dialogs_stub.cpp (and src/macos). Internal: not installed with the public headers.
#include "newui/platform.h"

namespace newui {

    namespace detail {

        // Tears down a dialog's native window immediately (Dialog's destructor, if it was destroyed while still open).
        void destroyNativeWindow(NativeWindowHandle window);

        // Asks the native window to close, asynchronously, through the same path the user's own close button takes.
        void requestNativeClose(NativeWindowHandle window);

    }

}
