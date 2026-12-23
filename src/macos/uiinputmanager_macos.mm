// macOS half of uiinputmanager_platform.h.
#include "../uiinputmanager_platform.h"
#include "coordinates.h"

#import <AppKit/AppKit.h>

namespace newui {

    namespace detail {

        namespace {
            // A RootView's handle is its NSView; a top-level window's is the NSWindow.
            NSWindow* windowOf(NativeWindowHandle handle) {
                id object = (__bridge id)handle;
                if ([object isKindOfClass:NSWindow.class]) {
                    return (NSWindow*)object;
                }
                if ([object isKindOfClass:NSView.class]) {
                    return ((NSView*)object).window;
                }
                return nil;
            }
        }

        NativeWindowHandle topLevelWindowOf(NativeWindowHandle window) {
            NSWindow* top = windowOf(window);
            return top != nil ? (__bridge NativeWindowHandle)top : nullptr;
        }

        // A popup or tool panel is a child window of its owner (popupframe_macos.mm); a sheet belongs to the window it is on.
        NativeWindowHandle ownerWindowOf(NativeWindowHandle topLevel) {
            NSWindow* window = windowOf(topLevel);
            NSWindow* owner = window.parentWindow ?: window.sheetParent;
            return owner != nil ? (__bridge NativeWindowHandle)owner : nullptr;
        }

        // NSCursor counts hide/unhide calls, as Windows does; UIInputManager keeps them balanced.
        void hidePointer() {
            [NSCursor hide];
        }

        void showPointer() {
            [NSCursor unhide];
        }

        bool pointerScreenPosition(Point& screen) {
            const NSPoint at = NSEvent.mouseLocation;   // points, from the primary screen's bottom-left
            const CGFloat scale = scaleOf(nil);
            screen = Point(float(at.x * scale), float((primaryScreenHeight() - at.y) * scale));
            return true;
        }

        bool setPointerScreenPosition(const Point& screen) {
            // Quartz display coordinates: points from the primary screen's top-left.
            const CGFloat scale = scaleOf(nil);
            if (CGWarpMouseCursorPosition(CGPointMake(screen.x / scale, screen.y / scale)) != kCGErrorSuccess) {
                return false;
            }
            CGAssociateMouseAndMouseCursorPosition(true);   // the mouse moves the pointer again straight away
            return true;
        }

    }

}
