// The macOS half of Application: NSApplication setup and the main event pump RunLoop::run() hands over to.
// The menu bar is menus_macos.mm.
// Light/Dark changes arrive through the views (rootview_macos.mm).
// TODO(macport): session-end delegates.
#include "newui/application.h"
#include "newui/themedata.h"
#include "../application_platform.h"
#include "../apple/mainloop.h"
#include "mainmenu.h"
#include "modal.h"

#import <AppKit/AppKit.h>

@interface NUIApplicationDelegate : NSObject <NSApplicationDelegate>
@end

@implementation NUIApplicationDelegate

// Quit (the menu, Command-Q, the Dock) closes the windows instead, so that they can veto and be torn down, and the run
// loop returns into Application::run() rather than the process exiting underneath it.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)application {
    // Not out from under a modal dialog or a sheet: that has to be answered first.
    bool blocked = application.modalWindow != nil;
    for (NSWindow* window in application.windows) {
        blocked = blocked || window.attachedSheet != nil;
    }
    if (blocked) {
        NSBeep();
        return NSTerminateCancel;
    }
    for (NSWindow* window in [application.windows copy]) {
        // Popup panels go with the window that owns them.
        if (![window isKindOfClass:NSPanel.class] && (window.visible || window.miniaturized)) {
            [window performClose:nil];
        }
    }
    return NSTerminateCancel;
}

@end

namespace {

    void runApplication() {
        [NSApp activateIgnoringOtherApps:YES];  // an unbundled binary otherwise opens behind everything else
        newui::detail::refreshMainMenu();  // the windows exist now, key or not
        [NSApp run];
    }

    void stopApplication() {
        [NSApp stop:nil];
        // stop: only takes effect after an event has been handled.
        NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
                                          timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0];
        [NSApp postEvent:wake atStart:YES];
    }

    const newui::detail::MainEventLoop appKitLoop{ &runApplication, &stopApplication, &newui::detail::beginModalWindow,
                                                  &newui::detail::pumpModalWindow, &newui::detail::endModalWindow };

    NUIApplicationDelegate* applicationDelegate = nil;  // NSApp.delegate is weak

}

namespace newui {

    namespace detail {

        void startPlatform(const std::string& appName, NativeInstanceHandle& instanceHandle, NativeWindowHandle& dummyWindowHandle) {
            instanceHandle = nullptr;
            dummyWindowHandle = nullptr;

            @autoreleasepool {
                [NSApplication sharedApplication];
                [NSApp setActivationPolicy:NSApplicationActivationPolicyRegular];
                applicationDelegate = [[NUIApplicationDelegate alloc] init];
                NSApp.delegate = applicationDelegate;
                installMainMenu(appName);
            }
            setMainEventLoop(&appKitLoop);

            // Same first-paint behaviour as Windows: the theme data for the current Light/Dark mode, if the app ships any.
            ThemeData::instance().reloadForCurrentMode();
        }

        void stopPlatform() {
            setMainEventLoop(nullptr);
        }

        void destroyDummyWindow(NativeWindowHandle) {}

    }

}
