// The Wayland half of PopupFrame (docs/linux-wayland-port-plan.md 7.12): a popup window (window_wayland.cpp), an
// xdg_popup on its owner's window. The compositor places it next to its anchor and keeps it on the screen, and its grab
// stands in for the Windows mouse hook: a click elsewhere ends it (popup_done), which dismisses it. The keyboard stays
// with the owner's view, as with a non-activating popup on Windows.
#include "wayland.h"
#include "newui/popupframe.h"

namespace newui {

    PopupFrame::PopupFrame() {
    }

    PopupFrame::~PopupFrame() {
        removeOutsideClickHook();
        // Frame::~Frame() throws if the window is still alive, so it goes first.
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->destroy();
        }
    }

    bool PopupFrame::initialize(NativeWindowHandle owner) {
        detail::WaylandWindow* parent = detail::windowOf(owner);
        if (parent == nullptr) {
            return false;
        }
        owner_ = owner;

        auto* window = new detail::WaylandWindow(*this, parent);
        window->placePopup(bounds_, anchor_);
        frameHandle_ = window;
        if (!frameCreated()) {
            frameHandle_ = nullptr;
            delete window;
            return false;
        }
        window->onPopupDone = [this]() {
            hide();
            onDismissed(*this);
        };
        updateViewBounds();
        return true;
    }

    void PopupFrame::moveTo(const Rect& screenBounds) {
        setBounds(screenBounds);
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->placePopup(screenBounds, anchor_);
            updateViewBounds();
        }
    }

    void PopupFrame::show() {
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        if (window == nullptr || window->isShown()) {
            return;
        }
        rootView().repaintNow();
        window->showPopup();
    }

    void PopupFrame::hide() {
        if (detail::WaylandWindow* window = detail::windowOf(frameHandle_)) {
            window->hidePopup();
        }
    }

    bool PopupFrame::isVisible() const {
        detail::WaylandWindow* window = detail::windowOf(frameHandle_);
        return window != nullptr && window->isShown();
    }

    // The grab does this job on Wayland.
    void PopupFrame::installOutsideClickHook() {
    }

    void PopupFrame::removeOutsideClickHook() {
        mouseHook_ = nullptr;
    }

    NativeLResult PopupFrame::MouseHookProc(int, NativeWParam, NativeLParam) {
        return 0;  // Windows only
    }

    bool PopupFrame::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
