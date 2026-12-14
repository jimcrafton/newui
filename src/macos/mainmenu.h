#pragma once
// The global menu bar (menus_macos.mm): the standard application and Window menus, plus the menus of the newui MenuBar in the
// active window. Internal: not installed with the public headers.
#include <string>

namespace newui {

    namespace detail {

        // Called once NSApplication exists; from then on the menu bar follows the active window.
        void installMainMenu(const std::string& appName);

        // Rebuilds it now. Changes are otherwise picked up on the next pass of the run loop.
        void refreshMainMenu();

    }

}
