// The Wayland connection: globals, the seat's pointer and cursors, and the run loop's display source
// (docs/linux-wayland-port-plan.md sections 6, 7.5). Windows are window_wayland.cpp.
#include "wayland.h"
#include "newui/runloop.h"

#include "xdg-shell-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"

#include <wayland-cursor.h>
#include <linux/input-event-codes.h>

#include <algorithm>
#include <cerrno>
#include <cstdio>
#include <cstdlib>
#include <cstring>

namespace newui {

    namespace detail {

        PixelRect PixelRect::united(const PixelRect& o) const {
            if (empty()) {
                return o;
            }
            if (o.empty()) {
                return *this;
            }
            const int left = std::min(x, o.x), top = std::min(y, o.y);
            const int right = std::max(x + w, o.x + o.w), bottom = std::max(y + h, o.y + o.h);
            return PixelRect{ left, top, right - left, bottom - top };
        }

        PixelRect PixelRect::intersected(const PixelRect& o) const {
            const int left = std::max(x, o.x), top = std::max(y, o.y);
            const int right = std::min(x + w, o.x + o.w), bottom = std::min(y + h, o.y + o.h);
            if (right <= left || bottom <= top) {
                return PixelRect{};
            }
            return PixelRect{ left, top, right - left, bottom - top };
        }

        namespace {

            WaylandConnection* theConnection = nullptr;
            bool connectTried = false;
            bool connectionLost = false;

            void lost(const char* what) {
                if (connectionLost) {
                    return;
                }
                connectionLost = true;
                std::fprintf(stderr, "newui: lost the Wayland connection (%s: %s)\n", what, std::strerror(errno));
                // Nothing can be shown or closed any more: end the application, as closing its window would.
                RunLoop::current().quit();
            }

            // The cursor theme's names for a CursorKind, freedesktop's first, then the older X11 ones.
            const char* const* cursorNames(CursorKind kind) {
                static const char* const arrow[] = { "default", "left_ptr", nullptr };
                static const char* const ibeam[] = { "text", "xterm", nullptr };
                static const char* const wait[] = { "wait", "watch", nullptr };
                static const char* const cross[] = { "crosshair", "cross", nullptr };
                static const char* const hand[] = { "pointer", "hand2", "hand1", nullptr };
                static const char* const ns[] = { "ns-resize", "sb_v_double_arrow", nullptr };
                static const char* const we[] = { "ew-resize", "sb_h_double_arrow", nullptr };
                static const char* const nwse[] = { "nwse-resize", "bd_double_arrow", "size_fdiag", nullptr };
                static const char* const nesw[] = { "nesw-resize", "fd_double_arrow", "size_bdiag", nullptr };
                static const char* const all[] = { "move", "fleur", "all-scroll", nullptr };
                static const char* const no[] = { "not-allowed", "crossed_circle", nullptr };
                static const char* const starting[] = { "progress", "left_ptr_watch", nullptr };
                static const char* const help[] = { "help", "question_arrow", nullptr };
                switch (kind) {
                    case CursorKind::IBeam: return ibeam;
                    case CursorKind::Wait: return wait;
                    case CursorKind::Cross: return cross;
                    case CursorKind::Hand: return hand;
                    case CursorKind::SizeNS: return ns;
                    case CursorKind::SizeWE: return we;
                    case CursorKind::SizeNWSE: return nwse;
                    case CursorKind::SizeNESW: return nesw;
                    case CursorKind::SizeAll: return all;
                    case CursorKind::No: return no;
                    case CursorKind::AppStarting: return starting;
                    case CursorKind::Help: return help;
                    default: return arrow;
                }
            }

        }

