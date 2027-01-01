// The macOS half of Dialog: NSAlert, NSOpenPanel / NSSavePanel, the dialog window itself (an NSPanel) and its modality.
// A dialog centred on its owner (DialogPosition's default) is a sheet on that window, which is the Mac form of it; the other
// positions give a free-standing modal window. The result/closed state, show/showModal flow and close() are src/dialogs.cpp.
#include "newui/dialogs.h"
#include "../dialogs_platform.h"
#include "newui/runloop.h"
#include "newui/subview.h"
#include "newui/uiinputmanager.h"
#include "newui/keyboard_constants.h"
#include "coordinates.h"
#include "dialogs_internal.h"
#include "macaccess.h"
#include "modal.h"

#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include <algorithm>
#include <vector>

using newui::detail::MacAccess;

@interface NUIDialogPanel : NSPanel <NSWindowDelegate>
// Null once the Dialog has let go of this panel.
@property (nonatomic, assign) newui::Dialog* dialog;
@property (nonatomic, assign) BOOL asSheet;  // shown on its owner by showModal()
@property (nonatomic, assign) BOOL modal;
- (void)requestClose;
@end

@implementation NUIDialogPanel

- (BOOL)canBecomeKeyWindow { return YES; }

// The user's close button, Escape and Dialog::close() all come here (WM_CLOSE on Windows): vetoes first, then the close.
- (void)requestClose {
    newui::Dialog* dialog = _dialog;
    if (dialog == nullptr) {
        return;
    }
    newui::Frame* frame = dialog;  // Dialog::onClosed hides Frame's
    bool canClose = true;
    if (_modal && newui::RunLoop::current()) {
        newui::RunLoop& loop = newui::RunLoop::current();
        loop.onModalEnding(loop, canClose);
    }
    if (canClose) {
        frame->onClosing(*frame, canClose);
    }
    if (!canClose) {
        return;
    }
    frame->onClosed(*frame);
    [self.sheetParent endSheet:self];
    [self close];
}

- (BOOL)windowShouldClose:(NSWindow*)window {
    [self requestClose];
    return NO;
}

// The window goes; the views stay, readable, until the Dialog itself is destroyed.
- (void)windowWillClose:(NSNotification*)notification {
    newui::Dialog* dialog = _dialog;
    if (dialog == nullptr) {
        return;
    }
    _dialog = nullptr;
    dialog->onDestroyed(*dialog);
    dialog->rootView().releaseWindow();
    if (dialog->frameHandle() != nullptr) {
        CFAutorelease(dialog->frameHandle());  // AppKit is still closing the window
        MacAccess::setFrameHandle(*dialog, nullptr);
    }
}

// Escape (or Command-.) closes a modal dialog unless one of its views wants the key, as RunLoop::runModal() does on Windows.
- (void)sendEvent:(NSEvent*)event {
    // While text is being composed, Escape is the input method's.
    const bool composing = [self.firstResponder conformsToProtocol:@protocol(NSTextInputClient)] &&
                           [(id<NSTextInputClient>)self.firstResponder hasMarkedText];
    if (_modal && _dialog != nullptr && !composing && event.type == NSEventTypeKeyDown) {
        const bool command = (event.modifierFlags & NSEventModifierFlagCommand) != 0;
        if (event.keyCode == 53 || (command && [event.charactersIgnoringModifiers isEqualToString:@"."])) {
            std::uint32_t keys = newui::kmUndefined;
            if (!command && (event.modifierFlags & NSEventModifierFlagShift)) keys |= newui::kmShift;
            if (!command && (event.modifierFlags & NSEventModifierFlagControl)) keys |= newui::kmMacControl;
            if (!command && (event.modifierFlags & NSEventModifierFlagOption)) keys |= newui::kmAlt;
            if (!newui::UIInputManager::instance().routeDialogKeyDown(_dialog->rootView(), keys, 0, 1, newui::vkEscape)) {
                [self requestClose];
            }
            return;
        }
    }
    [super sendEvent:event];
}

@end

