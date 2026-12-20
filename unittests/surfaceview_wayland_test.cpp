// SurfaceView on Wayland (include/newui/linux/surfaceview.h, src/linux/wayland/surfaceview_wayland.cpp), end to end:
// a real newui window against a fake compositor in this process (fake_compositor_wayland.h), which logs what the
// client asks of subsurfaces and viewports. The view's surface is made with the window's frame, moved, resized,
// clipped by a parent, hidden, shown and destroyed, each change synchronized with the window's commit; then the shown
// window is sized by Frame::setBounds(). Its own program
// (the unit tests open no windows): newui_surfaceview_test.
#include <gtest/gtest.h>

#include "newui/application.h"
#include "newui/frame.h"
#include "newui/linux/surfaceview.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/subview.h"

#include <algorithm>
#include <chrono>
#include <cstdlib>
#include <functional>
#include <sstream>
#include <string>
#include <vector>

#include "fake_compositor_wayland.h"

namespace {

    // The log's entries for one surface, without its id: "position 30 40", "sync", ...
    std::vector<std::string> entriesFor(const std::vector<std::string>& log, std::uint32_t id) {
        std::vector<std::string> result;
        const std::string tag = " " + std::to_string(id);
        for (const std::string& entry : log) {
            const std::size_t space = entry.find(' ');
            const std::size_t next = entry.find(' ', space + 1);
            if (entry.compare(space, (next == std::string::npos ? entry.size() : next) - space, tag) == 0) {
                result.push_back(entry.substr(0, space) + (next == std::string::npos ? "" : entry.substr(next)));
            }
        }
        return result;
    }

    bool contains(const std::vector<std::string>& entries, const std::string& entry) {
        for (const std::string& e : entries) {
            if (e == entry) {
                return true;
            }
        }
        return false;
    }

    // The last "position x y" in entries.
    bool lastPosition(const std::vector<std::string>& entries, int& x, int& y) {
        for (auto it = entries.rbegin(); it != entries.rend(); ++it) {
            if (it->rfind("position ", 0) == 0) {
                std::istringstream in(it->substr(9));
                in >> x >> y;
                return true;
            }
        }
        return false;
    }

}

