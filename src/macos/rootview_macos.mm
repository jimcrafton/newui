// The macOS half of RootView: one NSView (NUIRootView) per RootView, which does what RootView's WndProc does on Windows -
// turns native input into mouseDown()/mouseMove()/keyEvent() and so on. Everything else is src/rootview.cpp.
// TODO(macport): NSTextInputClient (dead keys, emoji, IME), drag and drop, pen/tablet data, custom cursors.
#include "newui/rootview.h"
#include "newui/application.h"
#include "newui/cursor.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/mouse_constants.h"
#include "newui/subview.h"
#include "../rootview_platform.h"
#include "../apple/popuptool_platform.h"
#include "coordinates.h"
#include "macaccess.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <cstdio>

using newui::detail::MacAccess;

namespace {

    // Command and Control both report kmCtrl: the shared shortcut handling (copy, paste, undo...) is written against it.
    // TODO(macport): a kmPrimary/kmCommand distinction, and Option/Command caret movement in text controls.
    std::uint32_t keyMaskFrom(NSEventModifierFlags flags) {
        std::uint32_t mask = newui::kmUndefined;
        if (flags & NSEventModifierFlagShift) mask |= newui::kmShift;
        if (flags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) mask |= newui::kmCtrl;
        if (flags & NSEventModifierFlagOption) mask |= newui::kmAlt;
        return mask;
    }

    std::uint32_t characterKeyCode(unichar ch) {
        if (ch >= 'a' && ch <= 'z') return newui::vkLetterA + (ch - 'a');
        if (ch >= 'A' && ch <= 'Z') return newui::vkLetterA + (ch - 'A');
        if (ch >= '0' && ch <= '9') return newui::vkNumber0 + (ch - '0');
        return newui::vkUndefined;
    }

    // Keys with no character of their own are identified by hardware key code; letters and digits by what the current
    // layout types, so shortcuts follow the layout as they do on Windows.
    std::uint32_t virtualKeyFrom(NSEvent* event) {
        switch (event.keyCode) {
            case 36: case 76: return newui::vkReturn;
            case 48: return newui::vkTab;
            case 49: return newui::vkSpaceBar;
            case 51: return newui::vkBackSpace;
            case 53: return newui::vkEscape;
            case 114: return newui::vkInsert;
            case 115: return newui::vkHome;
            case 116: return newui::vkPgUp;
            case 117: return newui::vkDelete;
            case 119: return newui::vkEnd;
            case 121: return newui::vkPgDown;
            case 123: return newui::vkLeftArrow;
            case 124: return newui::vkRightArrow;
            case 125: return newui::vkDownArrow;
            case 126: return newui::vkUpArrow;
            case 122: return newui::vkF1;
            case 120: return newui::vkF2;
            case 99: return newui::vkF3;
            case 118: return newui::vkF4;
            case 96: return newui::vkF5;
            case 97: return newui::vkF6;
            case 98: return newui::vkF7;
            case 100: return newui::vkF8;
            case 101: return newui::vkF9;
            case 109: return newui::vkF10;
            case 103: return newui::vkF11;
            case 111: return newui::vkF12;
            default: break;
        }
        NSString* plain = event.charactersIgnoringModifiers;
        return plain.length > 0 ? characterKeyCode([plain characterAtIndex:0]) : newui::vkUndefined;
    }

    NSCursor* nativeCursor(newui::CursorKind kind) {
        switch (kind) {
            case newui::CursorKind::IBeam: return NSCursor.IBeamCursor;
            case newui::CursorKind::Cross: return NSCursor.crosshairCursor;
            case newui::CursorKind::Hand: return NSCursor.pointingHandCursor;
            case newui::CursorKind::SizeNS: return NSCursor.resizeUpDownCursor;
            case newui::CursorKind::SizeWE: return NSCursor.resizeLeftRightCursor;
            case newui::CursorKind::SizeAll: return NSCursor.openHandCursor;
            case newui::CursorKind::No: return NSCursor.operationNotAllowedCursor;
            default: return NSCursor.arrowCursor;
        }
    }

}