// What runModal() holds between beginModalWindow() and endModalWindow().
@interface NUIModalSession : NSObject
@property (nonatomic, strong) NSWindow* window;
@property (nonatomic, strong) NSWindow* owner;
@property (nonatomic, assign) NSModalSession session;  // null for a sheet
@end

@implementation NUIModalSession
@end

namespace newui {

    namespace {

        NSString* text(const std::string& utf8) {
            return [NSString stringWithUTF8String:utf8.c_str()] ?: @"";
        }

        // A dialog's owner is given as a window or, by showModal(View*), as a view.
        NSWindow* windowFrom(NativeWindowHandle handle) {
            id object = (__bridge id)handle;
            if ([object isKindOfClass:NSView.class]) {
                return ((NSView*)object).window;
            }
            return [object isKindOfClass:NSWindow.class] ? (NSWindow*)object : nil;
        }

        // Sheets stack: the one to attach to is the last one already there.
        NSWindow* sheetHost(NSWindow* window) {
            while (window.attachedSheet != nil) {
                window = window.attachedSheet;
            }
            return window;
        }

        // Where a window of this size goes for position, in AppKit screen coordinates, kept on its screen.
        NSPoint originFor(NSSize size, NSWindow* owner, DialogPosition position) {
            NSRect anchor = owner != nil ? owner.frame : NSScreen.screens.firstObject.visibleFrame;
            if (position == DialogPosition::CenterOnMouse) {
                anchor = NSMakeRect(NSEvent.mouseLocation.x, NSEvent.mouseLocation.y, 0, 0);
            } else if (position == DialogPosition::CenterOnFocus && owner.contentView != nil) {
                if (RootView* root = RootView::fromWindow((__bridge void*)owner.contentView)) {
                    if (SubView* focused = root->focusedSubView()) {
                        const Rect bounds = focused->screenBounds();
                        if (bounds.width() > 0.0f && bounds.height() > 0.0f) {
                            anchor = detail::screenRectFrom(bounds, detail::scaleOf(owner));
                        }
                    }
                }
            }
            NSPoint at = NSMakePoint(NSMidX(anchor) - size.width / 2, NSMidY(anchor) - size.height / 2);
            NSScreen* screen = owner.screen ?: NSScreen.screens.firstObject;
            for (NSScreen* candidate in NSScreen.screens) {
                if (NSPointInRect(NSMakePoint(NSMidX(anchor), NSMidY(anchor)), candidate.frame)) {
                    screen = candidate;
                }
            }
            const NSRect area = screen.visibleFrame;
            at.x = std::max(NSMinX(area), std::min(at.x, NSMaxX(area) - size.width));
            at.y = std::max(NSMinY(area), std::min(at.y, NSMaxY(area) - size.height));
            return at;
        }

        // Shows an open/save panel, on its owner if it has one, and waits for the answer.
        bool runPanel(NSSavePanel* panel, NativeWindowHandle ownerHandle) {
            NSWindow* owner = windowFrom(ownerHandle);
            if (owner == nil) {
                return [panel runModal] == NSModalResponseOK;
            }
            [panel beginSheetModalForWindow:sheetHost(owner) completionHandler:^(NSModalResponse response) {
                [NSApp stopModalWithCode:response];
            }];
            const NSModalResponse response = [NSApp runModalForWindow:panel];
            [panel orderOut:nil];
            return response == NSModalResponseOK;
        }

        // The extensions of "*.txt;*.log" patterns. Empty when anything goes.
        NSArray<UTType*>* typesFor(const std::vector<FileDialogFilter>& filters) {
            NSMutableArray<UTType*>* types = [NSMutableArray array];
            for (const FileDialogFilter& filter : filters) {
                for (NSString* pattern in [text(filter.pattern) componentsSeparatedByString:@";"]) {
                    NSString* extension = [pattern stringByTrimmingCharactersInSet:NSCharacterSet.whitespaceCharacterSet].pathExtension;
                    if (extension.length == 0 || [extension containsString:@"*"]) {
                        return @[];
                    }
                    UTType* type = [UTType typeWithFilenameExtension:extension];
                    if (type != nil && ![types containsObject:type]) {
                        [types addObject:type];
                    }
                }
            }
            return types;
        }

