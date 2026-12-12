// The Apple half of the menus. TODO(macport): build a real NSMenu (macOS) / UIMenu (iOS) in ContextMenu::show(), and the global menu bar
// from the MenuItem tree (the in-window MenuBar is hidden on macOS - see docs/macport-handoff.md). Until then a popup shows nothing and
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

        void checkNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) {}
        void enableNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) {}

    }

}
