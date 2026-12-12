// The macOS half of Application: NSApplication setup and the main event pump RunLoop::run() hands over to.
// TODO(macport): the application's menus in the global menu bar, appearance (Light/Dark) changes, session-end delegates.
#include "newui/application.h"
#include "newui/themedata.h"
#include "../application_platform.h"
#include "../apple/mainloop.h"

#import <AppKit/AppKit.h>

@interface NUIApplicationDelegate : NSObject <NSApplicationDelegate>
@end

@implementation NUIApplicationDelegate

// Quit (the menu, Command-Q, the Dock) closes the windows instead, so that they can veto and be torn down, and the run
// loop returns into Application::run() rather than the process exiting underneath it.
- (NSApplicationTerminateReply)applicationShouldTerminate:(NSApplication*)application {
    for (NSWindow* window in [application.windows copy]) {
        if (window.visible || window.miniaturized) {
            [window performClose:nil];
        }
    }
    return NSTerminateCancel;
}

@end

namespace {

    void runApplication() {
        [NSApp activateIgnoringOtherApps:YES];  // an unbundled binary otherwise opens behind everything else
        [NSApp run];
    }

    void stopApplication() {
        [NSApp stop:nil];
        // stop: only takes effect after an event has been handled.
        NSEvent* wake = [NSEvent otherEventWithType:NSEventTypeApplicationDefined location:NSZeroPoint modifierFlags:0
                                          timestamp:0 windowNumber:0 context:nil subtype:0 data1:0 data2:0];
        [NSApp postEvent:wake atStart:YES];
    }

    const newui::detail::MainEventLoop appKitLoop{ &runApplication, &stopApplication };

    NUIApplicationDelegate* applicationDelegate = nil;  // NSApp.delegate is weak

    void installMainMenu(NSString* name) {
        NSMenu* bar = [[NSMenu alloc] init];
        NSMenuItem* appItem = [bar addItemWithTitle:@"" action:nil keyEquivalent:@""];
        NSMenu* appMenu = [[NSMenu alloc] init];
        [appMenu addItemWithTitle:[@"Quit " stringByAppendingString:name] action:@selector(terminate:) keyEquivalent:@"q"];
        appItem.submenu = appMenu;
        NSApp.mainMenu = bar;
    }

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
                NSString* name = [NSString stringWithUTF8String:appName.c_str()];
                installMainMenu(name.length > 0 ? name : NSProcessInfo.processInfo.processName);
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
