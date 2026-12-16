// PopupTool's window on Wayland (see common/popuptool_platform.h): a bare popup of its owner's window
// (window_wayland.cpp; RootView::initialize() in rootview_wayland.cpp makes it). It shows the composed image as it is,
// transparent corners and all, and takes the keyboard through its grab; the compositor ending the grab (a click
// outside) dismisses it, as losing the keyboard does on Windows.
#include "wayland.h"
#include "../../common/popuptool_platform.h"

namespace newui::detail {

    void placePopupToolWindow(NativeWindowHandle window, const Rect& screenBounds) {
        if (WaylandWindow* w = windowOf(window)) {
            w->placePopup(screenBounds, Rect());
        }
    }

    void presentPopupToolImage(NativeWindowHandle window, const BLImage& image) {
        if (WaylandWindow* w = windowOf(window)) {
            w->present(image, Rect(0.0f, 0.0f, float(image.width()), float(image.height())));
        }
    }

    // The compositor hands the keyboard back when the popup goes.
    void returnFocusToPopupToolOwner(NativeWindowHandle) {}

}
