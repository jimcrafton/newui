#pragma once

#include <cstdint>

#include <newui/newui.h>
#include <newui/action.h>
#include <newui/delegate.h>
#include <newui/geometry.h>
#include <newui/subview.h>

namespace newui {

    // The "basic Control" half of this toolkit's Control/Controller split
    // (see controllers.h's class comment): a SubView that represents
    // something the user interacts with (a button) or that displays live
    // status (a progress bar), and that may itself host other SubViews -
    // but that doesn't own or need any real data behind it. A Control
    // that *does* need real data (a future ListView/TreeView) is expected
    // to own a Controller as a member, not become one - see controllers.h.
    //
    // Not meant to be instantiated directly (constructor is protected) -
    // a subclassing point, like UIKit's UIControl, for Button/Progress/
    // EditControl/TextControl below and future controls.
    class Control : public SubView {
    public:
        enum StateFlags {
            Disabled    = 0x0001,
            HighLighted = 0x0002,
            Selected    = 0x0004,
            Focused     = 0x0008,
        };

        class State {
            public:
                void setEnabled(bool v) { setDisabled(!v); }

                void setDisabled(bool v) {
                    state_ = v ? state_ | StateFlags::Disabled : state_ & ~StateFlags::Disabled;
                }

                bool isEnabled() const { return (state_ & StateFlags::Disabled) == 0; }

                operator std::uint32_t () const { return state_; }
                State& operator=(const std::uint32_t& rhs) { state_ = rhs; return *this; }
            private:
            std::uint32_t   state_ = 0;
        };

        typedef Delegate<Control> StateChangedDelegate;

        // Fired on a "press, then release while still over this Control's
        // bounds" gesture - this toolkit's equivalent of UIControl's
        // target-action .touchUpInside, built on top of View's own raw
        // onMouseDown/onMouseUp (see Control::Control()) rather than a
        // separate dispatch mechanism, since Delegate already covers what
        // UIControl's addTarget:action:for: does (and more - multicast,
        // lambdas, member functions). Does not fire while disabled() -
        // see setEnabled().
        typedef Delegate<Control> ClickDelegate;

        virtual ~Control() {}

        StateChangedDelegate onStateChanged;
        ClickDelegate onClick;

        // Disabling a Control disables every Control inside it too (isEnabled() is false while any ancestor Control is
        // disabled); enabling it restores each child to its own setting.
        void setEnabled(bool v) {
            state_.setEnabled(v);
            enabledChanged();
            for (SubView* child : childViews()) {
                notifyEnabled(*child);
            }
        }

        bool isEnabled() const { return state_.isEnabled() && !insideDisabledControl(); }

        // A disabled Control is never a valid focus target - by mouse click or by Tab - even if acceptsFocus() is true.
        bool canBecomeFocused() const override { return View::canBecomeFocused() && isEnabled(); }


        // Non-owning - see Action's own class comment. Setting this does
        // not by itself wire this Control's onClick to action's
        // perform(), nor register action with a RunLoop for hotkey
        // dispatch (see MenuItem::setAction(), which does register) -
        // it's just storage a caller can use to keep a Control and the
        // command it triggers associated with each other.
        void setAction(Action* action) { action_ = action; }

        Action* action() { return action_; }
        const Action* action() const { return action_; }

        // The Control Return clicks when nothing in the window handles the key itself, and the one Escape
        // clicks (WPF's IsDefault/IsCancel, AppKit's defaultButtonCell): see UIInputManager::routeDialogKeyDown().
        // The first visible, enabled one in the tree wins.
        bool isDefaultControl() const { return defaultControl_; }
        void setDefaultControl(bool value) {
            if (defaultControl_ != value) {
                defaultControl_ = value;
                defaultControlChanged();
            }
        }
        bool isCancelControl() const { return cancelControl_; }
        void setCancelControl(bool value) { cancelControl_ = value; }

        // Whether this key, while this Control has focus, clicks it (a push button: Return and Space).
        virtual bool activatedByKey(std::uint32_t /*VKeyCode*/) const { return false; }

        // Fires onClick() as a completed click would; nothing while disabled.
        void click() {
            if (isEnabled()) {
                onClick(*this);
            }
        }

    protected:
        Control();

        // isDefaultControl() just changed: a control that draws the difference (Button) updates its look.
        virtual void defaultControlChanged() {}

    protected:
        // Whether a press with this onMouseDown mask is one that clicks: the left button's (or no button named), so a right
        // press is free to open a menu.
        static bool isClickPress(std::uint32_t btnMask);

    private:
        // This Control (or an ancestor) was enabled or disabled: a disabled one gives up focus and abandons a pending click.
        void enabledChanged();
        static void notifyEnabled(View& view);
        bool insideDisabledControl() const;
        void releaseFocus();
        State state_;
        bool tracking_ = false;
        bool defaultControl_ = false;
        bool cancelControl_ = false;
        Action* action_ = nullptr;

        SyncReturn handleTrackingMouseDown(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
        SyncReturn handleTrackingMouseUp(View& sender, const Point& pt, std::uint32_t btnMask, std::uint32_t keyMask);
    };

}
