#pragma once
// The few places where shared menus.cpp touches the native menu system. Implemented in src/win32/menus_win32.cpp and
// src/apple/menus_apple.cpp. Internal: not installed with the public headers.
#include <cstdint>
#include <memory>

#include "newui/platform.h"
#include "newui/viewstyle.h"

namespace newui {

    namespace detail {

        // The look of the MenuBar row and of each top-level button in it (Windows: the uxtheme MENU_BARBACKGROUND/MENU_BARITEM parts).
        std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle();
        std::unique_ptr<ViewStyle> createMenuBarItemStyle();

        // Updates one item of a live native popup menu, identified by the command id it was inserted with.
        void checkNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool checked);
        void enableNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool enabled);

    }

}