        void configurePanel(NSSavePanel* panel, const FileDialogOptions& options) {
            if (!options.title.empty()) {
                panel.title = text(options.title);
                panel.message = text(options.title);  // recent panels show no title
            }
            if (!options.initialDirectory.empty()) {
                panel.directoryURL = [NSURL fileURLWithPath:text(options.initialDirectory) isDirectory:YES];
            }
        }

        std::string pathOf(NSURL* url) {
            return url.fileSystemRepresentation != nullptr ? std::string(url.fileSystemRepresentation) : std::string();
        }

    }

    namespace detail {

        void configureOpenPanel(NSOpenPanel* panel, const FileDialogOptions& options) {
            configurePanel(panel, options);
            panel.canChooseFiles = YES;
            panel.canChooseDirectories = NO;
            // Mac panels have no filter pop-up: every listed type can be picked.
            panel.allowedContentTypes = typesFor(options.filters);
        }

        void configureSavePanel(NSSavePanel* panel, const FileDialogOptions& options) {
            configurePanel(panel, options);
            if (!options.defaultFileName.empty()) {
                panel.nameFieldStringValue = text(options.defaultFileName);
            }
            // The first allowed type is the one appended to a name typed without an extension.
            NSMutableArray<UTType*>* types = [typesFor(options.filters) mutableCopy];
            const bool anything = types.count == 0;
            if (!options.defaultExtension.empty()) {
                if (UTType* preferred = [UTType typeWithFilenameExtension:text(options.defaultExtension)]) {
                    [types removeObject:preferred];
                    [types insertObject:preferred atIndex:0];
                }
            }
            panel.allowedContentTypes = types;
            panel.allowsOtherFileTypes = anything;
        }

        void* beginModalWindow(NativeWindowHandle modalHandle, NativeWindowHandle ownerHandle) {
            NSWindow* window = windowFrom(modalHandle);
            if (window == nil) {
                return nullptr;
            }
            NUIModalSession* modal = [[NUIModalSession alloc] init];
            modal.window = window;
            modal.owner = windowFrom(ownerHandle);
            NUIDialogPanel* panel = [window isKindOfClass:NUIDialogPanel.class] ? (NUIDialogPanel*)window : nil;
            panel.modal = YES;
            if (panel.asSheet && modal.owner != nil) {
                [sheetHost(modal.owner) beginSheet:window completionHandler:nil];
                [window makeKeyWindow];
            } else {
                [window makeKeyAndOrderFront:nil];
                modal.session = [NSApp beginModalSessionForWindow:window];
            }
            return (void*)CFBridgingRetain(modal);
        }

        void pumpModalWindow(void* session, bool idlePending) {
            if (session == nullptr) {
                return;
            }
            @autoreleasepool {
                NUIModalSession* modal = (__bridge NUIModalSession*)session;
                NSDate* until = [NSDate dateWithTimeIntervalSinceNow:idlePending ? 0.001 : 0.05];
                if (modal.session != nullptr) {
                    [NSApp runModalSession:modal.session];
                    // Waits (running timers and posted work) without taking the event from the session.
                    [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until inMode:NSModalPanelRunLoopMode dequeue:NO];
                } else if (NSEvent* event = [NSApp nextEventMatchingMask:NSEventMaskAny untilDate:until
                                                                   inMode:NSDefaultRunLoopMode dequeue:YES]) {
                    [NSApp sendEvent:event];  // the sheet itself keeps events from its owner
                }
            }
        }

        void endModalWindow(void* session) {
            if (session == nullptr) {
                return;
            }
            NUIModalSession* modal = CFBridgingRelease(session);
            if (modal.session != nullptr) {
                [NSApp endModalSession:modal.session];
            }
            if ([modal.window isKindOfClass:NUIDialogPanel.class]) {
                ((NUIDialogPanel*)modal.window).modal = NO;
            }
            [modal.window.sheetParent endSheet:modal.window];
            [modal.window orderOut:nil];
            [modal.owner makeKeyWindow];
        }

