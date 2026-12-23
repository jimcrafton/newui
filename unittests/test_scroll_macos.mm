// Trackpad and wheel events, as AppKit delivers them to a RootView's view.
#import <AppKit/AppKit.h>

#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <gtest/gtest.h>

namespace {

    struct Fixture {
        newui::Frame frame;
        newui::ScrollView* scroll = nullptr;
        newui::SubView* content = nullptr;
        float scale = 1;

        Fixture() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
            scroll = new newui::ScrollView();
            frame.rootView().addChild(scroll);
            scroll->setBounds(newui::Rect(0, 0, 200, 200));
            scroll->setContentSize(newui::Size(900.0f, 900.0f));
            content = new newui::SubView();
            content->setVisible(true);
            scroll->addChild(content);
            content->setBounds(newui::Rect(0, 0, 900, 900));
            scale = float(window().backingScaleFactor);
        }

        ~Fixture() { [window() close]; }

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }

        // A scroll over the middle of the ScrollView. unit: pixels (a trackpad) or lines (a wheel).
        void send(CGScrollEventUnit unit, int dy, int dx) {
            CGEventRef event = CGEventCreateScrollWheelEvent(nullptr, unit, 2, dy, dx);
            // With no window of its own the event's location is read as the window's, so aim in those terms.
            NSPoint at = [window().contentView convertPoint:NSMakePoint(50 / scale, 50 / scale) toView:nil];
            CGEventSetLocation(event, CGPointMake(at.x, NSScreen.screens[0].frame.size.height - at.y));
            [window().contentView scrollWheel:[NSEvent eventWithCGEvent:event]];
            CFRelease(event);
        }
    };

}

TEST(MacScroll, ATrackpadMovesTheContentAsFarAsTheFingers) {
    Fixture f;
    f.send(kCGScrollEventUnitPixel, -12, -5);
    EXPECT_FLOAT_EQ(f.scroll->vBar()->value(), 12 * f.scale);
    EXPECT_FLOAT_EQ(f.scroll->hBar()->value(), 5 * f.scale);
}

TEST(MacScroll, AViewThatOnlyKnowsTheWheelStillGetsATrackpadAsNotches) {
    Fixture f;
    float wheel = 0;
    f.content->onMouseWheel.add([&](newui::View&, const newui::Point&, float delta) {
        wheel += delta;
        return newui::SyncReturn::Handled;
    });
    f.send(kCGScrollEventUnitPixel, -40, 0);  // 40 points: one notch
    EXPECT_FLOAT_EQ(wheel, -120.0f);
    EXPECT_FLOAT_EQ(f.scroll->vBar()->value(), 0.0f);  // the inner view took it
    f.send(kCGScrollEventUnitPixel, 0, -10);  // sideways is not its business
    EXPECT_FLOAT_EQ(wheel, -120.0f);
    EXPECT_FLOAT_EQ(f.scroll->hBar()->value(), 10 * f.scale);
}
