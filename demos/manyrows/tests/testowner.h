#pragma once

#include "newui/component.h"

#include <utility>

// What owns a test's components: declare one first in the test, make each component with make<T>(), and everything is
// freed, last made first, when the owner goes out of scope (an ASSERT that returns early included).
//
//     TestOwner owner;
//     auto& model = *owner.make<ManyRowsModel>();
// @reflect ignore=true
class TestOwner {
public:
    TestOwner() : owner_(new newui::Component()) {}
    ~TestOwner() { owner_->free(); }
    TestOwner(const TestOwner&) = delete;
    TestOwner& operator=(const TestOwner&) = delete;

    template<typename T, typename... A>
    T* make(A&&... args) {
        return owner_->createOwned<T>(std::forward<A>(args)...);
    }

    newui::Component& component() { return *owner_; }

private:
    newui::Component* owner_;
};
