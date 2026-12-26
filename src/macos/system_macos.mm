// The Mac's half of system.h: keys, screens and the Finder. The rest: src/apple/system_apple.cpp.
#include "newui/system.h"
#include "../system_platform.h"
#include "coordinates.h"
#include "newui/keyboard_constants.h"

#import <AppKit/AppKit.h>

namespace newui {

    // TODO(macport): only the keys an application watches while it is busy; the others answer false.
    bool isKeyDown(std::uint32_t key) {
        const auto down = [](CGKeyCode code) { return CGEventSourceKeyState(kCGEventSourceStateCombinedSessionState, code) != 0; };
        switch (key) {
            case vkEscape: return down(53);
            case vkSpaceBar: return down(49);
            case vkReturn: return down(36) || down(76);
            case vkShift: return down(56) || down(60);
            case vkAlt: return down(58) || down(61);
            default: return false;
        }
    }

    bool isApplicationActive() { return NSApp != nil && NSApp.active; }

    std::vector<Screen> screens() {
        std::vector<Screen> found;
        const auto pixels = [](NSRect r, CGFloat scale) {
            return Rect(float(r.origin.x * scale), float((detail::primaryScreenHeight() - NSMaxY(r)) * scale),
                        float(r.size.width * scale), float(r.size.height * scale));
        };
        for (NSScreen* each in NSScreen.screens) {
            Screen screen;
            screen.name = each.localizedName.UTF8String;
            screen.bounds = pixels(each.frame, each.backingScaleFactor);
            screen.workArea = pixels(each.visibleFrame, each.backingScaleFactor);
            screen.primary = found.empty();
            found.push_back(screen);
        }
        return found;
    }

    namespace detail {

        bool openNativeFolder(const std::string& path) {
            NSString* folder = [NSString stringWithUTF8String:path.c_str()];
            return folder != nil && [NSWorkspace.sharedWorkspace openURL:[NSURL fileURLWithPath:folder isDirectory:YES]];
        }

    }

}
