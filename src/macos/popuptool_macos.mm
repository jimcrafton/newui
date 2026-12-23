// The macOS window of a PopupTool: a borderless, transparent NSPanel attached to its owner. Unlike PopupFrame's it takes the
// keyboard, and losing it is what the shared code hears as lost focus (WM_KILLFOCUS on Windows).
#include "newui/popuptool.h"
#include "../common/popuptool_platform.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <objc/runtime.h>

using newui::detail::MacAccess;

@interface NUIToolPopupPanel : NSPanel <NSWindowDelegate>
@property (nonatomic, strong) id ownerObserver;
@end

@implementation NUIToolPopupPanel

- (BOOL)canBecomeKeyWindow { return YES; }
- (BOOL)canBecomeMainWindow { return NO; }

- (void)windowDidResignKey:(NSNotification*)notification {
    if (newui::RootView* root = newui::RootView::fromWindow((__bridge void*)self.contentView)) {
        MacAccess::lostFocus(*root);
    }
}

@end

namespace {

    // What keeps the panel alive: its content view, until the RootView lets go of that.
    const char kPanelKey = 0;

    NUIToolPopupPanel* panelOf(NSView* view) {
        return view != nil ? objc_getAssociatedObject(view, &kPanelKey) : nil;
    }

}

namespace newui::detail {

    void attachPopupToolPanel(NSView* view, NativeWindowHandle owner, const Rect& bounds) {
        id object = (__bridge id)owner;
        NSWindow* ownerWindow = [object isKindOfClass:NSView.class] ? ((NSView*)object).window : (NSWindow*)object;
        const CGFloat scale = scaleOf(ownerWindow);

        NUIToolPopupPanel* panel = [[NUIToolPopupPanel alloc]
            initWithContentRect:screenRectFrom(bounds, scale)
                      styleMask:NSWindowStyleMaskBorderless | NSWindowStyleMaskNonactivatingPanel
                        backing:NSBackingStoreBuffered
                          defer:NO];
        panel.releasedWhenClosed = NO;
        panel.hidesOnDeactivate = NO;
        panel.animationBehavior = NSWindowAnimationBehaviorNone;
        panel.opaque = NO;
        panel.backgroundColor = NSColor.clearColor;
        panel.hasShadow = YES;  // follows the shape of what is drawn
        panel.delegate = panel;
        panel.contentView = view;
        view.layer.contentsScale = scale;
        objc_setAssociatedObject(view, &kPanelKey, panel, OBJC_ASSOCIATION_RETAIN_NONATOMIC);

        // The attachment to the owner, which show() makes, is what returnFocus and the scale go by.
        [ownerWindow addChildWindow:panel ordered:NSWindowAbove];

        __weak NUIToolPopupPanel* weakPanel = panel;
        panel.ownerObserver = [NSNotificationCenter.defaultCenter
            addObserverForName:NSWindowWillCloseNotification object:ownerWindow queue:nil
                    usingBlock:^(NSNotification*) {
                        NUIToolPopupPanel* closing = weakPanel;
                        if (closing == nil) {
                            return;
                        }
                        [closing.parentWindow removeChildWindow:closing];
                        [closing orderOut:nil];
                        if (auto* popup = dynamic_cast<PopupTool*>(RootView::fromWindow((__bridge void*)closing.contentView))) {
                            popup->dismiss();
                        }
                    }];
    }

    void showPopupToolPanel(NSView* view) {
        NUIToolPopupPanel* panel = panelOf(view);
        if (panel == nil) {
            return;
        }
        panel.level = NSFloatingWindowLevel;  // attaching a child resets it
        [panel makeKeyAndOrderFront:nil];
        [panel invalidateShadow];
    }

    void closePopupToolPanel(NSView* view) {
        NUIToolPopupPanel* panel = panelOf(view);
        if (panel == nil) {
            return;
        }
        panel.delegate = nil;
        if (panel.ownerObserver != nil) {
            [NSNotificationCenter.defaultCenter removeObserver:panel.ownerObserver];
            panel.ownerObserver = nil;
        }
        [panel.parentWindow removeChildWindow:panel];
        [panel orderOut:nil];
        [panel close];
        objc_setAssociatedObject(view, &kPanelKey, nil, OBJC_ASSOCIATION_RETAIN_NONATOMIC);
    }

    void placePopupToolWindow(NativeWindowHandle window, const Rect& screenBounds) {
        if (NUIToolPopupPanel* panel = panelOf((__bridge NSView*)window)) {
            [panel setFrame:screenRectFrom(screenBounds, scaleOf(panel.parentWindow)) display:NO];
        }
    }

    void presentPopupToolImage(NativeWindowHandle window, const BLImage& image) {
        NSView* view = (__bridge NSView*)window;
        setLayerImage(view, image);
        [panelOf(view) invalidateShadow];
    }

    void returnFocusToPopupToolOwner(NativeWindowHandle window) {
        NUIToolPopupPanel* panel = panelOf((__bridge NSView*)window);
        if (panel.keyWindow) {
            [panel.parentWindow makeKeyWindow];
        }
    }

}
