// The Wayland half of Automation (docs/linux-wayland-port-plan.md 7.16). The socket server is
// src/common/automation_unixsocket.cpp; its endpoint called <name> is $XDG_RUNTIME_DIR/<name>.sock (a private,
// per-user folder), else <temporary folder>/<name>.sock.
//
// A Wayland client can't send input to another program, so the driver asks the app to deliver input to itself
// ("input"): WaylandConnection feeds it through the same code the compositor's events take. Screen coordinates are the
// toplevel's (plan 7.11), the same ones findView reports; one event unit is one screen pixel.
//
// Each event is delivered by a task of its own, after the reply: an event that opens a menu runs the menu's modal loop
// until it closes, and the driver has to be able to talk to the app (popupMenu, more input) meanwhile. The events still
// come before any later request, which is answered by idle work, run only once posted tasks are done.
#include "wayland.h"
#include "../../automation_platform.h"
#include "../../common/menupopup.h"
#include "../../common/messagebox.h"

#include "newui/automation.h"
#include "newui/menus.h"
#include "newui/runloop.h"

#include <cstdlib>
#include <filesystem>

namespace newui {
namespace detail {

std::string automationSocketPath(const std::string& name) {
    const char* runtime = std::getenv("XDG_RUNTIME_DIR");
    const std::filesystem::path folder = runtime != nullptr && *runtime != '\0' ? std::filesystem::path(runtime)
                                                                               : std::filesystem::temp_directory_path();
    return (folder / (name + ".sock")).string();
}

// The window injected keys go to: the one with the keyboard (a modal dialog rather than the window it disabled); with
// none of ours, the window injected input goes to.
bool isInFront(const RootView& root) {
    WaylandWindow* window = windowOf(root.windowHandle());
    if (window == nullptr) {
        return false;
    }
    WaylandConnection* connection = WaylandConnection::existing();
    WaylandWindow* keys = connection != nullptr ? connection->injectedKeyWindow() : WaylandWindow::injectionTarget();
    return keys != nullptr && window->toplevel() == keys->toplevel();
}

bool isShowing(const RootView& root) {
    return windowOf(root.windowHandle()) != nullptr;
}

void addOpenDialogsAndPopups(std::vector<RootView*>&) {}

double inputScale(const RootView&) {
    return 1.0;
}

// The menu newui draws (common/menupopup.h); this runs on the server's thread, which is why it reads a snapshot.
bool openPopupMenuItems(std::string& items, std::string& error) {
    std::vector<OpenMenuItem> open;
    if (!openMenuItems(open)) {
        error = "no menu is open";
        return false;
    }
    for (const OpenMenuItem& item : open) {
        items += (items.empty() ? "" : ",") + std::string("{\"text\":") + jsonQuote(item.text) +
            ",\"separator\":" + (item.separator ? "true" : "false") + ",\"enabled\":" + (item.enabled ? "true" : "false") +
            ",\"checked\":" + (item.checked ? "true" : "false") + ",\"hasSubmenu\":" + (item.hasSubmenu ? "true" : "false") +
            ",\"x\":" + std::to_string(int(item.box.left())) + ",\"y\":" + std::to_string(int(item.box.top())) +
            ",\"w\":" + std::to_string(int(item.box.width())) + ",\"h\":" + std::to_string(int(item.box.height())) + "}";
    }
    return true;
}

// A message box's views are the library's, not the app's: exposed as each box comes up, so a GUI test can press its
// buttons. Installed when this file is linked in (an app built for automation).
namespace {
const bool messageBoxesExposed = (setMessageBoxShownHook([](RootView& root) { Automation::expose(root); }), true);
}

bool injectInput(const std::vector<AutomationInput>& events, std::string& error) {
    WaylandConnection* connection = WaylandConnection::existing();
    if (connection == nullptr) {
        error = "no Wayland connection";
        return false;
    }
    if (WaylandWindow::injectionTarget() == nullptr) {
        error = "the app has no window shown";
        return false;
    }
    for (const AutomationInput& event : events) {
        RunLoop::current().post([event]() {
            WaylandConnection* c = WaylandConnection::existing();
            if (c == nullptr) {
                return;
            }
            using Kind = AutomationInput::Kind;
            switch (event.kind) {
                case Kind::Move: c->injectMove(Point(float(event.x), float(event.y))); break;
                case Kind::ButtonDown: c->injectButton(event.button, true); break;
                case Kind::ButtonUp: c->injectButton(event.button, false); break;
                case Kind::Wheel: c->injectWheel(event.notches); break;
                case Kind::KeyDown: c->injectKey(event.vk, true); break;
                case Kind::KeyUp: c->injectKey(event.vk, false); break;
                case Kind::Text: c->injectText(event.text); break;
            }
        });
    }
    return true;
}

}
}
