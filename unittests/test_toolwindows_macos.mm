// PopupTool and ToolFrame on real NSPanels.
#import <AppKit/AppKit.h>

#include "newui/application.h"
#include "newui/frame.h"
#include "newui/popuptool.h"
#include "newui/rootview.h"
#include "newui/toolframe.h"

#include <gtest/gtest.h>

namespace {

    struct Owner {
        newui::Frame frame;

        Owner() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
        }

        ~Owner() { [window() close]; }  // ~Frame() requires a torn-down window

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }
        NSWindow* child() { return window().childWindows.firstObject; }
    };

    int dismissedCount = 0;

    newui::SyncReturn countDismissed(newui::PopupTool&) {
        ++dismissedCount;
        return newui::SyncReturn::Handled;
    }

    // With no RunLoop running, dismiss() is synchronous; nothing below touches a popup after asking for that.
    newui::CalloutTool* openPopup(Owner& owner) {
        dismissedCount = 0;
        auto* popup = new newui::CalloutTool(owner.frame.frameHandle(), nullptr, newui::Rect(150, 150, 200, 120), "p");
        EXPECT_TRUE(popup->initialize());
        popup->onDismissed.add(&countDismissed);
        return popup;
    }

}

TEST(MacPopupTool, IsATransparentChildPanelAtTheRequestedPlace) {
    Owner owner;
    newui::CalloutTool* popup = openPopup(owner);
    NSWindow* panel = owner.child();
    ASSERT_NE(panel, nil);
    EXPECT_TRUE(panel.visible);
    EXPECT_FALSE(panel.opaque);
    EXPECT_TRUE(panel.canBecomeKeyWindow);
    EXPECT_NE(panel.contentView.layer.contents, nil);

    const CGFloat scale = panel.backingScaleFactor;
    EXPECT_NEAR(panel.frame.size.width, 200 / scale, 1.0);
    EXPECT_NEAR(panel.frame.size.height, 120 / scale, 1.0);
    const newui::Point origin = popup->localToScreen(newui::Point(0, 0));
    EXPECT_NEAR(origin.x, 150, 1.0);
    EXPECT_NEAR(origin.y, 150, 1.0);

    popup->setBounds(newui::Rect(160, 170, 240, 140));
    EXPECT_NEAR(panel.frame.size.width, 240 / scale, 1.0);
    EXPECT_NEAR(popup->localToScreen(newui::Point(0, 0)).y, 170, 1.0);
    popup->dismiss();
    EXPECT_EQ(dismissedCount, 1);
    EXPECT_EQ(owner.window().childWindows.count, 0u);
}

TEST(MacPopupTool, EscapeDismisses) {
    Owner owner;
    openPopup(owner);
    NSWindow* panel = owner.child();
    NSEvent* escape = [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0
                                   windowNumber:panel.windowNumber context:nil characters:@"\x1b"
                    charactersIgnoringModifiers:@"\x1b" isARepeat:NO keyCode:53];
    [panel sendEvent:escape];
    EXPECT_EQ(dismissedCount, 1);
    EXPECT_EQ(owner.window().childWindows.count, 0u);
}

TEST(MacPopupTool, LosingTheKeyboardDismisses) {
    Owner owner;
    openPopup(owner);
    NSWindow* panel = owner.child();
    [panel.delegate windowDidResignKey:[NSNotification notificationWithName:NSWindowDidResignKeyNotification object:panel]];
    EXPECT_EQ(dismissedCount, 1);
}

TEST(MacPopupTool, ClosingTheOwnerDismisses) {
    Owner owner;
    openPopup(owner);
    NSWindow* panel = owner.child();
    [owner.window() close];
    EXPECT_FALSE(panel.visible);
    EXPECT_EQ(dismissedCount, 1);
}

TEST(MacToolFrame, ShowsAndHidesAboveItsOwnerAndOnlyHidesOnClose) {
    Owner owner;
    newui::ToolFrame tool;
    tool.setBounds(newui::Rect(520, 100, 300, 200));
    ASSERT_TRUE(tool.initialize(owner.frame.frameHandle()));
    NSWindow* panel = (__bridge NSWindow*)tool.frameHandle();
    EXPECT_FALSE(tool.isVisible());
    EXPECT_FALSE(panel.canBecomeKeyWindow);

    tool.show();
    EXPECT_TRUE(tool.isVisible());
    EXPECT_EQ(panel.parentWindow, owner.window());
    const CGFloat scale = panel.backingScaleFactor;
    EXPECT_NEAR(panel.frame.size.width, 300 / scale, 1.0);
    EXPECT_GT(tool.rootView().bounds().size().height, 0);
    EXPECT_LT(tool.rootView().bounds().size().height, 200);  // less the caption

    [panel performClose:nil];
    EXPECT_FALSE(tool.isVisible());
    EXPECT_NE(tool.frameHandle(), nullptr);
    tool.show();
    EXPECT_TRUE(tool.isVisible());

    tool.setActivatesOnClick(true);
    EXPECT_TRUE(panel.canBecomeKeyWindow);

    tool.moveTo(newui::Rect(540, 120, 320, 240));
    EXPECT_NEAR(panel.frame.size.width, 320 / scale, 1.0);
}

TEST(MacToolFrame, ClosingTheOwnerTearsItDown) {
    Owner owner;
    newui::ToolFrame tool;
    ASSERT_TRUE(tool.initialize(owner.frame.frameHandle()));
    tool.show();
    [owner.window() close];
    EXPECT_EQ(tool.frameHandle(), nullptr);
    EXPECT_FALSE(tool.isVisible());
}