        void destroyNativeWindow(NativeWindowHandle handle) {
            NSWindow* window = (__bridge NSWindow*)handle;
            [window.sheetParent endSheet:window];
            [window close];
        }

        // Later, as a posted WM_CLOSE is: close() may be called from one of the dialog's own event handlers. A dialog's
        // panel has its own close path; any other window (Frame::requestClose()) asks its delegate, as its close button
        // does, then closes.
        void requestNativeClose(NativeWindowHandle handle) {
            NSWindow* window = (__bridge NSWindow*)handle;
            CFRunLoopPerformBlock(CFRunLoopGetMain(), kCFRunLoopCommonModes, ^{
                if ([window isKindOfClass:NUIDialogPanel.class]) {
                    [(NUIDialogPanel*)window requestClose];
                    return;
                }
                id<NSWindowDelegate> delegate = window.delegate;
                if ([delegate respondsToSelector:@selector(windowShouldClose:)] && ![delegate windowShouldClose:window]) {
                    return;
                }
                [window close];
            });
            CFRunLoopWakeUp(CFRunLoopGetMain());
        }

    }

    DialogResult Dialog::showMessageBox(NativeWindowHandle ownerHandle, const std::string& body, const std::string& title,
                                        MessageBoxButtons buttons, MessageBoxIcon icon, DialogPosition position) {
        if (NSApp == nil) {
            return DialogResult::None;
        }
        @autoreleasepool {
            NSAlert* alert = [[NSAlert alloc] init];
            alert.messageText = text(title);
            alert.informativeText = text(body);
            alert.alertStyle = icon == MessageBoxIcon::Error ? NSAlertStyleCritical
                             : icon == MessageBoxIcon::Warning ? NSAlertStyleWarning
                                                               : NSAlertStyleInformational;

            // In the Windows order, so the first stays the default.
            std::vector<std::pair<NSString*, DialogResult>> choices;
            switch (buttons) {
                case MessageBoxButtons::Ok: choices = { { @"OK", DialogResult::Ok } }; break;
                case MessageBoxButtons::OkCancel: choices = { { @"OK", DialogResult::Ok }, { @"Cancel", DialogResult::Cancel } }; break;
                case MessageBoxButtons::YesNo: choices = { { @"Yes", DialogResult::Yes }, { @"No", DialogResult::No } }; break;
                case MessageBoxButtons::YesNoCancel:
                    choices = { { @"Yes", DialogResult::Yes }, { @"No", DialogResult::No }, { @"Cancel", DialogResult::Cancel } };
                    break;
                case MessageBoxButtons::RetryCancel: choices = { { @"Retry", DialogResult::Retry }, { @"Cancel", DialogResult::Cancel } }; break;
                case MessageBoxButtons::AbortRetryIgnore:
                    choices = { { @"Abort", DialogResult::Abort }, { @"Retry", DialogResult::Retry }, { @"Ignore", DialogResult::Ignore } };
                    break;
            }
            for (const auto& choice : choices) {
                [alert addButtonWithTitle:choice.first];
            }

            NSWindow* owner = windowFrom(ownerHandle);
            NSModalResponse response;
            if (owner != nil && position == DialogPosition::CenterOnRootView) {
                [alert beginSheetModalForWindow:sheetHost(owner) completionHandler:^(NSModalResponse r) {
                    [NSApp stopModalWithCode:r];
                }];
                response = [NSApp runModalForWindow:alert.window];
            } else {
                [alert layout];
                [alert.window setFrameOrigin:originFor(alert.window.frame.size, owner, position)];
                response = [NSApp runModalForWindow:alert.window];
            }
            [alert.window orderOut:nil];
            [owner makeKeyWindow];

            const NSInteger index = response - NSAlertFirstButtonReturn;
            return index >= 0 && index < NSInteger(choices.size()) ? choices[size_t(index)].second : DialogResult::None;
        }
    }

