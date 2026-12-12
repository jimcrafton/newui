// The iOS half of the menus (macOS has src/macos/menus_macos.mm). TODO(macport): UIMenu in ContextMenu::show(). Until then a popup shows nothing and
// reports that nothing was clicked; the MenuItem model and command dispatch are fully shared and work.
#include "newui/menus.h"
#include "../menus_platform.h"

namespace newui {

    ContextMenu::~ContextMenu() {}

    void ContextMenu::buildMenuLevel(NativeMenuHandle, MenuItem&) {}

    void ContextMenu::buildNativeMenu(MenuItem&) {}

    bool ContextMenu::show(NativeWindowHandle, MenuItem&, int, int) { return false; }

    namespace detail {

        // Plain, unthemed styles until the menu bar has a native look.
        std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle() { return std::make_unique<ViewStyle>(); }
        std::unique_ptr<ViewStyle> createMenuBarItemStyle() { return std::make_unique<ViewStyle>(); }

        bool menuBarIsNative() { return false; }
        void menuBarChanged(MenuBar&) {}

        void checkNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) {}
        void enableNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) {}

    }

}
