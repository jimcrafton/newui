#pragma once


#include <newui/actioncontext.h>
#include <newui/delegate.h>
#include <newui/subview.h>

#include <cstdint>
#include <mutex>
#include <vector>

namespace newui {

    class Action;
    class RootView;
    class View;

    // Which way Tab/Shift+Tab should move focus - see UIInputManager::moveFocus().
    enum class FocusNavigationDirection {
        Next,
        Previous
    };

    // Which way an arrow key should spatially jump focus - see
    // UIInputManager::moveFocusSpatially(). Deliberately distinct from
    // FocusNavigationDirection above: that one is about *reading order*
    // (Tab's Next/Previous through a 1-D sequence), this one is about
    // real on-screen geometry in all four directions.
    enum class SpatialDirection {
        Up,
        Down,
        Left,
        Right
    };

    // An invisible SubView that redirects Tab/Shift+Tab through to a
    // different real View - this toolkit's answer to "put this specific
    // View next in Tab order without renumbering everything else",
    // modeled on UIKit's own UIFocusGuide rather than a numeric priority
    // field (the web/Win32 tabindex idea considered and rejected here -
    // a plain int silently drifts out of sync as a layout changes, the
    // exact failure mode a position-anchored placeholder avoids: this
    // guide's *position* in the tree/layout is itself the only thing
    // that determines where the redirect fires from, so moving real
    // content around it can't desync anything the way renumbering a
    // dozen tabOrder values by hand could).
    //
    // Usage: construct one, addChild() it wherever in the tree the
    // desired jump point falls in reading order (its parent's own
    // geometric position is what places it in the Tab sequence - see
    // setBounds() below), then setRedirectTarget() to the real View that
    // should actually receive focus when UIInputManager::moveFocus()
    // (uiinputmanager.h) reaches it. Never itself becomes RootView::
    // focusedSubView() - moveFocus()/UIInputManager::resolveClickFocusTarget()
    // both resolve straight through it (and, in a chain, through however
    // many further guides it points at) to the first real SubView they
    // find; a redirectTarget() left null, or a cyclic chain of guides,
    // makes reaching this guide a no-op rather than getting stuck on it
    // or crashing.
    //
    // setBounds() only ever keeps the position you pass it, forcing the
    // size to (0,0) regardless of what's given - a real footprint would
    // make this guide hit-testable (View::hitTestChildren()) and able to
    // steal real mouse clicks meant for whatever it's sitting near, which
    // UIKit's own UIFocusGuide never does either (it participates in the
    // focus engine only, never in touch hit-testing). Only position
    // matters for sorting into the reading-order candidate list
    // (UIInputManager::moveFocus() only ever reads accumulatedOffset(),
    // never size, for that).
    //
    // Purely a code-time construct today, not .newui-persistable -
    // redirectTarget() is a plain non-owning View* into elsewhere in the
    // same tree (a forward reference, not a back-reference like View::
    // parent()/rootView()), and this codebase has no established pattern
    // yet for persisting a cross-reference like that (see RootView::
    // hoveredSubView()'s own doc comment, rootview.h, for the reflectgen
    // double-serialization trap a raw structural pointer property would
    // hit here too). Wire it up programmatically instead - e.g. right
    // after building the two real Views it connects.
    //@reflect ignore=true
    class FocusGuide : public SubView {
    public:
        // setVisible(true) - not "this is drawn", "this participates in
        // the tree at all": SubView (like every View) defaults to
        // isVisible() == false, and gatherFocusableInScope()
        // (uiinputmanager.cpp) prunes invisible nodes before ever
        // checking canBecomeFocused() - so a guide the caller forgot to
        // setVisible(true) on would silently never be gathered as a
        // candidate in the first place, well before redirectTarget() ever
        // got a chance to matter. Same "the caller shouldn't have to
        // remember this" reasoning every concrete Control already applies
        // to itself in its own constructor (Button::Button(), e.g.).
        FocusGuide() {
            setVisible(true);
            setAcceptsFocus(true);
        }

        void setBounds(const Rect& bounds) override {
            SubView::setBounds(Rect(bounds.pos(), Size(0.0f, 0.0f)));
        }

        View* redirectTarget() const {
            return redirectTarget_;
        }

        ~FocusGuide() override {
            targetGoing_.disconnect();
        }

        // Non-owning: whoever built the tree keeps owning the real target.
        // Reads as null once the target is destroyed (its onFreeing()).
        void setRedirectTarget(View* target) {
            targetGoing_.disconnect();
            redirectTarget_ = target;
            if (target != nullptr) {
                targetGoing_ = target->onFreeing().add([this](Component&) {
                    redirectTarget_ = nullptr;
                    return SyncReturn::Handled;
                });
            }
        }

