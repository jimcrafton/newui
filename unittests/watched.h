#pragma once

#include "newui/component.h"

// Test helper: a pointer to a component that the component clears as it goes (onFreeing), so a test can see that it was freed.
template<typename T>
class Watched {
public:
    Watched() = default;
    Watched(T* target) { reset(target); }
    Watched(const Watched& other) { reset(other.target_); }
    Watched& operator=(const Watched& other) {
        reset(other.target_);
        return *this;
    }
    Watched& operator=(T* target) {
        reset(target);
        return *this;
    }
    ~Watched() { reset(nullptr); }

    void reset(T* target = nullptr) {
        if (target == target_) {
            return;
        }
        if (target_ != nullptr) {
            static_cast<newui::Component*>(target_)->onFreeing().remove(going_);
            going_ = newui::Connection();
        }
        target_ = target;
        if (target_ != nullptr) {
            going_ = static_cast<newui::Component*>(target_)->onFreeing().add([this](newui::Component&) {
                target_ = nullptr;
                going_ = newui::Connection();
                return newui::SyncReturn(newui::SyncReturn::Ignored);
            });
        }
    }

    T* get() const { return target_; }
    T* operator->() const { return target_; }
    T& operator*() const { return *target_; }
    explicit operator bool() const { return target_ != nullptr; }

private:
    T* target_ = nullptr;
    newui::Connection going_;
};
