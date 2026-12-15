#include "newui/uiinputmanager.h"
#include "newui/action.h"
#include "newui/controls.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <algorithm>
#include <cmath>
#include <limits>
#include <vector>

namespace {

    // Recurses node and every visible descendant, collecting whichever
    // ones actually want keyboard focus - mirrors
    // RootView::notifySubViewRemoved()'s isWithinSubtree() walk shape
    // (rootview.cpp), just downward instead of up. Doesn't recurse into
    // an invisible node's children at all, rather than checking each
    // candidate's own ancestor chain for visibility individually - an
    // invisible container's children are never real tab stops regardless
    // of their own isVisible(), and pruning the walk here gets that for
    // free.
    //
    // A focus scope (View::isFocusScope(), view.h) is never recursed
    // into - it's added as a single opaque stop instead (and only if it
    // can actually receive that stop's focus itself - see moveFocus()'s
    // own doc comment, uiinputmanager.h, for why a non-focusable scope is
    // skipped here rather than added as a dead stop). Its own descendants
    // only ever join a *different* candidate list - the one gathered once
    // something inside it is the active scope (findActiveScope() below).
    void gatherFocusableInScope(newui::SubView* node, std::vector<newui::SubView*>& out) {
        if (node == nullptr || !node->isVisible()) {
            return;
        }
        if (node->isFocusScope()) {
            if (node->canBecomeFocused()) {
                out.push_back(node);
            }
            return;
        }
        if (node->canBecomeFocused()) {
            out.push_back(node);
        }
        for (newui::SubView* child : node->childViews()) {
            gatherFocusableInScope(child, out);
        }
    }

    // Walks up from current (current itself included) looking for the
    // nearest View flagged as a focus scope - nullptr means "no scope
    // applies", i.e. the whole RootView tree is the (unscoped) candidate
    // pool, same as before focus scopes existed. Same parent()-walk-with-
    // a-cast shape as UIInputManager::resolveClickFocusTarget() - stops
    // naturally once it reaches the RootView itself.
    newui::SubView* findActiveScope(newui::SubView* current) {
        for (newui::SubView* runner = current; runner != nullptr; runner = dynamic_cast<newui::SubView*>(runner->parent())) {
            if (runner->isFocusScope()) {
                return runner;
            }
        }
        return nullptr;
    }

    // Follows a chain of FocusGuide::redirectTarget()s (uiinputmanager.h)
    // until it reaches a real, non-guide SubView - the "never actually
    // focus the guide itself" contract both UIInputManager::moveFocus()
    // and ::resolveClickFocusTarget() rely on this for. target itself may
    // already be a real (non-guide) SubView, in which case this returns
    // it unchanged immediately. Returns nullptr for a guide whose chain
    // never reaches a real SubView - an unset redirectTarget(), one
    // pointing at something that isn't even a SubView, or a cycle among
    // several guides (guarded via visited, so a misconfigured cycle can
    // never spin this loop forever) - callers treat that the same as "no
    // candidate to focus", a safe no-op rather than a crash or a stuck
    // guide.
    newui::SubView* resolveFocusRedirect(newui::SubView* target) {
        std::vector<newui::FocusGuide*> visited;
        while (target != nullptr) {
            auto* guide = dynamic_cast<newui::FocusGuide*>(target);
            if (guide == nullptr) {
                return target;
            }
            if (std::find(visited.begin(), visited.end(), guide) != visited.end()) {
                return nullptr;
            }
            visited.push_back(guide);
            target = dynamic_cast<newui::SubView*>(guide->redirectTarget());
        }
        return nullptr;
    }

}

namespace newui {

    UIInputManager& UIInputManager::instance() {
        static UIInputManager mgr;
        return mgr;
    }

    void UIInputManager::registerAction(Action* action, const View* scope) {
        if (action == nullptr) {
            return;
        }
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        for (RegisteredAction& registered : actions_) {
            if (registered.action == action) {
                registered.scope = scope;
                return;
            }
        }
        actions_.push_back(RegisteredAction{action, scope});
    }

    void UIInputManager::unregisterAction(Action* action) {
        if (action == nullptr) {
            return;
        }
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        actions_.erase(std::remove_if(actions_.begin(), actions_.end(),
                                      [action](const RegisteredAction& registered) { return registered.action == action; }),
                       actions_.end());
    }

    bool UIInputManager::isRegistered(const Action* action) const {
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        return std::any_of(actions_.begin(), actions_.end(),
                           [action](const RegisteredAction& registered) { return registered.action == action; });
    }

