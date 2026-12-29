// The macOS half of Frame: one NSWindow per Frame, with a delegate doing what Frame's WndProc does on Windows. Everything
// else is src/frame.cpp.
// Frame bounds are device pixels with a top-left origin, and include the title bar, as on Windows.
#include "newui/frame.h"
#include "newui/runloop.h"
#include "../frame_platform.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

using newui::detail::MacAccess;

@interface NUIWindowDelegate : NSObject <NSWindowDelegate>
@property (nonatomic, assign) newui::Frame* owner;
@end

@implementation NUIWindowDelegate

- (BOOL)windowShouldClose:(NSWindow*)window {
    if (_owner == nullptr) {
        return YES;
    }
    bool canClose = true;
    _owner->onClosing(*_owner, canClose);
    if (!canClose) {
        return NO;
    }
    _owner->onClosed(*_owner);
    return YES;
}

- (void)windowWillClose:(NSNotification*)notification {
    newui::Frame* frame = _owner;
    if (frame == nullptr) {
        return;
    }
    _owner = nullptr;
    MacAccess::destroy(*frame);

    if (frame->frameHandle() != nullptr) {
        CFAutorelease(frame->frameHandle());  // AppKit is still closing the window
        MacAccess::setFrameHandle(*frame, nullptr);
    }
    // Closing the window ends the application, as on Windows.
    newui::RunLoop::current().quit();
}

- (void)windowDidResize:(NSNotification*)notification {
    NSWindow* window = notification.object;
    if (_owner == nullptr) {
        return;
    }
    newui::Size size;
    if (newui::detail::nativeClientSize((__bridge void*)window, size)) {
        MacAccess::sizeChange(*_owner, size);
        MacAccess::updateViewBounds(*_owner);
    }
}

- (void)windowDidMove:(NSNotification*)notification {
    NSWindow* window = notification.object;
    if (_owner == nullptr) {
        return;
    }
    const CGFloat scale = window.backingScaleFactor;
    newui::Point position(float(window.frame.origin.x * scale),
                          float((newui::detail::primaryScreenHeight() - NSMaxY(window.frame)) * scale));
    _owner->onPosChanged(*_owner, position);
}

@end

namespace newui {

    namespace detail {

        void setNativeTitle(NativeWindowHandle handle, const std::string& title) {
            NSWindow* window = (__bridge NSWindow*)handle;
            window.title = [NSString stringWithUTF8String:title.c_str()] ?: @"";
        }

        bool nativeClientSize(NativeWindowHandle handle, Size& out) {
            NSWindow* window = (__bridge NSWindow*)handle;
            if (window == nil) {
                return false;
            }
            const NSSize points = [window contentRectForFrameRect:window.frame].size;
            const CGFloat scale = window.backingScaleFactor;
            out = Size(float(points.width * scale), float(points.height * scale));
            return true;
        }

        void setNativeFrameBounds(NativeWindowHandle handle, const Rect& bounds) {
            NSWindow* window = (__bridge NSWindow*)handle;
            if (window == nil || bounds.size().width <= 0 || bounds.size().height <= 0) {
                return;
            }
            // The outer frame, as Frame::initialize() makes it; windowDidResize: reports the new client size.
            [window setFrame:screenRectFrom(bounds, scaleOf(window)) display:YES];
        }

        bool nativeIsMaximized(NativeWindowHandle handle) {
            return ((__bridge NSWindow*)handle).zoomed;
        }

        void maximizeNative(NativeWindowHandle handle) {
            NSWindow* window = (__bridge NSWindow*)handle;
            if (!window.zoomed) {
                [window zoom:nil];
            }
        }

        std::string nativeScreenName(NativeWindowHandle handle) {
            NSScreen* screen = ((__bridge NSWindow*)handle).screen;
            return screen != nil ? std::string(screen.localizedName.UTF8String) : std::string();
        }

        // AppKit keeps the size a zoomed window goes back to for itself.
        bool nativeRestoredRect(NativeWindowHandle, Rect&) { return false; }
        void setNativeDarkFrame(NativeWindowHandle, bool) {}

    }

    bool Frame::initialize() {
        // Without Application::run() there is no NSApplication to show a window in.
        if (NSApp == nil) {
            return false;
        }

        const CGFloat scale = detail::scaleOf(nil);
        NSRect outer = NSMakeRect(bounds_.left() / scale, 0, bounds_.size().width / scale, bounds_.size().height / scale);
        if (outer.size.width <= 0 || outer.size.height <= 0) {
            outer.size = NSMakeSize(800, 600);
        }
        outer.origin.y = detail::primaryScreenHeight() - bounds_.top() / scale - outer.size.height;

        const NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable |
                                        NSWindowStyleMaskMiniaturizable | NSWindowStyleMaskResizable;
        NSWindow* window = [[NSWindow alloc] initWithContentRect:[NSWindow contentRectForFrameRect:outer styleMask:style]
                                                       styleMask:style
                                                         backing:NSBackingStoreBuffered
                                                           defer:NO];
        window.releasedWhenClosed = NO;
        window.title = [NSString stringWithUTF8String:title_.c_str()] ?: @"";

        NUIWindowDelegate* delegate = [[NUIWindowDelegate alloc] init];
        delegate.owner = this;
        // NSWindow.delegate is weak: the window keeps its delegate alive.
        objc_setAssociatedObject(window, @selector(delegate), delegate, OBJC_ASSOCIATION_RETAIN_NONATOMIC);

        frameHandle_ = (void*)CFBridgingRetain(window);
        if (!frameCreated()) {
            CFRelease(frameHandle_);
            frameHandle_ = nullptr;
            return false;
        }

        window.delegate = delegate;
        [window makeKeyAndOrderFront:nil];
        Size client;
        if (detail::nativeClientSize(frameHandle_, client)) {
            sizeChange(client);
            updateViewBounds();
        }
        return true;
    }

    Rect Frame::windowRect() const {
        if (frameHandle_ == nullptr) {
            return Rect();
        }
        NSWindow* window = (__bridge NSWindow*)frameHandle_;
        const CGFloat scale = detail::scaleOf(window);
        const NSRect frame = window.frame;
        return Rect(float(frame.origin.x * scale), float((detail::primaryScreenHeight() - NSMaxY(frame)) * scale),
                    float(frame.size.width * scale), float(frame.size.height * scale));
    }

    // Nothing delivers native messages on macOS; events come in through the window delegate and the view.
    bool Frame::handleMessage(NativeMessage, NativeWParam, NativeLParam, NativeLResult&) { return false; }

}