        // The listeners. Members are set by name: which events a listener struct has depends on the libwayland version.
        struct WaylandConnection::PointerEvents {
            static void enter(void* data, wl_pointer*, std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->enterSerial_ = serial;
                c->shownCursor_ = nullptr;
                c->pending_.entered = true;
                c->pending_.enterWindow = surface != nullptr ? WaylandWindow::fromSurface(surface) : nullptr;
                c->pending_.x = x;
                c->pending_.y = y;
                c->pending_.moved = true;
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void leave(void* data, wl_pointer*, std::uint32_t, wl_surface*) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->pending_.left = true;
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void motion(void* data, wl_pointer*, std::uint32_t time, wl_fixed_t x, wl_fixed_t y) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->pending_.moved = true;
                c->pending_.x = x;
                c->pending_.y = y;
                c->pending_.buttonTime = time;
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void button(void* data, wl_pointer*, std::uint32_t serial, std::uint32_t time, std::uint32_t button,
                               std::uint32_t state) {
                auto* c = static_cast<WaylandConnection*>(data);
                if (c->pending_.hasButton) {
                    c->dispatchPointerFrame();   // two buttons in one frame: one at a time
                }
                if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
                    c->lastPressSerial = serial;
                }
                c->pending_.hasButton = true;
                c->pending_.button = button;
                c->pending_.buttonState = state;
                c->pending_.buttonTime = time;
                c->pending_.buttonSerial = serial;
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void axis(void* data, wl_pointer*, std::uint32_t, std::uint32_t axis, wl_fixed_t value) {
                auto* c = static_cast<WaylandConnection*>(data);
                if (axis > 1) {
                    return;
                }
                c->pending_.hasAxis = true;
                c->pending_.axis[axis] += wl_fixed_to_double(value);
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void frame(void* data, wl_pointer*) {
                static_cast<WaylandConnection*>(data)->dispatchPointerFrame();
            }

            static void axisSource(void* data, wl_pointer*, std::uint32_t source) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->pending_.hasAxisSource = true;
                c->pending_.axisSource = source;
            }

            static void axisStop(void*, wl_pointer*, std::uint32_t, std::uint32_t) {}

            // Before wl_seat v8 only; value120 replaces it.
            static void axisDiscrete(void* data, wl_pointer*, std::uint32_t axis, std::int32_t discrete) {
                auto* c = static_cast<WaylandConnection*>(data);
                if (axis <= 1) {
                    c->pending_.hasDiscrete = true;
                    c->pending_.discrete120[axis] += discrete * 120;
                }
            }

            static void axisValue120(void* data, wl_pointer*, std::uint32_t axis, std::int32_t value120) {
                auto* c = static_cast<WaylandConnection*>(data);
                if (axis <= 1) {
                    c->pending_.hasDiscrete = true;
                    c->pending_.discrete120[axis] += value120;
                }
            }

            static const wl_pointer_listener* listener() {
                static const wl_pointer_listener l = [] {
                    wl_pointer_listener result{};
                    result.enter = &enter;
                    result.leave = &leave;
                    result.motion = &motion;
                    result.button = &button;
                    result.axis = &axis;
                    result.frame = &frame;
                    result.axis_source = &axisSource;
                    result.axis_stop = &axisStop;
                    result.axis_discrete = &axisDiscrete;
                    result.axis_value120 = &axisValue120;
                    return result;
                }();
                return &l;
            }
        };

        namespace {

            void registryGlobal(void* data, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t version);
            void registryGlobalRemove(void*, wl_registry*, std::uint32_t) {}
            const wl_registry_listener registryListener = { &registryGlobal, &registryGlobalRemove };

            void wmBasePing(void*, xdg_wm_base* base, std::uint32_t serial) { xdg_wm_base_pong(base, serial); }
            const xdg_wm_base_listener wmBaseListener = { &wmBasePing };

            void seatCapabilities(void* data, wl_seat*, std::uint32_t caps);
            void seatName(void*, wl_seat*, const char*) {}
            const wl_seat_listener seatListener = { &seatCapabilities, &seatName };

        }

        namespace {

            void registryGlobal(void* data, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t version) {
                static_cast<WaylandConnection*>(data)->bindGlobal(name, interface, version);
            }

            void seatCapabilities(void* data, wl_seat*, std::uint32_t caps) {
                static_cast<WaylandConnection*>(data)->seatCapabilities(caps);
            }

        }

        WaylandConnection* WaylandConnection::get() {
            if (theConnection != nullptr || connectTried) {
                return theConnection;
            }
            connectTried = true;
            auto* connection = new WaylandConnection();
            if (!connection->connect()) {
                delete connection;
                return nullptr;
            }
            theConnection = connection;
            setDisplaySource(connection);
            return connection;
        }

        bool WaylandConnection::connect() {
            display = wl_display_connect(nullptr);
            if (display == nullptr) {
                return false;
            }
            registry = wl_display_get_registry(display);
            wl_registry_add_listener(registry, &registryListener, this);
            // Globals; then what binding them sends (the seat's capabilities).
            if (wl_display_roundtrip(display) < 0 || wl_display_roundtrip(display) < 0) {
                wl_display_disconnect(display);
                display = nullptr;
                return false;
            }
            if (compositor == nullptr || shm == nullptr || wmBase == nullptr) {
                std::fprintf(stderr, "newui: the Wayland compositor lacks wl_compositor, wl_shm or xdg_wm_base\n");
                wl_display_disconnect(display);
                display = nullptr;
                return false;
            }
            return true;
        }

