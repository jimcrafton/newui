// The Wayland half of ToolFrame (docs/linux-wayland-port-plan.md 7.12): a toplevel of its own (window_wayland.cpp)
// that belongs to its owner's window (xdg_toplevel.set_parent: the desktop keeps it above the owner, and it goes with
// it). Made hidden, mapped by show() and unmapped by hide(). Its close button hides it and fires onClosed, as on
// Windows and the Mac.
//
// Differences Wayland imposes: the compositor places it (moveTo() only sizes it, plan 7.11), and a click gives it the
// keyboard whatever the app wants; unless activatesOnClick(), the keys it gets go to the owner's view instead
// (WaylandWindow::keyboardTarget()), which is what WS_EX_NOACTIVATE achieves on Windows.
#include "wayland.h"
#include "newui/application.h"
#include "newui/rootview.h"
#include "newui/toolframe.h"

namespace newui {

    ToolFrame::ToolFrame() {
    }

    ToolFrame::~ToolFrame() {
        // Frame::~Frame() throws if the window is still alive, so it goes first.
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->destroy();
        }
    }

    bool ToolFrame::initialize(NativeWindowHandle owner) {
        detail::WaylandWindow* ownerWindow = detail::windowOf(owner);
        if (ownerWindow == nullptr) {
            return false;
        }
        owner_ = owner;

        auto* window = new detail::WaylandWindow(*this);
        window->prepare(title_, Application::instance().getName(), bounds_.size(), ownerWindow->toplevel());
        window->setMinimumSize(minimumSize_);
        window->setTakesKeyboard(activatesOnClick_);
        window->onCloseRequested = [this]() {
            hide();
            onClosed(*this);
        };
        frameHandle_ = window;
        if (!frameCreated()) {
            frameHandle_ = nullptr;
            delete window;
            return false;
        }
        updateViewBounds();
        return true;
    }

    void ToolFrame::setActivatesOnClick(bool activates) {
        activatesOnClick_ = activates;
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->setTakesKeyboard(activates);
        }
    }

    // Only the size: a toplevel's place is the compositor's.
    void ToolFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        if (window != nullptr && !window->isShown()) {
            window->prepare(title_, Application::instance().getName(), screenBounds.size(), window->owner());
            updateViewBounds();
        }
    }

    void ToolFrame::show() {
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        if (window == nullptr || window->isShown()) {
            return;
        }
        window->setMinimumSize(minimumSize_);
        if (window->showToplevel()) {
            // Sizes the frame and its view from the first configure, and shows the first frame.
            window->start();
        }
    }

    void ToolFrame::hide() {
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->hideToplevel();
        }
    }

    bool ToolFrame::isVisible() const {
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        return window != nullptr && window->isShown();
    }

    bool ToolFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
