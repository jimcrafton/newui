// The Wayland connection: globals, the seat's pointer and cursors, and the run loop's display source
// (docs/linux-wayland-port-plan.md sections 6, 7.5). Windows are window_wayland.cpp.
#include "wayland.h"
#include "dragndrop_wayland.h"
#include "textinput_wayland.h"
#include "newui/uicolormanager.h"
#include "newui/runloop.h"
#include "newui/keyboard_constants.h"

#include "xdg-shell-client-protocol.h"
#include "viewporter-client-protocol.h"
#include "fractional-scale-v1-client-protocol.h"
#include "xdg-decoration-unstable-v1-client-protocol.h"
#include "cursor-shape-v1-client-protocol.h"
#include "xdg-dialog-v1-client-protocol.h"
#include "xdg-activation-v1-client-protocol.h"
#include "tablet-v2-client-protocol.h"
#include "tablet_wayland.h"
#include "xdg-foreign-unstable-v2-client-protocol.h"
#include "primary-selection-unstable-v1-client-protocol.h"
#include "text-input-unstable-v3-client-protocol.h"
#include "pointer-gestures-unstable-v1-client-protocol.h"

#include <wayland-cursor.h>
#include <linux/input-event-codes.h>
#include <sys/mman.h>
#include <unistd.h>