TEST(SurfaceViewWayland, ItsSurfaceFollowsTheViewInStepWithTheWindow) {
    FakeCompositor compositor(FakeCompositor::Input::PointerAndGestures);
    ASSERT_FALSE(compositor.socket().empty());
    setenv("WAYLAND_DISPLAY", compositor.socket().c_str(), 1);

    newui::Application& app = newui::Application::instance();
    newui::Frame frame;
    app.setName("surfaceviewtest");
    app.setFrame(&frame);
    frame.setTitle("surface view test");
    frame.setBounds(newui::Rect(0, 0, 600, 400));

    newui::RootView& root = frame.rootView();
    auto* clipper = new newui::SubView();
    clipper->setBounds(newui::Rect(0, 0, 500, 300));
    clipper->setVisible(true);
    root.addChild(clipper);
    auto* view = new newui::SurfaceView();
    view->setBounds(newui::Rect(50, 60, 200, 100));
    view->setVisible(true);
    clipper->addChild(view);

    std::vector<std::string> events;   // "created WxH", "resized WxH", "destroyed"
    const auto sizeText = [&]() {
        const newui::Size s = view->pixelSize();
        return std::to_string(int(s.width)) + "x" + std::to_string(int(s.height));
    };
    bool handlesWhenCreated = false;
    view->onSurfaceCreated.add([&](newui::SurfaceView& v) {
        handlesWhenCreated = v.nativeSurface() != nullptr && v.nativeDisplay() != nullptr;
        events.push_back("created " + sizeText());
        return newui::SyncReturn::Ignored;
    });
    view->onSurfaceResized.add([&](newui::SurfaceView&) {
        events.push_back("resized " + sizeText());
        return newui::SyncReturn::Ignored;
    });
    bool handleWhenDestroyed = false;
    view->onSurfaceDestroyed.add([&](newui::SurfaceView& v) {
        handleWhenDestroyed = v.nativeSurface() != nullptr;
        events.push_back("destroyed");
        return newui::SyncReturn::Ignored;
    });

    // The log as each step was taken (the compositor's view of what came before it).
    std::vector<std::vector<std::string>> logs;
    const auto changed = [&](const std::function<void()>& change) {
        return [&, change]() {
            change();
            root.markDirty();
        };
    };
    std::vector<std::function<void()>> steps = {
        changed([&] { view->setBounds(newui::Rect(80, 80, 200, 100)); }),          // moved 30, 20
        changed([&] { view->setBounds(newui::Rect(80, 80, 220, 120)); }),          // bigger
        changed([&] { clipper->setBounds(newui::Rect(0, 0, 150, 300)); }),         // 70 of its 220 show
        changed([&] { view->setVisible(false); }),
        changed([&] { view->setVisible(true); }),
        changed([&] { clipper->removeChild(view); view->destroy(); delete view; view = nullptr; }),
        // Frame::setBounds() on the shown window sizes it (Wayland can't place it): 700 x 450, newui's title bar and
        // borders included.
        changed([&] { frame.setBounds(newui::Rect(0, 0, 700, 450)); }),
    };
    std::size_t next = 0;
    int waited = 0;
    float rootWidth = 0.0f;   // the root view's, as the last step was taken
    const auto script = [&]() {
        if (next == 0 && (compositor.toplevelSurface == nullptr || view->nativeSurface() == nullptr)) {
            if (++waited < 100) {
                return false;   // not up yet: again (a task returning true is finished)
            }
            app.runLoop().quit();
            return true;
        }
        logs.push_back(compositor.requests());
        rootWidth = root.bounds().width();
        if (next < steps.size()) {
            steps[next]();
            ++next;
            return false;
        }
        app.runLoop().quit();
        return true;
    };
    app.runLoop().postIdle([&]() {
        app.runLoop().postDelayed(std::chrono::milliseconds(80), script);
        return true;
    });
    app.run();

    ASSERT_EQ(next, steps.size()) << "the window or the view's surface never came up on the fake compositor";
    ASSERT_EQ(logs.size(), steps.size() + 1);

    // Made with the window's first frame: a subsurface of the window's surface, taking no input, as big as the view.
    const std::vector<std::string>& all = logs.back();
    ASSERT_FALSE(all.empty());
    // The view's surface: the one given a subsurface (the window's own entries are its geometry).
    std::string what;
    std::uint32_t id = 0;
    for (const std::string& entry : all) {
        if (entry.rfind("subsurface ", 0) == 0) {
            std::istringstream first(entry);
            first >> what >> id;
            break;
        }
    }
    ASSERT_NE(id, 0u);
    const std::vector<std::string> start = entriesFor(logs[0], id);
    EXPECT_TRUE(contains(start, "inputregion"));
    EXPECT_TRUE(contains(start, "subsurface parent " + std::to_string(compositor.toplevelSurfaceId())));
    EXPECT_TRUE(contains(start, "destination 200 100"));
    EXPECT_TRUE(contains(start, "source -1 -1 -1 -1")) << "all of it shows: no crop";
    EXPECT_TRUE(handlesWhenCreated);
    ASSERT_GE(events.size(), 2u);
    EXPECT_EQ(events[0], "created 200x100");
    EXPECT_EQ(events[1], "resized 200x100");
    // Synchronized for the window's commit, then free again.
    ASSERT_FALSE(start.empty());
    EXPECT_EQ(start.back(), "desync");
    int x0 = 0, y0 = 0;
    ASSERT_TRUE(lastPosition(start, x0, y0));

    // Moved by (30, 20) pixels at scale 1: the subsurface by as much.
    const std::vector<std::string> moved = entriesFor(logs[1], id);
    int x1 = 0, y1 = 0;
    ASSERT_TRUE(lastPosition(moved, x1, y1));
    EXPECT_EQ(x1 - x0, 30);
    EXPECT_EQ(y1 - y0, 20);
    EXPECT_EQ(moved.back(), "desync");

    // Bigger: told, and shown at the new size.
    EXPECT_TRUE(contains(events, "resized 220x120"));
    EXPECT_TRUE(contains(entriesFor(logs[2], id), "destination 220 120"));

    // Clipped by its parent to 70 of 220 pixels: cropped to them, shown 70 wide.
    const std::vector<std::string> clipped = entriesFor(logs[3], id);
    EXPECT_TRUE(contains(clipped, "source 0 0 70 120"));
    EXPECT_TRUE(contains(clipped, "destination 70 120"));

    // Hidden: the subsurface goes (the surface stays, for the renderer); shown: a new one.
    const std::vector<std::string> hidden = entriesFor(logs[4], id);
    EXPECT_EQ(hidden.back(), "unsubsurface");
    const std::vector<std::string> shown = entriesFor(logs[5], id);
    EXPECT_EQ(std::count(shown.begin(), shown.end(), "subsurface parent " + std::to_string(compositor.toplevelSurfaceId())), 2);

    // Destroyed: the renderer was told while the surface was still there, then the surface went.
    EXPECT_EQ(events.back(), "destroyed");
    EXPECT_TRUE(handleWhenDestroyed);
    EXPECT_TRUE(contains(entriesFor(logs[6], id), "destroy"));

    // The window took the size it was given: its geometry, and the root view's client area inside it.
    const std::vector<std::string> window = entriesFor(logs[7], compositor.toplevelSurfaceId());
    ASSERT_FALSE(window.empty());
    EXPECT_EQ(window.back(), "geometry 700 450");
    EXPECT_LT(rootWidth, 700.0f);
    EXPECT_GT(rootWidth, 650.0f);
}
