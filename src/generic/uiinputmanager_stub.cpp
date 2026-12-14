// uiinputmanager_platform.h on iOS and headless Linux, until they have native windows: every window stands alone and
// there is no mouse pointer to hide or move.
#include "../uiinputmanager_platform.h"

namespace newui {

    namespace detail {

        NativeWindowHandle topLevelWindowOf(NativeWindowHandle window) { return window; }
        NativeWindowHandle ownerWindowOf(NativeWindowHandle) { return nullptr; }
        void hidePointer() {}
        void showPointer() {}
        bool pointerScreenPosition(Point&) { return false; }
        bool setPointerScreenPosition(const Point&) { return false; }

    }

}