@interface NUIRootView : NSView
// Null once the RootView has let go of this view; every event handler checks it.
@property (nonatomic, assign) newui::RootView* owner;
@end

@implementation NUIRootView {
    NSTrackingArea* _tracking;
    NSUInteger _buttonDown;  // newui mask of the button that started the current press (Control-click counts as right)
}

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        // Layer-hosting (the layer is set before wantsLayer): AppKit never draws into it, so what present() puts there stays.
        CALayer* layer = [CALayer layer];
        layer.opaque = NO;
        self.layer = layer;
        self.wantsLayer = YES;
    }
    return self;
}

- (BOOL)isFlipped { return YES; }
- (BOOL)acceptsFirstResponder { return YES; }
- (BOOL)acceptsFirstMouse:(NSEvent*)event { return YES; }

- (newui::Size)pixelSize {
    const CGFloat scale = newui::detail::scaleOf(self.window);
    return newui::Size(float(self.bounds.size.width * scale), float(self.bounds.size.height * scale));
}

- (newui::Point)pixelPoint:(NSEvent*)event {
    NSPoint p = [self convertPoint:event.locationInWindow fromView:nil];
    const CGFloat scale = newui::detail::scaleOf(self.window);
    return newui::Point(float(p.x * scale), float(p.y * scale));
}

// A frame-owned RootView is sized by its Frame (the window delegate); a hosted one follows its view.
- (void)setFrameSize:(NSSize)size {
    [super setFrameSize:size];
    if (_owner != nullptr && _owner->getFrame() == nullptr) {
        _owner->setBounds(newui::Rect(MacAccess::bounds(*_owner).pos(), [self pixelSize]));
    }
}

- (void)viewDidChangeBackingProperties {
    [super viewDidChangeBackingProperties];
    if (self.window == nil) {
        return;
    }
    self.layer.contentsScale = self.window.backingScaleFactor;
    if (_owner == nullptr) {
        return;
    }
    _owner->refreshDisplayMetrics();
    if (newui::Frame* frame = _owner->getFrame()) {
        MacAccess::updateViewBounds(*frame);
    } else {
        _owner->setBounds(newui::Rect(MacAccess::bounds(*_owner).pos(), [self pixelSize]));
    }
}

- (void)viewDidMoveToWindow {
    [super viewDidMoveToWindow];
    [self updateTrackingAreas];  // the options depend on the kind of window
}

- (void)updateTrackingAreas {
    [super updateTrackingAreas];
    if (_tracking != nil) {
        [self removeTrackingArea:_tracking];
    }
    // A popup's panel is never key, yet its rows still need hover (and AppKit allows no cursor updates for that case).
    const NSTrackingAreaOptions activity = [self.window isKindOfClass:NSPanel.class]
        ? NSTrackingActiveAlways
        : NSTrackingActiveInKeyWindow | NSTrackingCursorUpdate;
    _tracking = [[NSTrackingArea alloc] initWithRect:NSZeroRect
        options:NSTrackingMouseMoved | NSTrackingMouseEnteredAndExited | NSTrackingInVisibleRect | activity
        owner:self userInfo:nil];
    [self addTrackingArea:_tracking];
}

- (void)cursorUpdate:(NSEvent*)event {
    if (_owner != nullptr) {
        newui::View* target = MacAccess::cursorTargetAt(*_owner, [self pixelPoint:event]);
        [nativeCursor(target->cursor().kind()) set];
    }
}

- (void)pressed:(NSEvent*)event button:(std::uint32_t)button {
    if (_owner == nullptr) {
        return;
    }
    std::uint32_t keys = keyMaskFrom(event.modifierFlags);
    if (button == newui::mbmLeftButton && (event.modifierFlags & NSEventModifierFlagControl)) {
        button = newui::mbmRightButton;
        keys &= ~std::uint32_t(newui::kmCtrl);
    }
    _buttonDown = button;
    [self.window makeFirstResponder:self];
    // AppKit sends down/up/down(clickCount 2)/up; the shared code expects Windows' down/up/double-click/up.
    if (event.clickCount > 0 && event.clickCount % 2 == 0) {
        MacAccess::mouseDblClick(*_owner, [self pixelPoint:event], button, keys);
    } else {
        MacAccess::mouseDown(*_owner, [self pixelPoint:event], button, keys);
    }
}

