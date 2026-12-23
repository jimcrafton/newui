// The macOS half of PopupFrame: a borderless, non-activating NSPanel attached to its owner window. It never becomes key, so
// the keyboard stays with whatever opened it (WS_EX_NOACTIVATE on Windows), and event monitors stand in for the mouse hook
// that dismisses it on a click elsewhere.
#include "newui/popupframe.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

using newui::detail::MacAccess;

@interface NUIPopupPanel : NSPanel <NSWindowDelegate>
// Null once the PopupFrame has let go of this panel.
@property (nonatomic, assign) newui::PopupFrame* popup;
@end

@implementation NUIPopupPanel

- (BOOL)canBecomeKeyWindow { return NO; }
- (BOOL)canBecomeMainWindow { return NO; }

// The panel is its own delegate. Closing it is how it is destroyed (hide() only orders it out).
- (void)windowWillClose:(NSNotification*)notification {
    newui::PopupFrame* popup = _popup;
    if (popup == nullptr) {
        return;
    }
    _popup = nullptr;
    [self.parentWindow removeChildWindow:self];
    MacAccess::destroy(*popup);
    if (popup->frameHandle() != nullptr) {
        CFAutorelease(popup->frameHandle());  // AppKit is still closing the window
        MacAccess::setFrameHandle(*popup, nullptr);
    }
}

@end

// What PopupFrame::mouseHook_ holds while the popup is shown.
@interface NUIPopupWatch : NSObject
@property (nonatomic, strong) NSMutableArray* monitors;
@property (nonatomic, strong) NSMutableArray* observers;
@end

@implementation NUIPopupWatch
@end

namespace newui {

    namespace {

        void dismiss(PopupFrame& popup) {
            popup.hide();
            popup.onDismissed(popup);
        }

    }

    namespace detail {

        void closePopupPanel(NativeWindowHandle handle) {
            [(__bridge NSWindow*)handle close];
        }

    }

    PopupFrame::PopupFrame() {
    }

    PopupFrame::~PopupFrame() {
        removeOutsideClickHook();
        // Frame::~Frame() throws if the window is still alive, so it goes first.
        detail::closePopupPanel(frameHandle());
    }

    bool PopupFrame::initialize(NativeWindowHandle owner) {
        if (NSApp == nil || owner == nullptr) {
            return false;
        }
        owner_ = owner;

        const CGFloat scale = detail::scaleOf((__bridge NSWindow*)owner);
        NSUInteger style = NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel;
        NUIPopupPanel* panel = [[NUIPopupPanel alloc] initWithContentRect:detail::screenRectFrom(bounds_, scale)
                                                                styleMask:style
                                                                  backing:NSBackingStoreBuffered
                                                                    defer:NO];
        panel.releasedWhenClosed = NO;
        panel.hidesOnDeactivate = NO;  // deactivation dismisses it instead, so that DropDownList hears about it
        panel.animationBehavior = NSWindowAnimationBehaviorNone;
        panel.level = NSPopUpMenuWindowLevel;
        panel.opaque = NO;
        panel.backgroundColor = NSColor.clearColor;
        panel.hasShadow = YES;
        panel.popup = this;

        frameHandle_ = (void*)CFBridgingRetain(panel);
        if (!frameCreated()) {
            panel.popup = nullptr;
            CFRelease(frameHandle_);
            frameHandle_ = nullptr;
            return false;
        }
        panel.delegate = panel;

        // Rounded corners and a hairline border, as AppKit's own pop-up lists have.
        CALayer* layer = panel.contentView.layer;
        layer.cornerRadius = 6.0;
        layer.masksToBounds = YES;
        layer.borderWidth = 0.5;
        layer.borderColor = [NSColor colorWithWhite:0.5 alpha:0.5].CGColor;

        updateViewBounds();
        return true;
    }

