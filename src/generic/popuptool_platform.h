#pragma once
// PopupTool's native window off Windows (macos/popuptool_macos.mm, generic/popuptool_stub.cpp). window is the RootView's handle.
#include "newui/geometry.h"
#include "newui/platform.h"

#include <blend2d/blend2d.h>

#include <cstddef>

namespace newui::detail {

    // The preCreateHints() window style that asks RootView::initialize() for a top-level popup window.
    constexpr std::size_t kTopLevelPopupStyle = 1;

    void placePopupToolWindow(NativeWindowHandle window, const Rect& screenBounds);
    void presentPopupToolImage(NativeWindowHandle window, const BLImage& image);
    void returnFocusToPopupToolOwner(NativeWindowHandle window);

}