    namespace {
        // The top-level window a view is in; null for a view in no window.
        HWND topLevelOf(const View* view) {
            if (view == nullptr) {
                return nullptr;
            }
            const RootView* root = dynamic_cast<const RootView*>(view);
            if (root == nullptr) {
                root = view->rootView();
            }
            if (root == nullptr || root->windowHandle() == nullptr) {
                return nullptr;
            }
            HWND top = ::GetAncestor(root->windowHandle(), GA_ROOT);
            return top != nullptr ? top : root->windowHandle();
        }
    }

    bool UIInputManager::inWindowOf(const View* target, const View& scope) {
        const HWND scopeTop = topLevelOf(&scope);
        if (scopeTop == nullptr) {
            return false;
        }
        for (HWND top = topLevelOf(target); top != nullptr; top = ::GetWindow(top, GW_OWNER)) {
            if (top == scopeTop) {
                return true;
            }
        }
        return false;
    }

    ActionContextTree UIInputManager::contexts() const {
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        return contexts_;
    }

    void UIInputManager::setContextParent(const ActionContext& child, const ActionContext& parent) {
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        contexts_.setParent(child, parent);
    }

    bool UIInputManager::waitingForSecondKey() const {
        std::lock_guard<std::mutex> lock(hotkeyMutex_);
        return waitingForSecondKey_;
    }

    namespace {
        class WindowsPointer : public PointerDevice {
        public:
            Point position() const override {
                POINT pt{};
                if (::GetCursorPos(&pt) == FALSE) {
                    return Point(0.0f, 0.0f);
                }
                return Point(float(pt.x), float(pt.y));
            }
            bool setPosition(const Point& screen) override {
                return ::SetCursorPos(int(std::lround(screen.x)), int(std::lround(screen.y))) != FALSE;
            }
            void setVisible(bool visible) override {
                ::ShowCursor(visible ? TRUE : FALSE);
            }
        };

        PointerDevice& windowsPointer() {
            static WindowsPointer device;
            return device;
        }
    }

    void UIInputManager::setPointerDevice(PointerDevice* device) {
        if (device == pointerDevice_) {
            return;
        }
        const bool hidden = pointerHidden_;
        showPointer();
        pointerDevice_ = device;
        if (hidden) {
            hidePointer();
        }
    }

    void UIInputManager::hidePointer() {
        if (pointerHidden_) {
            return;
        }
        pointerHidden_ = true;
        (pointerDevice_ != nullptr ? *pointerDevice_ : windowsPointer()).setVisible(false);
    }

    void UIInputManager::showPointer() {
        if (!pointerHidden_) {
            return;
        }
        pointerHidden_ = false;
        (pointerDevice_ != nullptr ? *pointerDevice_ : windowsPointer()).setVisible(true);
    }

    Point UIInputManager::pointerScreenPosition() const {
        return (pointerDevice_ != nullptr ? *pointerDevice_ : windowsPointer()).position();
    }

    bool UIInputManager::setPointerScreenPosition(const Point& screen) {
        return (pointerDevice_ != nullptr ? *pointerDevice_ : windowsPointer()).setPosition(screen);
    }

    bool UIInputManager::routeHotkeyDown(const View* target, std::uint32_t keyMask, std::uint32_t VKeyCode) {
        if (!waitingForSecondKey()) {
            bool claimed = false;
            keyClaimed.syncCallFirst(*this, target, keyMask, VKeyCode, claimed);
            if (claimed) {
                return false;
            }
        }
        std::vector<ActionContext> active;
        activeContexts.syncCallFirst(*this, target, active);
        const bool modifierOnly = VKeyCode == vkCtrl || VKeyCode == vkShift || VKeyCode == vkAlt;
        const HWND top = topLevelOf(target);

        Action* toPerform = nullptr;
        bool used = false;
        bool waitStarted = false;
        bool waitEnded = false;
        std::uint32_t firstKey = 0;
        std::uint32_t firstMask = 0;
        std::uint32_t endedKey = 0;
        std::uint32_t endedMask = 0;
        {
            std::lock_guard<std::mutex> lock(hotkeyMutex_);
            std::vector<Action*> candidates;
            candidates.reserve(actions_.size());
            for (const RegisteredAction& registered : actions_) {
                if (registered.scope == nullptr || inWindowOf(target, *registered.scope)) {
                    candidates.push_back(registered.action);
                }
            }

            if (waitingForSecondKey_ && top != firstWindow_) {
                waitingForSecondKey_ = false;
                waitEnded = true;
                endedKey = firstKey_;
                endedMask = firstMask_;
            }
            if (waitingForSecondKey_) {
                used = true;
                if (!modifierOnly) {
                    waitingForSecondKey_ = false;
                    waitEnded = true;
                    endedKey = firstKey_;
                    endedMask = firstMask_;
                    toPerform = ActionMatcher::findSequence(candidates, firstKey_, firstMask_, VKeyCode, keyMask, contexts_, active);
                }
            } else if (Action* matched = ActionMatcher::find(candidates, VKeyCode, keyMask, contexts_, active)) {
                used = true;
                toPerform = matched;
            } else if (!modifierOnly && ActionMatcher::startsSequence(candidates, VKeyCode, keyMask, contexts_, active)) {
                used = true;
                waitingForSecondKey_ = true;
                firstKey_ = VKeyCode;
                firstMask_ = keyMask;
                firstWindow_ = top;
                waitStarted = true;
                firstKey = VKeyCode;
                firstMask = keyMask;
            }
        }
        if (waitEnded) {
            onWaitingForSecondKey(*this, false, endedKey, endedMask);
        }
        if (waitStarted) {
            onWaitingForSecondKey(*this, true, firstKey, firstMask);
        }
        if (toPerform != nullptr) {
            toPerform->perform();
        }
        return used;
    }