    private:
        View* redirectTarget_ = nullptr;
        Connection targetGoing_;
    };

    // What UIInputManager moves, reads, hides and shows the mouse pointer through. The default is the system's
    // (uiinputmanager_platform.h); a test installs its own (setPointerDevice) so it does not move the pointer the person at the
    // machine and other running programs share.
    //@reflect ignore=true
    class PointerDevice {
    public:
        virtual ~PointerDevice() = default;
        virtual Point position() const = 0;
        virtual bool setPosition(const Point& screen) = 0;
        virtual void setVisible(bool visible) = 0;
    };

    // The process's mouse and keyboard handling that does not belong on any single View: which View a click focuses
    // (resolveClickFocusTarget()), where Tab, the arrow keys, Return and Escape move or act (moveFocus(),
    // routeArrowKeyDown(), routeDialogKeyDown()), and the hotkeys: the registered Actions, the contexts their bindings
    // apply in, and key sequences (routeHotkeyDown()).
    //
    // Focus itself stays with each RootView (focusedSubView()), since a process has several at once (the main window,
    // a dialog, a popup): the focus methods take the RootView they act on. The hotkey state is the process's, and a
    // mutex guards it, so Actions can be registered from any thread; routeHotkeyDown() runs a matched Action, and fires
    // onWaitingForSecondKey, on the thread whose message pump got the key, without the lock held. Every key comes
    // with the window it was sent to, so an app with several windows scopes its Actions and answers activeContexts per
    // window, and a key sequence started in one window is never completed in another.
    //
    // Call sites: RootView::mouseDown()/mouseDblClick() and RootView::keyEvent() (rootview.cpp), and RunLoop::run()'s
    // WM_KEYDOWN/WM_SYSKEYDOWN case (runloop.cpp) for the hotkeys.
    class UIInputManager {
    public:
        static UIInputManager& instance();

        // Starting at hitView (whatever View::hitTestChildren() found
        // under the mouse - nullptr for a click on empty space, or on a
        // View whose whole subtree is design-time - see
        // RootView::resolveInteractiveHit()), walks up parent() looking
        // for the nearest View that actually wants keyboard focus
        // (canBecomeFocused(), which is gated on acceptsFocus() - view.h)
        // - the same "clicking a Button's own drawn label still focuses
        // the Button" reasoning a real toolkit's hit-testing needs,
        // since the exact pixel-perfect leaf hit isn't necessarily the
        // right thing to focus. Returns nullptr if nothing in the chain
        // qualifies - clicking empty space, or a plain non-focusable
        // SubView with no focusable ancestor either, clears focus rather
        // than leaving it wherever it happened to be. If the walk lands on
        // a FocusGuide (above - vanishingly unlikely given its forced
        // (0,0) size makes it unhittable on its own, but not impossible if
        // something real were nested inside one), resolves straight
        // through its redirectTarget() chain the same way moveFocus()
        // does, rather than ever returning the guide itself.
        SubView* resolveClickFocusTarget(SubView* hitView) const;

        // Moves root's focusedSubView() to the next (direction Next) or
        // previous (direction Previous) focusable SubView in reading
        // order - top-to-bottom, then left-to-right within a 5px-
        // tolerance row (see the sort in uiinputmanager.cpp). Wraps around
        // at either end; a no-op if there's no focusable SubView to move
        // to. If root's own focusedSubView() isn't itself a focusable
        // candidate right now (nothing focused yet, or a focus veto has
        // otherwise left something odd in place), starts from the first
        // (direction Next) or last (direction Previous) candidate rather
        // than treating that as an error.
        //
        // Scoped, not always root's whole tree: walks up from
        // focusedSubView() looking for the nearest ancestor with
        // isFocusScope() true (View::, view.h) and, if one exists, cycles
        // only among candidates inside *that* subtree - the "Scoped
        // Geometric Hierarchy" a properties panel/inspector/timeline needs
        // so Tab can't leak out of it into unrelated parts of the same
        // window. A nested scope found while gathering candidates becomes
        // a single opaque stop in its parent scope's own cycle (its own
        // descendants aren't mixed in) rather than being recursed into -
        // but only if it can itself become focused (canBecomeFocused()):
        // an isFocusScope() View that never opted into acceptsFocus() too
        // has no way to actually receive that stop's focus (setFocusedSubView()
        // just no-ops against a non-focusable target), so treating it as a
        // reachable stop would make Tab appear to do nothing - its
        // descendants stay reachable by a mouse click instead, same as
        // any other unscoped container.
        //
        // Whatever candidate this lands on - the computed "next"/
        // "previous" entry, or the fallback first/last one - is resolved
        // through FocusGuide::redirectTarget() (above) before actually
        // being focused, exactly like resolveClickFocusTarget() does. A
        // guide with no redirectTarget() set, or a cyclic chain of them,
        // makes landing on it a no-op (focus stays exactly where it was)
        // rather than ever focusing the guide itself or crashing.
        void moveFocus(RootView& root, FocusNavigationDirection direction) const;

