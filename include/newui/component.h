#pragma once

#include "newui/delegate.h"

#include <cstddef>
#include <cstdint>
#include <memory>
#include <string>
#include <vector>
#include <utility>

#include "newui/componentsettings.h"
#include "newui/delegate.h"

namespace newui {

    // Design-time state bits on a Component. Transient runtime state, never persisted.
    enum class DesignTimeFlags : std::uint32_t {
        None = 0,

        // Part of a document being edited in a designer: shown and edited rather than run
        // (no normal input, no focus).
        DesignTime = 1,

        // An implementation detail of the control that created it (e.g. a TabControl's tab strip
        // and buttons). A designer doesn't list it, drop onto it, or offer property or component
        // editors for it - the owning control manages it. Whether it can be selected is a separate
        // flag (NotSelectable).
        Internal = 2,

        // A real, user-visible part whose state the owning control manages: a designer still
        // shows and selects it, but offers no verbs and shows its properties read-only.
        ReadOnly = 4,

        // A designer never selects it: a click on it selects the nearest selectable ancestor
        // instead (a Slider's thumb, a TabControl's tab buttons). Independent of Internal - an
        // internal part may still be selectable, and vice versa.
        NotSelectable = 8,
    };

    constexpr DesignTimeFlags operator|(DesignTimeFlags a, DesignTimeFlags b) {
        return static_cast<DesignTimeFlags>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
    }
    constexpr DesignTimeFlags operator&(DesignTimeFlags a, DesignTimeFlags b) {
        return static_cast<DesignTimeFlags>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
    }
    constexpr DesignTimeFlags operator~(DesignTimeFlags a) {
        return static_cast<DesignTimeFlags>(~static_cast<std::uint32_t>(a));
    }

    // Lifecycle state bits on a Component - transient, never persisted. Independent bits: a component can be Initialized
    // and Destroying at once.
    enum class ComponentState : std::uint32_t {
        None = 0,
        // Being torn down (set on a whole subtree before any of it is detached): layout and
        // resize work is skipped, so listeners whose owners are already gone never run.
        Destroying = 1,
        // Set for the duration of internal_init() (see Component::initialize()).
        Initializing = 2,
        // initialize() has already run internal_init() to completion once - isInitialized() below.
        Initialized = 4,
        // free() is running on this component.
        Freeing = 8,
        // connections() disconnected, onFreeing() fired and beforeDestruction() called.
        TornDown = 16,
    };

    constexpr ComponentState operator|(ComponentState a, ComponentState b) {
        return static_cast<ComponentState>(static_cast<std::uint32_t>(a) | static_cast<std::uint32_t>(b));
    }
    constexpr ComponentState operator&(ComponentState a, ComponentState b) {
        return static_cast<ComponentState>(static_cast<std::uint32_t>(a) & static_cast<std::uint32_t>(b));
    }
    constexpr ComponentState operator~(ComponentState a) {
        return static_cast<ComponentState>(~static_cast<std::uint32_t>(a));
    }

    // Common base for anything nameable/design-time-aware: View, Model,
    // Controller - and the unit of ownership, after Delphi's TComponent.
    //
    // A component has an owner (initially null) and a list of the components it owns. Destroying a component destroys what
    // it owns, last added first, and takes it out of its owner's list. free() does the same while the object is still whole
    // (it calls beforeDestruction() first). For a View, ownership is separate from the visual parent. UI thread only.
    class Component {
    public:
        // What notification() is being told about a component this one owns.
        enum class Operation {
            Inserted,
            Removing,
        };

        typedef Delegate<Component> FreeingDelegate;

        Component() = default;
        // Copies the name, the design-time flags and whether it is initialized: ownership, connections and teardown state
        // are never copied.
        Component(const Component& other)
            : name_(other.name_), designTimeFlags_(other.designTimeFlags_),
              componentState_(other.componentState_ & ComponentState::Initialized) {}
        Component& operator=(const Component& other) {
            name_ = other.name_;
            designTimeFlags_ = other.designTimeFlags_;
            setComponentState(ComponentState::Initialized, other.hasComponentState(ComponentState::Initialized));
            return *this;
        }

        // Destroys what this owns, last added first, and leaves the owner.
        virtual ~Component();

        //@reflect ignore=true
        Component* owner() const { return owner_; }
        // What this component owns, in the order it was added. Don't add or remove while iterating it; take a copy.
        //@reflect ignore=true
        const std::vector<Component*>& components() const { return components_; }
        //@reflect ignore=true
        std::size_t componentCount() const { return components_.size(); }
        // The first directly owned component with that name, or null.
        //@reflect ignore=true
        Component* findComponent(const std::string& name) const;

        // Takes ownership of child, moving it from any previous owner; nothing happens if this already owns it. Only ownership
        // changes: a view's visual parent is left alone. Refused (asserting in debug builds) for null, this, an owner of this
        // at any level, and when either is being destroyed.
        //@reflect ignore=true
        void addComponent(Component* child);
        // Gives child up without freeing it: the caller now owns it. Nothing happens if this doesn't own it.
        //@reflect ignore=true
        void removeComponent(Component* child);
        // newOwner->addComponent(this), or removal from the current owner when null.
        //@reflect ignore=true
        void setOwner(Component* newOwner);

