#pragma once

#include "newui/keyboard_constants.h"

#include <cstdint>
#include <string>
#include <unordered_map>
#include <vector>

namespace newui {

class Action;

// Name-based, open-ended id for "where a key binding applies" (canvas,
// textInput, ...), minted from a string like CommandId (command.h) with no
// central registration. Identity is the hash alone.
//@reflect ignore=true
class ActionContext {
public:
    ActionContext() : ActionContext("global") {}
    ActionContext(std::string name)
        : name_(std::move(name)), hash_(fnv1a(name_)) {
    }

    bool operator==(const ActionContext& other) const { return hash_ == other.hash_; }
    bool operator!=(const ActionContext& other) const { return hash_ != other.hash_; }

    std::uint64_t hash() const { return hash_; }
    const std::string& toString() const { return name_; }

    static const ActionContext& global() {
        static const ActionContext ctx("global");
        return ctx;
    }

private:
    static std::uint64_t fnv1a(const std::string& s) {
        std::uint64_t h = 14695981039346656037ull;
        for (unsigned char ch : s) {
            h ^= static_cast<std::uint64_t>(ch);
            h *= 1099511628211ull;
        }
        return h;
    }

    std::string name_;
    std::uint64_t hash_;
};

// One key an Action answers to, and where. A key is a key combination (a key with its modifiers, pressed together), or a key sequence:
// two key combinations pressed one after the other (Ctrl+K, then Ctrl+C). secondKey is vkUndefined for a key combination.
//@reflect ignore=true
struct ActionBinding {
    ActionContext context;
    VirtualKeyCode key = vkUndefined;
    std::uint32_t mask = kmUndefined;
    VirtualKeyCode secondKey = vkUndefined;
    std::uint32_t secondMask = kmUndefined;

    bool isSequence() const { return secondKey != vkUndefined; }

    bool operator==(const ActionBinding& other) const {
        return context == other.context && key == other.key && mask == other.mask && secondKey == other.secondKey && secondMask == other.secondMask;
    }
};

// Parent links between contexts (trace -> canvas -> global). A context with
// no recorded parent sits directly under global; global has none.
//@reflect ignore=true
class ActionContextTree {
public:
    void setParent(const ActionContext& child, const ActionContext& parent);

    // Global's parent is global itself.
    ActionContext parent(const ActionContext& context) const;

    // global = 0, a direct child of global = 1, ...
    int depth(const ActionContext& context) const;

    // True when ancestor is context itself or one of its ancestors.
    bool inherits(const ActionContext& context, const ActionContext& ancestor) const;

    // Two contexts can be active at the same time exactly when one inherits
    // the other, which is when two bindings of the same key clash.
    bool overlaps(const ActionContext& a, const ActionContext& b) const;

private:
    std::unordered_map<std::uint64_t, ActionContext> parents_;
};

// The context-aware lookup UIInputManager::routeHotkeyDown() uses for a keystroke.
//@reflect ignore=true
class ActionMatcher {
public:
    // Among the actions with a binding for key/mask whose context is active
    // (equal to or an ancestor of one of activeContexts), returns the one
    // bound in the deepest context; the first registered wins a tie. An
    // empty activeContexts means just global. Enabled state is not checked.
    // Key sequence bindings are ignored here; see findSequence.
    static Action* find(const std::vector<Action*>& actions,
                        std::uint32_t key,
                        std::uint32_t mask,
                        const ActionContextTree& tree,
                        const std::vector<ActionContext>& activeContexts);

    // The action whose active key sequence binding is first then second (deepest context wins, first registered on a tie).
    static Action* findSequence(const std::vector<Action*>& actions,
                             std::uint32_t firstKey,
                             std::uint32_t firstMask,
                             std::uint32_t secondKey,
                             std::uint32_t secondMask,
                             const ActionContextTree& tree,
                             const std::vector<ActionContext>& activeContexts);

    // True when an active key sequence binding begins with this key, so the key should wait for the second one.
    static bool startsSequence(const std::vector<Action*>& actions,
                            std::uint32_t key,
                            std::uint32_t mask,
                            const ActionContextTree& tree,
                            const std::vector<ActionContext>& activeContexts);
};

}
