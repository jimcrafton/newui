// Touchpad pinches and a mouse's side buttons on Wayland (src/linux/wayland/connection_wayland.cpp,
// pointer-gestures-unstable-v1; window_wayland.cpp), end to end: a real newui window against a fake compositor in this
// process (fake_compositor_wayland.h) with a mouse pointer and pinch gestures. A pinch comes to the window as the wheel
// with Ctrl held, as on Windows: ln(change) / ln(1.15) notches, spreading the fingers is up. The back and forward side
// buttons come to View::onNavigateButton, not as presses. Its own program (the unit tests open no windows):
// newui_gestures_test.
#include <gtest/gtest.h>

#include "newui/application.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/mouse_constants.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/utils.h"

#include <chrono>
#include <cmath>
#include <linux/input-event-codes.h>
#include <cstdlib>
#include <functional>
#include <vector>

#include "fake_compositor_wayland.h"

namespace {

    struct Wheel {
        float delta = 0.0f;
        std::uint32_t keys = 0;   // currentKeyModifiers() while it was delivered
    };

}

TEST(GesturesWayland, APinchIsTheWheelWithCtrlHeldAndSideButtonsNavigate) {
    FakeCompositor compositor(FakeCompositor::Input::PointerAndGestures);
    ASSERT_FALSE(compositor.socket().empty());
    setenv("WAYLAND_DISPLAY", compositor.socket().c_str(), 1);

    newui::Application& app = newui::Application::instance();
    newui::Frame frame;
    app.setName("gesturestest");
    app.setFrame(&frame);
    frame.setTitle("gestures test");
    frame.setBounds(newui::Rect(0, 0, 600, 400));

    std::vector<Wheel> wheels;
    std::vector<std::size_t> afterStep;   // wheels.size() as each step was posted
    newui::RootView& root = frame.rootView();
    root.onMouseWheel.add([&](newui::View&, const newui::Point&, float delta) {
        wheels.push_back(Wheel{ delta, newui::currentKeyModifiers() });
        return newui::SyncReturn::Ignored;
    });
    std::uint32_t keysAfter = ~0u;
    std::vector<std::uint32_t> navigated;
    int presses = 0;
    root.onNavigateButton.add([&](newui::View&, const newui::Point&, std::uint32_t button, std::uint32_t) {
        navigated.push_back(button);
        return newui::SyncReturn::Handled;
    });
    root.onMouseDown.add([&](newui::View&, const newui::Point&, std::uint32_t, std::uint32_t) {
        ++presses;
        return newui::SyncReturn::Ignored;
    });

    // The script, a step each 80 ms once the window is up: the pointer comes over the window, two fingers spread to 1.15
    // then 1.3225 (a notch each), close back to 1 (two notches down), lift; a second pinch starts again from 1. Then the
    // side buttons.
    std::vector<std::function<void(FakeCompositor&)>> steps = {
        [](FakeCompositor& c) { c.pointerEnter(200, 200); c.pointerFrame(); },
        [](FakeCompositor& c) { c.pinchBegin(); c.pinchUpdate(1.15); },
        [](FakeCompositor& c) { c.pinchUpdate(1.15 * 1.15); },
        [](FakeCompositor& c) { c.pinchUpdate(1.0); c.pinchEnd(); },
        [](FakeCompositor& c) { c.pinchBegin(); c.pinchUpdate(1.0 / 1.15); c.pinchEnd(); },
        // Back (BTN_SIDE) and forward (BTN_EXTRA), each pressed and released.
        [](FakeCompositor& c) { c.pointerButton(BTN_SIDE, true); c.pointerFrame(); c.pointerButton(BTN_SIDE, false); c.pointerFrame(); },
        [](FakeCompositor& c) { c.pointerButton(BTN_EXTRA, true); c.pointerFrame(); c.pointerButton(BTN_EXTRA, false); c.pointerFrame(); },
    };
    std::size_t next = 0;
    int waited = 0;
    const auto script = [&]() {
        if (next == 0 && (!compositor.pinchReady || compositor.toplevelSurface == nullptr || compositor.pointer == nullptr)) {
            return ++waited >= 100;   // not up yet: again (a task returning true is finished)
        }
        afterStep.push_back(wheels.size());
        if (next < steps.size()) {
            compositor.post(steps[next]);
            ++next;
            return false;
        }
        keysAfter = newui::currentKeyModifiers();
        app.runLoop().quit();
        return true;
    };
    // Timers start once the loop runs: from its first idle turn.
    app.runLoop().postIdle([&]() {
        app.runLoop().postDelayed(std::chrono::milliseconds(80), script);
        return true;
    });
    app.run();

    ASSERT_EQ(next, steps.size()) << "the window never came up on the fake compositor";
    ASSERT_EQ(wheels.size(), 4u);
    // wl_fixed_t has 8 bits of fraction: the scales arrive to within 1/256.
    EXPECT_NEAR(wheels[0].delta, 120.0f, 3.0f);
    EXPECT_NEAR(wheels[1].delta, 120.0f, 3.0f);
    EXPECT_NEAR(wheels[2].delta, -240.0f, 3.0f);
    EXPECT_NEAR(wheels[3].delta, -120.0f, 3.0f) << "a new pinch starts from scale 1 again";
    for (const Wheel& wheel : wheels) {
        EXPECT_NE(wheel.keys & newui::kmCtrl, 0u) << "Ctrl is held while a pinch's wheel turn is delivered";
    }
    EXPECT_EQ(keysAfter & newui::kmCtrl, 0u) << "and not after";

    EXPECT_EQ(navigated, (std::vector<std::uint32_t>{ newui::mbmBackButton, newui::mbmForwardButton }));
    EXPECT_EQ(presses, 0) << "side buttons are not mouse presses";
}
