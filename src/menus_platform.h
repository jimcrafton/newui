#pragma once
// The few places where shared menus.cpp touches the native menu system. Implemented in src/win32/menus_win32.cpp and
// src/generic/menus_stub.cpp (and src/macos). Internal: not installed with the public headers.
#include <cstdint>
#include <memory>

#include "newui/platform.h"
#include "newui/viewstyle.h"

namespace newui {

    class MenuBar;

    namespace detail {

        // The look of the MenuBar row and of each top-level button in it (Windows: the uxtheme MENU_BARBACKGROUND/MENU_BARITEM parts).
        std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle();
        std::unique_ptr<ViewStyle> createMenuBarItemStyle();

        // True where the application's menus belong to the system (the macOS global menu bar): the in-window MenuBar then
        // hides itself, takes no layout space, and only supplies the MenuItem tree.
        bool menuBarIsNative();
        // A MenuBar's top-level menus were rebuilt, or it is being destroyed.
        void menuBarChanged(MenuBar& bar);

        // Updates one item of a live native popup menu, identified by the command id it was inserted with.
        void checkNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool checked);
        void enableNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool enabled);

    }

}
