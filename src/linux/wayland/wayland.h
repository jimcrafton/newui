#pragma once
// The Wayland backend's internals (docs/linux-wayland-port-plan.md sections 6-7). Not installed with the public headers.
//
// WaylandConnection: the display connection, its globals and the seat (pointer input, cursors). It is the run loop's
//   DisplaySource on the thread that connected.
// WaylandWindow: one per Frame: a wl_surface with an xdg_toplevel, the decorations newui draws itself (title bar,
//   border, resize margin), shared-memory buffers and frame pacing. Its RootView's image is copied into the buffer
//   below the title bar.
// WaylandView: a RootView's view handle.
//
// Units. The compositor talks in logical units (surface coordinates); newui in device pixels, logical × scale. A
// window's "geometry" is what the compositor treats as the window (xdg_surface.set_window_geometry): the border, title
// bar and client area, without the transparent resize margin around them. Frame bounds are the geometry in device
// pixels; "screen" coordinates are geometry coordinates in device pixels (plan 7.11: a toplevel has no position).
#include "newui/cursor.h"
#include "newui/frame.h"
#include "newui/geometry.h"
#include "newui/mouse_constants.h"
#include "newui/platform.h"
#include "newui/presentsurface.h"
#include "newui/rootview.h"
#include "../displaysource.h"
#include "xkbkeyboard.h"

#include <blend2d/blend2d.h>
#include <wayland-client.h>

#include <cstdint>
#include <memory>
#include <string>
#include <vector>

struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;
struct wp_viewporter;
struct wp_fractional_scale_manager_v1;
struct zxdg_decoration_manager_v1;
struct zxdg_toplevel_decoration_v1;
struct wl_cursor_theme;

namespace newui {

    class Frame;
    class RootView;

    namespace detail {

        class WaylandWindow;

        // What every NativeWindowHandle of this backend points at.
        struct WaylandHandle {
            enum class Kind { Window, View };
            explicit WaylandHandle(Kind k) : kind(k) {}
            Kind kind;
        };

        // A RootView's view handle: the RootView and the window it draws into (null once detached).
        struct WaylandView : WaylandHandle {
            WaylandView() : WaylandHandle(Kind::View) {}
            RootView* owner = nullptr;
            WaylandWindow* window = nullptr;
        };

        // The window of a frame or view handle; null for anything else.
        WaylandWindow* windowOf(NativeWindowHandle handle);

        // newui's virtual key for a printable ASCII character, or vkUndefined (keyboard_wayland.cpp).
        std::uint32_t characterVirtualKey(std::uint32_t ch);

        // A rectangle of whole buffer pixels; empty when either side is <= 0.
        struct PixelRect {
            int x = 0, y = 0, w = 0, h = 0;
            bool empty() const { return w <= 0 || h <= 0; }
            PixelRect united(const PixelRect& o) const;
            PixelRect intersected(const PixelRect& o) const;
        };

        class WaylandConnection : public DisplaySource {
        public:
            // Connects on the first call (and installs itself in the calling thread's run loop). Null if there is no
            // compositor to talk to, or it lacks wl_compositor, wl_shm or xdg_wm_base.
            static WaylandConnection* get();

            int prepare(bool& wantWrite) override;
            void finish(bool readable) override;

            // Waits for the compositor to have handled every request so far (and dispatches the events that come back).
            void roundtrip();

            wl_display* display = nullptr;
            wl_registry* registry = nullptr;
            wl_compositor* compositor = nullptr;
            std::uint32_t compositorVersion = 0;
            wl_shm* shm = nullptr;
            xdg_wm_base* wmBase = nullptr;
            std::uint32_t wmBaseVersion = 0;
            wl_seat* seat = nullptr;
            std::uint32_t seatVersion = 0;
            wl_pointer* pointer = nullptr;
            wp_viewporter* viewporter = nullptr;
            wp_fractional_scale_manager_v1* fractionalScale = nullptr;
            zxdg_decoration_manager_v1* decorationManager = nullptr;

            // The serial of the latest pointer press: moving, resizing and the window menu need a recent one.
            std::uint32_t lastPressSerial = 0;

            // Shows the cursor of kind while the pointer is over a window's client area (views call it as the pointer moves).
            void setPointerCursor(CursorKind kind);

            // Shows a cursor from the theme by name (the first of names the theme has), for the decorations.
            void setNamedCursor(const char* const* names);

            // A window going away: forget it as the pointer's and the keyboard's focus.
            void forgetWindow(WaylandWindow* window);

            // newui's key mask (kmShift, kmCtrl, kmAlt) for the modifiers held now.
            std::uint32_t keyMask() const { return xkb_.keyMask(); }

            // The registry's and the seat's listeners (connection_wayland.cpp).
            void bindGlobal(std::uint32_t name, const char* interface, std::uint32_t version);
            void seatCapabilities(std::uint32_t caps);

            // The pointer listener's entry points (connection_wayland.cpp).
            struct PointerEvents;
            // The keyboard's (keyboard_wayland.cpp).
            struct KeyboardEvents;

        private:
            WaylandConnection() = default;
            bool connect();
            void dispatchPointerFrame();

