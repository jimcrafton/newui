// The macOS half of Automation. The socket server is src/common/automation_unixsocket.cpp; its endpoint called <name> is
// <temporary folder>/<name>.sock.
#include "../automation_platform.h"

#include "newui/rootview.h"

#import <AppKit/AppKit.h>

#include <filesystem>

namespace newui {
namespace detail {

std::string automationSocketPath(const std::string& name) {
    return (std::filesystem::temp_directory_path() / (name + ".sock")).string();
}

bool isInFront(const RootView& root) {
    NSView* view = (__bridge NSView*)root.windowHandle();
    return view != nil && view.window.isKeyWindow;
}

bool isShowing(const RootView& root) {
    NSView* view = (__bridge NSView*)root.windowHandle();
    return view != nil && view.window.isVisible;
}

void addOpenDialogsAndPopups(std::vector<RootView*>&) {}

double inputScale(const RootView& root) {
    NSView* view = (__bridge NSView*)root.windowHandle();
    return view != nil && view.window != nil ? view.window.backingScaleFactor : 1.0;
}

bool openPopupMenuItems(std::string&, std::string& error) {
    error = "popupMenu is not supported on macOS yet";   // TODO(macport): walk the NSMenu that is tracking
    return false;
}

bool injectInput(const std::vector<AutomationInput>&, std::string& error) {
    error = "input is sent as real events on macOS (CGEvent)";
    return false;
}

}
}
