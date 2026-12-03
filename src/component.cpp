#include "newui/component.h"

#include <algorithm>
#include <cassert>

namespace newui {

    Component::~Component() {
        if (!hasComponentState(ComponentState::TornDown)) {
            setComponentState(ComponentState::TornDown, true);
            onFreeing_.syncCall(*this);
        }
        connections_.clear();
        detachFromOwner();
        setComponentState(ComponentState::Freeing, true);
        while (!components_.empty()) {
            Component* child = components_.back();
            if (child->isBeingFreed()) {
                components_.pop_back();
                child->owner_ = nullptr;
            } else {
                child->free();
            }
        }
    }

    Component* Component::findComponent(const std::string& name) const {
        for (Component* child : components_) {
            if (child->name_ == name) {
                return child;
            }
        }
        return nullptr;
    }

    void Component::addComponent(Component* child) {
        assert(child != nullptr && "addComponent(nullptr)");
        if (child == nullptr) {
            return;
        }
        for (const Component* above = this; above != nullptr; above = above->owner_) {
            assert(above != child && "a component cannot own itself or one of its owners");
            if (above == child) {
                return;
            }
        }
        const bool eitherGoing = isDestroying() || child->isDestroying() || isBeingFreed() || child->isBeingFreed();
        assert(!eitherGoing && "addComponent on a component that is being destroyed");
        if (eitherGoing) {
            return;
        }
        if (child->owner_ == this) {
            return;
        }
        if (child->owner_ != nullptr) {
            child->owner_->removeComponent(child);
        }
        components_.push_back(child);
        child->owner_ = this;
        notification(*child, Operation::Inserted);
    }

    void Component::removeComponent(Component* child) {
        if (child == nullptr || child->owner_ != this) {
            return;
        }
        assert(!isBeingFreed() && "removeComponent while the owner is freeing its components");
        if (isBeingFreed()) {
            return;
        }
        child->detachFromOwner();
    }

    void Component::detachFromOwner() {
        Component* const previous = owner_;
        if (previous == nullptr) {
            return;
        }
        std::vector<Component*>& theirs = previous->components_;
        theirs.erase(std::remove(theirs.begin(), theirs.end(), this), theirs.end());
        owner_ = nullptr;
        // An owner on its way out has already dropped its listeners, and part of it may be gone.
        if (!previous->isBeingFreed()) {
            previous->notification(*this, Operation::Removing);
        }
    }

    void Component::setOwner(Component* newOwner) {
        if (newOwner != nullptr) {
            newOwner->addComponent(this);
        } else if (owner_ != nullptr) {
            owner_->removeComponent(this);
        }
    }

    void Component::markDestroyingTree() {
        setDestroying();
        for (Component* child : components_) {
            child->markDestroyingTree();
        }
    }

    void Component::destroyOwnedComponents() {
        if (!hasComponentState(ComponentState::TornDown)) {
            setComponentState(ComponentState::TornDown, true);
            onFreeing_.syncCall(*this);
            connections_.clear();
            beforeDestruction();
        }
        while (!components_.empty()) {
            Component* child = components_.back();
            if (child->isBeingFreed()) {
                // It is already being freed further up the stack (this call came from inside that): let it finish by itself.
                components_.pop_back();
                child->owner_ = nullptr;
            } else {
                freeOwnedComponent(*child);
            }
        }
    }

    void Component::free() {
        if (isBeingFreed()) {
            return;
        }
        setComponentState(ComponentState::Freeing, true);
        // Already marked when an owner going marked its whole tree, or a frame whose window was destroyed queued this free.
        if (!isDestroying()) {
            markDestroyingTree();
        }
        destroyOwnedComponents();
        tearDownForFree();
        detachFromOwner();
        delete this;
    }

}
