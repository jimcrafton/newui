#pragma once

#include "newui/component.h"

#include <cassert>
#include <functional>
#include <memory>
#include <type_traits>
#include <utility>

namespace newui {

    template<typename Signature>
    class Callback;

    // One listener that gives a value back - what a Delegate cannot do. It is installed on behalf of a component and is
    // cleared as that component starts being freed or destroyed (through its onFreeing()), so nobody has to clear it by hand.
    //
    //   Callback<std::string(int)> describe;
    //   describe.set(*this, [this](int row) { return rowText(row); });
    //   std::string text = describe.call("-", 3);   // "-" when unset
    template<typename R, typename... Args>
    class Callback<R(Args...)> {
    public:
        Callback() = default;
        // A copy has the same owner and function, and is cleared with it on its own.
        Callback(const Callback& other) {
            copyFrom(other);
        }
        Callback& operator=(const Callback& other) {
            if (this != &other) {
                copyFrom(other);
            }
            return *this;
        }

        ~Callback() {
            clear();
        }

        // Installs fn, replacing any earlier one. An empty fn, or an owner that is already being torn down, leaves it unset.
        void set(Component& owner, std::function<R(Args...)> fn) {
            clear();
            if (!fn || owner.hasComponentState(ComponentState::TornDown)) {
                return;
            }
            owner_ = &owner;
            ownerGoing_ = owner.onFreeing().add([this](Component&) {
                owner_ = nullptr;
                ownerGoing_ = Connection();
                fn_.reset();
                return SyncReturn(SyncReturn::Ignored);
            });
            fn_ = std::make_shared<const std::function<R(Args...)>>(std::move(fn));
        }

        void clear() {
            if (owner_ != nullptr) {
                owner_->onFreeing().remove(ownerGoing_);
                owner_ = nullptr;
                ownerGoing_ = Connection();
            }
            fn_.reset();
        }

        explicit operator bool() const {
            return fn_ != nullptr;
        }

        // For a callback known to be set: calling an unset one is a mistake. It asserts in debug builds, then returns R()
        // or, for a result with no default, throws std::bad_function_call.
        R operator()(Args... args) const {
            if (fn_) {
                // Held for the call: fn may set or clear this very callback.
                const auto held = fn_;
                return (*held)(std::forward<Args>(args)...);
            }
            assert(false && "calling an unset newui::Callback");
            if constexpr (std::is_void<R>::value) {
                return;
            } else if constexpr (std::is_default_constructible<R>::value) {
                return R();
            } else {
                throw std::bad_function_call();
            }
        }

        // The result, or fallback when unset. (Not for a callback returning void.)
        template<typename Fallback>
        R call(Fallback&& fallback, Args... args) const {
            if (fn_) {
                const auto held = fn_;
                return (*held)(std::forward<Args>(args)...);
            }
            return std::forward<Fallback>(fallback);
        }

    private:
        void copyFrom(const Callback& other) {
            if (other.owner_ != nullptr && other.fn_) {
                set(*other.owner_, *other.fn_);
            } else {
                clear();
            }
        }

        Component* owner_ = nullptr;
        Connection ownerGoing_;
        std::shared_ptr<const std::function<R(Args...)>> fn_;
    };

}
