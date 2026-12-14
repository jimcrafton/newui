#pragma once
// The native half of Application startup/shutdown. Implemented in src/win32/application_win32.cpp, src/macos/application_macos.mm and src/generic/application_stub.cpp.
// Internal: not installed with the public headers.
#include <string>

#include "newui/platform.h"

namespace newui {

    namespace detail {

        // Process-wide native setup, run once at the start of Application::run() before the Frame is initialized (Windows: DPI awareness,
        // dark-mode opt-in, ThemeData for the current Light/Dark mode, common controls, buffered paint, and the hidden helper window).
        // Fills in the app's instance handle and the helper window (either may stay null where the platform has no such thing).
        // Throws std::runtime_error if something essential can't be set up.
        void startPlatform(const std::string& appName, NativeInstanceHandle& instanceHandle, NativeWindowHandle& dummyWindowHandle);

        // Undoes startPlatform() once the run loop has ended.
        void stopPlatform();

        // Destroys the helper window startPlatform() made (called when the Frame is destroyed). Null-safe.
        void destroyDummyWindow(NativeWindowHandle window);

    }

}
