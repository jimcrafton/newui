#pragma once
// The OS-specific parts of Automation (automation.cpp has the protocol).
#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace newui {

class RootView;

namespace detail {

    std::string jsonQuote(const std::string& text);   // automation.cpp

    // The number of the driver's last marker that came in as input; "idle" says it (automation.cpp).
    void inputMarkSeen(int mark);

    // Whether root is in the window the user is working in.
    bool isInFront(const RootView& root);

    // Whether root's window is showing.
    bool isShowing(const RootView& root);

    // Adds the windows a driver must reach without the app exposing them: every open Dialog and showing PopupFrame of the
    // UI thread not in roots yet. Windows only so far; elsewhere the app exposes them.
    void addOpenDialogsAndPopups(std::vector<RootView*>& roots);

    // Screen units in the replies per unit of the OS's input events, for root's window: 1 on Windows, the backing scale
    // on macOS (replies are device pixels, events are points).
    double inputScale(const RootView& root);

    // The items of the native popup menu that is open, as comma-separated JSON objects; false (and why) when there is none.
    bool openPopupMenuItems(std::string& items, std::string& error);

    // One event of the "input" command: input the app delivers to itself, for platforms where a test driver cannot send
    // real input to another program (Wayland). Points are screen pixels, as in findView's replies.
    struct AutomationInput {
        enum class Kind { Move, ButtonDown, ButtonUp, Wheel, KeyDown, KeyUp, Text };
        Kind kind = Kind::Move;
        double x = 0, y = 0;            // Move
        int button = 0;                 // ButtonDown/Up: 0 left, 1 right, 2 middle
        int notches = 0;                // Wheel: positive is up (away from the user)
        std::uint32_t vk = 0;           // KeyDown/Up: newui's virtual key (keyboard_constants.h)
        std::string text;               // Text: characters typed, UTF-8, layout-independent
    };

    // Delivers events in order, as if they came from the OS; false (and why) where real input is used instead.
    bool injectInput(const std::vector<AutomationInput>& events, std::string& error);

    // Where the socket for an endpoint name goes (macOS and Linux; src/common/automation_unixsocket.cpp serves it).
    std::string automationSocketPath(const std::string& name);

    // Serves newline-delimited requests on a background thread, for this user only; answer is called on that thread.
    // False when a server is already running or the endpoint cannot be made.
    bool startAutomationServer(const std::string& name, std::size_t uiThread, std::function<std::string(const std::string&)> answer);
    void stopAutomationServer();

}
}