        // Arrow-key equivalent of moveFocus() above, called directly by
        // RootView::keyEvent() for VKeyCode in {vkUpArrow, vkDownArrow,
        // vkLeftArrow, vkRightArrow} on keKeyDown - same shape as Tab's
        // own handling there, just dispatch-then-fallback instead of
        // intercept-first: unlike Tab (always swallowed before it ever
        // reaches a View's own onKeyDown), an arrow key must always be
        // offered to root's focusedSubView() first - a ListView moving
        // its selection, a Slider changing its value, DropDownList's
        // popup navigation, ... - and only falls back to a spatial jump
        // if that View's onKeyDown doesn't handle it. This keeps
        // RootView::keyEvent itself a thin "detect the key, hand off to
        // UIInputManager" dispatcher for both, rather than splitting
        // "who owns focusedSubView_ dispatch" one way for Tab and another
        // for arrows - focusedSubView_ itself stays owned by RootView
        // throughout (read here only via its own public focusedSubView()
        // accessor, same as every other method in this class), so this
        // doesn't need RootView::keyEvent to also separately dispatch
        // onKeyDown to it beforehand the way the plain (non-arrow) key
        // path still does for every other key.
        //
        // A no-op if root's focusedSubView() is nullptr. Returns true if
        // the key was consumed locally (the focused View's own onKeyDown
        // handled it) or by a resulting spatial jump; false if neither
        // did anything - RootView::keyEvent doesn't currently need this,
        // but it's cheap to report and mirrors moveFocusSpatially()'s own
        // "did anything actually happen" return below.
        bool routeArrowKeyDown(RootView& root, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) const;

        // The actual spatial-jump policy routeArrowKeyDown() above falls
        // back to once it finds root's focusedSubView() didn't handle the
        // arrow key itself - a ListView/TreeView reporting that because
        // Up/Down already clamped at its own first/last row (nothing left
        // for it to do internally), but equally any other focused View
        // that simply never hooks arrow keys at all (a Button, Toggle,
        // Label, ...): a control that already consumes arrow keys for its
        // own purpose (Slider, DropDownList, ...) always reports Handled
        // and this never runs for it, so behavior for those is unchanged
        // either way - see routeArrowKeyDown()'s own doc comment for why
        // that generalization (not just ListView/TreeView) is the right
        // shape here, not scope creep. Adapted from the docx/plan.md's
        // own ArrowResult::BoundaryReached design (see
        // uiinputmanager-plan.md's HandleArrowKeyPressed) - real
        // accumulatedOffset()-based geometry here instead of a
        // GetGlobalBounds() RECT, and FocusGuide-aware/scope-respecting
        // candidate gathering reused straight from moveFocus() instead of
        // a flat GatherAllFocusableViews(). Exposed as its own public
        // method (rather than folded entirely into routeArrowKeyDown())
        // since the geometric jump itself is a reusable piece of policy
        // in its own right - e.g. a future explicit "jump focus" command
        // wired to something other than a raw arrow keystroke.
        //
        // Searches every focusable candidate in root's currently active
        // focus scope (same scope-trapping moveFocus() itself respects -
        // an arrow jump escaping a properties-panel/inspector container
        // would be exactly as surprising as Tab doing it), filters out
        // anything that isn't actually positioned in direction relative
        // to the current View's own edge (not just "happens to be
        // closer" - a candidate to the upper-left is never a valid
        // Down-jump target no matter how close), and moves focus to
        // whichever of those remaining candidates has the nearest
        // center-to-center distance. A no-op (returns false) if nothing
        // qualifies - root's focusedSubView() is nullptr, no other
        // candidate exists, or nothing lies in the requested direction at
        // all. Returns true if focus actually moved.
        bool moveFocusSpatially(RootView& root, SpatialDirection direction) const;

        // Return and Escape on key-down, called by RootView::keyEvent(). A focused Control that activatedByKey() is clicked by
        // Return or Space. Otherwise the key goes to root's focusedSubView() first, and only if that did not
        // handle it does Return click the first visible, enabled default Control in root and Escape the
        // first cancel Control (Control::isDefaultControl()/isCancelControl()). Returns whether the key was
        // consumed; Alt/Ctrl combinations are never touched. A click may close root's window, so the
        // caller must not touch root afterwards.
        bool routeDialogKeyDown(RootView& root, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) const;