        void WaylandConnection::bindGlobal(std::uint32_t name, const char* interface, std::uint32_t version) {
            const auto bind = [&](const wl_interface* type, std::uint32_t highest) {
                return wl_registry_bind(registry, name, type, std::min(version, highest));
            };
            if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
                // v4: damage_buffer. TODO(linuxport): v6 (preferred_buffer_scale) with the scale step.
                compositorVersion = std::min(version, 4u);
                compositor = static_cast<wl_compositor*>(bind(&wl_compositor_interface, 4));
            } else if (std::strcmp(interface, wl_shm_interface.name) == 0) {
                shm = static_cast<wl_shm*>(bind(&wl_shm_interface, 1));
            } else if (std::strcmp(interface, xdg_wm_base_interface.name) == 0) {
                wmBaseVersion = std::min(version, 5u);
                wmBase = static_cast<xdg_wm_base*>(bind(&xdg_wm_base_interface, 5));
                xdg_wm_base_add_listener(wmBase, &wmBaseListener, this);
            } else if (std::strcmp(interface, wl_seat_interface.name) == 0 && seat == nullptr) {
                // The first seat only: one pointer and keyboard, as on the other platforms.
                seatVersion = std::min(version, 8u);
                seat = static_cast<wl_seat*>(bind(&wl_seat_interface, 8));
                wl_seat_add_listener(seat, &seatListener, this);
            } else if (std::strcmp(interface, wp_viewporter_interface.name) == 0) {
                viewporter = static_cast<wp_viewporter*>(bind(&wp_viewporter_interface, 1));
            } else if (std::strcmp(interface, wp_fractional_scale_manager_v1_interface.name) == 0) {
                fractionalScale = static_cast<wp_fractional_scale_manager_v1*>(bind(&wp_fractional_scale_manager_v1_interface, 1));
            } else if (std::strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
                decorationManager = static_cast<zxdg_decoration_manager_v1*>(bind(&zxdg_decoration_manager_v1_interface, 1));
            }
        }

