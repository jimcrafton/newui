// The Wayland halves of Application and Frame (docs/linux-wayland-port-plan.md 7.1): the connection is opened at startup,
// and each Frame is a WaylandWindow (window_wayland.cpp), which plays the part of Frame's WndProc.
#include "wayland.h"
#include "../appearance_linux.h"
#include "newui/application.h"
#include "newui/bundle.h"
#include "newui/themedata.h"
#include "../../application_platform.h"
#include "../../dialogs_platform.h"
#include "../../frame_platform.h"

#include <cstdio>

namespace newui {

    namespace detail {

        void startPlatform(const std::string&, NativeInstanceHandle& instanceHandle, NativeWindowHandle& dummyWindowHandle) {
            instanceHandle = nullptr;
            dummyWindowHandle = nullptr;

            if (WaylandConnection::get() == nullptr) {
                std::fprintf(stderr, "newui: no Wayland compositor to connect to (is WAYLAND_DISPLAY set?)\n");
            }

            // Dark mode and the accent colour, and their changes while the application runs on this thread's loop.
            followSystemAppearance();

            // Same first-paint behaviour as Windows: the theme data for the current Light/Dark mode, if the app ships any.
            ThemeData::instance().reloadForCurrentMode();
        }

        // The connection stays open for the life of the process: other frames, and anything the app still shows after
        // run() returns, may use it. Windows still open (the app quit the loop without closing them) go, so a frame
        // on the stack isn't left with a live window when it is destroyed.
        void stopPlatform() {
            WaylandWindow::destroyToplevels();
        }

        void destroyDummyWindow(NativeWindowHandle) {}

        void setNativeTitle(NativeWindowHandle handle, const std::string& title) {
            if (WaylandWindow* window = windowOf(handle)) {
                window->setTitle(title);
            }
        }

        void setNativeFrameBounds(NativeWindowHandle handle, const Rect& bounds) {
            if (WaylandWindow* window = windowOf(handle)) {
                window->requestSize(bounds.size());   // no placing windows on Wayland: the size only
            }
        }

        bool nativeIsMaximized(NativeWindowHandle handle) {
            WaylandWindow* window = windowOf(handle);
            return window != nullptr && window->isMaximized();
        }

        void maximizeNative(NativeWindowHandle handle) {
            if (WaylandWindow* window = windowOf(handle)) {
                window->maximize();
            }
        }

        // Wayland tells neither which screen a window is on nor the size it will be restored to.
        std::string nativeScreenName(NativeWindowHandle) { return std::string(); }
        bool nativeRestoredRect(NativeWindowHandle, Rect&) { return false; }
        void setNativeDarkFrame(NativeWindowHandle, bool) {}

        bool nativeClientSize(NativeWindowHandle handle, Size& out) {
            WaylandWindow* window = windowOf(handle);
            if (window == nullptr) {
                return false;
            }
            out = window->clientSize();
            return true;
        }

        void destroyNativeWindow(NativeWindowHandle handle) {
            if (WaylandWindow* window = windowOf(handle)) {
                window->destroy();
            }
        }

        void requestNativeClose(NativeWindowHandle handle) {
            if (WaylandWindow* window = windowOf(handle)) {
                window->requestClose();
            }
        }

    }

    namespace detail {

        std::string applicationId() {
            const std::string& identifier = Bundle::instance().appIdentifier();
            return identifier.empty() ? Application::instance().getName() : identifier;
        }

    }

    bool Frame::initialize() {
        auto* window = new detail::WaylandWindow(*this);
        // The app id names the application to the desktop (its .desktop file, the dock's grouping).
        if (!window->create(title_, detail::applicationId(), bounds_.size())) {
            delete window;
            return false;
        }
        frameHandle_ = window;
        if (!frameCreated()) {
            frameHandle_ = nullptr;
            delete window;
            return false;
        }
        // Sizes the frame and its view from the first configure, and shows the first frame.
        window->start();
        window->activate();
        return true;
    }

    // A toplevel has no position on Wayland (plan 7.11): the geometry at the origin (beside its owner for an owned
    // one: WaylandWindow::screenOrigin()).
    Rect Frame::windowRect() const {
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        return window != nullptr ? Rect(window->screenOrigin(), window->geometrySize()) : Rect();
    }

    // Nothing delivers native messages on Wayland; events come in through the window (window_wayland.cpp).
    bool Frame::handleMessage(NativeMessage, NativeWParam, NativeLParam, NativeLResult&) { return false; }

}
