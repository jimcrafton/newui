// The Wayland half of Automation (docs/linux-wayland-port-plan.md 7.16). The socket server is
// src/common/automation_unixsocket.cpp; its endpoint called <name> is $XDG_RUNTIME_DIR/<name>.sock (a private,
// per-user folder), else <temporary folder>/<name>.sock.
//
// A Wayland client can't send input to another program, so the driver asks the app to deliver input to itself
// ("input"): WaylandConnection feeds it through the same code the compositor's events take. Screen coordinates are the
// toplevel's (plan 7.11), the same ones findView reports; one event unit is one screen pixel.
#include "wayland.h"
#include "../../automation_platform.h"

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

// The window with the keyboard; with none of ours, the window injected input goes to.
bool isInFront(const RootView& root) {
    WaylandWindow* window = windowOf(root.windowHandle());
    if (window == nullptr) {
        return false;
    }
    WaylandConnection* connection = WaylandConnection::existing();
    WaylandWindow* focus = connection != nullptr ? connection->keyboardWindow() : nullptr;
    WaylandWindow* front = focus != nullptr ? focus->toplevel() : WaylandWindow::injectionTarget();
    return window->toplevel() == front;
}

double inputScale(const RootView&) {
    return 1.0;
}

bool openPopupMenuItems(std::string&, std::string& error) {
    error = "popupMenu: there are no native menus on Linux";
    return false;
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
    using Kind = AutomationInput::Kind;
    for (const AutomationInput& event : events) {
        switch (event.kind) {
            case Kind::Move: connection->injectMove(Point(float(event.x), float(event.y))); break;
            case Kind::ButtonDown: connection->injectButton(event.button, true); break;
            case Kind::ButtonUp: connection->injectButton(event.button, false); break;
            case Kind::Wheel: connection->injectWheel(event.notches); break;
            case Kind::KeyDown: connection->injectKey(event.vk, true); break;
            case Kind::KeyUp: connection->injectKey(event.vk, false); break;
            case Kind::Text: connection->injectText(event.text); break;
        }
    }
    return true;
}

}
}
