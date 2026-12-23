// Pens and other tablet tools through tablet-v2 (tablet_wayland.h).
#include "tablet_wayland.h"

#include "cursor-shape-v1-client-protocol.h"
#include "tablet-v2-client-protocol.h"

#include <linux/input-event-codes.h>

#include <algorithm>
#include <cmath>
#include <ctime>

namespace newui {
    namespace detail {

        // What one tool has said, applied at its frame event.
        struct WaylandTablet::Tool {
            WaylandTablet* owner = nullptr;
            zwp_tablet_tool_v2* tool = nullptr;
            wp_cursor_shape_device_v1* shape = nullptr;
            std::uint32_t type = ZWP_TABLET_TOOL_V2_TYPE_PEN;
            bool hasPressure = false, hasTilt = false, hasRotation = false;

            // Where it is.
            WaylandWindow* window = nullptr;   // in proximity over one of ours (null: not, or not ours)
            std::uint32_t proximitySerial = 0;
            bool down = false;
            double x = 0.0, y = 0.0;
            float pressure = 0.0f, tiltX = 0.0f, tiltY = 0.0f, rotation = 0.0f;
            std::uint32_t heldButtons = 0;   // BTN_STYLUS, BTN_STYLUS2, BTN_STYLUS3 as bits 0..2

            // Since the last frame.
            PenFrame frame;
            bool any = false;
        };

        namespace {

            // The frame's time (the compositor's milliseconds, CLOCK_MONOTONIC as steady_clock is here, wrapping at 2^32)
            // as performanceNowSeconds() seconds.
            double frameSeconds(std::uint32_t time) {
                timespec now{};
                clock_gettime(CLOCK_MONOTONIC, &now);
                const std::uint64_t nowMs = std::uint64_t(now.tv_sec) * 1000u + std::uint64_t(now.tv_nsec) / 1000000u;
                const std::uint32_t ago = std::uint32_t(nowMs) - time;   // modulo 2^32
                if (ago > 60000u) {
                    return performanceNowSeconds();   // not the clock thought
                }
                return double(now.tv_sec) + double(now.tv_nsec) / 1e9 - double(ago) / 1000.0;
            }

            int stylusBit(std::uint32_t button) {
                switch (button) {
                case BTN_STYLUS: return 0;
                case BTN_STYLUS2: return 1;
                case BTN_STYLUS3: return 2;
                default: return -1;
                }
            }

        }

        struct WaylandTablet::Events {
            // The seat: tablets are only named, tools are what moves, pads are let go.
            static void tabletAdded(void*, zwp_tablet_seat_v2*, zwp_tablet_v2* tablet) {
                zwp_tablet_v2_add_listener(tablet, tabletListener(), nullptr);
            }
            static void toolAdded(void* data, zwp_tablet_seat_v2*, zwp_tablet_tool_v2* id) {
                auto* self = static_cast<WaylandTablet*>(data);
                auto tool = std::make_unique<Tool>();
                tool->owner = self;
                tool->tool = id;
                if (self->connection_.cursorShapeManager != nullptr) {
                    tool->shape = wp_cursor_shape_manager_v1_get_tablet_tool_v2(self->connection_.cursorShapeManager, id);
                }
                zwp_tablet_tool_v2_add_listener(id, toolListener(), tool.get());
                self->tools_.push_back(std::move(tool));
            }
            static void padAdded(void*, zwp_tablet_seat_v2*, zwp_tablet_pad_v2* pad) { zwp_tablet_pad_v2_destroy(pad); }

            static void tabletName(void*, zwp_tablet_v2*, const char*) {}
            static void tabletId(void*, zwp_tablet_v2*, std::uint32_t, std::uint32_t) {}
            static void tabletPath(void*, zwp_tablet_v2*, const char*) {}
            static void tabletDone(void*, zwp_tablet_v2*) {}
            static void tabletRemoved(void*, zwp_tablet_v2* tablet) { zwp_tablet_v2_destroy(tablet); }

            static Tool& of(void* data) { return *static_cast<Tool*>(data); }

            static void type(void* data, zwp_tablet_tool_v2*, std::uint32_t toolType) { of(data).type = toolType; }
            static void hardwareSerial(void*, zwp_tablet_tool_v2*, std::uint32_t, std::uint32_t) {}
            static void hardwareId(void*, zwp_tablet_tool_v2*, std::uint32_t, std::uint32_t) {}
            static void capability(void* data, zwp_tablet_tool_v2*, std::uint32_t what) {
                Tool& t = of(data);
                t.hasPressure = t.hasPressure || what == ZWP_TABLET_TOOL_V2_CAPABILITY_PRESSURE;
                t.hasTilt = t.hasTilt || what == ZWP_TABLET_TOOL_V2_CAPABILITY_TILT;
                t.hasRotation = t.hasRotation || what == ZWP_TABLET_TOOL_V2_CAPABILITY_ROTATION;
            }
            static void done(void*, zwp_tablet_tool_v2*) {}