- (void)released:(NSEvent*)event {
    if (_owner != nullptr) {
        MacAccess::mouseUp(*_owner, [self pixelPoint:event], std::uint32_t(_buttonDown), keyMaskFrom(event.modifierFlags));
    }
    _buttonDown = newui::mbmUndefined;
}

- (void)moved:(NSEvent*)event {
    if (_owner != nullptr) {
        MacAccess::mouseMove(*_owner, [self pixelPoint:event], std::uint32_t(_buttonDown), keyMaskFrom(event.modifierFlags));
    }
}

- (void)mouseDown:(NSEvent*)event { [self pressed:event button:newui::mbmLeftButton]; }
- (void)rightMouseDown:(NSEvent*)event { [self pressed:event button:newui::mbmRightButton]; }
- (void)otherMouseDown:(NSEvent*)event { [self pressed:event button:newui::mbmMiddleButton]; }
- (void)mouseUp:(NSEvent*)event { [self released:event]; }
- (void)rightMouseUp:(NSEvent*)event { [self released:event]; }
- (void)otherMouseUp:(NSEvent*)event { [self released:event]; }
- (void)mouseMoved:(NSEvent*)event { [self moved:event]; }
- (void)mouseDragged:(NSEvent*)event { [self moved:event]; }
- (void)rightMouseDragged:(NSEvent*)event { [self moved:event]; }
- (void)otherMouseDragged:(NSEvent*)event { [self moved:event]; }

- (void)mouseEntered:(NSEvent*)event {
    if (_owner != nullptr) {
        MacAccess::mouseEntered(*_owner, [self pixelPoint:event]);
    }
}

- (void)mouseExited:(NSEvent*)event {
    if (_owner != nullptr) {
        MacAccess::mouseLeft(*_owner, [self pixelPoint:event], keyMaskFrom(event.modifierFlags));
    }
}

- (void)scrollWheel:(NSEvent*)event {
    if (_owner == nullptr || event.scrollingDeltaY == 0) {
        return;
    }
    // The shared code counts in wheel notches of 120. A trackpad reports points: 40 of them make a notch.
    // TODO(macport): horizontal and pixel-exact scrolling.
    const float notches = float(event.hasPreciseScrollingDeltas ? event.scrollingDeltaY / 40.0 : event.scrollingDeltaY);
    MacAccess::mouseWheel(*_owner, [self pixelPoint:event], notches * 120.0f, keyMaskFrom(event.modifierFlags));
}

- (void)keyDown:(NSEvent*)event {
    if (_owner == nullptr) {
        return;
    }
    const std::uint32_t keys = keyMaskFrom(event.modifierFlags);
    const std::uint32_t vk = virtualKeyFrom(event);
    NSString* typed = event.characters;
    const int first = typed.length > 0 ? [typed characterAtIndex:0] : 0;
    const int repeat = 1;
    MacAccess::keyEvent(*_owner, newui::keKeyDown, keys, first < 0x80 ? first : 0, repeat, vk);

    // The character event Windows sends as WM_CHAR. Shortcuts don't type, and the function-key range is AppKit's own.
    if (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) {
        return;
    }
    for (NSUInteger i = 0; i < typed.length && _owner != nullptr; ++i) {
        unichar ch = [typed characterAtIndex:i];
        if (ch >= 0xF700 && ch <= 0xF8FF) {
            continue;
        }
        if (ch == 0x7F) ch = '\b';
        if (ch == 0x03) ch = '\r';  // keypad Enter
        MacAccess::keyEvent(*_owner, newui::keKeyPress, keys, ch, repeat, characterKeyCode(ch));
    }
}

