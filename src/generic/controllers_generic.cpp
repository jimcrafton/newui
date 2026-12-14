// controllers_platform.h for macOS, iOS and Linux.
#include "../controllers_platform.h"
#include "newui/runloop.h"

namespace newui {

    namespace detail {

        // TODO: the active window, once the platform says (macOS: the key window of NSApp).
        NativeWindowHandle activeNativeWindow() { return nullptr; }

        // The exit code has nowhere to go until the app entry point exists; ask the current loop to end.
        void postQuit(int) { RunLoop::current().quit(); }

    }

}