            static void removed(void* data, zwp_tablet_tool_v2*) {
                Tool& t = of(data);
                WaylandTablet* self = t.owner;
                if (t.window != nullptr) {   // gone while over us: it leaves
                    t.frame = PenFrame{};
                    t.frame.left = true;
                    t.window = nullptr;
                    self->connection_.penFrame(t.frame);
                }
                if (t.shape != nullptr) {
                    wp_cursor_shape_device_v1_destroy(t.shape);
                }
                zwp_tablet_tool_v2_destroy(t.tool);
                self->tools_.erase(std::remove_if(self->tools_.begin(), self->tools_.end(),
                                                  [&](const std::unique_ptr<Tool>& p) { return p.get() == &t; }),
                                   self->tools_.end());
            }

            static void proximityIn(void* data, zwp_tablet_tool_v2*, std::uint32_t serial, zwp_tablet_v2*, wl_surface* surface) {
                Tool& t = of(data);
                WaylandWindow* window = surface != nullptr ? WaylandWindow::fromSurface(surface) : nullptr;
                t.proximitySerial = serial;
                t.window = window;
                t.down = false;
                t.heldButtons = 0;
                if (window != nullptr) {
                    t.frame.entered = true;
                    t.frame.left = false;
                    t.frame.enterWindow = window;
                    t.any = true;
                }
            }
            static void proximityOut(void* data, zwp_tablet_tool_v2*) {
                Tool& t = of(data);
                if (t.window != nullptr || t.frame.entered) {
                    // A tip or button still down comes up first (a lift and leave in one frame).
                    if (t.down) {
                        t.frame.buttons.push_back({ BTN_LEFT, false, 0 });
                    }
                    for (int bit = 0; bit < 3; ++bit) {
                        if ((t.heldButtons & (1u << bit)) != 0) {
                            t.frame.buttons.push_back({ std::uint32_t(bit == 0 ? BTN_RIGHT : BTN_MIDDLE), false, 0 });
                        }
                    }
                    t.frame.left = true;
                    t.any = true;
                }
                t.window = nullptr;
                t.down = false;
                t.heldButtons = 0;
            }
            static void down(void* data, zwp_tablet_tool_v2*, std::uint32_t serial) {
                Tool& t = of(data);
                t.down = true;
                if (t.window != nullptr) {
                    t.frame.buttons.push_back({ BTN_LEFT, true, serial });
                    t.any = true;
                }
            }
            static void up(void* data, zwp_tablet_tool_v2*) {
                Tool& t = of(data);
                t.down = false;
                if (t.window != nullptr) {
                    t.frame.buttons.push_back({ BTN_LEFT, false, 0 });
                    t.any = true;
                }
            }
            static void motion(void* data, zwp_tablet_tool_v2*, wl_fixed_t x, wl_fixed_t y) {
                Tool& t = of(data);
                t.x = wl_fixed_to_double(x);
                t.y = wl_fixed_to_double(y);
                t.frame.moved = true;
                t.any = true;
            }
            static void pressure(void* data, zwp_tablet_tool_v2*, std::uint32_t value) {
                of(data).pressure = float(value) / 65535.0f;
                of(data).any = true;
            }
            static void distance(void*, zwp_tablet_tool_v2*, std::uint32_t) {}
            static void tilt(void* data, zwp_tablet_tool_v2*, wl_fixed_t x, wl_fixed_t y) {
                of(data).tiltX = float(wl_fixed_to_double(x));
                of(data).tiltY = float(wl_fixed_to_double(y));
                of(data).any = true;
            }
            static void rotation(void* data, zwp_tablet_tool_v2*, wl_fixed_t degrees) {
                of(data).rotation = float(wl_fixed_to_double(degrees));
                of(data).any = true;
            }
            static void slider(void*, zwp_tablet_tool_v2*, std::int32_t) {}
            static void wheel(void*, zwp_tablet_tool_v2*, wl_fixed_t, std::int32_t) {}
            // The stylus buttons are the right and middle buttons, as the compositor makes them without tablet-v2.
            static void button(void* data, zwp_tablet_tool_v2*, std::uint32_t serial, std::uint32_t which, std::uint32_t state) {
                Tool& t = of(data);
                const int bit = stylusBit(which);
                if (bit < 0) {
                    return;
                }
                const bool pressed = state == ZWP_TABLET_TOOL_V2_BUTTON_STATE_PRESSED;
                if (pressed) {
                    t.heldButtons |= 1u << bit;
                } else {
                    t.heldButtons &= ~(1u << bit);
                }
                if (t.window != nullptr) {
                    t.frame.buttons.push_back({ std::uint32_t(bit == 0 ? BTN_RIGHT : BTN_MIDDLE), pressed, serial });
                    t.any = true;
                }
            }