        // Hotkeys. A registered Action's bindings (Action::bindings()) are matched against every key-down RunLoop::run()
        // takes, before any view sees it. An Action with a scope matches only keys sent to the scope's window (see
        // inWindowOf), so two windows of one app keep their hotkeys apart; one without a scope matches keys sent anywhere.
        // Not owned: whoever owns the Action (and the scope) unregisters it before it goes. Registering again changes the
        // scope; unregistering one that is not registered (or nullptr) does nothing.
        void registerAction(Action* action, const View* scope = nullptr);
        void unregisterAction(Action* action);
        bool isRegistered(const Action* action) const;

        // True when target (the view a key was sent to) is in scope's window: the same top-level window, or a window it
        // owns (a floating panel, a popup). False for a null target or a view in no window.
        static bool inWindowOf(const View* target, const View& scope);

        // The context hierarchy (trace -> canvas -> global) the bindings are matched in; a copy of it.
        ActionContextTree contexts() const;
        void setContextParent(const ActionContext& child, const ActionContext& parent);

        // Asked on every key-down, with the view the key was sent to (null when it went to no newui window), for the
        // contexts that are active there now (the most specific ones; their ancestors count too). A listener answers
        // (returns Handled) only for its own window (inWindowOf) and ignores the others; with no answer, only global
        // bindings match.
        Delegate<UIInputManager, const View*, std::vector<ActionContext>&> activeContexts;
        // The first key of a key sequence was taken (waiting true, with that key and its mask), or the wait for the
        // second key ended (waiting false); an app shows "Ctrl+K, ..." while it waits.
        Delegate<UIInputManager, bool, std::uint32_t, std::uint32_t> onWaitingForSecondKey;
        // Asked on every key-down before the bindings are matched (not while a key sequence waits for its second key),
        // with the view the key was sent to, its mask and its key. A listener that sets claimed to true keeps the key from
        // the hotkeys: routeHotkeyDown returns false and the key goes on to the views as an ordinary key. A listener
        // answers (returns Handled) only for its own window (inWindowOf). Called with syncCallFirst.
        Delegate<UIInputManager, const View*, std::uint32_t, std::uint32_t, bool&> keyClaimed;

        // One key-down sent to target (the root view of the window that got it; null for none; keyMask: kmShift/kmCtrl/
        // kmAlt). A key claimed through keyClaimed is not matched and false is returned. Otherwise runs the Action bound
        // to it in the active contexts, starts a key sequence, or ends the wait for a second key; true when the key was
        // used and must go no further. While waiting, every key but a lone modifier ends the
        // wait and is used, whether or not it completed a sequence (so Escape cancels); a key sent to another top-level
        // window ends the wait and is then routed as usual. A key combination binding that matches wins over a key
        // sequence that starts with it.
        bool routeHotkeyDown(const View* target, std::uint32_t keyMask, std::uint32_t VKeyCode);
        // A key sequence's first key was taken and the second has not come yet.
        bool waitingForSecondKey() const;

        // The mouse pointer. hidePointer and showPointer are balanced here: the system counts hides (ShowCursor on Windows,
        // NSCursor on the Mac), so a second hide is a no-op and a show without a hide does nothing, and one showPointer always
        // brings it back. Call them on the UI thread (on Windows the count is per thread).
        void hidePointer();
        void showPointer();
        bool pointerHidden() const { return pointerHidden_; }
        // Where the pointer is, in screen pixels; (0, 0) when Windows cannot say.
        Point pointerScreenPosition() const;
        // Moves the pointer to a point in screen pixels; false when Windows refused (another desktop, a locked session).
        bool setPointerScreenPosition(const Point& screen);
        // Where the pointer calls above go: `device`, or Windows when null. The caller owns the device and puts null back before
        // freeing it. A pointer hidden through one device is shown on it before the switch, and hidden on the new one.
        void setPointerDevice(PointerDevice* device);
        PointerDevice* pointerDevice() const { return pointerDevice_; }

    private:
        UIInputManager() = default;
        UIInputManager(const UIInputManager&) = delete;
        UIInputManager& operator=(const UIInputManager&) = delete;

        struct RegisteredAction {
            Action* action = nullptr;
            const View* scope = nullptr;
        };

        mutable std::mutex hotkeyMutex_;
        std::vector<RegisteredAction> actions_;
        ActionContextTree contexts_;
        bool waitingForSecondKey_ = false;
        std::uint32_t firstKey_ = 0;
        std::uint32_t firstMask_ = 0;
        NativeWindowHandle firstWindow_ = nullptr;   // the top-level window the first key was sent to
        bool pointerHidden_ = false;
        PointerDevice* pointerDevice_ = nullptr;
    };

}