    SubView* UIInputManager::resolveClickFocusTarget(SubView* hitView) const {
        // Same parent()-walk-with-a-cast shape as
        // RootView::notifySubViewRemoved()'s isWithinSubtree() helper
        // (rootview.cpp) - naturally stops once the walk reaches the
        // RootView itself (View::parent() on a RootView is always
        // nullptr; dynamic_cast<SubView*> on it also fails, either way
        // ending the loop) without needing to special-case RootView here.
        for (SubView* v = hitView; v != nullptr; v = dynamic_cast<SubView*>(v->parent())) {
            if (v->canBecomeFocused()) {
                return resolveFocusRedirect(v);
            }
        }
        return nullptr;
    }

    void UIInputManager::moveFocus(RootView& root, FocusNavigationDirection direction) const {
        SubView* current = root.focusedSubView();
        SubView* activeScope = (current != nullptr) ? findActiveScope(current) : nullptr;

        std::vector<SubView*> candidates;
        if (activeScope != nullptr) {
            for (SubView* child : activeScope->childViews()) {
                gatherFocusableInScope(child, candidates);
            }
        } else {
            for (SubView* child : root.childViews()) {
                gatherFocusableInScope(child, candidates);
            }
        }
        if (candidates.empty()) {
            return;
        }

        // Reading order: top-to-bottom, then left-to-right within a row -
        // same 5px tolerance a real toolkit's tab order needs to treat two
        // controls whose tops are nearly, but not exactly, level (a Label
        // and its paired TextField, say) as being on the same row rather
        // than sorting purely on a pixel-perfect y coordinate. stable_sort,
        // not sort - two candidates at the exact same position (a
        // FocusGuide deliberately placed exactly where a real View already
        // sits, say) need a deterministic relative order (gather order),
        // not whatever an unstable sort happens to produce.
        std::stable_sort(candidates.begin(), candidates.end(), [&root](SubView* a, SubView* b) {
            Point posA = root.accumulatedOffset(a);
            Point posB = root.accumulatedOffset(b);
            if (std::abs(posA.y - posB.y) > 5.0f) {
                return posA.y < posB.y;
            }
            return posA.x < posB.x;
        });

        auto it = current != nullptr ? std::find(candidates.begin(), candidates.end(), current) : candidates.end();

        SubView* next = nullptr;
        if (it == candidates.end()) {
            next = (direction == FocusNavigationDirection::Previous) ? candidates.back() : candidates.front();
        } else {
            std::size_t idx = static_cast<std::size_t>(std::distance(candidates.begin(), it));
            if (direction == FocusNavigationDirection::Previous) {
                idx = (idx == 0) ? candidates.size() - 1 : idx - 1;
            } else {
                idx = (idx + 1) % candidates.size();
            }
            next = candidates[idx];
        }

        next = resolveFocusRedirect(next);
        if (next == nullptr) {
            return;
        }

        root.setFocusedSubView(next);
    }

    bool UIInputManager::routeArrowKeyDown(RootView& root, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) const {
        SubView* focused = root.focusedSubView();
        if (focused == nullptr) {
            return false;
        }

        SyncReturn result = focused->onKeyDown.syncCallFirst(*focused, keyMask, keyCharVal, repeatCount, VKeyCode);
        if (result.handled()) {
            return true;
        }

        SpatialDirection direction;
        switch (VKeyCode) {
            case vkUpArrow:    direction = SpatialDirection::Up;    break;
            case vkDownArrow:  direction = SpatialDirection::Down;  break;
            case vkLeftArrow:  direction = SpatialDirection::Left;  break;
            case vkRightArrow: direction = SpatialDirection::Right; break;
            default:
                // Not actually an arrow key - callers (RootView::keyEvent)
                // only ever pass one of the four above, but fail safe
                // (no jump) rather than reading an uninitialized
                // direction if that ever changes.
                return false;
        }
        return moveFocusSpatially(root, direction);
    }