            static void frame(void* data, zwp_tablet_tool_v2*, std::uint32_t time) {
                Tool& t = of(data);
                if (!t.any) {
                    return;
                }
                PenFrame f = t.frame;
                t.frame = PenFrame{};
                t.any = false;
                f.x = t.x;
                f.y = t.y;
                f.time = time;
                f.tool = t.tool;
                f.shape = t.shape;
                f.proximitySerial = t.proximitySerial;
                PenState& s = f.state;
                s.inRange = !f.left;
                s.inContact = t.down;
                s.barrel = (t.heldButtons & 1u) != 0;
                s.eraser = t.type == ZWP_TABLET_TOOL_V2_TYPE_ERASER;
                s.hasPressure = t.hasPressure;
                s.pressure = t.hasPressure ? (t.down ? t.pressure : 0.0f) : (t.down ? 1.0f : 0.0f);
                s.hasTilt = t.hasTilt;
                s.tiltX = int(std::lround(t.tiltX));
                s.tiltY = int(std::lround(t.tiltY));
                s.twist = t.hasRotation ? (int(std::lround(t.rotation)) % 360 + 360) % 360 : 0;
                s.timeSeconds = frameSeconds(time);
                t.owner->connection_.penFrame(f);
            }

            static const zwp_tablet_seat_v2_listener* seatListener() {
                static const zwp_tablet_seat_v2_listener l = { &tabletAdded, &toolAdded, &padAdded };
                return &l;
            }
            static const zwp_tablet_v2_listener* tabletListener() {
                static const zwp_tablet_v2_listener l = [] {
                    zwp_tablet_v2_listener r{};
                    r.name = &tabletName;
                    r.id = &tabletId;
                    r.path = &tabletPath;
                    r.done = &tabletDone;
                    r.removed = &tabletRemoved;
                    return r;
                }();
                return &l;
            }
            static const zwp_tablet_tool_v2_listener* toolListener() {
                static const zwp_tablet_tool_v2_listener l = [] {
                    zwp_tablet_tool_v2_listener r{};
                    r.type = &type;
                    r.hardware_serial = &hardwareSerial;
                    r.hardware_id_wacom = &hardwareId;
                    r.capability = &capability;
                    r.done = &done;
                    r.removed = &removed;
                    r.proximity_in = &proximityIn;
                    r.proximity_out = &proximityOut;
                    r.down = &down;
                    r.up = &up;
                    r.motion = &motion;
                    r.pressure = &pressure;
                    r.distance = &distance;
                    r.tilt = &tilt;
                    r.rotation = &rotation;
                    r.slider = &slider;
                    r.wheel = &wheel;
                    r.button = &button;
                    r.frame = &frame;
                    return r;
                }();
                return &l;
            }
        };

        WaylandTablet::WaylandTablet(WaylandConnection& connection, zwp_tablet_manager_v2* manager) : connection_(connection) {
            seat_ = zwp_tablet_manager_v2_get_tablet_seat(manager, connection.seat);
            zwp_tablet_seat_v2_add_listener(seat_, Events::seatListener(), this);
        }

        WaylandTablet::~WaylandTablet() {
            for (const std::unique_ptr<Tool>& tool : tools_) {
                if (tool->shape != nullptr) {
                    wp_cursor_shape_device_v1_destroy(tool->shape);
                }
                zwp_tablet_tool_v2_destroy(tool->tool);
            }
            if (seat_ != nullptr) {
                zwp_tablet_seat_v2_destroy(seat_);
            }
        }

        void WaylandTablet::forgetWindow(WaylandWindow* window) {
            for (const std::unique_ptr<Tool>& tool : tools_) {
                if (tool->window == window) {
                    tool->window = nullptr;
                    tool->down = false;
                }
                if (tool->frame.enterWindow == window) {
                    tool->frame.enterWindow = nullptr;
                    tool->frame.entered = false;
                }
            }
        }

    }
}