    void PopupFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
        NSWindow* panel = (__bridge NSWindow*)frameHandle_;
        if (panel != nil) {
            const CGFloat scale = detail::scaleOf((__bridge NSWindow*)owner_);
            [panel setFrame:detail::screenRectFrom(screenBounds, scale) display:NO];
            updateViewBounds();  // setBounds() ran before the window had its new size
        }
    }

    void PopupFrame::show() {
        NSWindow* panel = (__bridge NSWindow*)frameHandle_;
        if (panel == nil) {
            return;
        }
        rootView().repaintNow();
        NSWindow* owner = (__bridge NSWindow*)owner_;
        if (panel.parentWindow == nil) {
            [owner addChildWindow:panel ordered:NSWindowAbove];
        }
        panel.level = NSPopUpMenuWindowLevel;  // attaching a child resets it
        [panel orderFront:nil];
        [panel invalidateShadow];  // the shadow follows the content, which has only now been drawn
        installOutsideClickHook();
    }

    void PopupFrame::hide() {
        NSWindow* panel = (__bridge NSWindow*)frameHandle_;
        if (panel == nil) {
            return;
        }
        removeOutsideClickHook();
        // Ordering out a child window leaves it attached, and AppKit would bring it back with its parent.
        [panel.parentWindow removeChildWindow:panel];
        [panel orderOut:nil];
    }

    bool PopupFrame::isVisible() const {
        NSWindow* panel = (__bridge NSWindow*)frameHandle_;
        return panel != nil && panel.visible;
    }

    void PopupFrame::installOutsideClickHook() {
        if (mouseHook_ != nullptr) {
            return;
        }
        NUIPopupWatch* watch = [[NUIPopupWatch alloc] init];
        watch.monitors = [NSMutableArray array];
        watch.observers = [NSMutableArray array];

        PopupFrame* self = this;
        NSWindow* panel = (__bridge NSWindow*)frameHandle_;
        const NSEventMask downs = NSEventMaskLeftMouseDown | NSEventMaskRightMouseDown | NSEventMaskOtherMouseDown;

        // A click elsewhere in this application only closes the popup: it is swallowed, as on Windows.
        id local = [NSEvent addLocalMonitorForEventsMatchingMask:downs handler:^NSEvent*(NSEvent* event) {
            if (event.window == panel) {
                return event;
            }
            dismiss(*self);
            return nil;
        }];
        if (local != nil) {
            [watch.monitors addObject:local];
        }
        // Clicks in other applications can only be observed.
        id global = [NSEvent addGlobalMonitorForEventsMatchingMask:downs handler:^(NSEvent*) { dismiss(*self); }];
        if (global != nil) {
            [watch.monitors addObject:global];
        }

        NSNotificationCenter* center = NSNotificationCenter.defaultCenter;
        // By value: a block copies what it names, but a reference captured by this lambda would be copied as a reference.
        auto observe = [watch, center, self](NSNotificationName name, id object) {
            [watch.observers addObject:[center addObserverForName:name object:object queue:nil
                                                       usingBlock:^(NSNotification*) { dismiss(*self); }]];
        };
        NSWindow* owner = (__bridge NSWindow*)owner_;
        observe(NSWindowDidResignKeyNotification, owner);
        observe(NSWindowDidResizeNotification, owner);
        observe(NSWindowWillCloseNotification, owner);
        observe(NSApplicationDidResignActiveNotification, NSApp);

        mouseHook_ = (void*)CFBridgingRetain(watch);
    }

    void PopupFrame::removeOutsideClickHook() {
        if (mouseHook_ == nullptr) {
            return;
        }
        NUIPopupWatch* watch = CFBridgingRelease(mouseHook_);
        mouseHook_ = nullptr;
        for (id monitor in watch.monitors) {
            [NSEvent removeMonitor:monitor];
        }
        for (id observer in watch.observers) {
            [NSNotificationCenter.defaultCenter removeObserver:observer];
        }
    }

    NativeLResult PopupFrame::MouseHookProc(int, NativeWParam, NativeLParam) {
        return 0;  // Windows only
    }

    bool PopupFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
