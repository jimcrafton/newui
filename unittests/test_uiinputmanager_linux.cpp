// The Wayland half of UIInputManager (src/linux/wayland/uiinputmanager_wayland.cpp): the windows hotkeys are scoped to,
// without a compositor. With one: test_hotkeys.cpp's window tests.
#include "../src/uiinputmanager_platform.h"
#include "wayland.h"

#include "newui/frame.h"
#include "newui/uiinputmanager.h"

#include <gtest/gtest.h>

#include "testowner.h"

using namespace newui;
using namespace newui::detail;

TEST(WaylandInputManager, APopupIsAWindowOwnedByWhatItOpenedFrom) {
    TestOwner owner;
    auto& frame = *owner.make<Frame>();
    WaylandWindow window(frame);
    {
        WaylandWindow popup(&window);
        WaylandWindow inner(&popup);
        WaylandView view;
        popup.attachView(&view);
        EXPECT_EQ(topLevelWindowOf(&view), NativeWindowHandle(&popup)) << "a view's window";
        EXPECT_EQ(topLevelWindowOf(&popup), NativeWindowHandle(&popup));
        EXPECT_EQ(ownerWindowOf(&inner), NativeWindowHandle(&popup));
        EXPECT_EQ(ownerWindowOf(&popup), NativeWindowHandle(&window));
        EXPECT_EQ(ownerWindowOf(&window), nullptr);
        popup.detachView(&view);
        EXPECT_EQ(topLevelWindowOf(&view), nullptr) << "a view taken out of its window";
    }
    EXPECT_EQ(topLevelWindowOf(nullptr), nullptr);
    EXPECT_EQ(ownerWindowOf(nullptr), nullptr);
}

TEST(WaylandInputManager, ScreenPointsRoundTrip) {
    TestOwner owner;
    auto& frame = *owner.make<Frame>();
    WaylandWindow window(frame);
    const Point screen(120.0f, 45.0f);
    const Point surface = window.surfacePoint(screen);
    EXPECT_EQ(window.screenPoint(surface.x, surface.y), screen);
}

TEST(WaylandInputManager, ThePointerCannotBeMoved) {
    EXPECT_FALSE(UIInputManager::instance().setPointerScreenPosition(Point(10.0f, 10.0f)));
}
