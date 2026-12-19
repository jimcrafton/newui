// A pen on Wayland (src/linux/wayland/tablet_wayland.cpp), end to end: a real newui window against a fake compositor
// in this process that offers only wl_compositor, wl_shm, wl_seat (no pointer), xdg_wm_base and the tablet manager, and
// plays a pen over the window: hover, a stroke with pressure, a stylus button, out of range. Its own program (the unit
// tests open no windows): newui_tablet_test. Requests are taken by one dispatcher per object, by opcode, and events sent
// by opcode, so no server code needs generating; the interfaces are the client's (in newui).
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

extern "C" {
    extern const struct wl_interface xdg_wm_base_interface;
    extern const struct wl_interface xdg_positioner_interface;
    extern const struct wl_interface xdg_surface_interface;
    extern const struct wl_interface xdg_toplevel_interface;
    extern const struct wl_interface zwp_tablet_manager_v2_interface;
    extern const struct wl_interface zwp_tablet_seat_v2_interface;
    extern const struct wl_interface zwp_tablet_v2_interface;
    extern const struct wl_interface zwp_tablet_tool_v2_interface;
}

namespace {

    // ---- The fake compositor ----

    class FakeCompositor {
    public:
        FakeCompositor() {
            display_ = wl_display_create();
            // A name of its own: the automatic ones start at wayland-0, the desktop's.
            const std::string name = "newui-tablet-test-" + std::to_string(getpid());
            socket_ = wl_display_add_socket(display_, name.c_str()) == 0 ? name : "";
            wl_global_create(display_, &wl_compositor_interface, 4, this, &bindCompositor);
            wl_global_create(display_, &wl_shm_interface, 1, this, &bindShm);
            wl_global_create(display_, &wl_seat_interface, 5, this, &bindSeat);
            wl_global_create(display_, &xdg_wm_base_interface, 2, this, &bindWmBase);
            wl_global_create(display_, &zwp_tablet_manager_v2_interface, 1, this, &bindTabletManager);
            thread_ = std::thread([this] { run(); });
        }
        ~FakeCompositor() {
            stop_ = true;
            thread_.join();
            wl_display_destroy_clients(display_);
            wl_display_destroy(display_);
        }
        const std::string& socket() const { return socket_; }

        // Runs fn on the compositor's thread, between dispatches.
        void post(std::function<void(FakeCompositor&)> fn) {
            std::lock_guard<std::mutex> lock(mutex_);
            queue_.push_back(std::move(fn));
        }

        // What the client did (read on the compositor's thread, or after it stops).
        wl_resource* toplevelSurface = nullptr;
        wl_resource* tablet = nullptr;
        wl_resource* tool = nullptr;
        std::atomic<int> setCursors{ 0 };
        std::atomic<std::uint32_t> lastSetCursorSerial{ 0 };
        std::atomic<bool> toolReady{ false };
        std::uint32_t serial = 100;

        // Tool events (tablet-v2 zwp_tablet_tool_v2 event opcodes).
        void proximityIn() { wl_resource_post_event(tool, 6, ++serial, tablet, toplevelSurface); }
        void proximityOut() { wl_resource_post_event(tool, 7); }
        void down() { wl_resource_post_event(tool, 8, ++serial); }
        void up() { wl_resource_post_event(tool, 9); }
        void motion(double x, double y) { wl_resource_post_event(tool, 10, wl_fixed_from_double(x), wl_fixed_from_double(y)); }
        void pressure(std::uint32_t value) { wl_resource_post_event(tool, 11, value); }
        void tilt(double x, double y) { wl_resource_post_event(tool, 13, wl_fixed_from_double(x), wl_fixed_from_double(y)); }
        void button(std::uint32_t which, bool pressed) { wl_resource_post_event(tool, 17, ++serial, which, pressed ? 1u : 0u); }
        void frame() { wl_resource_post_event(tool, 18, std::uint32_t(0)); }

    private:
        void run() {
            wl_event_loop* loop = wl_display_get_event_loop(display_);
            while (!stop_) {
                wl_event_loop_dispatch(loop, 5);
                std::vector<std::function<void(FakeCompositor&)>> due;
                {
                    std::lock_guard<std::mutex> lock(mutex_);
                    due.swap(queue_);
                }
                for (auto& fn : due) {
                    fn(*this);
                }
                wl_display_flush_clients(display_);
            }
        }