- (void)keyUp:(NSEvent*)event {
    if (_owner != nullptr) {
        MacAccess::keyEvent(*_owner, newui::keKeyUp, keyMaskFrom(event.modifierFlags), 0, 1, virtualKeyFrom(event));
    }
}

- (BOOL)becomeFirstResponder {
    if (_owner != nullptr) {
        MacAccess::gotFocus(*_owner);
    }
    return YES;
}

- (BOOL)resignFirstResponder {
    if (_owner != nullptr) {
        MacAccess::lostFocus(*_owner);
    }
    return YES;
}

@end

namespace newui {

    namespace detail {

        void applyNativeBounds(NativeWindowHandle handle, const Rect& bounds) {
            NSView* view = (__bridge NSView*)handle;
            // A window's content view is sized by the window.
            if (view == nil || view == view.window.contentView) {
                return;
            }
            const CGFloat scale = scaleOf(view.window);
            view.frame = NSMakeRect(bounds.left() / scale, bounds.top() / scale,
                                    bounds.size().width / scale, bounds.size().height / scale);
        }

        void applyCursor(const Cursor& cursor) {
            [nativeCursor(cursor.kind()) set];
        }

        void releaseNativeThemes(View&) {}

        DropEffect startNativeDrag(NativeWindowHandle, std::vector<VirtualFile>&, const std::u16string&, bool, const Point&) {
            return DropEffect::None;
        }

        void debugOutput(const char*) {}

    }

    RootView* RootView::fromWindow(NativeWindowHandle handle) {
        id object = (__bridge id)handle;
        return [object isKindOfClass:NUIRootView.class] ? ((NUIRootView*)object).owner : nullptr;
    }

    bool RootView::initialize() {
        NativeWindowHandle parent = parentFrame_ ? parentFrame_->frameHandle() : externalParentHandle_;
        if (parent == nullptr || name_.empty()) {
            return false;
        }

        // A PopupTool asks for a window of its own, owned by parent, through preCreateHints().
        size_t classFlags = 0, styleFlags = 0, exStyleFlags = 0;
        if (parentFrame_ == nullptr) {
            preCreateHints(classFlags, styleFlags, exStyleFlags);
        }
        const bool popup = (styleFlags & detail::kTopLevelPopupStyle) != 0;
        if (popup && NSApp == nil) {
            return false;
        }

        NUIRootView* view = [[NUIRootView alloc] initWithFrame:NSZeroRect];
        view.owner = this;
        MacAccess::setViewHandle(*this, (void*)CFBridgingRetain(view));

        if (parentFrame_ != nullptr) {
            NSWindow* window = (__bridge NSWindow*)parent;
            window.contentView = view;
            view.layer.contentsScale = window.backingScaleFactor;
        } else if (popup) {
            detail::attachPopupToolPanel(view, parent, bounds_);
        } else {
            // Hosted: the caller owns the parent view.
            NSView* host = (__bridge NSView*)parent;
            const CGFloat scale = detail::scaleOf(host.window);
            view.frame = NSMakeRect(bounds_.left() / scale, bounds_.top() / scale,
                                    bounds_.size().width / scale, bounds_.size().height / scale);
            view.layer.contentsScale = scale;
            [host addSubview:view];
        }

        viewCreated();

        resizeImageBuffer((int)bounds_.size().width, (int)bounds_.size().height);

        postCreate();

        [view.window makeFirstResponder:view];
        if (popup) {
            detail::showPopupToolPanel(view);
        }

        return View::initialize();
    }

    void RootView::viewCreated() {
        refreshDisplayMetrics();
        onCreated(*this);
    }

    void RootView::releaseWindow() {
        if (viewHandle_ == nullptr) {
            return;
        }
        NUIRootView* view = CFBridgingRelease(viewHandle_);
        view.owner = nullptr;
        detail::closePopupToolPanel(view);
        if (view != view.window.contentView) {
            [view removeFromSuperview];
        }
        viewHandle_ = nullptr;
        surface_->setWindow(nullptr);
    }

}
