#pragma once
// A menu newui draws itself, for platforms with no native popup menus (Linux): one PopupFrame per open level, drawn
// from the same MenuItem tree ContextMenu builds native menus from. Items, separators, check marks and radio dots,
// shortcut text, submenus (opened by hovering, clicking or the Right key), owner-drawn items (onMeasure/onDraw), and
// keyboard navigation (arrows, Enter, Space, Escape, Left, mnemonics). Internal: not installed with the public headers.
#include <cstdint>
#include <string>
#include <vector>

#include "newui/geometry.h"
#include "newui/platform.h"

namespace newui {

    class MenuItem;

    namespace detail {

        // Shows parentItem's children at screenPoint (moved by the platform to stay on the screen) as a popup of owner
        // (a frame's window), and runs a modal loop until an item is chosen or the menu is dismissed (Escape, a click
        // outside). Returns the chosen item, which is enabled and has no children; null when nothing was chosen. Call
        // ContextMenu::buildNativeMenu() first: it brings each item's enabled state up to date with its Action.
        MenuItem* runMenuPopup(NativeWindowHandle owner, MenuItem& parentItem, const Point& screenPoint);

        // One level's layout, in pixels from the top left of the menu's client area: drawing, hit testing and the
        // tests all use it.
        struct MenuRow {
            MenuItem* item = nullptr;
            float top = 0.0f;
            float height = 0.0f;
        };
        struct MenuLayout {
            std::vector<MenuRow> rows;
            Size size;              // the client area the rows need, padding included
            float shortcutRight = 0.0f;   // where shortcut text ends (right-aligned)
        };
        MenuLayout layoutMenu(MenuItem& parentItem);

        // The character a menu label's mnemonic is ("&Open" -> 'o', lower case), or 0 when it has none.
        char mnemonicOf(const std::string& text);

        // One item of the innermost menu level open now, for GUI automation. box: screen pixels.
        struct OpenMenuItem {
            std::string text;       // mnemonics stripped
            bool separator = false;
            bool enabled = true;
            bool checked = false;
            bool hasSubmenu = false;
            Rect box;
        };
        // From any thread. False when no menu is open.
        bool openMenuItems(std::vector<OpenMenuItem>& items);

        // Draws the open menus again (an item's check mark or enabled state changed while they are shown).
        void refreshOpenMenus();

        // Platform: popupWindow (a PopupFrame's window) takes the keyboard, rather than leaving it with its owner as a
        // DropDownList's popup does.
        void takeKeyboardInPopup(NativeWindowHandle popupWindow);

    }

}
