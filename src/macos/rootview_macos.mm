// The macOS half of RootView: one NSView (NUIRootView) per RootView, which does what RootView's WndProc does on Windows -
// turns native input into mouseDown()/mouseMove()/keyEvent() and so on. Everything else is src/rootview.cpp.
// TODO(macport): pen/tablet data.
#include "newui/rootview.h"
#include "newui/application.h"
#include "newui/controls.h"
#include "newui/cursor.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/mouse_constants.h"
#include "newui/runloop.h"
#include "newui/themedata.h"
#include "newui/uicolormanager.h"
#include "newui/utils.h"
#include "newui/subview.h"
#include "../rootview_platform.h"
#include "../drop_routing.h"
#include "../common/popuptool_platform.h"
#include "coordinates.h"
#include "dragndrop.h"
#include "macaccess.h"
#include "../textcomposition.h"

#import <AppKit/AppKit.h>
#import <QuartzCore/QuartzCore.h>

#include <algorithm>
#include <cstdio>
#include <optional>

using newui::detail::MacAccess;

namespace {

    // Command is kmCtrl, the shortcut key shared code is written against; Control has a bit of its own.
    // TODO(macport): the Control-A/E/K editing keys of Mac text fields.
    std::uint32_t keyMaskFrom(NSEventModifierFlags flags) {
        std::uint32_t mask = newui::kmUndefined;
        if (flags & NSEventModifierFlagShift) mask |= newui::kmShift;
        if (flags & NSEventModifierFlagCommand) mask |= newui::kmCtrl;
        if (flags & NSEventModifierFlagControl) mask |= newui::kmMacControl;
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
        std::uint32_t vk = plain.length > 0 ? characterKeyCode([plain characterAtIndex:0]) : newui::vkUndefined;
        if (vk == newui::vkUndefined) {
            // Shift still applies to the above ("#" for Shift-3), and a non-Latin layout types no Latin letter until
            // Command is down: ask the layout what the key is without them.
            NSString* bare = [event charactersByApplyingModifiers:event.modifierFlags & NSEventModifierFlagCommand];
            vk = bare.length > 0 ? characterKeyCode([bare characterAtIndex:0]) : newui::vkUndefined;
        }
        return vk;
    }

    NSCursor* nativeCursor(const newui::Cursor& cursor) {
        return (__bridge NSCursor*)cursor.handle() ?: NSCursor.arrowCursor;
    }

    // True the first time each change of Light/Dark is seen (every view reports it); the palette file follows then.
    bool noteAppearance() {
        static std::optional<bool> seen;
        const bool dark = newui::UIColorManager::isDarkMode();
        if (seen == dark) {
            return false;
        }
        const bool changed = seen.has_value();
        seen = dark;
        if (changed) {
            newui::ThemeData::instance().reloadForCurrentMode();
        }
        return changed;
    }

}

namespace newui {
    std::uint32_t currentKeyModifiers() {
        return keyMaskFrom(NSEvent.modifierFlags);
    }
}

@interface NUIRootView : NSView <NSTextInputClient, NSDraggingSource>
// Null once the RootView has let go of this view; every event handler checks it.
@property (nonatomic, assign) newui::RootView* owner;
// done is called when the drag ends - at once, with None, if it cannot start.
- (void)beginDrag:(NSArray<NSDraggingItem*>*)items done:(std::function<void(newui::DropEffect)>)done;
@end

@implementation NUIRootView {
    NSTrackingArea* _tracking;
    NSUInteger _buttonDown;  // newui mask of the button that started the current press (Control-click counts as right)
    newui::detail::TextComposition _composition;
    BOOL _keyIsCommand;      // interpretKeyEvents: found an editing command, not text
    NSUInteger _modifiers;   // of the key being interpreted
    newui::View* _dropHover; // the incoming drag's current target (drop_routing.h)
    std::function<void(newui::DropEffect)> _dragDone;  // set while an outgoing drag runs
}

