// Light/Dark on the Mac: what the application (or, lacking one, the system) looks like. NUIRootView reports changes.
#import <AppKit/AppKit.h>

#include "../uicolormanager_platform.h"

#include <atomic>

namespace newui {
namespace detail {

    std::optional<bool> systemDarkMode() {
        // AppKit is for the main thread; elsewhere, the last answer it gave.
        static std::atomic<bool> dark{ false };
        if (NSThread.isMainThread) {
            NSAppearance* appearance = NSApp != nil ? NSApp.effectiveAppearance : NSAppearance.currentDrawingAppearance;
            NSAppearanceName name = [appearance bestMatchFromAppearancesWithNames:@[ NSAppearanceNameAqua, NSAppearanceNameDarkAqua ]];
            dark = [name isEqualToString:NSAppearanceNameDarkAqua];
        }
        return dark.load();
    }

}
}
