// Stand-in for PopupTool's window on iOS and headless Linux (macOS: src/macos/popuptool_macos.mm).
#include "popuptool_platform.h"

namespace newui::detail {

    void placePopupToolWindow(NativeWindowHandle, const Rect&) {}
    void presentPopupToolImage(NativeWindowHandle, const BLImage&) {}
    void returnFocusToPopupToolOwner(NativeWindowHandle) {}

}
