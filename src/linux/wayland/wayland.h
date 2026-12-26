#pragma once
// The Wayland backend's internals (docs/linux-wayland-port-plan.md sections 6-7). Not installed with the public headers.
//
// WaylandConnection: the display connection, its globals and the seat (pointer input, cursors). It is the run loop's
//   DisplaySource on the thread that connected.
// WaylandWindow: one per Frame: a wl_surface with an xdg_toplevel, the decorations newui draws itself (title bar,
//   border, resize margin), shared-memory buffers and frame pacing. Its RootView's image is copied into the buffer
//   below the title bar. A PopupFrame's is an xdg_popup instead (plan 7.12): a border, rounded corners and a shadow,
//   placed by the compositor next to its parent window, and only there (a surface) while shown. A PopupTool's has no
//   frame: a bare popup showing the image it is handed (transparent, no border or shadow), which takes the keyboard.
// WaylandView: a RootView's view handle.
//
// Units. The compositor talks in logical units (surface coordinates); newui in device pixels, logical × scale (plan 7.4:
// integer through wl_surface.set_buffer_scale, fractional through wp_fractional_scale_v1 and a wp_viewport). A
// window's "geometry" is what the compositor treats as the window (xdg_surface.set_window_geometry): the border, title
// bar and client area, without the transparent resize margin around them. Frame bounds are the geometry in device
// pixels; "screen" coordinates are geometry coordinates in device pixels (plan 7.11: a toplevel has no position). A
// popup's screen coordinates are its toplevel's: the popup sits at screenOrigin() in them.
#include "newui/cursor.h"
#include "newui/frame.h"
#include "newui/geometry.h"
#include "newui/mouse_constants.h"
#include "newui/pen.h"
#include "newui/platform.h"
#include "newui/presentsurface.h"
#include "newui/rootview.h"
#include "../displaysource.h"
#include "xkbkeyboard.h"

#include <blend2d/blend2d.h>
#include <wayland-client.h>

#include <cstdint>
#include <functional>
#include <memory>
#include <string>
#include <vector>

