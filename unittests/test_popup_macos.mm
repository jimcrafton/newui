// DropDownList's popup on a real NSPanel. Events go through -[NSApplication sendEvent:], so the outside-click monitor sees
// them as it would a real mouse.
#import <AppKit/AppKit.h>

#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/models.h"
#include "newui/popupframe.h"
#include "newui/rootview.h"

#include <gtest/gtest.h>

#include <memory>
#include <string>

namespace {

    struct Fixture {
        newui::Frame frame;
        newui::DropDownList* list = nullptr;

        Fixture() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
            list = new newui::DropDownList();
            auto* model = new newui::StringListModel();   // nobody owns it, so the list's controller takes it
            for (const char* row : { "One", "Two", "Three" }) {
                model->addItem(row);
            }
            list->setModel(model);
            frame.rootView().addChild(list);
            list->setBounds(newui::Rect(20, 20, 160, 24));
        }

        ~Fixture() { [window() close]; }  // ~Frame() requires a torn-down window

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }
        NSWindow* popup() { return window().childWindows.firstObject; }
    };

    // at is in view pixels from the top-left.
    void click(NSWindow* window, float x, float y) {
        const CGFloat scale = window.backingScaleFactor;
        NSPoint point = NSMakePoint(x / scale, window.contentView.bounds.size.height - y / scale);
        for (NSEventType type : { NSEventTypeLeftMouseDown, NSEventTypeLeftMouseUp }) {
            NSEvent* event = [NSEvent mouseEventWithType:type location:point modifierFlags:0 timestamp:0
                                            windowNumber:window.windowNumber context:nil eventNumber:0
                                              clickCount:1 pressure:1];
            [NSApp sendEvent:event];
        }
    }

    void clickButton(Fixture& f) { click(f.window(), 170, 32); }

}

TEST(MacPopup, TheButtonOpensAPanelThatNeverTakesTheKeyboard) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    NSWindow* popup = f.popup();
    ASSERT_NE(popup, nil);
    EXPECT_TRUE([popup isKindOfClass:NSPanel.class]);
    EXPECT_TRUE(popup.visible);
    EXPECT_FALSE(popup.canBecomeKeyWindow);
    const CGFloat scale = f.window().backingScaleFactor;
    EXPECT_NEAR(popup.frame.size.width, 160 / scale, 1.0);
    EXPECT_GT(popup.frame.size.height, 0);
    // Directly under the control.
    const newui::Point below = f.frame.rootView().localToScreen(newui::Point(20, 44));
    EXPECT_NEAR(popup.frame.origin.x, below.x / scale, 1.0);
}

TEST(MacPopup, ClickingARowSelectsItAndCloses) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    NSWindow* popup = f.popup();
    const float rowHeight = f.list->controller().resolvedItemHeight();
    click(popup, 40, rowHeight * 1.5f);
    EXPECT_FALSE(f.list->isOpen());
    ASSERT_TRUE(f.list->selectedIndex().has_value());
    EXPECT_EQ(*f.list->selectedIndex(), 1u);
    EXPECT_EQ(f.window().childWindows.count, 0u);
}

TEST(MacPopup, AClickElsewhereOnlyClosesIt) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    clickButton(f);  // swallowed: were it delivered too, the list would reopen
    EXPECT_FALSE(f.list->isOpen());
    clickButton(f);
    EXPECT_TRUE(f.list->isOpen());
    click(f.window(), 300, 200);
    EXPECT_FALSE(f.list->isOpen());
}

TEST(MacPopup, ResizingTheOwnerClosesIt) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    [f.window() setContentSize:NSMakeSize(500, 350)];
    EXPECT_FALSE(f.list->isOpen());
}

TEST(MacPopup, ClosingTheOwnerWithThePopupOpenTearsBothDown) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    NSWindow* popup = f.popup();
    [f.window() close];
    EXPECT_FALSE(popup.visible);
}

TEST(MacPopup, DestroyingTheDropDownTakesTheOpenPanelWithIt) {
    Fixture f;
    clickButton(f);
    ASSERT_TRUE(f.list->isOpen());
    NSWindow* popup = f.popup();
    f.frame.rootView().removeChild(f.list);
    f.list->destroy();
    delete f.list;
    EXPECT_FALSE(popup.visible);
    EXPECT_EQ(f.window().childWindows.count, 0u);
}
