// The Wayland half of controls.cpp's native-window touchpoints (see src/controls_platform.h).
#include "wayland.h"
#include "../../controls_platform.h"
#include "newui/frame.h"
#include "newui/rootview.h"

namespace newui::detail {

    // TODO(linuxport): the desktop's double-click time (settings portal, Phase 2a).
    unsigned doubleClickMilliseconds() { return 500; }
    float doubleClickSlopX() { return 2.0f; }
    float doubleClickSlopY() { return 2.0f; }

    void destroyPopupWindow(NativeWindowHandle window) {
        if (WaylandWindow* w = windowOf(window)) {
            w->destroy();
        }
    }

    // A popup hangs off the window of the view that opens it: its frame's, a toplevel or another popup.
    NativeWindowHandle popupOwnerWindow(RootView& root) {
        if (Frame* frame = root.getFrame()) {
            return windowOf(frame->frameHandle()) != nullptr ? frame->frameHandle() : nullptr;
        }
        return windowOf(root.windowHandle()) != nullptr ? root.windowHandle() : nullptr;
    }

    // A window doesn't know where it is on the screen (plan 7.11); the popup's positioner flips it instead.
    bool workAreaAround(NativeWindowHandle, float&, float&) { return false; }

    // The keyboard comes back to the owner by itself when its popup goes.
    void focusNativeWindow(RootView&) {}

}
