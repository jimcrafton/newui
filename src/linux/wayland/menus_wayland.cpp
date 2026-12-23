// The menus' platform half on Wayland, which has no native menus: ContextMenu::show() runs a menu newui draws itself
// (common/menupopup.cpp), one popup window per open level. Its "native menu" handle is the MenuItem whose children a
// level lists, so nothing is built or freed beyond the command ids. The MenuBar is in the window, as on Windows.
#include "newui/menus.h"
#include "../../menus_platform.h"
#include "../../common/menupopup.h"
#include "wayland.h"

namespace newui {

    ContextMenu::~ContextMenu() {}

    void ContextMenu::buildMenuLevel(NativeMenuHandle menu, MenuItem& parentItem) {
        for (MenuItem* child : parentItem.children_) {
            MenuItem& item = *child;
            item.ownerMenu_ = menu;
            item.onBeforeShow.syncCall(item);
            // As on Windows: an item with an Action takes its enabled state from it each time the menu opens.
            if (item.action() != nullptr) {
                item.action()->update();
                item.state().setEnabled(item.action()->enabled());
            }
            if (item.isSeparator()) {
                continue;
            }
            if (item.hasChildren()) {
                buildMenuLevel(&item, item);
            } else {
                item.commandId_ = nextCommandId_++;
                commandMap_[item.commandId_] = &item;
            }
        }
    }

    void ContextMenu::buildNativeMenu(MenuItem& parentItem) {
        commandMap_.clear();
        nextCommandId_ = 1000;
        parentItem.onBeforeShow.syncCall(parentItem);
        hmenu_ = &parentItem;
        buildMenuLevel(hmenu_, parentItem);
    }

    bool ContextMenu::show(NativeWindowHandle owner, MenuItem& parentItem, int screenX, int screenY) {
        buildNativeMenu(parentItem);
        MenuItem* chosen = detail::runMenuPopup(owner, parentItem, Point(float(screenX), float(screenY)));
        hmenu_ = nullptr;
        return chosen != nullptr && dispatchCommand(chosen->commandId());
    }

    namespace detail {

        // Plain, unthemed styles until the menu bar has a Fluent look of its own.
        std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle() { return std::make_unique<ViewStyle>(); }
        std::unique_ptr<ViewStyle> createMenuBarItemStyle() { return std::make_unique<ViewStyle>(); }

        bool menuBarIsNative() { return false; }
        void menuBarChanged(MenuBar&) {}

        // The open menu reads its items' state as it draws: only drawing again is needed.
        void checkNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) { refreshOpenMenus(); }
        void enableNativeMenuItem(NativeMenuHandle, std::uint32_t, bool) { refreshOpenMenus(); }

        void takeKeyboardInPopup(NativeWindowHandle popupWindow) {
            if (WaylandWindow* window = windowOf(popupWindow)) {
                window->setTakesKeyboard(true);
            }
        }

    }

}
