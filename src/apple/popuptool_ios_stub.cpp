// TODO(macport): UIKit half of PopupTool's window.
#include "popuptool_platform.h"

namespace newui::detail {

    void placePopupToolWindow(NativeWindowHandle, const Rect&) {}
    void presentPopupToolImage(NativeWindowHandle, const BLImage&) {}
    void returnFocusToPopupToolOwner(NativeWindowHandle) {}

}