        static FakeCompositor& of(wl_resource* resource) {
            return *static_cast<FakeCompositor*>(wl_resource_get_user_data(resource));
        }

        // A resource whose requests go to dispatch (by opcode).
        static wl_resource* make(wl_client* client, const wl_interface* interface, int version, std::uint32_t id,
                                 FakeCompositor* self, wl_dispatcher_func_t dispatch) {
            wl_resource* resource = wl_resource_create(client, interface, version, id);
            wl_resource_set_dispatcher(resource, dispatch, nullptr, self, nullptr);
            return resource;
        }

        // Objects whose only request that matters is destroy (opcode 0 for all of these).
        static int destroyOnly(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument*) {
            if (opcode == 0) {
                wl_resource_destroy(static_cast<wl_resource*>(target));
            }
            return 0;
        }

        static int surfaceRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* surface = static_cast<wl_resource*>(target);
            auto* state = static_cast<SurfaceState*>(wl_resource_get_user_data(surface));
            switch (opcode) {
            case 0: wl_resource_destroy(surface); break;
            case 1: state->buffer = reinterpret_cast<wl_resource*>(args[0].o); break;   // attach
            case 3: {                                                                     // frame
                wl_resource* callback = wl_resource_create(wl_resource_get_client(surface), &wl_callback_interface, 1, args[0].n);
                state->callbacks.push_back(callback);
                break;
            }
            case 6:                                                                       // commit
                if (state->buffer != nullptr) {
                    wl_buffer_send_release(state->buffer);   // "copied": the client may reuse it
                    state->buffer = nullptr;
                }
                for (wl_resource* callback : state->callbacks) {
                    wl_callback_send_done(callback, 0);
                    wl_resource_destroy(callback);
                }
                state->callbacks.clear();
                break;
            default: break;
            }
            return 0;
        }
        struct SurfaceState {
            FakeCompositor* self = nullptr;
            wl_resource* buffer = nullptr;
            std::vector<wl_resource*> callbacks;
        };