            // Pointer state, gathered over one wl_pointer.frame.
            struct PendingPointer {
                bool entered = false, left = false, moved = false;
                WaylandWindow* enterWindow = nullptr;
                wl_fixed_t x = 0, y = 0;
                std::uint32_t button = 0, buttonState = 0, buttonTime = 0, buttonSerial = 0;
                bool hasButton = false;
                std::uint32_t axisSource = 0;
                bool hasAxisSource = false;
                double axis[2] = { 0, 0 };
                int discrete120[2] = { 0, 0 };
                bool hasAxis = false, hasDiscrete = false;
            };
            PendingPointer pending_;
            WaylandWindow* pointerFocus_ = nullptr;
            std::uint32_t enterSerial_ = 0;
            double pointerX_ = 0, pointerY_ = 0;   // surface-local logical units

            wl_cursor_theme* cursorTheme_ = nullptr;
            int cursorThemeScale_ = 0;
            wl_surface* cursorSurface_ = nullptr;
            const char* shownCursor_ = nullptr;   // the theme name last shown, while focus stays put
            void showCursor(const char* const* names);

            // Keyboard (keyboard_wayland.cpp).
            void seatKeyboard(bool present);   // the seat gained or lost its keyboard
            void releaseKeyboard();
            void handleKey(std::uint32_t keycode, bool pressed, bool repeat);
            void stopRepeat();
            wl_keyboard* keyboard_ = nullptr;
            WaylandWindow* keyboardFocus_ = nullptr;
            XkbKeyboard xkb_;
            std::int32_t repeatRate_ = 25;      // keys a second; 0: no repeat
            std::int32_t repeatDelay_ = 600;    // ms
            std::uint32_t repeatKey_ = 0;       // xkb keycode repeating, 0: none
            std::uintptr_t repeatTimer_ = 0;    // RunLoop::TimerHandle
        };

        class WaylandWindow : public WaylandHandle {
        public:
            explicit WaylandWindow(Frame& frame);
            ~WaylandWindow();

            WaylandWindow(const WaylandWindow&) = delete;
            WaylandWindow& operator=(const WaylandWindow&) = delete;

            // Creates the toplevel and waits for its first configure. size: the geometry wanted, in device pixels (empty:
            // a default). False if the compositor refuses.
            bool create(const std::string& title, const std::string& appId, const Size& size);

            Frame& frame() const { return frame_; }
            wl_surface* surface() const { return surface_; }
            static WaylandWindow* fromSurface(wl_surface* surface);

            // The first configure applied, from here on sizes are the compositor's.
            void start();

            void setTitle(const std::string& title);
            float scale() const { return float(scale_); }
            Size geometrySize() const;   // device pixels
            Size clientSize() const;     // device pixels
            Point clientOrigin() const;  // device pixels, in the geometry

            // The view drawing into the client area (null: none) and the image it draws into.
            void attachView(WaylandView* view);
            void detachView(WaylandView* view);
            WaylandView* view() const { return view_; }

            // A region of the view's image changed (image coordinates, device pixels): show it.
            void present(const BLImage& image, const Rect& dirty);

            // xdg_toplevel.close, the close button: asks the frame (onClosing may veto) on a later turn of the run loop.
            void requestClose();

            // Destroys the window: the frame's views go first, as with WM_DESTROY. The object is deleted on return.
            void destroy();

            // Pointer input, in surface-local logical units (connection_wayland.cpp calls these).
            void pointerEnter(double x, double y);
            void pointerLeave();
            void pointerMotion(double x, double y, std::uint32_t time);
            void pointerButton(std::uint32_t button, bool pressed, std::uint32_t serial, std::uint32_t time);
            void pointerScroll(const Point& amount, bool precise);

            // Keyboard input (keyboard_wayland.cpp calls these). text: what the key typed, UTF-8 (after compose; empty for
            // none).
            void keyboardEnter();
            void keyboardLeave();
            void keyDown(std::uint32_t vk, std::uint32_t keys, const std::string& text, bool repeat);
            void keyUp(std::uint32_t vk, std::uint32_t keys);
            bool pointerInClient() const { return hover_ == Area::Client || grab_ == Grab::Client; }

            // The listener's entry points (window_wayland.cpp).
            struct Events;

        private:
            enum class Area { None, Client, Caption, Minimize, Maximize, Close, Resize };
            enum class Grab { None, Client, Button, Other };

            struct Buffer {
                wl_buffer* buffer = nullptr;
                void* data = nullptr;
                std::size_t bytes = 0;
                int width = 0, height = 0;
                BLImage image;
                bool busy = false;              // the compositor holds it until wl_buffer.release
                unsigned decorVersion = 0;      // decorations drawn as of this version
                PixelRect staleClient;          // client pixels newer in the view's image than here
            };

            void configureToplevel(std::int32_t width, std::int32_t height, wl_array* states);
            void configureSurface(std::uint32_t serial);
            void applyConfigure();
            void frameDone();
            void bufferReleased(wl_buffer* buffer);

            int margin() const;                 // logical: the transparent resize band around the geometry
            int border() const;                 // logical
            int titleBar() const;               // logical
            PixelRect clientBufferRect() const; // where the client area is in the buffer

