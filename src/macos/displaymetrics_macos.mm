// DisplayMetrics::forWindow(): the window's backing scale factor, as a DPI relative to the 96 baseline.
#include "newui/displayunit.h"

#import <AppKit/AppKit.h>

namespace newui {

    DisplayMetrics DisplayMetrics::forWindow(NativeWindowHandle handle) {
        // Either an NSWindow (a Frame's handle) or an NSView (a RootView's).
        id object = (__bridge id)handle;
        NSWindow* window = nil;
        if ([object isKindOfClass:NSWindow.class]) {
            window = object;
        } else if ([object isKindOfClass:NSView.class]) {
            window = ((NSView*)object).window;
        }
        const CGFloat scale = window != nil ? window.backingScaleFactor : 1.0;
        return forDpi(static_cast<unsigned>(kBaselineDpi * scale + 0.5));
    }

}