struct xdg_wm_base;
struct xdg_surface;
struct xdg_toplevel;
struct xdg_popup;
struct xdg_positioner;
struct wp_viewporter;
struct wp_viewport;
struct wp_fractional_scale_manager_v1;
struct wp_fractional_scale_v1;
struct zxdg_decoration_manager_v1;
struct zwp_primary_selection_device_manager_v1;
struct zxdg_toplevel_decoration_v1;
struct wl_cursor_theme;
struct wl_cursor;
struct wp_cursor_shape_manager_v1;
struct wp_cursor_shape_device_v1;
struct xdg_wm_dialog_v1;
struct xdg_dialog_v1;
struct zxdg_exporter_v2;
struct zxdg_exported_v2;
struct zwp_text_input_manager_v3;
struct zwp_tablet_manager_v2;
struct zwp_tablet_tool_v2;
struct zwp_pointer_gestures_v1;
struct zwp_pointer_gesture_pinch_v1;
struct xdg_activation_v1;
struct xdg_activation_token_v1;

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

        // The windows' app id, which the desktop matches to the app's .desktop file: Info.json's "identifier"
        // (Bundle::appIdentifier()), else Application::getName().
        std::string applicationId();

        // The window of a frame or view handle; null for anything else.
        WaylandWindow* windowOf(NativeWindowHandle handle);

        class WaylandConnection;
        class WaylandTextInput;
        class WaylandWindow;

        // SurfaceViews (surfaceview_wayland.cpp), placed with each frame a window commits: before it (synchronized,
        // so they change with it), after it (desynchronized again), and let go when the window's surface goes.
        void surfaceViewsBeforeCommit(WaylandWindow& window);
        void surfaceViewsAfterCommit(WaylandWindow& window);
        void surfaceViewsWindowGone(WaylandWindow& window);
        class WaylandTablet;

        // What a tablet tool did in one of its frames (tablet_wayland.cpp), for WaylandConnection::penFrame(): as the
        // pointer's frame, with the pen state that goes with it.
        struct PenFrame {
            bool entered = false, left = false, moved = false;
            WaylandWindow* enterWindow = nullptr;
            double x = 0.0, y = 0.0;   // surface-local, logical
            struct Button {
                std::uint32_t button = 0;   // BTN_LEFT (the tip), BTN_RIGHT, BTN_MIDDLE (stylus buttons)
                bool pressed = false;
                std::uint32_t serial = 0;
            };
            std::vector<Button> buttons;
            std::uint32_t time = 0;
            PenState state;   // position filled in by penFrame()
            zwp_tablet_tool_v2* tool = nullptr;
            wp_cursor_shape_device_v1* shape = nullptr;
            std::uint32_t proximitySerial = 0;
        };
        // Follows the seat's selection from connect() on (clipboard_wayland.cpp).
        void startClipboard(WaylandConnection& connection);

        // newui's virtual key for a printable ASCII character, or vkUndefined (keyboard_wayland.cpp).
        std::uint32_t characterVirtualKey(std::uint32_t ch);

        // A custom Cursor's native handle (cursor_wayland.cpp builds it): its image, shown on the pointer's cursor surface.
        // The image is bufferScale pixels per logical unit (2 for SVG art, rendered sharp for high-DPI screens); the
        // hotspot is logical. The wl_buffer is made the first time it is shown.
        struct WaylandCursorImage {
            BLImage image;
            int hotspotX = 0, hotspotY = 0;
            int bufferScale = 1;
            wl_buffer* buffer = nullptr;
            void* data = nullptr;
            std::size_t bytes = 0;
            ~WaylandCursorImage();
        };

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

            // The connection if get() has made one; never connects.
            static WaylandConnection* existing();

            int prepare(bool& wantWrite) override;
            void finish(bool readable) override;
            void flush() override;

            // RunLoop::runModal() (plan 7.14): the modal window (a Dialog's) is marked modal and shown if it isn't yet,
            // and the toplevel of its owner refuses input until endModal(), as EnableWindow(FALSE) does on Windows.
            void beginModal(NativeWindowHandle modal, NativeWindowHandle owner) override;
            void endModal() override;
            // The innermost modal window showModal() is running, if it is still there.
            WaylandWindow* modalWindow() const;
            bool inModal() const { return !modals_.empty(); }

            // Waits for the compositor to have handled every request so far (and dispatches the events that come back).
            void roundtrip();

            wl_display* display = nullptr;
            wl_registry* registry = nullptr;
            wl_compositor* compositor = nullptr;
            wl_subcompositor* subcompositor = nullptr;   // SurfaceView's subsurfaces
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
            wp_cursor_shape_manager_v1* cursorShapeManager = nullptr;
            xdg_wm_dialog_v1* wmDialog = nullptr;   // xdg-dialog-v1: dialogs and modality (GNOME 47 and later, KDE)
            zxdg_exporter_v2* exporter = nullptr;   // xdg-foreign-unstable-v2: handles for other programs (portals)
            xdg_activation_v1* activation = nullptr;   // xdg-activation-v1: focus for windows shown later (see activate())
            wl_data_device_manager* dataDeviceManager = nullptr;   // the clipboard (and later drag and drop)
            zwp_primary_selection_device_manager_v1* primarySelection = nullptr;   // middle-click paste (not on WSLg)
            zwp_text_input_manager_v3* textInputManager = nullptr;   // input methods (not on WSLg)
            WaylandTextInput* textInput = nullptr;                   // the seat's; null without a manager
            zwp_tablet_manager_v2* tabletManager = nullptr;          // pens (tablet-v2; not on WSLg)
            WaylandTablet* tablet = nullptr;                         // the seat's; null without a manager
            zwp_pointer_gestures_v1* pointerGestures = nullptr;      // touchpad pinches (not on WSLg)

            // The serial of the latest pointer press: moving, resizing and the window menu need a recent one.
            std::uint32_t lastPressSerial = 0;
            // The latest pointer press or key press: what a popup's grab is made with.
            std::uint32_t lastInputSerial = 0;
            // The latest press was injected (automation): it has no serial, so a popup it opens can't have a grab.
            bool lastInputInjected = false;

            // Input a GUI test has the app deliver to itself (automation's "input", plan 7.16 B), through the paths the
            // compositor's events take. Pointer events go to the newest toplevel (or the popup of it under the point);
            // screen is in that toplevel's screen coordinates. Keys go to the toplevel with the keyboard, else that one.
            void injectMove(const Point& screen);
            void injectButton(int button, bool pressed);   // 0 left, 1 right, 2 middle
            void injectWheel(int notches);                 // positive: up
            // An in-app drag (dragndrop_wayland.cpp) ended: the pointer enters the window under it afresh.
            void pointerAfterDrag();
            // A tablet tool's frame (tablet_wayland.cpp): the pointer's enter, leave, moves and buttons, with the
            // window's RootView::penState() set first. While a tool is over one of ours the cursor is the tool's and the
            // mouse is left out; when it goes the mouse enters again where it is.
            void penFrame(const PenFrame& frame);
            void injectKey(std::uint32_t vk, bool pressed);
            void injectText(const std::string& text);
            WaylandWindow* keyboardWindow() const { return keyboardFocus_; }
            WaylandWindow* pointerWindow() const { return pointerFocus_; }
            WaylandWindow* injectedKeyWindow() const;

            // Shows cursor while the pointer is over a window's client area (views call it as the pointer moves): a
            // custom one's image, else its kind.
            void setPointerCursor(const Cursor& cursor);

            // UIInputManager::hidePointer()/showPointer(): no pointer over any of the app's windows while hidden; the
            // cursor asked for meanwhile is shown afterwards.
            void setPointerHidden(bool hidden);

            // Where the pointer is, in the screen coordinates of the window it is over; false over none of ours.
            bool pointerPosition(Point& screen) const;

            // A custom cursor's image is going away: stop showing it.
            void forgetCursorImage(WaylandCursorImage* image);

            // Shows a cursor from the theme by name (the first of names the theme has), for the decorations.
            void setNamedCursor(const char* const* names);

            // A window going away: forget it as the pointer's and the keyboard's focus.
            void forgetWindow(WaylandWindow* window);

            // newui's key mask (kmShift, kmCtrl, kmAlt) for the modifiers held now.
            std::uint32_t keyMask() const { return xkb_.keyMask() | injectedKeys_ | gestureKeys_; }

            // The registry's and the seat's listeners (connection_wayland.cpp).
            void bindGlobal(std::uint32_t name, const char* interface, std::uint32_t version);
            void removeGlobal(std::uint32_t name);
            void seatCapabilities(std::uint32_t caps);

            // An output's integer scale (wl_output.scale; 1 if unknown).
            int outputScale(wl_output* output) const;

            // A window's scale changed: its cursor is reloaded at the new size the next time it is set.
            void windowScaleChanged(WaylandWindow* window);

            // NEWUI_SCALE (as GDK_SCALE, QT_SCALE_FACTOR): a scale to use whatever the compositor prefers, in 120ths
            // ("2" → 240, "1.5" → 180); 0 when unset. For testing scales a desktop isn't set to.
            static int forcedScale120();

            // The wl_output listener's entry points (connection_wayland.cpp).
            struct OutputEvents;

            // The pointer listener's entry points (connection_wayland.cpp).
            struct PointerEvents;
            // The pinch gesture's (connection_wayland.cpp).
            struct PinchEvents;
            // A touchpad pinch's progress: scale is the fingers' spread against the start (1 at the start). Each change
            // goes to the window under the pointer as a wheel turn with Ctrl held, as on Windows, which is what newui
            // programs zoom on: ln(change) / ln(1.15) notches, out (bigger) is up. 1.15 a notch is the sketch demo's zoom
            // step, so it zooms with the fingers.
            void pinchBegin();
            void pinchUpdate(double scale);
            void pinchEnd();
            // The keyboard's (keyboard_wayland.cpp).
            struct KeyboardEvents;

        private:
            WaylandConnection() = default;
            bool connect();
            void dispatchPointerFrame();

            // runModal() calls in progress, innermost last. Either window is null once it has gone.
            struct Modal {
                WaylandWindow* window = nullptr;
                WaylandWindow* disabled = nullptr;
            };
            std::vector<Modal> modals_;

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
            std::uint32_t injectedKeys_ = 0;        // modifiers held by injected keys (kmShift, kmCtrl, kmAlt)
            std::uint32_t gestureKeys_ = 0;         // kmCtrl while a pinch's wheel turn is delivered
            zwp_pointer_gesture_pinch_v1* pinch_ = nullptr;   // the pointer's, with pointerGestures
            double pinchScale_ = 1.0;               // the scale delivered so far in this pinch
            bool pinching_ = false;
            Point injectedScreen_;                  // where the last injected move went
            std::uint32_t swallowedButtons_ = 0;    // presses that dismissed a popup: their releases go nowhere
            WaylandWindow* pointerFocus_ = nullptr;
            std::uint32_t enterSerial_ = 0;
            double pointerX_ = 0, pointerY_ = 0;   // surface-local logical units

            struct Output {
                wl_output* output = nullptr;
                std::uint32_t name = 0;       // the registry's
                int scale = 1, pendingScale = 1;   // pendingScale takes effect on wl_output.done
            };
            std::vector<Output> outputs_;
            void outputScaleEvent(wl_output* output, int scale);
            void outputDone(wl_output* output);

            // Cursors: by shape (wp_cursor_shape_v1, the compositor draws it), else from the theme (wayland-cursor) or a
            // custom image, on cursorSurface_.
            wl_cursor_theme* cursorTheme_ = nullptr;
            int cursorThemeScale_ = 0;
            wl_surface* cursorSurface_ = nullptr;
            wp_cursor_shape_device_v1* shapeDevice_ = nullptr;
            const char* shownCursor_ = nullptr;   // the theme name last shown, while focus stays put
            WaylandCursorImage* shownImage_ = nullptr;   // or the custom image
            const char* const* wantedCursor_ = nullptr;   // what was last asked for, shown or (pointer hidden) not
            WaylandCursorImage* wantedImage_ = nullptr;
            bool pointerHidden_ = false;
            void applyPointerHidden();            // no cursor, for the latest enter
            // The cursor goes on the tool in range over one of ours, else the pointer.
            bool cursorDevice() const { return penTool_ != nullptr || pointer != nullptr; }
            wp_cursor_shape_device_v1* cursorShapeDevice() const { return penTool_ != nullptr ? penShape_ : shapeDevice_; }
            std::uint32_t cursorSerial() const { return penTool_ != nullptr ? penSerial_ : enterSerial_; }
            void setCursorSurface(wl_surface* surface, std::int32_t hotspotX, std::int32_t hotspotY);
            void cursorDeviceChanged();           // a new enter: the cursor is set again, with its serial
            zwp_tablet_tool_v2* penTool_ = nullptr;
            wp_cursor_shape_device_v1* penShape_ = nullptr;
            std::uint32_t penSerial_ = 0;
            // The mouse as the compositor last put it, kept while a pen stands in for it.
            WaylandWindow* mouseWindow_ = nullptr;
            wl_fixed_t mouseX_ = 0, mouseY_ = 0;
            wl_cursor* animated_ = nullptr;       // a theme cursor with several frames, being stepped through
            unsigned animationFrame_ = 0;
            std::uintptr_t animationTimer_ = 0;   // RunLoop::TimerHandle
            void showCursor(const char* const* names);
            void showImage(WaylandCursorImage* image);
            void showThemeFrame();
            void stopCursorAnimation();
            void createPointer();
            void releasePointer();

            // Keyboard (keyboard_wayland.cpp).
            void seatKeyboard(bool present);   // the seat gained or lost its keyboard
            void releaseKeyboard();
            void handleKey(std::uint32_t keycode, bool pressed, bool repeat);
            void stopRepeat();
            void keyboardEntered(WaylandWindow* window);
            void keyboardLeft();
            void flushKeyboardLeave();
            wl_keyboard* keyboard_ = nullptr;
            // The toplevel with the keyboard. While one of its popups has it (a grab), the keys still go to the toplevel,
            // as they do to the owner of a non-activating popup on Windows.
            WaylandWindow* keyboardFocus_ = nullptr;
            // A leave not yet passed on: the enter that usually follows in the same batch may be for the same toplevel
            // (focus moving to or from one of its popups), and then the toplevel keeps its focus.
            bool keyboardLeavePending_ = false;
            // Where an injected press would have moved the keyboard (the compositor moves it only for real input): the
            // window injected keys then go to, until the compositor moves the keyboard itself.
            WaylandWindow* injectedKeyFocus_ = nullptr;
            XkbKeyboard xkb_;
            std::int32_t repeatRate_ = 25;      // keys a second; 0: no repeat
            std::int32_t repeatDelay_ = 600;    // ms
            std::uint32_t repeatKey_ = 0;       // xkb keycode repeating, 0: none
            std::uintptr_t repeatTimer_ = 0;    // RunLoop::TimerHandle
        };

        class WaylandWindow : public WaylandHandle {
        public:
            explicit WaylandWindow(Frame& frame);
            // A popup of parent (a toplevel or another popup), with no surface until it is shown. A PopupFrame's.
            WaylandWindow(Frame& frame, WaylandWindow* parent);
            // A bare popup of parent with no frame (a PopupTool's): it shows the image presented to it as it is, takes
            // the keyboard, and belongs to its view, which deletes it (destroyOwned()).
            explicit WaylandWindow(WaylandWindow* parent);
            ~WaylandWindow();

            WaylandWindow(const WaylandWindow&) = delete;
            WaylandWindow& operator=(const WaylandWindow&) = delete;

            // Creates the toplevel and waits for its first configure. size: the geometry wanted, in device pixels (empty:
            // a default). False if the compositor refuses.
            bool create(const std::string& title, const std::string& appId, const Size& size);

            // A toplevel made hidden and shown later (a ToolFrame's): prepare() sets it up without a surface; show()
            // maps it (waiting for the first configure), hide() unmaps it, keeping its size; shown again, it is a new
            // toplevel to the compositor. owner: the toplevel it belongs to (xdg_toplevel.set_parent: kept above it, and
            // destroyed with it), or null.
            void prepare(const std::string& title, const std::string& appId, const Size& size, WaylandWindow* owner);
            bool showToplevel();
            void hideToplevel() { hidePopup(); }
            WaylandWindow* owner() const { return owner_; }
            // The smallest size the user may make it, in device pixels (no smaller than the title bar's own).
            void setMinimumSize(const Size& size);
            // The application asks for a size (device pixels, the geometry: newui's decorations included), as
            // create() does: applied at once while the window floats; ignored while it is maximized, fullscreen or
            // tiled (the compositor's size), and for popups.
            void requestSize(const Size& size);
            bool isMaximized() const { return maximized_; }
            // Asks the compositor to maximize a toplevel; it answers with a configure.
            void maximize();
            // How much bigger than its client area a toplevel's geometry is at scale (the border and title bar newui
            // draws), in device pixels: for a window made to fit its content (a message box).
            static Size decorationExtent(float scale);
            // Set: the window's close button calls this instead of closing it (a ToolFrame hides).
            std::function<void()> onCloseRequested;

            // A Dialog's window (before it is shown): marked as a dialog to the compositor (xdg_dialog_v1, where there
            // is one), fixed in size, with only a close button; closing it takes down only the window: the views stay,
            // readable, until the Dialog is freed, and the application doesn't end with it.
            void setDialog() { isDialog_ = true; }
            // Modal while showModal() runs (xdg_dialog_v1.set_modal): the compositor keeps it above its owner and the
            // owner from being used, and Escape asks it to close (vetoable through RunLoop::onModalEnding).
            void setModal(bool modal);
            bool isModal() const { return modal_; }
            // A toplevel's (and its popups') input refused while a modal dialog runs over it; counted, as nested modal
            // dialogs can disable the same window. Disabling ends a press in progress, as ReleaseCapture() does.
            void disable();
            void enable();
            bool isEnabled() const { return disabled_ == 0; }

            // Asks the compositor to give a newly shown toplevel the keyboard (xdg-activation), as Windows' SW_SHOW does;
            // a compositor that prevents focus stealing (GNOME) otherwise may leave it behind with an "is ready" notice.
            // The first window takes the token the launcher gave the process (XDG_ACTIVATION_TOKEN, taken out of the
            // environment so programs the app starts don't reuse it); a later one asks for a token with the latest real
            // input in the window that has the keyboard. Nothing where neither applies (injected input: no serial).
            void activate();

            // A handle another program can make its window a child of (xdg-foreign), as a portal's parent_window
            // "wayland:<handle>"; empty where the compositor has no exporter or the window isn't shown. Made once per
            // mapping, on a toplevel (a popup's is its toplevel's).
            std::string exportedHandle();

            Frame* frame() const { return frame_; }
            wl_surface* surface() const { return surface_; }
            static WaylandWindow* fromSurface(wl_surface* surface);

            bool isPopup() const { return popupRole_; }
            bool isBare() const { return frame_ == nullptr; }
            // The window whose view gets the keys while this one has the keyboard: itself, or for a popup that doesn't
            // take the keyboard (a DropDownList's, non-activating as on Windows) its parent's. A bare popup (a
            // PopupTool's) and a menu's take it.
            WaylandWindow* keyboardTarget();
            void setTakesKeyboard(bool takes) { takesKeyboard_ = takes; }
            bool takesKeyboard() const { return takesKeyboard_; }
            // A bare window: its popups, surface and itself go.
            void destroyOwned();
            WaylandWindow* parent() const { return parent_; }
            // The toplevel at the root of a chain of popups (this window, if it is one).
            WaylandWindow* toplevel();

            // Popups. bounds: where the popup goes, in screen coordinates (device pixels; see above); anchor: what it opens
            // from (a drop-down's control: the popup flips to its other side if there is no room), or empty. While shown,
            // the compositor moves it again. The popup takes its parent's scale until the compositor gives it its own.
            void placePopup(const Rect& bounds, const Rect& anchor);
            // Maps the popup where placePopup() put it, with a grab (the keyboard, and dismissed by a click elsewhere) made
            // with the latest input. False if the compositor refuses.
            bool showPopup();
            // Unmaps it: the surface goes, the window (and its frame and view) stays.
            void hidePopup();
            bool isShown() const { return surface_ != nullptr && configured_; }
            // Where this window's geometry is in screen coordinates: the origin for a toplevel. A compositor never says
            // where a toplevel is (plan 7.11), so an owned one (a ToolFrame) is given a place of its own beside its
            // owner, after the owner's other shown ones: its views then have screen coordinates of their own, for
            // automation and injected input, and the screen conversions round-trip.
            Point screenOrigin() const;
            // The window an owned toplevel belongs to, through any number of owners; this window if it has none.
            const WaylandWindow* ownerRoot() const;

            // For injected input. The newest toplevel that is shown and owned by none; in it, the window under a screen
            // point (the newest of its popups and owned toplevels there, else itself); a screen point in this window's
            // surface coordinates (logical).
            static WaylandWindow* injectionTarget();
            WaylandWindow* windowAt(const Point& screen);
            Point surfacePoint(const Point& screen) const;
            Point screenPoint(double x, double y) const;   // the other way round
            // A point in surface coordinates (logical) in the client area's (the view's; device pixels).
            Point clientPoint(double x, double y) const;
            // A press at window (null: none of ours) dismisses the shown popups that aren't window or under it, as
            // Windows does: those opened by injected input have no grab for the compositor to end, and a grab lets
            // presses on the app's own windows through. Whether any was.
            static bool dismissPopupsOutside(WaylandWindow* window);
            // Run loop over with windows still open (the app called quit()): they are torn down as if closed, newest
            // first, so their frames and views are freed as on Windows' WM_DESTROY rather than left with a dead window.
            static void destroyToplevels();
            // For injected keys, on a toplevel: its newest shown popup that takes the keyboard, else itself.
            WaylandWindow* injectedKeyTarget();
            // A shown popup was dismissed by the compositor (a click outside it, or its grab refused); called on a later
            // turn of the run loop.
            std::function<void()> onPopupDone;

            // The first configure applied, from here on sizes are the compositor's.
            void start();

            void setTitle(const std::string& title);
            // Device pixels per logical unit: 1, 2, or fractional (1.25, 1.5, ...).
            float scale() const { return float(scale120_) / 120.0f; }

            // The theme changed (UIColorManager::onThemeChanged): every window's decorations are drawn again.
            static void themeChanged();

            // An output's scale changed, or it went away (gone): windows on it work out their scale again.
            static void outputChanged(wl_output* output, bool gone);
            Size geometrySize() const;   // device pixels
            Size clientSize() const;     // device pixels
            Point clientOrigin() const;  // device pixels, in the geometry
            // A point in the client area (device pixels, as the view's) in surface coordinates (logical).
            Point clientToSurface(const Point& client) const;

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
            void configurePopup(std::int32_t x, std::int32_t y, std::int32_t width, std::int32_t height);
            void popupDone();
            xdg_positioner* makePositioner() const;
            void createSurface();      // the wl_surface, with its viewport and fractional scale
            void destroySurface();     // and the role, buffers and frame callback with it
            void destroyPopups();      // before this window goes: framed popups destroyed, bare ones orphaned
            void orphan();             // a bare popup whose parent goes: hidden, and dismissed on a later turn
            void configureSurface(std::uint32_t serial);
            void applyConfigure();
            void frameDone();
            void bufferReleased(wl_buffer* buffer);

            int margin() const;                 // logical: the transparent resize band around the geometry
            int border() const;                 // logical
            int titleBar() const;               // logical
            // A logical distance from the surface's top-left corner, in buffer pixels. Every edge goes through it, so
            // at a fractional scale neighbouring parts meet without gaps or overlaps.
            int px(int logical) const;
            PixelRect clientBufferRect() const; // where the client area is in the buffer
            // Rounded corners and a shadow while the window floats (not maximized, tiled, fullscreen or server-
            // decorated): the outer corner radius in buffer pixels (0: square), and the shape inside the border (the
            // title bar and client area) that the client image and the title bar are filled through.
            double cornerRadius() const;
            BLRoundRect innerShape() const;
            void drawShadow(BLContext& ctx, const BLRectI& geometry, double radius) const;

            // Scale: what the compositor (or NEWUI_SCALE) asks for, and taking it on.
            int wantedScale120() const;
            void updateScale();
            void surfaceEnter(wl_output* output);
            void surfaceLeave(wl_output* output);

            void scheduleCommit(bool now = false);
            void commit();
            Buffer* freeBuffer(int width, int height);
            void drawDecorations(Buffer& buffer);
            void copyClient(Buffer& buffer, const PixelRect& region);
            void decorationsChanged();

            Area hitTest(double x, double y, std::uint32_t& resizeEdges) const;
            void setHover(Area area, double x, double y);
            void toggleMaximized();
            // The caption buttons shown, right to left (close always; maximize and minimize if the compositor can);
            // returns how many.
            int captionButtons(Area (&buttons)[3]) const;
            std::uint32_t keys() const;   // the modifiers held now, as a newui key mask

            Frame* const frame_;                // null: a bare popup (see above)
            const bool popupRole_ = false;
            bool takesKeyboard_ = false;
            WaylandWindow* parent_ = nullptr;   // a popup's
            WaylandView* view_ = nullptr;
            const BLImage* image_ = nullptr;    // the view's image, as last presented

            wl_surface* surface_ = nullptr;
            xdg_surface* xdgSurface_ = nullptr;
            xdg_toplevel* toplevel_ = nullptr;
            xdg_popup* popup_ = nullptr;
            zxdg_toplevel_decoration_v1* decoration_ = nullptr;
            wl_callback* frameCallback_ = nullptr;
            wp_viewport* viewport_ = nullptr;   // set: buffers are any size, shown at the logical size (fractional)
            wp_fractional_scale_v1* fractionalScale_ = nullptr;

            std::string title_;
            std::string appId_;
            WaylandWindow* owner_ = nullptr;    // a toplevel's owner (prepare())
            Size minimumSize_;                  // device pixels; empty: the default
            int minWidth() const;               // logical
            int minHeight() const;
            int scale120_ = 120;                // the scale, in 120ths (wp_fractional_scale_v1's unit)
            int bufferScale_ = 1;               // without a viewport: what wl_surface.set_buffer_scale was told
            int preferredScale120_ = 0;         // wp_fractional_scale_v1.preferred_scale; 0: not sent
            int preferredBufferScale_ = 0;      // wl_surface.preferred_buffer_scale (v6); 0: not sent
            std::vector<wl_output*> outputs_;   // the outputs the surface is on
            int width_ = 0, height_ = 0;        // geometry, logical
            int pendingWidth_ = 0, pendingHeight_ = 0;
            bool maximized_ = false, fullscreen_ = false, activated_ = false, tiled_ = false, resizing_ = false;
            bool pendingMaximized_ = false, pendingFullscreen_ = false, pendingActivated_ = false, pendingTiled_ = false,
                 pendingResizing_ = false;
            bool serverDecorations_ = false, pendingServerDecorations_ = false;
            // xdg_toplevel.wm_capabilities (xdg-shell v5): what the compositor will do. Compositors that don't send it
            // do everything.
            bool canMaximize_ = true, canMinimize_ = true, canWindowMenu_ = true;
            bool pendingCanMaximize_ = true, pendingCanMinimize_ = true, pendingCanWindowMenu_ = true;
            bool configured_ = false;           // the first configure has come
            bool started_ = false;              // start() has run
            bool inConfigure_ = false;
            bool needsCommit_ = false;
            bool closing_ = false;              // a requestClose() is queued
            bool isDialog_ = false;             // setDialog()
            bool modal_ = false;                // setModal()
            int disabled_ = 0;                  // disable() calls not yet matched by enable()
            xdg_dialog_v1* dialog_ = nullptr;
            zxdg_exported_v2* exported_ = nullptr;
            xdg_activation_token_v1* activationToken_ = nullptr;   // asked for, not yet given
            struct ActivationEvents;
            std::string exportedHandle_;
            struct ExportEvents;
            void updateDialog();                // the xdg_dialog_v1 made and told whether it is modal

            // A popup's placement, logical units relative to its parent's geometry: what was asked for and where the
            // compositor put it.
            BLRectI popupRect_{}, popupAnchor_{};
            bool popupHasAnchor_ = false;
            int popupX_ = 0, popupY_ = 0, pendingPopupX_ = 0, pendingPopupY_ = 0;
            std::uint32_t repositionToken_ = 0;
            bool dismissing_ = false;           // a popup_done is queued
            bool grabbed_ = false;              // the popup was shown with a grab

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
            static void navigateButton(RootView& v, const Point& pt, std::uint32_t button, std::uint32_t keys) {
                v.navigateButton(pt, button, keys);
            }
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
            static RootView* rootView(Frame& f) { return f.rootView_; }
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