        // new T(args...) owned by this: the normal way to make an owned component. Null if this is being destroyed.
        //@reflect ignore=true
        template<typename T, typename... A>
        T* createOwned(A&&... args) {
            T* child = new T(std::forward<A>(args)...);
            Component* base = child;
            addComponent(base);
            if (base->owner() != this) {
                delete child;
                return nullptr;
            }
            return child;
        }

        // Destroys this heap-allocated component now. In order: marks it and everything it owns Destroying (unless that is
        // already done); disconnects its connections(); calls beforeDestruction(); frees what it owns, last added first;
        // leaves its owner; deletes itself. A second call while that is under way does nothing. Not from inside the
        // component's own event handler: that would return into freed memory. (A frame is closed with a posted WM_CLOSE
        // instead, and frees itself once its window is gone.)
        //@reflect ignore=true
        void free();

        // Fired as this component starts being freed or destroyed, while it is still whole (if it is simply deleted, only
        // its Component part is left by then). How anything that holds a pointer to a component it does not own learns
        // that it is going; a component listening subscribes with connect(), so the subscription ends when either goes.
        //@reflect ignore=true
        FreeingDelegate& onFreeing() { return onFreeing_; }

        void setName(const std::string& name) { name_ = name; }
        std::string name() const { return name_; }

        // All of these are transient runtime state, not persisted - see rootview.h's
        // hoveredSubView() etc. for the same ignore pattern.
        //@reflect ignore=true
        DesignTimeFlags designTimeFlags() const { return designTimeFlags_; }
        //@reflect ignore=true
        void setDesignTimeFlags(DesignTimeFlags flags) { designTimeFlags_ = flags; }

        // True only if every bit of flag is set.
        //@reflect ignore=true
        bool hasDesignTimeFlag(DesignTimeFlags flag) const { return (designTimeFlags_ & flag) == flag; }
        //@reflect ignore=true
        void setDesignTimeFlag(DesignTimeFlags flag, bool on = true) {
            designTimeFlags_ = on ? (designTimeFlags_ | flag) : (designTimeFlags_ & ~flag);
        }

        // The DesignTime bit alone - the long-standing bool accessors (setDesignTime is also
        // invoked by name through reflection, see reflection.h).
        //@reflect ignore=true
        bool isDesignTime() const { return hasDesignTimeFlag(DesignTimeFlags::DesignTime); }
        void setDesignTime(bool designTime) { setDesignTimeFlag(DesignTimeFlags::DesignTime, designTime); }

        // One get/set pair per remaining flag - each touches only its own bit.
        //@reflect ignore=true
        bool isInternal() const { return hasDesignTimeFlag(DesignTimeFlags::Internal); }
        //@reflect ignore=true
        void setInternal(bool internal) { setDesignTimeFlag(DesignTimeFlags::Internal, internal); }

        //@reflect ignore=true
        bool isNotSelectable() const { return hasDesignTimeFlag(DesignTimeFlags::NotSelectable); }
        //@reflect ignore=true
        void setNotSelectable(bool notSelectable) { setDesignTimeFlag(DesignTimeFlags::NotSelectable, notSelectable); }

        //@reflect ignore=true
        bool isReadOnly() const { return hasDesignTimeFlag(DesignTimeFlags::ReadOnly); }
        //@reflect ignore=true
        void setReadOnly(bool readOnly) { setDesignTimeFlag(DesignTimeFlags::ReadOnly, readOnly); }

        // Reads better at a hit-test/selection call site than !isNotSelectable().
        //@reflect ignore=true
        bool isSelectableAtDesignTime() const { return !isNotSelectable(); }

        //@reflect ignore=true
        ComponentState componentState() const { return componentState_; }
        // True only if every bit of state is set.
        //@reflect ignore=true
        bool hasComponentState(ComponentState state) const { return (componentState_ & state) == state; }
        //@reflect ignore=true
        bool isDestroying() const { return hasComponentState(ComponentState::Destroying); }
        //@reflect ignore=true
        void setDestroying() { setComponentState(ComponentState::Destroying, true); }

        //@reflect ignore=true
        bool isInitialized() const { return hasComponentState(ComponentState::Initialized); }

        // Idempotent - a no-op returning true once already initialized, so any caller (a
        // subtree cascade, a second explicit call, ...) can call this freely without tracking
        // who's already run it. internal_init() below is the real customization point - override
        // that, not this, so the guard here always applies regardless of what a subclass does.
        // RootView/SubView (view.h) still each declare their own initialize() too (matching how
        // Frame - an unrelated hierarchy - already spells this name), chaining to this one at
        // whatever point their own real setup succeeds.
        //@reflect ignore=true
        virtual bool initialize() {
            if (isInitialized()) {
                return true;
            }
            setComponentState(ComponentState::Initializing, true);
            bool result = internal_init();
            setComponentState(ComponentState::Initializing, false);
            setComponentState(ComponentState::Initialized, result);
            return result;
        }