        void WaylandConnection::seatCapabilities(std::uint32_t caps) {
            const bool hasPointer = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;
            if (hasPointer && pointer == nullptr) {
                pointer = wl_seat_get_pointer(seat);
                wl_pointer_add_listener(pointer, PointerEvents::listener(), this);
            } else if (!hasPointer && pointer != nullptr) {
                if (seatVersion >= WL_POINTER_RELEASE_SINCE_VERSION) {
                    wl_pointer_release(pointer);
                } else {
                    wl_pointer_destroy(pointer);
                }
                pointer = nullptr;
                if (pointerFocus_ != nullptr) {
                    pointerFocus_->pointerLeave();
                    pointerFocus_ = nullptr;
                }
            }
            seatKeyboard((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0);
        }

        void WaylandConnection::dispatchPointerFrame() {
            PendingPointer p = pending_;
            pending_ = PendingPointer{};

            if (p.left && pointerFocus_ != nullptr) {
                WaylandWindow* window = pointerFocus_;
                pointerFocus_ = nullptr;
                window->pointerLeave();
            }
            if (p.entered) {
                pointerFocus_ = p.enterWindow;
                pointerX_ = wl_fixed_to_double(p.x);
                pointerY_ = wl_fixed_to_double(p.y);
                if (pointerFocus_ != nullptr) {
                    pointerFocus_->pointerEnter(pointerX_, pointerY_);
                }
                p.moved = false;
            }
            WaylandWindow* window = pointerFocus_;
            if (window == nullptr) {
                return;
            }
            if (p.moved) {
                pointerX_ = wl_fixed_to_double(p.x);
                pointerY_ = wl_fixed_to_double(p.y);
                window->pointerMotion(pointerX_, pointerY_, p.buttonTime);
                if (pointerFocus_ != window) {
                    return;   // the motion closed it
                }
            }
            if (p.hasButton) {
                window->pointerButton(p.button, p.buttonState == WL_POINTER_BUTTON_STATE_PRESSED, p.buttonSerial,
                                      p.buttonTime);
                if (pointerFocus_ != window) {
                    return;
                }
            }
            if (p.hasAxis || p.hasDiscrete) {
                // Wayland's axes point down and right; newui's amounts point the way the content moves (as AppKit's
                // and the Windows wheel delta do): negate. A wheel reports notches (120 each), anything else pixels.
                const bool wheel = p.hasDiscrete ||
                    (p.hasAxisSource && p.axisSource == WL_POINTER_AXIS_SOURCE_WHEEL);
                if (wheel) {
                    // A wheel without discrete steps: about 10 logical units a notch (Weston, Mutter).
                    const double h = p.hasDiscrete ? p.discrete120[1] : p.axis[1] * 12.0;
                    const double v = p.hasDiscrete ? p.discrete120[0] : p.axis[0] * 12.0;
                    window->pointerScroll(Point(float(-h), float(-v)), false);
                } else {
                    window->pointerScroll(Point(float(-p.axis[1]), float(-p.axis[0])), true);
                }
            }
        }

        void WaylandConnection::forgetWindow(WaylandWindow* window) {
            if (pointerFocus_ == window) {
                pointerFocus_ = nullptr;
            }
            if (keyboardFocus_ == window) {
                stopRepeat();
                keyboardFocus_ = nullptr;
            }
            if (pending_.enterWindow == window) {
                pending_.enterWindow = nullptr;
            }
        }

        void WaylandConnection::setPointerCursor(CursorKind kind) {
            if (pointerFocus_ != nullptr && pointerFocus_->pointerInClient()) {
                showCursor(cursorNames(kind));
            }
        }

        void WaylandConnection::setNamedCursor(const char* const* names) {
            showCursor(names);
        }

        void WaylandConnection::showCursor(const char* const* names) {
            if (pointer == nullptr || pointerFocus_ == nullptr || names == nullptr || names[0] == nullptr) {
                return;
            }
            if (shownCursor_ == names[0]) {
                return;
            }
            const int scale = std::max(1, int(pointerFocus_->scale()));
            if (cursorTheme_ == nullptr || cursorThemeScale_ != scale) {
                if (cursorTheme_ != nullptr) {
                    wl_cursor_theme_destroy(cursorTheme_);
                }
                const char* sizeText = std::getenv("XCURSOR_SIZE");
                int size = sizeText != nullptr ? std::atoi(sizeText) : 0;
                if (size <= 0) {
                    size = 24;
                }
                cursorTheme_ = wl_cursor_theme_load(std::getenv("XCURSOR_THEME"), size * scale, shm);
                cursorThemeScale_ = scale;
                if (cursorTheme_ == nullptr) {
                    return;
                }
            }
            wl_cursor* cursor = nullptr;
            for (const char* const* name = names; *name != nullptr && cursor == nullptr; ++name) {
                cursor = wl_cursor_theme_get_cursor(cursorTheme_, *name);
            }
            if (cursor == nullptr) {
                cursor = wl_cursor_theme_get_cursor(cursorTheme_, "left_ptr");
            }
            if (cursor == nullptr || cursor->image_count == 0) {
                return;
            }
            // TODO(linuxport): animated cursors (wait, progress) show their first frame.
            wl_cursor_image* image = cursor->images[0];
            wl_buffer* buffer = wl_cursor_image_get_buffer(image);
            if (buffer == nullptr) {
                return;
            }
            if (cursorSurface_ == nullptr) {
                cursorSurface_ = wl_compositor_create_surface(compositor);
            }
            if (compositorVersion >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
                wl_surface_set_buffer_scale(cursorSurface_, scale);
            }
            wl_pointer_set_cursor(pointer, enterSerial_, cursorSurface_, std::int32_t(image->hotspot_x) / scale,
                                  std::int32_t(image->hotspot_y) / scale);
            wl_surface_attach(cursorSurface_, buffer, 0, 0);
            wl_surface_damage(cursorSurface_, 0, 0, std::int32_t(image->width), std::int32_t(image->height));
            wl_surface_commit(cursorSurface_);
            shownCursor_ = names[0];
        }

        void WaylandConnection::roundtrip() {
            if (!connectionLost && wl_display_roundtrip(display) < 0) {
                lost("roundtrip");
            }
        }

        int WaylandConnection::prepare(bool& wantWrite) {
            wantWrite = false;
            if (connectionLost) {
                return -1;
            }
            while (wl_display_prepare_read(display) != 0) {
                if (wl_display_dispatch_pending(display) < 0) {
                    lost("dispatch");
                    return -1;
                }
            }
            if (wl_display_flush(display) < 0) {
                if (errno != EAGAIN) {
                    wl_display_cancel_read(display);
                    lost("flush");
                    return -1;
                }
                wantWrite = true;
            }
            return wl_display_get_fd(display);
        }

        void WaylandConnection::finish(bool readable) {
            if (readable) {
                if (wl_display_read_events(display) < 0) {
                    lost("read");
                    return;
                }
            } else {
                wl_display_cancel_read(display);
            }
            if (wl_display_dispatch_pending(display) < 0) {
                lost("dispatch");
            }
        }

    }

}
