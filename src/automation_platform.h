#pragma once
// The OS-specific parts of Automation (automation.cpp has the protocol).
#include <cstddef>
#include <functional>
#include <string>

namespace newui {

class RootView;

namespace detail {

    std::string jsonQuote(const std::string& text);   // automation.cpp

    // Whether root is in the window the user is working in.
    bool isInFront(const RootView& root);

    // Screen units in the replies per unit of the OS's input events, for root's window: 1 on Windows, the backing scale
    // on macOS (replies are device pixels, events are points).
    double inputScale(const RootView& root);

    // The items of the native popup menu that is open, as comma-separated JSON objects; false (and why) when there is none.
    bool openPopupMenuItems(std::string& items, std::string& error);

    // Serves newline-delimited requests on a background thread, for this user only; answer is called on that thread.
    // False when a server is already running or the endpoint cannot be made.
    bool startAutomationServer(const std::string& name, std::size_t uiThread, std::function<std::string(const std::string&)> answer);
    void stopAutomationServer();

}
}
