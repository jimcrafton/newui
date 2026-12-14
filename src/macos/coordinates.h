#pragma once
// newui works in device pixels with a top-left origin (as on Windows); AppKit works in points, with screen coordinates
// measured from the bottom-left of the primary screen.
#import <AppKit/AppKit.h>

#include "newui/geometry.h"

namespace newui {

    namespace detail {

        inline CGFloat scaleOf(NSWindow* window) {
            if (window != nil) {
                return window.backingScaleFactor;
            }
            NSScreen* primary = NSScreen.screens.firstObject;
            return primary != nil ? primary.backingScaleFactor : 1.0;
        }

        inline CGFloat primaryScreenHeight() {
            NSScreen* primary = NSScreen.screens.firstObject;
            return primary != nil ? NSMaxY(primary.frame) : 0.0;
        }

        // A rect in screen pixels as an AppKit screen rect.
        inline NSRect screenRectFrom(const Rect& pixels, CGFloat scale) {
            const CGFloat height = pixels.size().height / scale;
            return NSMakeRect(pixels.left() / scale, primaryScreenHeight() - pixels.top() / scale - height,
                              pixels.size().width / scale, height);
        }

    }

}
