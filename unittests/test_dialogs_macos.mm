// Dialog on real AppKit windows, inside Application's run loop as an application would use it: sheets, modal windows,
// Escape, close() and the message box. The file panels are only configured, not shown.
#import <AppKit/AppKit.h>
#import <UniformTypeIdentifiers/UniformTypeIdentifiers.h>

#include "newui/application.h"
#include "newui/dialogs.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/subview.h"
#include "../src/macos/dialogs_internal.h"

#include <gtest/gtest.h>

#include <functional>

namespace {

    // Runs test on the loop of a running application that has one window, then closes that window (which ends the loop).
    void inApplication(const std::function<void(newui::Frame&)>& test) {
        newui::Application& app = newui::Application::instance();
        // Windows that earlier tests closed asked a loop that wasn't running to quit. Still pending, that would end the
        // first modal loop at once: answer it now.
        newui::RunLoop::current().quit();
        newui::RunLoop::current().run();
        newui::Frame frame;
        frame.setBounds(newui::Rect(100, 100, 500, 400));
        app.setFrame(&frame);
        bool ran = false;
        newui::RunLoop::current().post([&]() {
            test(frame);
            ran = true;
            [(__bridge NSWindow*)frame.frameHandle() close];
        });
        app.run();
        EXPECT_TRUE(ran);
    }

    // Runs action once the modal loop or alert now being entered is up.
    void soon(void (^action)(void)) {
        NSTimer* timer = [NSTimer timerWithTimeInterval:0.2 repeats:NO block:^(NSTimer*) { action(); }];
        [NSRunLoop.mainRunLoop addTimer:timer forMode:NSRunLoopCommonModes];
    }

    NSWindow* windowOf(newui::Dialog& dialog) { return (__bridge NSWindow*)dialog.dialogHandle(); }

    void pressEscape(NSWindow* window) {
        [window sendEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0
                                       windowNumber:window.windowNumber context:nil characters:@"\x1b"
                        charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:53]];
    }

}

TEST(MacDialog, ModalOnItsOwnerIsASheetAndCloseEndsIt) {
    inApplication([](newui::Frame& frame) {
        newui::Dialog dialog;
        dialog.setBounds(newui::Rect(0, 0, 300, 200));
        auto* child = new newui::SubView();
        dialog.rootView().addChild(child);
        newui::Dialog* d = &dialog;
        newui::Frame* f = &frame;
        __block bool wasSheet = false;
        soon(^{
            wasSheet = windowOf(*d).sheetParent == (__bridge NSWindow*)f->frameHandle();
            d->close(newui::DialogResult::Ok);
        });
        EXPECT_EQ(dialog.showModal(&frame), newui::DialogResult::Ok);
        EXPECT_TRUE(wasSheet);
        EXPECT_TRUE(dialog.isClosed());
        EXPECT_EQ(dialog.dialogHandle(), nullptr);
        EXPECT_EQ(((__bridge NSWindow*)frame.frameHandle()).attachedSheet, nil);
        ASSERT_EQ(dialog.rootView().childViews().size(), 1u);  // the views outlive the window
        EXPECT_EQ(dialog.rootView().childViews()[0], child);
    });
}

TEST(MacDialog, ElsewhereItIsAModalWindowAndEscapeCancels) {
    inApplication([](newui::Frame& frame) {
        newui::Dialog dialog;
        dialog.setBounds(newui::Rect(0, 0, 300, 200));
        dialog.setPosition(newui::DialogPosition::CenterOnMouse);
        newui::Dialog* d = &dialog;
        __block bool wasModal = false;
        soon(^{
            wasModal = NSApp.modalWindow == windowOf(*d) && windowOf(*d).sheetParent == nil;
            pressEscape(windowOf(*d));
        });
        EXPECT_EQ(dialog.showModal(&frame), newui::DialogResult::Cancel);
        EXPECT_TRUE(wasModal);
        EXPECT_EQ(NSApp.modalWindow, nil);
    });
}

TEST(MacDialog, TheCloseButtonCancelsAndOnClosingCanVeto) {
    inApplication([](newui::Frame& frame) {
        newui::Dialog dialog;
        dialog.setPosition(newui::DialogPosition::CenterOnMouse);
        int asked = 0;
        newui::Frame& base = dialog;
        base.onClosing.add([&asked](newui::Frame&, bool& canClose) {
            canClose = ++asked > 1;
            return newui::SyncReturn::Handled;
        });
        newui::Dialog* d = &dialog;
        __block bool stayed = false;
        soon(^{
            [windowOf(*d) performClose:nil];
            stayed = d->dialogHandle() != nullptr;
            [windowOf(*d) performClose:nil];
        });
        EXPECT_EQ(dialog.showModal(&frame), newui::DialogResult::Cancel);
        EXPECT_TRUE(stayed);
        EXPECT_EQ(asked, 2);
    });
}

TEST(MacDialog, ShowPutsUpAWindowAndDestroyingItTakesItDown) {
    inApplication([](newui::Frame&) {
        NSWindow* window = nil;
        {
            newui::Dialog dialog;
            ASSERT_TRUE(dialog.show());
            window = windowOf(dialog);
            EXPECT_TRUE(window.visible);
        }
        EXPECT_FALSE(window.visible);
    });
}

TEST(MacDialog, MessageBoxReportsTheButtonPressed) {
    inApplication([](newui::Frame& frame) {
        newui::Frame* f = &frame;
        // The second of Yes / No / Cancel, on the sheet and then in a window of its own.
        for (auto position : { newui::DialogPosition::CenterOnRootView, newui::DialogPosition::CenterOnMouse }) {
            const bool sheet = position == newui::DialogPosition::CenterOnRootView;
            soon(^{
                NSWindow* alert = sheet ? ((__bridge NSWindow*)f->frameHandle()).attachedSheet : NSApp.modalWindow;
                NSMutableArray<NSView*>* views = [NSMutableArray arrayWithObject:alert.contentView];
                while (views.count > 0) {
                    NSView* view = views.lastObject;
                    [views removeLastObject];
                    if ([view isKindOfClass:NSButton.class] && [((NSButton*)view).title isEqualToString:@"No"]) {
                        [(NSButton*)view performClick:nil];
                        return;
                    }
                    [views addObjectsFromArray:view.subviews];
                }
                [NSApp stopModal];
            });
            EXPECT_EQ(newui::Dialog::showMessageBox(frame.frameHandle(), "body", "title", newui::MessageBoxButtons::YesNoCancel,
                                                    newui::MessageBoxIcon::Question, position),
                      newui::DialogResult::No);
        }
    });
}

TEST(MacDialog, FilterPatternsBecomeContentTypes) {
    [NSApplication sharedApplication];
    newui::FileDialogOptions options;
    options.filters = { { "Text", "*.txt; *.md" } };
    options.defaultExtension = "md";

    NSOpenPanel* open = [NSOpenPanel openPanel];
    newui::detail::configureOpenPanel(open, options);
    EXPECT_EQ(open.allowedContentTypes.count, 2u);

    NSSavePanel* save = [NSSavePanel savePanel];
    newui::detail::configureSavePanel(save, options);
    ASSERT_EQ(save.allowedContentTypes.count, 2u);
    EXPECT_TRUE([save.allowedContentTypes.firstObject.preferredFilenameExtension isEqualToString:@"md"]);
    EXPECT_FALSE(save.allowsOtherFileTypes);

    options.filters.push_back({ "All", "*.*" });
    newui::detail::configureOpenPanel(open, options);
    EXPECT_EQ(open.allowedContentTypes.count, 0u);
}
