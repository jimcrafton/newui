// A pen on Wayland (src/linux/wayland/tablet_wayland.cpp), end to end: a real newui window against a fake compositor
// in this process (fake_compositor_wayland.h) that offers a pen and no pointer, and plays the pen over the window:
// hover, a stroke with pressure, a stylus button, out of range. Its own program (the unit tests open no windows):
// newui_tablet_test.
#include <gtest/gtest.h>

#include "newui/application.h"
#include "newui/frame.h"
#include "newui/mouse_constants.h"
#include "newui/pen.h"
#include "newui/rootview.h"
#include "newui/runloop.h"

#include <wayland-server.h>

#include <linux/input-event-codes.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cmath>
#include <cstdlib>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include <vector>

#include "fake_compositor_wayland.h"

namespace {

    // ---- What the window saw ----

    struct Seen {
        std::string what;      // "down", "move", "up"
        std::uint32_t buttons = 0;
        newui::Point at;
        newui::PenState pen;
    };

}

TEST(TabletWayland, APenDrivesTheMouseWithItsState) {
    FakeCompositor compositor;
    ASSERT_FALSE(compositor.socket().empty());
    setenv("WAYLAND_DISPLAY", compositor.socket().c_str(), 1);

    newui::Application& app = newui::Application::instance();
    newui::Frame frame;
    app.setName("tablettest");
    app.setFrame(&frame);
    frame.setTitle("tablet test");
    frame.setBounds(newui::Rect(0, 0, 600, 400));

    std::vector<Seen> seen;
    newui::RootView& root = frame.rootView();
    const auto record = [&](const char* what) {
        return [&seen, &root, what](newui::View&, const newui::Point& at, std::uint32_t buttons, std::uint32_t) {
            seen.push_back(Seen{ what, buttons, at, root.penState() });
            return newui::SyncReturn::Ignored;
        };
    };
    root.onMouseDown.add(record("down"));
    root.onMouseUp.add(record("up"));
    root.onMouseMove.add(record("move"));

    // The script, a step each 80 ms once the window is up: the pen comes into range over the window, touches down
    // lightly, presses harder as it moves, lifts, clicks its stylus button, and goes out of range.
    newui::PenState afterOut;
    afterOut.inRange = true;
    int hoverMoves = -1;
    std::vector<std::function<void(FakeCompositor&)>> steps = {
        [](FakeCompositor& c) { c.proximityIn(); c.motion(200, 200); c.frame(); },
        [](FakeCompositor& c) { c.motion(210, 205); c.tilt(10, -20); c.frame(); },
        [](FakeCompositor& c) { c.pressure(16384); c.down(); c.frame(); },
        [](FakeCompositor& c) { c.motion(230, 215); c.pressure(49152); c.frame(); },
        [](FakeCompositor& c) { c.pressure(0); c.up(); c.frame(); },
        [](FakeCompositor& c) { c.button(BTN_STYLUS, true); c.frame(); },
        [](FakeCompositor& c) { c.button(BTN_STYLUS, false); c.frame(); },
        [](FakeCompositor& c) { c.proximityOut(); c.frame(); },
    };
    std::size_t next = 0;
    int waited = 0;
    const auto script = [&]() {
        if (next == 0 && (!compositor.toolReady || compositor.toplevelSurface == nullptr)) {
            return ++waited >= 100;   // not up yet: again (a task returning true is finished)
        }
        if (next < steps.size()) {
            compositor.post(steps[next]);
            if (next == 2) {
                hoverMoves = int(seen.size());
            }
            ++next;
            return false;
        }
        afterOut = root.penState();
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

    // Hovering: moves with the pen in range, not touching.
    ASSERT_GE(hoverMoves, 1);
    EXPECT_EQ(seen[0].what, "move");
    EXPECT_TRUE(seen[0].pen.inRange);
    EXPECT_FALSE(seen[0].pen.inContact);
    EXPECT_TRUE(seen[0].pen.hasPressure);
    EXPECT_TRUE(seen[0].pen.hasTilt);

    // The tip: a left press with its pressure, moves with more, a release.
    std::vector<Seen> rest(seen.begin() + hoverMoves, seen.end());
    const auto find = [&](const char* what, std::uint32_t button) -> const Seen* {
        for (const Seen& s : rest) {
            if (s.what == what && (s.buttons & button) != 0) {
                return &s;
            }
        }
        return nullptr;
    };
    const Seen* press = find("down", newui::mbmLeftButton);
    ASSERT_NE(press, nullptr);
    EXPECT_TRUE(press->pen.inContact);
    EXPECT_NEAR(press->pen.pressure, 0.25f, 0.01f);
    EXPECT_EQ(press->pen.tiltX, 10);
    EXPECT_EQ(press->pen.tiltY, -20);
    EXPECT_FALSE(press->pen.eraser);
    EXPECT_GT(press->pen.timeSeconds, 0.0);
    // The pen's position is the event's.
    EXPECT_NEAR(press->pen.position.x, press->at.x, 1.0f);
    EXPECT_NEAR(press->pen.position.y, press->at.y, 1.0f);

    const Seen* harder = nullptr;
    for (const Seen& s : rest) {
        if (s.what == "move" && s.pen.inContact) {
            harder = &s;
        }
    }
    ASSERT_NE(harder, nullptr);
    EXPECT_NEAR(harder->pen.pressure, 0.75f, 0.01f);
    EXPECT_NEAR(harder->at.x - press->at.x, 20.0f, 1.0f);   // 230 - 210, at scale 1
    EXPECT_NEAR(harder->at.y - press->at.y, 10.0f, 1.0f);

    const Seen* release = find("up", newui::mbmLeftButton);
    ASSERT_NE(release, nullptr);
    EXPECT_FALSE(release->pen.inContact);

    // The stylus button: the right button, with barrel set while it is held.
    const Seen* right = find("down", newui::mbmRightButton);
    ASSERT_NE(right, nullptr);
    EXPECT_TRUE(right->pen.barrel);
    EXPECT_NE(find("up", newui::mbmRightButton), nullptr);

    // Out of range: no pen any more. The cursor was set on the tool, with its proximity serial.
    EXPECT_FALSE(afterOut.inRange);
    EXPECT_GE(compositor.setCursors.load(), 1);
}
