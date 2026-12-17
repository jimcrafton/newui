// The Wayland half of uiinputmanager_platform.h: which window a view is in and which window that belongs to (hotkeys
// scoped to a window, key sequences), and the mouse pointer.
#include "wayland.h"
#include "../../uiinputmanager_platform.h"

namespace newui {

    namespace detail {

        // A popup counts as a window of its own, owned by what it opened from, as a WS_POPUP window does on Windows.
        NativeWindowHandle topLevelWindowOf(NativeWindowHandle window) { return windowOf(window); }

        NativeWindowHandle ownerWindowOf(NativeWindowHandle topLevel) {
            const WaylandWindow* window = windowOf(topLevel);
            if (window == nullptr) {
                return nullptr;
            }
            return window->parent() != nullptr ? window->parent() : window->owner();
        }

        void hidePointer() {
            if (WaylandConnection* connection = WaylandConnection::existing()) {
                connection->setPointerHidden(true);
            }
        }

        void showPointer() {
            if (WaylandConnection* connection = WaylandConnection::existing()) {
                connection->setPointerHidden(false);
            }
        }

        // A compositor says where the pointer is only while it is over one of the app's windows (or one holds a press).
        bool pointerScreenPosition(Point& screen) {
            const WaylandConnection* connection = WaylandConnection::existing();
            return connection != nullptr && connection->pointerPosition(screen);
        }

        // Wayland gives a program no way to move the pointer (pointer-warp-v1 is too new to rely on).
        bool setPointerScreenPosition(const Point&) { return false; }

    }

}