- (instancetype)initWithFrame:(NSRect)frame {
    if ((self = [super initWithFrame:frame])) {
        // Layer-hosting (the layer is set before wantsLayer): AppKit never draws into it, so what present() puts there stays.
        CALayer* layer = [CALayer layer];
        layer.opaque = NO;
        self.layer = layer;
        self.wantsLayer = YES;
        [self registerForDraggedTypes:newui::detail::draggedTypes()];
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

// Also how a change between Light and Dark arrives. Same order as on Windows: redraw, then tell the application.
- (void)viewDidChangeEffectiveAppearance {
    [super viewDidChangeEffectiveAppearance];
    const bool changed = noteAppearance();
    if (_owner == nullptr) {
        return;
    }
    _owner->refreshThemes();
    if (changed && _owner->getFrame() != nullptr) {
        newui::Application& application = newui::Application::instance();
        application.onThemeChanged(application);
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
        [nativeCursor(target->cursor()) set];
    }
}

- (void)pressed:(NSEvent*)event button:(std::uint32_t)button {
    if (_owner == nullptr) {
        return;
    }
    std::uint32_t keys = keyMaskFrom(event.modifierFlags);
    if (button == newui::mbmLeftButton && (event.modifierFlags & NSEventModifierFlagControl)) {
        button = newui::mbmRightButton;
        keys &= ~std::uint32_t(newui::kmMacControl);
    }
    _buttonDown = button;
    [self unmarkText];  // a click ends a composition where it stands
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
// Buttons 3 and 4 are a mouse's back and forward side buttons: View::onNavigateButton on the press, nothing on the
// release, never a mouse down. Any other button is the middle one.
- (void)otherMouseDown:(NSEvent*)event {
    if (event.buttonNumber == 3 || event.buttonNumber == 4) {
        if (_owner != nullptr) {
            MacAccess::navigateButton(*_owner, [self pixelPoint:event],
                                      event.buttonNumber == 3 ? newui::mbmBackButton : newui::mbmForwardButton,
                                      keyMaskFrom(event.modifierFlags));
        }
        return;
    }
    [self pressed:event button:newui::mbmMiddleButton];
}
- (void)mouseUp:(NSEvent*)event { [self released:event]; }
- (void)rightMouseUp:(NSEvent*)event { [self released:event]; }
- (void)otherMouseUp:(NSEvent*)event {
    if (event.buttonNumber == 3 || event.buttonNumber == 4) {
        return;
    }
    [self released:event];
}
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

#pragma mark Drag and drop

- (newui::Point)dragPoint:(id<NSDraggingInfo>)drag {
    const NSPoint p = [self convertPoint:drag.draggingLocation fromView:nil];
    const CGFloat scale = newui::detail::scaleOf(self.window);
    return newui::Point(float(p.x * scale), float(p.y * scale));
}

- (NSDragOperation)draggingEntered:(id<NSDraggingInfo>)drag {
    return [self draggingUpdated:drag];
}

- (NSDragOperation)draggingUpdated:(id<NSDraggingInfo>)drag {
    return _owner == nullptr ? NSDragOperationNone
        : newui::detail::updateIncomingDrag(*_owner, drag, [self dragPoint:drag], _dropHover);
}

- (void)draggingExited:(id<NSDraggingInfo>)drag {
    newui::detail::endDropHover(_dropHover);
}

- (void)draggingEnded:(id<NSDraggingInfo>)drag {
    newui::detail::endDropHover(_dropHover);
}

- (BOOL)performDragOperation:(id<NSDraggingInfo>)drag {
    return _owner != nullptr && newui::detail::performIncomingDrop(*_owner, drag, [self dragPoint:drag], _dropHover);
}

- (void)beginDrag:(NSArray<NSDraggingItem*>*)items done:(std::function<void(newui::DropEffect)>)done {
    NSEvent* event = NSApp.currentEvent;
    const BOOL byMouse = event.type == NSEventTypeLeftMouseDown || event.type == NSEventTypeLeftMouseDragged;
    if (items.count == 0 || _dragDone || !byMouse || event.window != self.window) {
        done(newui::DropEffect::None);
        return;
    }
    _dragDone = std::move(done);
    [self beginDraggingSessionWithItems:items event:event source:self];
}

- (NSDragOperation)draggingSession:(NSDraggingSession*)session
    sourceOperationMaskForDraggingContext:(NSDraggingContext)context {
    return NSDragOperationCopy;
}

// AppKit keeps the button-up that ends a drag to itself, so the press is let go of here.
- (void)draggingSession:(NSDraggingSession*)session endedAtPoint:(NSPoint)point operation:(NSDragOperation)operation {
    _buttonDown = newui::mbmUndefined;
    if (_owner != nullptr) {
        MacAccess::clearCapture(*_owner);
    }
    const std::function<void(newui::DropEffect)> done = std::move(_dragDone);
    _dragDone = nullptr;
    if (done) {
        done((operation & NSDragOperationCopy) != 0 ? newui::DropEffect::Copy : newui::DropEffect::None);
    }
}

#pragma mark Scrolling and keys

// A trackpad reports points, to be followed exactly (momentum arrives as more of the same); a mouse wheel reports
// notches. AppKit has already applied the user's scroll direction, and turns Shift-wheel sideways.
- (void)scrollWheel:(NSEvent*)event {
    if (_owner == nullptr || (event.scrollingDeltaX == 0 && event.scrollingDeltaY == 0)) {
        return;
    }
    const bool precise = event.hasPreciseScrollingDeltas;
    const float scale = float(newui::detail::scaleOf(self.window));
    const float unit = precise ? scale : 120.0f;
    // 40 points of trackpad travel make a notch for what only understands notches.
    MacAccess::mouseScroll(*_owner, [self pixelPoint:event],
        newui::Point(float(event.scrollingDeltaX) * unit, float(event.scrollingDeltaY) * unit), precise, 40.0f * scale);
}

// A registered Action's hotkey is taken before the view, its controls or the menu bar see the key, as on Windows -
// and, as there, not while something modal is up.
- (BOOL)performHotkey:(NSEvent*)event {
    if (NSApp.modalWindow != nil || self.window.sheetParent != nil || self.window.attachedSheet != nil) {
        return NO;
    }
    return newui::RunLoop::current().dispatchHotkey(_owner, virtualKeyFrom(event), keyMaskFrom(event.modifierFlags));
}

// Where AppKit offers Command and Control keys, ahead of keyDown: and the menu bar.
- (BOOL)performKeyEquivalent:(NSEvent*)event {
    if (event.type == NSEventTypeKeyDown && _owner != nullptr && [self performHotkey:event]) {
        return YES;
    }
    return [super performKeyEquivalent:event];
}

// Key down first (shortcuts, navigation, editing keys), then what it types. In a text control the latter goes through
// the input system, which may compose instead of typing; while it composes, the keys are all its own.
- (void)keyDown:(NSEvent*)event {
    if (_owner == nullptr) {
        return;
    }
    const BOOL command = (event.modifierFlags & (NSEventModifierFlagCommand | NSEventModifierFlagControl)) != 0;
    _modifiers = event.modifierFlags;
    if (_composition.active()) {
        if (!command) {
            [self interpretKeyEvents:@[ event ]];
            return;
        }
        [self unmarkText];
    }

    if ([self performHotkey:event]) {
        return;
    }

    const std::uint32_t keys = keyMaskFrom(event.modifierFlags);
    const std::uint32_t vk = virtualKeyFrom(event);
    NSString* typed = event.characters;
    const int first = typed.length > 0 ? [typed characterAtIndex:0] : 0;
    MacAccess::keyEvent(*_owner, newui::keKeyDown, keys, first < 0x80 ? first : 0, 1, vk);

    // Shortcuts don't type.
    if (command || _owner == nullptr) {
        return;
    }
    if (newui::detail::focusedTextController(*_owner) != nullptr) {
        _keyIsCommand = NO;
        [self interpretKeyEvents:@[ event ]];
        if (!_keyIsCommand) {
            return;
        }
    }
    [self typeCharacters:typed vk:newui::vkUndefined];
}

// The character event Windows sends as WM_CHAR, one per UTF-16 unit. The function-key range is AppKit's own.
- (void)typeCharacters:(NSString*)typed vk:(std::uint32_t)vk {
    const std::uint32_t keys = keyMaskFrom(_modifiers);
    for (NSUInteger i = 0; i < typed.length && _owner != nullptr; ++i) {
        unichar ch = [typed characterAtIndex:i];
        if (ch >= 0xF700 && ch <= 0xF8FF) {
            continue;
        }
        if (ch == 0x7F) ch = '\b';
        if (ch == 0x03) ch = '\r';  // keypad Enter
        MacAccess::keyEvent(*_owner, newui::keKeyPress, keys, ch, 1, vk != newui::vkUndefined ? vk : characterKeyCode(ch));
    }
}

#pragma mark NSTextInputClient

static NSString* plainString(id string) {
    return [string isKindOfClass:NSAttributedString.class] ? ((NSAttributedString*)string).string : (NSString*)string;
}

static std::u16string utf16(NSString* string) {
    std::u16string result(string.length, u'\0');
    [string getCharacters:reinterpret_cast<unichar*>(result.data()) range:NSMakeRange(0, string.length)];
    return result;
}

// The press-and-hold accent picker replaces what was just typed by naming its range.
- (void)selectReplacementRange:(NSRange)range {
    if (range.location == NSNotFound || _owner == nullptr) {
        return;
    }
    if (newui::TextController* text = newui::detail::focusedTextController(*_owner)) {
        const std::size_t length = text->model().length();
        if (range.location < length && range.length > 0) {
            text->selection().setRange(newui::text::TextRange(range.location, std::min<std::size_t>(range.length, length - range.location)));
        }
    }
}

- (void)insertText:(id)string replacementRange:(NSRange)replacementRange {
    if (_owner == nullptr) {
        return;
    }
    const bool composed = _composition.active();
    if (composed) {
        _composition.remove(*_owner);
    } else {
        [self selectReplacementRange:replacementRange];
    }
    [self typeCharacters:plainString(string) vk:newui::vkUndefined];
    if (composed && _owner != nullptr) {
        _composition.end(*_owner);
    }
    _modifiers = 0;
}

// Return, the arrows, delete and so on: already handled as a key down.
- (void)doCommandBySelector:(SEL)selector {
    _keyIsCommand = YES;
}

- (void)setMarkedText:(id)string selectedRange:(NSRange)selectedRange replacementRange:(NSRange)replacementRange {
    if (_owner == nullptr) {
        return;
    }
    if (!_composition.active()) {
        [self selectReplacementRange:replacementRange];
    }
    NSString* text = plainString(string);
    // A selected range with a length is the clause being converted (Japanese, Chinese): underlined thicker.
    const bool none = selectedRange.location == NSNotFound;
    _composition.set(*_owner, utf16(text), none ? text.length : selectedRange.location, none ? 0 : selectedRange.location,
                     none ? 0 : selectedRange.length);
}

- (void)unmarkText {
    if (_owner != nullptr && _composition.active()) {
        _composition.finish(*_owner);
        [self.inputContext discardMarkedText];
    }
}

- (BOOL)hasMarkedText { return _composition.active(); }

- (NSRange)markedRange {
    return _composition.active() ? NSMakeRange(_composition.start(), _composition.length()) : NSMakeRange(NSNotFound, 0);
}

- (NSRange)selectedRange {
    newui::TextController* text = _owner != nullptr ? newui::detail::focusedTextController(*_owner) : nullptr;
    if (text == nullptr) {
        return NSMakeRange(NSNotFound, 0);
    }
    if (!text->selection().isEmpty()) {
        const newui::text::TextRange range = text->selection().ranges()[0];
        return NSMakeRange(range.start(), range.length());
    }
    return NSMakeRange(text->caret().position().isValid() ? text->caret().position().offset() : text->model().length(), 0);
}

- (NSAttributedString*)attributedSubstringForProposedRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    newui::TextController* text = _owner != nullptr ? newui::detail::focusedTextController(*_owner) : nullptr;
    // A password is nobody's to read back.
    if (text == nullptr || text->inputTraits().isSecureTextEntry()) {
        return nil;
    }
    const std::u16string& all = text->model().text();
    if (range.location >= all.size()) {
        return nil;
    }
    const NSUInteger length = std::min<NSUInteger>(range.length, all.size() - range.location);
    if (actualRange != nullptr) {
        *actualRange = NSMakeRange(range.location, length);
    }
    return [[NSAttributedString alloc] initWithString:
        [NSString stringWithCharacters:reinterpret_cast<const unichar*>(all.data()) + range.location length:length]];
}

- (NSArray<NSAttributedStringKey>*)validAttributesForMarkedText { return @[]; }

- (NSRect)firstRectForCharacterRange:(NSRange)range actualRange:(NSRangePointer)actualRange {
    if (_owner == nullptr) {
        return NSZeroRect;
    }
    const newui::Rect caret = newui::detail::caretScreenRect(*_owner, range.location == NSNotFound ? 0 : range.location);
    return newui::detail::screenRectFrom(caret, newui::detail::scaleOf(self.window));
}

- (NSUInteger)characterIndexForPoint:(NSPoint)point { return NSNotFound; }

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
    [self unmarkText];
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

        void flushNativePaint(NativeWindowHandle handle) {
            [(__bridge NSView*)handle displayIfNeeded];
        }

        void applyCursor(const Cursor& cursor) {
            [nativeCursor(cursor) set];
        }

        void startNativeDrag(NativeWindowHandle handle, std::vector<VirtualFile>& files, const std::u16string& text,
                             bool providingFiles, const Point& windowPt, std::function<void(DropEffect)> done) {
            NUIRootView* view = (__bridge NUIRootView*)handle;
            if (view == nil) {
                done(DropEffect::None);
                return;
            }
            const CGFloat scale = scaleOf(view.window);
            const NSPoint at = NSMakePoint(windowPt.x / scale, windowPt.y / scale);
            [view beginDrag:draggingItems(files, text, providingFiles, at) done:std::move(done)];
        }

        void debugOutput(const char*) {}

    }

    RootView* RootView::fromWindow(NativeWindowHandle handle) {
        id object = (__bridge id)handle;
        return [object isKindOfClass:NUIRootView.class] ? ((NUIRootView*)object).owner : nullptr;
    }

    // penMessage() takes Windows pointer messages; here a pen comes in as ordinary mouse events.
    bool RootView::penMessage(NativeMessage, const PenState&) { return false; }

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

        noteAppearance();  // what a later change is measured from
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