            void scheduleCommit(bool now = false);
            void commit();
            Buffer* freeBuffer(int width, int height);
            void drawDecorations(Buffer& buffer);
            void copyClient(Buffer& buffer, const PixelRect& region);
            void decorationsChanged();

            Area hitTest(double x, double y, std::uint32_t& resizeEdges) const;
            void setHover(Area area, double x, double y);
            Point clientPoint(double x, double y) const;
            void toggleMaximized();
            std::uint32_t keys() const;   // the modifiers held now, as a newui key mask

            Frame& frame_;
            WaylandView* view_ = nullptr;
            const BLImage* image_ = nullptr;    // the view's image, as last presented

            wl_surface* surface_ = nullptr;
            xdg_surface* xdgSurface_ = nullptr;
            xdg_toplevel* toplevel_ = nullptr;
            zxdg_toplevel_decoration_v1* decoration_ = nullptr;
            wl_callback* frameCallback_ = nullptr;

            std::string title_;
            int scale_ = 1;
            int width_ = 0, height_ = 0;        // geometry, logical
            int pendingWidth_ = 0, pendingHeight_ = 0;
            bool maximized_ = false, fullscreen_ = false, activated_ = false, tiled_ = false, resizing_ = false;
            bool pendingMaximized_ = false, pendingFullscreen_ = false, pendingActivated_ = false, pendingTiled_ = false,
                 pendingResizing_ = false;
            bool serverDecorations_ = false, pendingServerDecorations_ = false;
            bool configured_ = false;           // the first configure has come
            bool started_ = false;              // start() has run
            bool inConfigure_ = false;
            bool needsCommit_ = false;
            bool closing_ = false;              // a requestClose() is queued

            std::vector<std::unique_ptr<Buffer>> buffers_;
            unsigned decorVersion_ = 1;
            PixelRect pendingDamage_;

            Area hover_ = Area::None;
            Area pressed_ = Area::None;         // a caption button being pressed
            Grab grab_ = Grab::None;
            std::uint32_t buttonsDown_ = 0;     // newui mouse button mask
            double pointerX_ = 0, pointerY_ = 0;
            // Double-click synthesis, as Windows makes WM_LBUTTONDBLCLK: client and caption separately.
            std::uint32_t lastClickTime_ = 0, lastClickButton_ = 0;
            Point lastClickPos_;
            bool lastWasDouble_ = false;
            std::uint32_t lastCaptionClick_ = 0;
        };

        // The door into Frame and RootView (a friend of both), as MacAccess is on the Mac: the backend stands in for the
        // Win32 window procedures, so it needs the same private members and protected event entry points.
        struct WaylandAccess {
            // RootView
            static void setViewHandle(RootView& v, NativeWindowHandle handle) {
                v.viewHandle_ = handle;
                v.surface_->setWindow(handle);
            }
            static const Rect& bounds(const RootView& v) { return v.bounds_; }
            static void mouseDown(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseDown(pt, buttons, keys); }
            static void mouseUp(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseUp(pt, buttons, keys); }
            static void mouseMove(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseMove(pt, buttons, keys); }
            static void mouseDblClick(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseDblClick(pt, buttons, keys); }
            static void mouseEntered(RootView& v, const Point& pt) { v.mouseEntered(pt); }
            static void mouseLeft(RootView& v, const Point& pt, std::uint32_t buttons, std::uint32_t keys) { v.mouseLeft(pt, buttons, keys); }
            static void mouseScroll(RootView& v, const Point& pt, const Point& amount, bool precise, float pixelsPerNotch) {
                v.mouseScroll(pt, amount, precise, pixelsPerNotch);
            }
            static void keyEvent(RootView& v, int type, std::uint32_t keys, int character, int repeat, std::uint32_t vk) {
                v.keyEvent(type, keys, character, repeat, vk);
            }
            static void gotFocus(RootView& v) { v.gotFocus(); }
            static void lostFocus(RootView& v) { v.lostFocus(); }
            static void clearCapture(RootView& v) { v.capturedSubView_ = nullptr; }
            static View* cursorTargetAt(RootView& v, const Point& pt) { return v.cursorTargetAt(pt); }

            // Frame
            static void setFrameHandle(Frame& f, NativeWindowHandle handle) { f.frameHandle_ = handle; }
            static bool frameCreated(Frame& f) { return f.frameCreated(); }
            static void destroy(Frame& f) { f.destroy(); }
            static void sizeChange(Frame& f, const Size& size) { f.sizeChange(size); }
            static void updateViewBounds(Frame& f) { f.updateViewBounds(); }
            static bool freesWithWindow(const Frame& f) { return f.freesWithWindow(); }
            static void freeAfterWindowGone(Frame& f) { f.freeAfterWindowGone(); }
            static void setWindowGoing(Frame& f) { f.windowGoing_ = true; }
            static bool isBeingFreed(const Frame& f) { return f.isBeingFreed(); }
            static bool quitsWith(const Frame& f);   // Application::quitsWith (window_wayland.cpp)
        };

    }

}
