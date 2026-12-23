// The macOS half of controls.cpp's native-window touchpoints (see src/controls_platform.h). The drawing hooks, shared with
// iOS, are in src/apple/controls_apple.cpp.
#include "../controls_platform.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>

namespace newui::detail {

    unsigned doubleClickMilliseconds() { return unsigned(NSEvent.doubleClickInterval * 1000.0); }
    float doubleClickSlopX() { return 2.0f * float(scaleOf(nil)); }
    float doubleClickSlopY() { return 2.0f * float(scaleOf(nil)); }

    void destroyPopupWindow(NativeWindowHandle window) { closePopupPanel(window); }

    NativeWindowHandle popupOwnerWindow(RootView& root) {
        if (Frame* frame = root.getFrame()) {
            return frame->frameHandle();
        }
        NSView* view = (__bridge NSView*)root.windowHandle();
        return view != nil ? (__bridge void*)view.window : nullptr;
    }

    bool workAreaAround(NativeWindowHandle owner, float& top, float& bottom) {
        NSWindow* window = (__bridge NSWindow*)owner;
        NSScreen* screen = window.screen;
        if (screen == nil) {
            return false;
        }
        const CGFloat scale = scaleOf(window);
        const NSRect visible = screen.visibleFrame;
        top = float((primaryScreenHeight() - NSMaxY(visible)) * scale);
        bottom = float((primaryScreenHeight() - NSMinY(visible)) * scale);
        return true;
    }

    void focusNativeWindow(RootView& root) {
        NSView* view = (__bridge NSView*)root.windowHandle();
        [view.window makeFirstResponder:view];
    }

}