#include <algorithm>
#include <chrono>
#include <cerrno>
#include <cmath>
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

            // The cursor-shape protocol's shape for a theme name (the CSS names, which come first in every list above
            // and in window_wayland.cpp's); 0 for none.
            std::uint32_t cursorShape(const char* name) {
                static const struct { const char* name; std::uint32_t shape; } shapes[] = {
                    { "default", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_DEFAULT },
                    { "text", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_TEXT },
                    { "wait", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_WAIT },
                    { "progress", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_PROGRESS },
                    { "crosshair", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_CROSSHAIR },
                    { "pointer", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_POINTER },
                    { "help", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_HELP },
                    { "move", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_MOVE },
                    { "not-allowed", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NOT_ALLOWED },
                    { "ns-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NS_RESIZE },
                    { "ew-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_EW_RESIZE },
                    { "nwse-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NWSE_RESIZE },
                    { "nesw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NESW_RESIZE },
                    { "n-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_N_RESIZE },
                    { "s-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_S_RESIZE },
                    { "e-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_E_RESIZE },
                    { "w-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_W_RESIZE },
                    { "ne-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NE_RESIZE },
                    { "nw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_NW_RESIZE },
                    { "se-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SE_RESIZE },
                    { "sw-resize", WP_CURSOR_SHAPE_DEVICE_V1_SHAPE_SW_RESIZE },
                };
                for (const auto& s : shapes) {
                    if (std::strcmp(s.name, name) == 0) {
                        return s.shape;
                    }
                }
                return 0;
            }

        }

        // The listeners. Members are set by name: which events a listener struct has depends on the libwayland version.
        struct WaylandConnection::PointerEvents {
            static void enter(void* data, wl_pointer*, std::uint32_t serial, wl_surface* surface, wl_fixed_t x, wl_fixed_t y) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->enterSerial_ = serial;
                c->mouseWindow_ = surface != nullptr ? WaylandWindow::fromSurface(surface) : nullptr;
                c->mouseX_ = x;
                c->mouseY_ = y;
                if (c->penTool_ != nullptr) {
                    return;   // a pen stands in for the pointer: it enters again when the pen goes
                }
                // A new enter needs the cursor set again, with its serial.
                c->cursorDeviceChanged();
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
                c->mouseWindow_ = nullptr;
                if (c->penTool_ != nullptr) {
                    return;
                }
                c->stopCursorAnimation();
                c->pending_.left = true;
                if (c->seatVersion < WL_POINTER_FRAME_SINCE_VERSION) {
                    c->dispatchPointerFrame();
                }
            }

            static void motion(void* data, wl_pointer*, std::uint32_t time, wl_fixed_t x, wl_fixed_t y) {
                auto* c = static_cast<WaylandConnection*>(data);
                c->mouseX_ = x;
                c->mouseY_ = y;
                if (c->penTool_ != nullptr) {
                    return;
                }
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
                if (c->penTool_ != nullptr) {
                    return;   // the mouse's buttons while a pen is over the window: the pen has it
                }
                if (c->pending_.hasButton) {
                    c->dispatchPointerFrame();   // two buttons in one frame: one at a time
                }
                if (state == WL_POINTER_BUTTON_STATE_PRESSED) {
                    c->lastPressSerial = serial;
                    c->lastInputSerial = serial;
                    c->lastInputInjected = false;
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
                auto* c = static_cast<WaylandConnection*>(data);
                if (c->penTool_ != nullptr) {
                    c->pending_ = PendingPointer{};
                    return;
                }
                c->dispatchPointerFrame();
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

        struct WaylandConnection::PinchEvents {
            static void begin(void* data, zwp_pointer_gesture_pinch_v1*, std::uint32_t, std::uint32_t, wl_surface*, std::uint32_t) {
                static_cast<WaylandConnection*>(data)->pinchBegin();
            }
            static void update(void* data, zwp_pointer_gesture_pinch_v1*, std::uint32_t, wl_fixed_t, wl_fixed_t, wl_fixed_t scale,
                               wl_fixed_t) {
                static_cast<WaylandConnection*>(data)->pinchUpdate(wl_fixed_to_double(scale));
            }
            static void end(void* data, zwp_pointer_gesture_pinch_v1*, std::uint32_t, std::uint32_t, std::int32_t) {
                static_cast<WaylandConnection*>(data)->pinchEnd();
            }
            static const zwp_pointer_gesture_pinch_v1_listener* listener() {
                static const zwp_pointer_gesture_pinch_v1_listener l = [] {
                    zwp_pointer_gesture_pinch_v1_listener result{};
                    result.begin = &begin;
                    result.update = &update;
                    result.end = &end;
                    return result;
                }();
                return &l;
            }
        };

        void WaylandConnection::pinchBegin() {
            pinching_ = true;
            pinchScale_ = 1.0;
        }

        void WaylandConnection::pinchUpdate(double scale) {
            if (!pinching_ || scale <= 0.0 || pinchScale_ <= 0.0) {
                return;
            }
            const double notches = std::log(scale / pinchScale_) / std::log(1.15);
            pinchScale_ = scale;
            WaylandWindow* window = pointerFocus_;
            if (window == nullptr || notches == 0.0) {
                return;
            }
            gestureKeys_ = kmCtrl;
            window->pointerScroll(Point(0.0f, float(notches * 120.0)), false);
            gestureKeys_ = 0;
        }

        void WaylandConnection::pinchEnd() {
            pinching_ = false;
            pinchScale_ = 1.0;
        }

        namespace {

            void registryGlobal(void* data, wl_registry*, std::uint32_t name, const char* interface, std::uint32_t version);
            void registryGlobalRemove(void* data, wl_registry*, std::uint32_t name) {
                static_cast<WaylandConnection*>(data)->removeGlobal(name);
            }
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

        struct WaylandConnection::OutputEvents {
            static void geometry(void*, wl_output*, std::int32_t, std::int32_t, std::int32_t, std::int32_t, std::int32_t,
                                 const char*, const char*, std::int32_t) {}
            static void mode(void*, wl_output*, std::uint32_t, std::int32_t, std::int32_t, std::int32_t) {}
            static void done(void* data, wl_output* output) { static_cast<WaylandConnection*>(data)->outputDone(output); }
            static void scale(void* data, wl_output* output, std::int32_t factor) {
                static_cast<WaylandConnection*>(data)->outputScaleEvent(output, factor);
            }
            static void name(void*, wl_output*, const char*) {}
            static void description(void*, wl_output*, const char*) {}

            static const wl_output_listener* listener() {
                static const wl_output_listener l = { &geometry, &mode, &done, &scale, &name, &description };
                return &l;
            }
        };

        int WaylandConnection::forcedScale120() {
            static const int forced = [] {
                const char* text = std::getenv("NEWUI_SCALE");
                if (text == nullptr || *text == '\0') {
                    return 0;
                }
                const double value = std::strtod(text, nullptr);
                return value >= 0.5 && value <= 8.0 ? int(std::lround(value * 120.0)) : 0;
            }();
            return forced;
        }

        int WaylandConnection::outputScale(wl_output* output) const {
            for (const Output& o : outputs_) {
                if (o.output == output) {
                    return o.scale;
                }
            }
            return 1;
        }

        void WaylandConnection::outputScaleEvent(wl_output* output, int scale) {
            for (Output& o : outputs_) {
                if (o.output == output) {
                    o.pendingScale = std::max(1, scale);
                }
            }
        }

        void WaylandConnection::outputDone(wl_output* output) {
            for (Output& o : outputs_) {
                if (o.output == output && o.pendingScale != o.scale) {
                    o.scale = o.pendingScale;
                    WaylandWindow::outputChanged(output, false);
                }
            }
        }

        void WaylandConnection::removeGlobal(std::uint32_t name) {
            for (auto it = outputs_.begin(); it != outputs_.end(); ++it) {
                if (it->name == name) {
                    wl_output* output = it->output;
                    outputs_.erase(it);
                    WaylandWindow::outputChanged(output, true);
                    if (wl_output_get_version(output) >= WL_OUTPUT_RELEASE_SINCE_VERSION) {
                        wl_output_release(output);
                    } else {
                        wl_output_destroy(output);
                    }
                    return;
                }
            }
        }

        void WaylandConnection::windowScaleChanged(WaylandWindow* window) {
            if (pointerFocus_ == window) {
                shownCursor_ = nullptr;
            }
        }

        WaylandConnection* WaylandConnection::existing() {
            return theConnection;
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
            startClipboard(*this);
            if (textInputManager != nullptr && seat != nullptr) {
                textInput = new WaylandTextInput(*this);   // for the connection's life, the process's
            }
            if (tabletManager != nullptr && seat != nullptr) {
                tablet = new WaylandTablet(*this, tabletManager);   // the same
            }
            // The decorations are drawn from the theme's colours; the views follow a change by themselves (RootView).
            UIColorManager::instance().onThemeChanged.add([](UIColorManager&) {
                WaylandWindow::themeChanged();
                return SyncReturn::Ignored;
            });
            return true;
        }

        void WaylandConnection::bindGlobal(std::uint32_t name, const char* interface, std::uint32_t version) {
            const auto bind = [&](const wl_interface* type, std::uint32_t highest) {
                return wl_registry_bind(registry, name, type, std::min(version, highest));
            };
            if (std::strcmp(interface, wl_subcompositor_interface.name) == 0) {
                subcompositor = static_cast<wl_subcompositor*>(bind(&wl_subcompositor_interface, 1));
            } else if (std::strcmp(interface, wl_compositor_interface.name) == 0) {
                // v4: damage_buffer; v6: wl_surface.preferred_buffer_scale.
                compositorVersion = std::min(version, 6u);
                compositor = static_cast<wl_compositor*>(bind(&wl_compositor_interface, 6));
            } else if (std::strcmp(interface, wl_output_interface.name) == 0) {
                // For the scale of the outputs a window is on, where the compositor doesn't say what it prefers.
                Output output;
                output.output = static_cast<wl_output*>(bind(&wl_output_interface, 4));
                output.name = name;
                wl_output_add_listener(output.output, OutputEvents::listener(), this);
                outputs_.push_back(output);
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
            } else if (std::strcmp(interface, wp_cursor_shape_manager_v1_interface.name) == 0) {
                cursorShapeManager = static_cast<wp_cursor_shape_manager_v1*>(bind(&wp_cursor_shape_manager_v1_interface, 1));
            } else if (std::strcmp(interface, wl_data_device_manager_interface.name) == 0) {
                dataDeviceManager = static_cast<wl_data_device_manager*>(bind(&wl_data_device_manager_interface, 3));
            } else if (std::strcmp(interface, zwp_primary_selection_device_manager_v1_interface.name) == 0) {
                primarySelection = static_cast<zwp_primary_selection_device_manager_v1*>(
                    bind(&zwp_primary_selection_device_manager_v1_interface, 1));
            } else if (std::strcmp(interface, zwp_text_input_manager_v3_interface.name) == 0) {
                textInputManager = static_cast<zwp_text_input_manager_v3*>(bind(&zwp_text_input_manager_v3_interface, 1));
            } else if (std::strcmp(interface, zxdg_exporter_v2_interface.name) == 0) {
                exporter = static_cast<zxdg_exporter_v2*>(bind(&zxdg_exporter_v2_interface, 1));
            } else if (std::strcmp(interface, zwp_tablet_manager_v2_interface.name) == 0) {
                tabletManager = static_cast<zwp_tablet_manager_v2*>(bind(&zwp_tablet_manager_v2_interface, 1));
            } else if (std::strcmp(interface, zwp_pointer_gestures_v1_interface.name) == 0) {
                pointerGestures = static_cast<zwp_pointer_gestures_v1*>(bind(&zwp_pointer_gestures_v1_interface, 1));
            } else if (std::strcmp(interface, xdg_activation_v1_interface.name) == 0) {
                activation = static_cast<xdg_activation_v1*>(bind(&xdg_activation_v1_interface, 1));
            } else if (std::strcmp(interface, xdg_wm_dialog_v1_interface.name) == 0) {
                wmDialog = static_cast<xdg_wm_dialog_v1*>(bind(&xdg_wm_dialog_v1_interface, 1));
            } else if (std::strcmp(interface, zxdg_decoration_manager_v1_interface.name) == 0) {
                decorationManager = static_cast<zxdg_decoration_manager_v1*>(bind(&zxdg_decoration_manager_v1_interface, 1));
            }
        }

        void WaylandConnection::seatCapabilities(std::uint32_t caps) {
            const bool hasPointer = (caps & WL_SEAT_CAPABILITY_POINTER) != 0;
            if (hasPointer && pointer == nullptr) {
                createPointer();
            } else if (!hasPointer && pointer != nullptr) {
                releasePointer();
            }
            seatKeyboard((caps & WL_SEAT_CAPABILITY_KEYBOARD) != 0);
        }

        void WaylandConnection::createPointer() {
            pointer = wl_seat_get_pointer(seat);
            wl_pointer_add_listener(pointer, PointerEvents::listener(), this);
            if (cursorShapeManager != nullptr) {
                shapeDevice_ = wp_cursor_shape_manager_v1_get_pointer(cursorShapeManager, pointer);
            }
            if (pointerGestures != nullptr) {
                pinch_ = zwp_pointer_gestures_v1_get_pinch_gesture(pointerGestures, pointer);
                zwp_pointer_gesture_pinch_v1_add_listener(pinch_, PinchEvents::listener(), this);
            }
        }

        void WaylandConnection::releasePointer() {
            stopCursorAnimation();
            if (shapeDevice_ != nullptr) {
                wp_cursor_shape_device_v1_destroy(shapeDevice_);
                shapeDevice_ = nullptr;
            }
            if (pinch_ != nullptr) {
                zwp_pointer_gesture_pinch_v1_destroy(pinch_);
                pinch_ = nullptr;
                pinchEnd();
            }
            if (seatVersion >= WL_POINTER_RELEASE_SINCE_VERSION) {
                wl_pointer_release(pointer);
            } else {
                wl_pointer_destroy(pointer);
            }
            pointer = nullptr;
            shownCursor_ = nullptr;
            shownImage_ = nullptr;
            if (pointerFocus_ != nullptr) {
                pointerFocus_->pointerLeave();
                pointerFocus_ = nullptr;
            }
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
                // The press that closes a popup (one not under it) does nothing else, nor does its release, as on Windows.
                const int index = p.button == BTN_RIGHT ? 1 : p.button == BTN_MIDDLE ? 2 : p.button == BTN_LEFT ? 0 : 3;
                const std::uint32_t bit = 1u << index;
                if (p.buttonState == WL_POINTER_BUTTON_STATE_PRESSED) {
                    if (WaylandWindow::dismissPopupsOutside(window)) {
                        swallowedButtons_ |= bit;
                        return;
                    }
                } else if ((swallowedButtons_ & bit) != 0) {
                    swallowedButtons_ &= ~bit;
                    return;
                }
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
            dragForgetWindow(window);
            if (textInput != nullptr) {
                textInput->forgetWindow(window);
            }
            if (tablet != nullptr) {
                tablet->forgetWindow(window);
            }
            if (pointerFocus_ == window) {
                pointerFocus_ = nullptr;
            }
            if (mouseWindow_ == window) {
                mouseWindow_ = nullptr;
            }
            if (keyboardFocus_ == window) {
                stopRepeat();
                keyboardFocus_ = nullptr;
                keyboardLeavePending_ = false;
            }
            if (injectedKeyFocus_ == window) {
                injectedKeyFocus_ = nullptr;
            }
            if (pending_.enterWindow == window) {
                pending_.enterWindow = nullptr;
            }
            for (Modal& modal : modals_) {
                if (modal.window == window) {
                    modal.window = nullptr;
                }
                if (modal.disabled == window) {
                    modal.disabled = nullptr;
                }
            }
        }

        // As Windows' runModal(): the owner's top-level window disabled, then the dialog shown.
        void WaylandConnection::beginModal(NativeWindowHandle modalHandle, NativeWindowHandle ownerHandle) {
            Modal modal;
            modal.window = windowOf(modalHandle);
            // Without a modal window of ours (a menu's loop: its popups belong to owner) owner stays as it is.
            WaylandWindow* owner = windowOf(ownerHandle);
            if (owner != nullptr && modal.window != nullptr) {
                owner = owner->toplevel();
                if (owner != modal.window && !owner->isPopup()) {
                    owner->disable();
                    modal.disabled = owner;
                }
            }
            modals_.push_back(modal);
            if (WaylandWindow* window = modal.window) {
                window->setModal(true);
                if (!window->isShown() && window->showToplevel()) {
                    // Sizes the frame and its view from the first configure, and shows the first frame.
                    window->start();
                    window->activate();
                }
            }
        }

        void WaylandConnection::endModal() {
            if (modals_.empty()) {
                return;
            }
            const Modal modal = modals_.back();
            modals_.pop_back();
            if (modal.window != nullptr) {
                modal.window->setModal(false);   // still open: the app is quitting
            }
            if (modal.disabled != nullptr) {
                modal.disabled->enable();
            }
        }

        WaylandWindow* WaylandConnection::modalWindow() const {
            return !modals_.empty() ? modals_.back().window : nullptr;
        }

        void WaylandConnection::setPointerCursor(const Cursor& cursor) {
            if (pointerFocus_ == nullptr || !pointerFocus_->pointerInClient()) {
                return;
            }
            if (cursor.kind() == CursorKind::Custom && cursor.handle() != nullptr) {
                showImage(static_cast<WaylandCursorImage*>(cursor.handle()));
            } else {
                showCursor(cursorNames(cursor.kind() == CursorKind::Custom ? CursorKind::Arrow : cursor.kind()));
            }
        }

        void WaylandConnection::setNamedCursor(const char* const* names) {
            showCursor(names);
        }

        void WaylandConnection::setPointerHidden(bool hidden) {
            pointerHidden_ = hidden;
            if (hidden) {
                applyPointerHidden();
            } else if (wantedImage_ != nullptr) {
                showImage(wantedImage_);
            } else {
                showCursor(wantedCursor_);
            }
        }

        void WaylandConnection::applyPointerHidden() {
            stopCursorAnimation();
            shownCursor_ = nullptr;
            shownImage_ = nullptr;
            setCursorSurface(nullptr, 0, 0);
        }

        void WaylandConnection::setCursorSurface(wl_surface* surface, std::int32_t hotspotX, std::int32_t hotspotY) {
            if (penTool_ != nullptr) {
                zwp_tablet_tool_v2_set_cursor(penTool_, penSerial_, surface, hotspotX, hotspotY);
            } else if (pointer != nullptr) {
                wl_pointer_set_cursor(pointer, enterSerial_, surface, hotspotX, hotspotY);
            }
        }

        void WaylandConnection::cursorDeviceChanged() {
            stopCursorAnimation();
            shownCursor_ = nullptr;
            shownImage_ = nullptr;
            if (pointerHidden_) {
                applyPointerHidden();
            }
        }

        bool WaylandConnection::pointerPosition(Point& screen) const {
            if (pointerFocus_ == nullptr) {
                return false;
            }
            screen = pointerFocus_->screenPoint(pointerX_, pointerY_);
            return true;
        }

        void WaylandConnection::forgetCursorImage(WaylandCursorImage* image) {
            if (wantedImage_ == image) {
                wantedImage_ = nullptr;
                wantedCursor_ = cursorNames(CursorKind::Arrow);
            }
            if (shownImage_ == image) {
                shownImage_ = nullptr;
                // Off the image before its buffer goes; the view sets the cursor it has now on the next move.
                const char* const* arrow = cursorNames(CursorKind::Arrow);
                showCursor(arrow);
            }
        }

        void WaylandConnection::stopCursorAnimation() {
            if (animationTimer_ != RunLoop::kInvalidTimerHandle) {
                RunLoop::current().cancelDelayed(animationTimer_);
                animationTimer_ = RunLoop::kInvalidTimerHandle;
            }
            animated_ = nullptr;
        }

        void WaylandConnection::showCursor(const char* const* names) {
            if (!cursorDevice() || pointerFocus_ == nullptr || names == nullptr || names[0] == nullptr) {
                return;
            }
            wantedCursor_ = names;
            wantedImage_ = nullptr;
            if (pointerHidden_ || (shownCursor_ == names[0] && shownImage_ == nullptr)) {
                return;
            }
            stopCursorAnimation();
            shownImage_ = nullptr;

            // The compositor's own cursor where it offers shapes: drawn at the output's scale, animated, themed as
            // the desktop's.
            if (wp_cursor_shape_device_v1* device = cursorShapeDevice(); device != nullptr) {
                if (const std::uint32_t shape = cursorShape(names[0]); shape != 0) {
                    wp_cursor_shape_device_v1_set_shape(device, cursorSerial(), shape);
                    shownCursor_ = names[0];
                    return;
                }
            }

            // A cursor theme comes in whole sizes: at a fractional scale the next one up, shown at its logical size.
            const int scale = std::max(1, int(std::ceil(pointerFocus_->scale() - 0.01f)));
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
            animated_ = cursor;
            animationFrame_ = 0;
            showThemeFrame();
            shownCursor_ = names[0];
        }

        // Shows animated_'s current frame; one with more frames to come (wait, progress) steps on after the frame's
        // delay, while it is still the cursor shown.
        void WaylandConnection::showThemeFrame() {
            wl_cursor* cursor = animated_;
            if (cursor == nullptr || !cursorDevice()) {
                return;
            }
            wl_cursor_image* image = cursor->images[animationFrame_ % cursor->image_count];
            wl_buffer* buffer = wl_cursor_image_get_buffer(image);
            if (buffer == nullptr) {
                return;
            }
            const int scale = std::max(1, cursorThemeScale_);
            if (cursorSurface_ == nullptr) {
                cursorSurface_ = wl_compositor_create_surface(compositor);
            }
            if (compositorVersion >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
                wl_surface_set_buffer_scale(cursorSurface_, scale);
            }
            setCursorSurface(cursorSurface_, std::int32_t(image->hotspot_x) / scale, std::int32_t(image->hotspot_y) / scale);
            wl_surface_attach(cursorSurface_, buffer, 0, 0);
            wl_surface_damage(cursorSurface_, 0, 0, std::int32_t(image->width), std::int32_t(image->height));
            wl_surface_commit(cursorSurface_);

            if (cursor->image_count > 1 && image->delay > 0) {
                animationTimer_ = RunLoop::current().postDelayed(this, std::chrono::milliseconds(image->delay), [this, cursor]() {
                    animationTimer_ = RunLoop::kInvalidTimerHandle;
                    if (animated_ == cursor) {
                        ++animationFrame_;
                        showThemeFrame();
                    }
                    return false;   // one frame; showThemeFrame() starts the next
                });
            } else {
                animated_ = nullptr;   // a still cursor: nothing more to do
            }
        }

        void WaylandConnection::showImage(WaylandCursorImage* image) {
            if (!cursorDevice() || pointerFocus_ == nullptr || image == nullptr) {
                return;
            }
            wantedImage_ = image;
            wantedCursor_ = nullptr;
            if (pointerHidden_ || shownImage_ == image) {
                return;
            }
            stopCursorAnimation();
            if (image->buffer == nullptr) {
                const int width = image->image.width(), height = image->image.height();
                const int stride = width * 4;
                const std::size_t bytes = std::size_t(stride) * std::size_t(height);
                const int fd = memfd_create("newui-cursor", MFD_CLOEXEC);
                if (fd < 0) {
                    return;
                }
                void* data = ftruncate(fd, off_t(bytes)) == 0 ? mmap(nullptr, bytes, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)
                                                              : MAP_FAILED;
                if (data == MAP_FAILED) {
                    close(fd);
                    return;
                }
                BLImageData pixels{};
                image->image.get_data(&pixels);
                for (int y = 0; y < height; ++y) {
                    std::memcpy(static_cast<std::uint8_t*>(data) + std::size_t(y) * std::size_t(stride),
                                static_cast<const std::uint8_t*>(pixels.pixel_data) + std::intptr_t(y) * pixels.stride,
                                std::size_t(stride));
                }
                wl_shm_pool* pool = wl_shm_create_pool(shm, fd, std::int32_t(bytes));
                image->buffer = wl_shm_pool_create_buffer(pool, 0, width, height, stride, WL_SHM_FORMAT_ARGB8888);
                wl_shm_pool_destroy(pool);
                close(fd);
                image->data = data;
                image->bytes = bytes;
            }
            if (cursorSurface_ == nullptr) {
                cursorSurface_ = wl_compositor_create_surface(compositor);
            }
            const int scale = std::max(1, image->bufferScale);
            if (compositorVersion >= WL_SURFACE_SET_BUFFER_SCALE_SINCE_VERSION) {
                wl_surface_set_buffer_scale(cursorSurface_, scale);
            }
            setCursorSurface(cursorSurface_, image->hotspotX, image->hotspotY);
            wl_surface_attach(cursorSurface_, image->buffer, 0, 0);
            wl_surface_damage(cursorSurface_, 0, 0, image->image.width(), image->image.height());
            wl_surface_commit(cursorSurface_);
            shownImage_ = image;
            shownCursor_ = nullptr;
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
            // Everything that happened since the last time is done: what the input method should know now.
            if (textInput != nullptr) {
                textInput->update();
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

        void WaylandConnection::flush() {
            // EAGAIN: the rest goes with the next prepare(), which asks to be woken when it can.
            if (!connectionLost && wl_display_flush(display) < 0 && errno != EAGAIN) {
                lost("flush");
            }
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


        namespace {

            std::uint32_t injectedTime() {
                using namespace std::chrono;
                return std::uint32_t(duration_cast<milliseconds>(steady_clock::now().time_since_epoch()).count());
            }

        }

        void WaylandConnection::injectMove(const Point& screen) {
            WaylandWindow* toplevel = WaylandWindow::injectionTarget();
            if (toplevel == nullptr) {
                return;
            }
            WaylandWindow* window = toplevel->windowAt(screen);
            const Point local = window->surfacePoint(screen);
            injectedScreen_ = screen;
            if (dragInApp()) {
                dragInAppMoved(window, local.x, local.y);   // the drag has the pointer, as the compositor's would
                return;
            }
            pending_ = PendingPointer{};
            pending_.x = wl_fixed_from_double(local.x);
            pending_.y = wl_fixed_from_double(local.y);
            pending_.buttonTime = injectedTime();
            if (pointerFocus_ != window) {
                // As the compositor does: leave and enter, then the motion (which the view sees) in a frame of its own.
                pending_.left = pointerFocus_ != nullptr;
                pending_.entered = true;
                pending_.enterWindow = window;
                dispatchPointerFrame();
                pending_.x = wl_fixed_from_double(local.x);
                pending_.y = wl_fixed_from_double(local.y);
                pending_.buttonTime = injectedTime();
            }
            pending_.moved = true;
            dispatchPointerFrame();
        }

        void WaylandConnection::injectButton(int button, bool pressed) {
            const std::uint32_t bit = 1u << button;
            if (pressed) {
                lastInputInjected = true;
            }
            if (dragInApp()) {
                if (!pressed && button == 0) {
                    dragInAppReleased();
                    pointerAfterDrag();
                }
                return;
            }
            if (pointerFocus_ == nullptr) {
                // Over none of our windows: a click on another app, which ends our popups.
                if (pressed && WaylandWindow::dismissPopupsOutside(nullptr)) {
                    swallowedButtons_ |= bit;
                } else if (!pressed) {
                    swallowedButtons_ &= ~bit;
                }
                return;
            }
            if (pressed) {
                injectedKeyFocus_ = pointerFocus_->toplevel()->keyboardTarget();
            }
            pending_ = PendingPointer{};
            pending_.hasButton = true;
            pending_.button = button == 1 ? BTN_RIGHT : button == 2 ? BTN_MIDDLE : BTN_LEFT;
            pending_.buttonState = pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED;
            pending_.buttonTime = injectedTime();
            dispatchPointerFrame();
        }

        // A drag that ran in the app is over: as after the compositor's, the pointer enters the window it is over afresh
        // (which forgets the press that started the drag).
        void WaylandConnection::penFrame(const PenFrame& frame) {
            const auto rootOf = [](WaylandWindow* window) -> RootView* {
                WaylandView* view = window != nullptr ? window->view() : nullptr;
                return view != nullptr ? view->owner : nullptr;
            };
            if (frame.entered && frame.enterWindow != nullptr) {
                if (penTool_ == nullptr) {
                    pending_ = PendingPointer{};   // the mouse's half-gathered frame: the pen takes over
                }
                penTool_ = frame.tool;
                penShape_ = frame.shape;
                penSerial_ = frame.proximitySerial;
                cursorDeviceChanged();
            }
            if (penTool_ == nullptr || (frame.tool != nullptr && frame.tool != penTool_)) {
                return;   // not over ours, or another tool than the one that is
            }
            // The state, in client pixels, for the window the events go to.
            WaylandWindow* target = frame.entered ? frame.enterWindow : pointerFocus_;
            if (RootView* root = rootOf(target); root != nullptr && !frame.left) {
                PenState state = frame.state;
                state.position = target->clientPoint(frame.x, frame.y);
                root->penMessage(0, state);
            }
            const wl_fixed_t x = wl_fixed_from_double(frame.x), y = wl_fixed_from_double(frame.y);
            pending_ = PendingPointer{};
            if (frame.entered) {
                pending_.left = pointerFocus_ != nullptr;
                pending_.entered = true;
                pending_.enterWindow = frame.enterWindow;
            }
            pending_.moved = frame.moved || frame.entered;
            pending_.x = x;
            pending_.y = y;
            pending_.buttonTime = frame.time;
            for (const PenFrame::Button& button : frame.buttons) {
                if (pending_.hasButton) {
                    dispatchPointerFrame();   // one button at a time
                    pending_.x = x;
                    pending_.y = y;
                }
                if (button.pressed) {
                    lastPressSerial = button.serial;
                    lastInputSerial = button.serial;
                    lastInputInjected = false;
                }
                pending_.hasButton = true;
                pending_.button = button.button;
                pending_.buttonState = button.pressed ? WL_POINTER_BUTTON_STATE_PRESSED : WL_POINTER_BUTTON_STATE_RELEASED;
                pending_.buttonSerial = button.serial;
                pending_.buttonTime = frame.time;
            }
            dispatchPointerFrame();
            if (!frame.left) {
                return;
            }
            // Out of range: the window's pen state goes, the pen leaves, and the mouse enters again where it is.
            if (RootView* root = rootOf(pointerFocus_)) {
                root->penMessage(0, PenState());
            }
            pending_ = PendingPointer{};
            pending_.left = true;
            dispatchPointerFrame();
            penTool_ = nullptr;
            penShape_ = nullptr;
            cursorDeviceChanged();
            if (mouseWindow_ != nullptr) {
                pending_ = PendingPointer{};
                pending_.entered = true;
                pending_.enterWindow = mouseWindow_;
                pending_.x = mouseX_;
                pending_.y = mouseY_;
                dispatchPointerFrame();
            }
        }

        void WaylandConnection::pointerAfterDrag() {
            WaylandWindow* toplevel = WaylandWindow::injectionTarget();
            if (toplevel == nullptr) {
                return;
            }
            WaylandWindow* window = toplevel->windowAt(injectedScreen_);
            const Point local = window->surfacePoint(injectedScreen_);
            pending_ = PendingPointer{};
            pending_.left = pointerFocus_ != nullptr;
            pending_.entered = true;
            pending_.enterWindow = window;
            pending_.x = wl_fixed_from_double(local.x);
            pending_.y = wl_fixed_from_double(local.y);
            dispatchPointerFrame();
        }

        void WaylandConnection::injectWheel(int notches) {
            if (pointerFocus_ == nullptr || notches == 0) {
                return;
            }
            pending_ = PendingPointer{};
            pending_.hasDiscrete = true;
            pending_.discrete120[0] = -notches * 120;   // Wayland's vertical axis points down
            dispatchPointerFrame();
        }
    }

}
