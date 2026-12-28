#include "newui/control.h"
#include "newui/mouse_constants.h"
#include "newui/rootview.h"
#include "newui/runloop.h"

#include <algorithm>

namespace newui {

    void Control::releaseFocus() {
        if (RootView* root = rootView(); root != nullptr && root->focusedSubView() == this) {
            root->setFocusedSubView(nullptr);
        }
    }

    void Control::enabledChanged() {
        if (!isEnabled()) {
            tracking_ = false;   // a press in progress never clicks
            releaseFocus();
        }
        onStateChanged(*this);
    }

    void Control::notifyEnabled(View& view) {
        if (Control* control = dynamic_cast<Control*>(&view)) {
            control->enabledChanged();
        }
        for (SubView* child : view.childViews()) {
            notifyEnabled(*child);
        }
    }

    bool Control::insideDisabledControl() const {
        for (const View* up = parent(); up != nullptr; up = up->parent()) {
            if (const Control* control = dynamic_cast<const Control*>(up); control != nullptr && !control->state_.isEnabled()) {
                return true;
            }
        }
        return false;
    }

    Control::Control() {
        onMouseDown.add(this, &Control::handleTrackingMouseDown);
        onMouseUp.add(this, &Control::handleTrackingMouseUp);
    }

    bool Control::isClickPress(std::uint32_t btnMask) {
        return btnMask == mbmUndefined || (btnMask & mbmLeftButton) != 0;
    }

    SyncReturn Control::handleTrackingMouseDown(View& /*sender*/, const Point& /*pt*/,
            std::uint32_t btnMask, std::uint32_t /*keyMask*/) {
        if (!isEnabled() || !isClickPress(btnMask)) {
            return SyncReturn::Ignored;
        }
        tracking_ = true;
        return SyncReturn::Handled;
    }

    SyncReturn Control::handleTrackingMouseUp(View& /*sender*/, const Point& pt,
            std::uint32_t /*btnMask*/, std::uint32_t /*keyMask*/) {
        bool wasTracking = tracking_;
        tracking_ = false;
        if (!wasTracking || !isEnabled()) {
            return SyncReturn::Ignored;
        }

        // pt arrives in this Control's own local space (see
        // RootView::mouseUp()'s capturedSubView_ handling) - a
        // zero-origin rect matching this Control's own size is what
        // "still inside" means here, mirroring UIControl's isTouchInside
        // at release time.
        Rect localBounds(Point(0.0f, 0.0f), bounds().size());
        if (localBounds.contains(pt)) {
            onClick(*this);
        }
        return SyncReturn::Handled;
    }

}