        static int compositorRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* resource = static_cast<wl_resource*>(target);
            wl_client* client = wl_resource_get_client(resource);
            if (opcode == 0) {
                wl_resource* surface = wl_resource_create(client, &wl_surface_interface, wl_resource_get_version(resource), args[0].n);
                auto* state = new SurfaceState{ &of(resource), nullptr, {} };
                wl_resource_set_dispatcher(surface, &surfaceRequest, nullptr, state, [](wl_resource* r) {
                    delete static_cast<SurfaceState*>(wl_resource_get_user_data(r));
                });
            } else if (opcode == 1) {
                make(client, &wl_region_interface, 1, args[0].n, &of(resource), &destroyOnly);
            }
            return 0;
        }
        static void bindCompositor(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            make(client, &wl_compositor_interface, int(version), id, static_cast<FakeCompositor*>(data), &compositorRequest);
        }

        static int poolRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* pool = static_cast<wl_resource*>(target);
            if (opcode == 0) {
                make(wl_resource_get_client(pool), &wl_buffer_interface, 1, args[0].n, &of(pool), &destroyOnly);
            } else if (opcode == 1) {
                wl_resource_destroy(pool);
            }
            return 0;
        }
        static int shmRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* shm = static_cast<wl_resource*>(target);
            if (opcode == 0) {
                close(args[1].h);
                make(wl_resource_get_client(shm), &wl_shm_pool_interface, 1, args[0].n, &of(shm), &poolRequest);
            }
            return 0;
        }
        static void bindShm(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            wl_resource* shm = make(client, &wl_shm_interface, int(version), id, static_cast<FakeCompositor*>(data), &shmRequest);
            wl_shm_send_format(shm, WL_SHM_FORMAT_ARGB8888);
            wl_shm_send_format(shm, WL_SHM_FORMAT_XRGB8888);
        }

        static int seatRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument*) {
            if (opcode == 3) {
                wl_resource_destroy(static_cast<wl_resource*>(target));
            }
            return 0;
        }
        static void bindSeat(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            wl_resource* seat = make(client, &wl_seat_interface, int(version), id, static_cast<FakeCompositor*>(data), &seatRequest);
            wl_seat_send_capabilities(seat, 0);   // no pointer, no keyboard: only the tablet
        }

        static int toplevelRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument*) {
            if (opcode == 0) {
                wl_resource_destroy(static_cast<wl_resource*>(target));
            }
            return 0;
        }
        static int xdgSurfaceRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* xdgSurface = static_cast<wl_resource*>(target);
            FakeCompositor& self = of(xdgSurface);
            if (opcode == 0) {
                wl_resource_destroy(xdgSurface);
            } else if (opcode == 1) {   // get_toplevel: configured straight away, 800 x 600, activated
                wl_resource* toplevel = make(wl_resource_get_client(xdgSurface), &xdg_toplevel_interface,
                                             wl_resource_get_version(xdgSurface), args[0].n, &self, &toplevelRequest);
                wl_array states;
                wl_array_init(&states);
                *static_cast<std::uint32_t*>(wl_array_add(&states, sizeof(std::uint32_t))) = 4;   // activated
                wl_resource_post_event(toplevel, 0, 800, 600, &states);
                wl_array_release(&states);
                wl_resource_post_event(xdgSurface, 0, ++self.serial);
                if (self.toplevelSurface == nullptr) {
                    self.toplevelSurface = self.pendingSurface_;
                }
            }
            return 0;
        }
        static int wmBaseRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* base = static_cast<wl_resource*>(target);
            FakeCompositor& self = of(base);
            wl_client* client = wl_resource_get_client(base);
            if (opcode == 0) {
                wl_resource_destroy(base);
            } else if (opcode == 1) {
                make(client, &xdg_positioner_interface, wl_resource_get_version(base), args[0].n, &self, &destroyOnly);
            } else if (opcode == 2) {
                self.pendingSurface_ = reinterpret_cast<wl_resource*>(args[1].o);
                make(client, &xdg_surface_interface, wl_resource_get_version(base), args[0].n, &self, &xdgSurfaceRequest);
            }
            return 0;
        }
        static void bindWmBase(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            make(client, &xdg_wm_base_interface, int(version), id, static_cast<FakeCompositor*>(data), &wmBaseRequest);
        }

        static int toolRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* tool = static_cast<wl_resource*>(target);
            FakeCompositor& self = of(tool);
            if (opcode == 0) {   // set_cursor
                self.lastSetCursorSerial = args[0].u;
                ++self.setCursors;
            } else if (opcode == 1) {
                wl_resource_destroy(tool);
            }
            return 0;
        }
        // get_tablet_seat: one tablet with one pen (pressure and tilt), announced at once.
        static int tabletManagerRequest(const void*, void* target, std::uint32_t opcode, const wl_message*, wl_argument* args) {
            auto* manager = static_cast<wl_resource*>(target);
            FakeCompositor& self = of(manager);
            wl_client* client = wl_resource_get_client(manager);
            if (opcode == 0) {
                wl_resource* seat = make(client, &zwp_tablet_seat_v2_interface, 1, args[0].n, &self, &destroyOnly);
                self.tablet = make(client, &zwp_tablet_v2_interface, 1, 0, &self, &destroyOnly);
                wl_resource_post_event(seat, 0, self.tablet);   // tablet_added
                wl_resource_post_event(self.tablet, 0, "Fake Tablet");
                wl_resource_post_event(self.tablet, 3);   // done
                self.tool = make(client, &zwp_tablet_tool_v2_interface, 1, 0, &self, &toolRequest);
                wl_resource_post_event(seat, 1, self.tool);   // tool_added
                wl_resource_post_event(self.tool, 0, std::uint32_t(0x140));   // type: pen
                wl_resource_post_event(self.tool, 3, std::uint32_t(1));       // capability: tilt
                wl_resource_post_event(self.tool, 3, std::uint32_t(2));       // capability: pressure
                wl_resource_post_event(self.tool, 4);                          // done
                self.toolReady = true;
            } else if (opcode == 1) {
                wl_resource_destroy(manager);
            }
            return 0;
        }
        static void bindTabletManager(wl_client* client, void* data, std::uint32_t version, std::uint32_t id) {
            make(client, &zwp_tablet_manager_v2_interface, int(version), id, static_cast<FakeCompositor*>(data), &tabletManagerRequest);
        }

        wl_display* display_ = nullptr;
        std::string socket_;
        std::thread thread_;
        std::atomic<bool> stop_{ false };
        std::mutex mutex_;
        std::vector<std::function<void(FakeCompositor&)>> queue_;
        wl_resource* pendingSurface_ = nullptr;
    };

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