        // ---- Property change notification --------------------------------------------------------
        // Fired, with the property's reflected name, when a property that data binding (binding.h) can
        // watch changes its value - Slider "value", Toggle "checked", TextControl "text", Splitter
        // "splitPosition". A component opts a property in by calling notifyPropertyChanged() from its
        // setter, after the value actually changed; most properties don't, and are only ever read.
        typedef Delegate<Component, const std::string&> PropertyChangedDelegate;
        PropertyChangedDelegate onPropertyChanged;

        //@reflect ignore=true
        void notifyPropertyChanged(const std::string& propertyName) { onPropertyChanged(*this, propertyName); }

        // ---- Settings (see componentsettings.h) -------------------------------------------------
        // A setting persists one reflected property of this component between runs. Nothing is stored
        // until the component is registered with a SettingsManager (Application::settings()).

        // Marks propertyName - which must be a reflected property with a getter and setter, of a type
        // SettingValue can hold (bool, integers, float/double, std::string) - as a setting. key is the
        // name it is stored under (default: propertyName). Calling this again for the same key updates
        // that setting rather than adding a second one. Returns the setting.
        //@reflect ignore=true
        ComponentSetting& assignSetting(const std::string& propertyName,
                                        SettingScope scope = SettingScope::User,
                                        const std::string& key = std::string());

        //@reflect ignore=true
        const std::vector<ComponentSetting>& settings() const { return settings_; }

        // nullptr if no setting has this key.
        //@reflect ignore=true
        const ComponentSetting* findSetting(const std::string& key) const;

        //@reflect ignore=true
        bool removeSetting(const std::string& key);

        // Hooks for settings that aren't just a reflected property (a window's restored state, a recent
        // files list, ...). loadSettings() runs after the property-backed settings were applied;
        // storeSettings() runs before they are collected. Defaults do nothing.
        //@reflect ignore=true
        virtual void loadSettings(SettingsAccess& /*access*/) {}
        //@reflect ignore=true
        virtual void storeSettings(SettingsAccess& /*access*/) {}

    protected:
        // The standard place to wire this object's own delegates to handler methods (e.g.
        // saveButton_->onClick.add(this, &MyDialog::onSaveButtonClicked);) - guaranteed to run
        // exactly once, after construction, regardless of which concrete initialize() override
        // actually triggers it. Exists specifically so generated code (cpp_codetools's delegate-
        // wiring codegen, cpptools_codegen) has one predictable override to emit such a call
        // into, instead of guessing at a constructor or some other ad hoc spot. Always call
        // Component::internal_init() from an override, same as any other base-chaining override
        // in this codebase (see SubView::destroy()) - base is a no-op today but that's not
        // guaranteed to stay true.
        virtual bool internal_init() { return true; }

        // Called once, by free() or (for a View) destroy(), while the object is still whole and its owned components still
        // exist: stop timers, stop worker threads, cancel queued work (RunLoop::cancelPosts(this)), unregister.
        // connections() are already disconnected.
        virtual void beforeDestruction() {}

        // Marks this and what goes with it Destroying. A View adds the child views that are not owned from outside.
        virtual void markDestroyingTree();
        // Called by free() after the owned components are gone and before the object is deleted.
        virtual void tearDownForFree() {}
        // How each owned component is freed. An override may do something first (a Frame destroys its window before its root
        // view goes), but the component must have left this one's list by the time it returns.
        virtual void freeOwnedComponent(Component& component) { component.free(); }

        // Disconnects connections(), calls beforeDestruction() (both once only) and frees what this owns, last added first.
        // For a class that is torn down by something other than free().
        void destroyOwnedComponents();

        // True while free() is running on this component.
        bool isBeingFreed() const { return hasComponentState(ComponentState::Freeing); }

        void setComponentState(ComponentState state, bool on) {
            componentState_ = on ? (componentState_ | state) : (componentState_ & ~state);
        }

        // Told when a component is added to, or is leaving, the ones this owns. Removing comes as the component leaves the
        // list, once what it owns is gone: compare its address only. Not called while this is itself being freed.
        virtual void notification(Component& component, Operation operation) {
            (void)component;
            (void)operation;
        }

        // Subscriptions made on this component's behalf, disconnected as soon as it starts being freed.
        Connections& connections() { return connections_; }

        template<typename DelegateT>
        void connect(DelegateT& delegate, typename DelegateT::Callback fn) {
            connections_.add(delegate, std::move(fn));
        }

        std::string name_;
        DesignTimeFlags designTimeFlags_ = DesignTimeFlags::None;
        ComponentState componentState_ = ComponentState::None;
        std::vector<ComponentSetting> settings_;

    private:
        void detachFromOwner();

        Component* owner_ = nullptr;
        std::vector<Component*> components_;
        Connections connections_;
        FreeingDelegate onFreeing_;
    };

}
