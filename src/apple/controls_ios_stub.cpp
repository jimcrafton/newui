// The iOS stand-in for controls.cpp's native-window touchpoints (see src/controls_platform.h).
// TODO(macport): UIKit presentation.
#include "../controls_platform.h"

namespace newui::detail {

    unsigned doubleClickMilliseconds() { return 500; }
    float doubleClickSlopX() { return 2.0f; }
    float doubleClickSlopY() { return 2.0f; }

    void destroyPopupWindow(NativeWindowHandle) {}

    // No native windows yet, so no popup owner: DropDownList::openPopup() quietly does nothing.
    NativeWindowHandle popupOwnerWindow(RootView&) { return nullptr; }

    bool workAreaAround(NativeWindowHandle, float&, float&) { return false; }

    void focusNativeWindow(RootView&) {}

}
