// The macOS half of ToolFrame: a titled, resizable utility NSPanel attached to its owner window. It takes the keyboard only
// if activatesOnClick() (WS_EX_NOACTIVATE on Windows), and its close button hides it.
#include "newui/toolframe.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>

using newui::detail::MacAccess;

@interface NUIToolFramePanel : NSPanel <NSWindowDelegate>
// Null once the ToolFrame has let go of this panel.
@property (nonatomic, assign) newui::ToolFrame* tool;
@property (nonatomic, assign) BOOL takesKeyboard;
@property (nonatomic, weak) NSWindow* ownerWindow;  // kept while hidden, when there is no parentWindow
@property (nonatomic, strong) id ownerObserver;
@end

@implementation NUIToolFramePanel

- (BOOL)canBecomeKeyWindow { return _takesKeyboard; }
- (BOOL)canBecomeMainWindow { return NO; }

- (BOOL)windowShouldClose:(NSWindow*)window {
    if (newui::ToolFrame* tool = _tool) {
        tool->hide();
        tool->onClosed(*tool);
    }
    return NO;
}

// Only reached by -close: the owner closing, or the ToolFrame being destroyed.
- (void)windowWillClose:(NSNotification*)notification {
    if (_ownerObserver != nil) {
        [NSNotificationCenter.defaultCenter removeObserver:_ownerObserver];
        _ownerObserver = nil;
    }
    newui::ToolFrame* tool = _tool;
    if (tool == nullptr) {
        return;
    }
    _tool = nullptr;
    [self.parentWindow removeChildWindow:self];
    MacAccess::destroy(*tool);
    if (tool->frameHandle() != nullptr) {
        CFAutorelease(tool->frameHandle());  // AppKit is still closing the window
        MacAccess::setFrameHandle(*tool, nullptr);
    }
}

- (void)windowDidResize:(NSNotification*)notification {
    if (_tool == nullptr) {
        return;
    }
    const NSSize points = [self contentRectForFrameRect:self.frame].size;
    const CGFloat scale = self.backingScaleFactor;
    MacAccess::sizeChange(*_tool, newui::Size(float(points.width * scale), float(points.height * scale)));
    MacAccess::updateViewBounds(*_tool);
}

- (void)windowDidMove:(NSNotification*)notification {
    if (_tool == nullptr) {
        return;
    }
    const CGFloat scale = self.backingScaleFactor;
    newui::Point position(float(self.frame.origin.x * scale),
                          float((newui::detail::primaryScreenHeight() - NSMaxY(self.frame)) * scale));
    _tool->onPosChanged(*_tool, position);
}

@end

namespace newui {

    namespace {

        NUIToolFramePanel* panelFrom(NativeWindowHandle handle) {
            return (__bridge NUIToolFramePanel*)handle;
        }

    }

    ToolFrame::ToolFrame() {
    }

    ToolFrame::~ToolFrame() {
        // Frame::~Frame() throws if the window is still alive, so it goes first.
        [panelFrom(frameHandle()) close];
    }

    bool ToolFrame::initialize(NativeWindowHandle owner) {
        if (NSApp == nil || owner == nullptr) {
            return false;
        }
        owner_ = owner;
        NSWindow* ownerWindow = (__bridge NSWindow*)owner;
        const CGFloat scale = detail::scaleOf(ownerWindow);

        NSRect outer = detail::screenRectFrom(getBounds(), scale);
        if (outer.size.width <= 0 || outer.size.height <= 0) {
            outer.size = NSMakeSize(240, 180);
        }
        const NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable | NSWindowStyleMaskResizable |
                                        NSWindowStyleMaskUtilityWindow | NSWindowStyleMaskNonactivatingPanel;
        NUIToolFramePanel* panel =
            [[NUIToolFramePanel alloc] initWithContentRect:[NSPanel contentRectForFrameRect:outer styleMask:style]
                                                 styleMask:style
                                                   backing:NSBackingStoreBuffered
                                                     defer:NO];
        panel.releasedWhenClosed = NO;
        panel.hidesOnDeactivate = NO;
        panel.floatingPanel = NO;  // above its owner, not above other applications
        panel.title = [NSString stringWithUTF8String:title_.c_str()] ?: @"";
        panel.tool = this;
        panel.takesKeyboard = activatesOnClick_;
        panel.ownerWindow = ownerWindow;

        frameHandle_ = (void*)CFBridgingRetain(panel);
        if (!frameCreated()) {
            panel.tool = nullptr;
            CFRelease(frameHandle_);
            frameHandle_ = nullptr;
            return false;
        }
        panel.delegate = panel;

        __weak NUIToolFramePanel* weakPanel = panel;
        panel.ownerObserver = [NSNotificationCenter.defaultCenter
            addObserverForName:NSWindowWillCloseNotification object:ownerWindow queue:nil
                    usingBlock:^(NSNotification*) { [weakPanel close]; }];

        updateViewBounds();
        return true;
    }

    void ToolFrame::setActivatesOnClick(bool activates) {
        activatesOnClick_ = activates;
        NUIToolFramePanel* panel = panelFrom(frameHandle());
        panel.takesKeyboard = activates;
        if (!activates && panel.keyWindow) {
            [panel.ownerWindow makeKeyWindow];
        }
    }

    void ToolFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
        NUIToolFramePanel* panel = panelFrom(frameHandle());
        if (panel != nil) {
            [panel setFrame:detail::screenRectFrom(screenBounds, detail::scaleOf(panel.ownerWindow)) display:NO];
            updateViewBounds();
        }
    }

    void ToolFrame::show() {
        NUIToolFramePanel* panel = panelFrom(frameHandle());
        if (panel == nil) {
            return;
        }
        const CGFloat scale = panel.backingScaleFactor;
        panel.minSize = NSMakeSize(minimumSize_.width / scale, minimumSize_.height / scale);
        rootView().repaintNow();
        if (panel.parentWindow == nil) {
            [panel.ownerWindow addChildWindow:panel ordered:NSWindowAbove];
        }
        [panel orderFront:nil];
    }

    void ToolFrame::hide() {
        NUIToolFramePanel* panel = panelFrom(frameHandle());
        if (panel == nil) {
            return;
        }
        if (panel.keyWindow) {
            [panel.ownerWindow makeKeyWindow];
        }
        // Ordering out a child window leaves it attached, and AppKit would bring it back with its parent.
        [panel.parentWindow removeChildWindow:panel];
        [panel orderOut:nil];
    }

    bool ToolFrame::isVisible() const {
        return panelFrom(frameHandle()).visible;
    }

    bool ToolFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