    bool Dialog::nativeOpenFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
        if (NSApp == nil) {
            return false;
        }
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            detail::configureOpenPanel(panel, options);
            if (!runPanel(panel, owner) || panel.URL == nil) {
                return false;
            }
            outPath = pathOf(panel.URL);
            return true;
        }
    }

    bool Dialog::nativeOpenFileMulti(NativeWindowHandle owner, const FileDialogOptions& options, std::vector<std::string>& outPaths) {
        if (NSApp == nil) {
            return false;
        }
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            detail::configureOpenPanel(panel, options);
            panel.allowsMultipleSelection = YES;
            if (!runPanel(panel, owner) || panel.URLs.count == 0) {
                return false;
            }
            for (NSURL* url in panel.URLs) {
                outPaths.push_back(pathOf(url));
            }
            return true;
        }
    }

    bool Dialog::nativeSaveFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath, std::size_t* outFilter) {
        if (NSApp == nil) {
            return false;
        }
        @autoreleasepool {
            NSSavePanel* panel = [NSSavePanel savePanel];
            detail::configureSavePanel(panel, options);
            if (!runPanel(panel, owner) || panel.URL == nil) {
                return false;
            }
            if (outFilter != nullptr) {
                *outFilter = options.filter;
            }
            outPath = pathOf(panel.URL);
            return true;
        }
    }

    bool Dialog::nativeBrowseForFolder(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
        if (NSApp == nil) {
            return false;
        }
        @autoreleasepool {
            NSOpenPanel* panel = [NSOpenPanel openPanel];
            configurePanel(panel, options);
            panel.canChooseFiles = NO;
            panel.canChooseDirectories = YES;
            panel.canCreateDirectories = YES;
            if (!runPanel(panel, owner) || panel.URL == nil) {
                return false;
            }
            outPath = pathOf(panel.URL);
            return true;
        }
    }

    Size Dialog::chromeSize() {
        const NSSize extra = [NSPanel frameRectForContentRect:NSZeroRect
                                                    styleMask:NSWindowStyleMaskTitled | NSWindowStyleMaskClosable].size;
        const CGFloat scale = detail::scaleOf(nil);
        return Size(float(extra.width * scale), float(extra.height * scale));
    }

    bool Dialog::initialize() {
        if (NSApp == nil) {
            return false;
        }
        NSWindow* owner = windowFrom(modalOwner_);
        const CGFloat scale = detail::scaleOf(owner);
        NSRect outer = detail::screenRectFrom(bounds_, scale);
        if (outer.size.width <= 0 || outer.size.height <= 0) {
            outer.size = NSMakeSize(400, 300);
        }
        const NSWindowStyleMask style = NSWindowStyleMaskTitled | NSWindowStyleMaskClosable;
        NSRect content = [NSPanel contentRectForFrameRect:outer styleMask:style];
        NUIDialogPanel* panel = [[NUIDialogPanel alloc] initWithContentRect:content styleMask:style
                                                                    backing:NSBackingStoreBuffered defer:NO];
        panel.releasedWhenClosed = NO;
        panel.hidesOnDeactivate = NO;
        panel.title = text(title_);
        panel.dialog = this;
        panel.asSheet = owner != nil && position_ == DialogPosition::CenterOnRootView;
        if (owner != nil) {
            [panel setFrameOrigin:originFor(panel.frame.size, owner, position_)];
        }

        frameHandle_ = (void*)CFBridgingRetain(panel);
        if (!frameCreated()) {
            panel.dialog = nullptr;
            CFRelease(frameHandle_);
            frameHandle_ = nullptr;
            return false;
        }
        panel.delegate = panel;
        updateViewBounds();
        // show(): there is no modal loop to put it on screen.
        if (modalOwner_ == nullptr) {
            [panel makeKeyAndOrderFront:nil];
        }
        return true;
    }

    // Nothing delivers native messages on macOS.
    bool Dialog::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
