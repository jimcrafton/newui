#include "../controllers_platform.h"
#include "newui/runloop.h"

namespace newui {

    namespace detail {

        // TODO(macport): the key window of NSApp once windows exist.
        NativeWindowHandle activeNativeWindow() { return nullptr; }

        // The exit code has nowhere to go until the app entry point exists; ask the current loop to end.
        void postQuit(int) { RunLoop::current().quit(); }

    }

}