    bool UIInputManager::routeDialogKeyDown(RootView& root, std::uint32_t keyMask, int keyCharVal, int repeatCount, std::uint32_t VKeyCode) const {
        if ((keyMask & (kmAlt | kmCtrl)) != 0) {
            return false;
        }
        const bool isReturn = VKeyCode == vkReturn;
        if (!isReturn && VKeyCode != vkEscape && VKeyCode != vkSpaceBar) {
            return false;
        }

        SubView* focused = root.focusedSubView();
        if (focused != nullptr) {
            if (auto* control = dynamic_cast<Control*>(focused); control != nullptr && control->activatedByKey(VKeyCode)) {
                control->click();
                return true;
            }
            if (focused->onKeyDown.syncCallFirst(*focused, keyMask, keyCharVal, repeatCount, VKeyCode).handled()) {
                return true;
            }
        }
        if (VKeyCode == vkSpaceBar) {
            return false;
        }

        Control* target = nullptr;
        const auto search = [&](auto&& self, SubView* node) -> void {
            if (target != nullptr || node == nullptr || !node->isVisible()) {
                return;
            }
            if (auto* control = dynamic_cast<Control*>(node);
                control != nullptr && control->isEnabled() && (isReturn ? control->isDefaultControl() : control->isCancelControl())) {
                target = control;
                return;
            }
            for (SubView* child : node->childViews()) {
                self(self, child);
            }
        };
        for (SubView* child : root.childViews()) {
            search(search, child);
        }
        if (target == nullptr) {
            return false;
        }
        target->click();
        return true;
    }

    bool UIInputManager::moveFocusSpatially(RootView& root, SpatialDirection direction) const {
        SubView* current = root.focusedSubView();
        if (current == nullptr) {
            return false;
        }

        SubView* activeScope = findActiveScope(current);
        std::vector<SubView*> candidates;
        if (activeScope != nullptr) {
            for (SubView* child : activeScope->childViews()) {
                gatherFocusableInScope(child, candidates);
            }
        } else {
            for (SubView* child : root.childViews()) {
                gatherFocusableInScope(child, candidates);
            }
        }

        Rect currentRect(root.accumulatedOffset(current), current->bounds().size());
        Point currentCenter(currentRect.left() + currentRect.width() * 0.5f, currentRect.top() + currentRect.height() * 0.5f);

        SubView* best = nullptr;
        float bestDistanceSq = std::numeric_limits<float>::max();
        for (SubView* candidate : candidates) {
            if (candidate == current) {
                continue;
            }

            Rect candidateRect(root.accumulatedOffset(candidate), candidate->bounds().size());

            // Must actually lie in the requested direction relative to
            // current's own edge, not just "happen to be closer" - same
            // edge-based filter uiinputmanager-plan.md's own
            // HandleArrowKeyPressed uses (there against GetGlobalBounds()
            // RECTs), just against real accumulatedOffset() geometry
            // here. A candidate straddling the edge (overlapping it) is
            // deliberately excluded too, same as the plan's own strict
            // less-than - it isn't unambiguously "in that direction" yet.
            switch (direction) {
                case SpatialDirection::Down:
                    if (candidateRect.top() < currentRect.bottom()) continue;
                    break;
                case SpatialDirection::Up:
                    if (candidateRect.bottom() > currentRect.top()) continue;
                    break;
                case SpatialDirection::Right:
                    if (candidateRect.left() < currentRect.right()) continue;
                    break;
                case SpatialDirection::Left:
                    if (candidateRect.right() > currentRect.left()) continue;
                    break;
            }

            Point candidateCenter(candidateRect.left() + candidateRect.width() * 0.5f, candidateRect.top() + candidateRect.height() * 0.5f);
            float dx = candidateCenter.x - currentCenter.x;
            float dy = candidateCenter.y - currentCenter.y;
            float distanceSq = dx * dx + dy * dy;
            if (distanceSq < bestDistanceSq) {
                bestDistanceSq = distanceSq;
                best = candidate;
            }
        }

        if (best == nullptr) {
            return false;
        }

        SubView* resolved = resolveFocusRedirect(best);
        if (resolved == nullptr) {
            return false;
        }

        root.setFocusedSubView(resolved);
        return true;
    }

}
