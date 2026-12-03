// Being told that a component goes (onFreeing) and Callback<R(Args...)>.

#include "newui/callback.h"
#include "newui/component.h"
#include "watched.h"
#include "newui/runloop.h"
#include "newui/subview.h"

#include <gtest/gtest.h>

#include <chrono>
#include <functional>
#include <future>
#include <memory>
#include <string>
#include <vector>

namespace {

using newui::Callback;
using newui::Component;

std::vector<std::string> g_told;

// Listens to other components' onFreeing() through connect(), noting each as "<this> lost <other>".
class Watcher : public Component {
public:
    explicit Watcher(const std::string& name) { setName(name); }

    void watch(Component& other) {
        connect(other.onFreeing(), [this](Component& gone) {
            g_told.push_back(name() + " lost " + gone.name());
            if (onLost) {
                onLost(gone);
            }
            return newui::SyncReturn::Handled;
        });
    }

    std::function<void(Component&)> onLost;
    std::function<void()> onBeforeDestruction;

protected:
    void beforeDestruction() override {
        if (onBeforeDestruction) {
            onBeforeDestruction();
        }
    }
};

class OnFreeing : public ::testing::Test {
protected:
    void SetUp() override { g_told.clear(); }
};

std::vector<std::string> told() { return g_told; }

}  // namespace

TEST_F(OnFreeing, TheWatcherIsToldWhileTheOtherIsStillWhole) {
    Watcher* watcher = new Watcher("watcher");
    Watcher* target = new Watcher("target");
    watcher->watch(*target);
    Watched<Watcher> reference(target);   // subscribes after the watcher, so it is told after it
    bool whole = false;
    watcher->onLost = [&](Component& gone) {
        whole = &gone == target && reference.get() == target && target->name() == "target";
    };

    target->free();

    EXPECT_TRUE(whole);
    EXPECT_FALSE(reference);
    EXPECT_EQ(told(), (std::vector<std::string>{"watcher lost target"}));
    watcher->free();
}

TEST_F(OnFreeing, WatchingEachOtherWorksWhicheverGoesFirst) {
    for (const bool firstGoesFirst : {true, false}) {
        g_told.clear();
        Watcher* a = new Watcher("a");
        Watcher* b = new Watcher("b");
        a->watch(*b);
        b->watch(*a);
        Watcher* going = firstGoesFirst ? a : b;
        Watcher* staying = firstGoesFirst ? b : a;
        const std::string expected = staying->name() + " lost " + going->name();

        going->free();
        EXPECT_EQ(told(), (std::vector<std::string>{expected}));
        staying->free();
        EXPECT_EQ(told(), (std::vector<std::string>{expected})) << "the one already gone is not told, nor touched";
    }
}

TEST_F(OnFreeing, AWatcherThatGoesFirstIsNoLongerCalled) {
    Watcher* watcher = new Watcher("watcher");
    Watcher* target = new Watcher("target");
    watcher->watch(*target);
    watcher->free();
    target->free();
    EXPECT_TRUE(told().empty());
}

TEST_F(OnFreeing, AWatcherOnItsWayOutIsNoLongerCalled) {
    Watcher* target = new Watcher("target");
    Watcher* watcher = new Watcher("watcher");
    watcher->watch(*target);
    watcher->onBeforeDestruction = [&]() { target->free(); };

    watcher->free();

    EXPECT_TRUE(told().empty());
}

TEST_F(OnFreeing, EveryWatcherIsToldInTheOrderTheySubscribed) {
    Watcher* target = new Watcher("target");
    Watcher* a = new Watcher("a");
    Watcher* b = new Watcher("b");
    a->watch(*target);
    b->watch(*target);

    target->free();

    EXPECT_EQ(told(), (std::vector<std::string>{"a lost target", "b lost target"}));
    a->free();
    b->free();
}

TEST_F(OnFreeing, AHandlerMayFreeAnotherWatcher) {
    Watcher* target = new Watcher("target");
    Watcher* a = new Watcher("a");
    Watcher* b = new Watcher("b");
    Watched<Watcher> second(b);
    a->watch(*target);
    b->watch(*target);
    a->onLost = [&](Component&) { b->free(); };

    target->free();

    EXPECT_FALSE(second);
    EXPECT_EQ(told(), (std::vector<std::string>{"a lost target"}));
    a->free();
}

TEST_F(OnFreeing, AHandlerMayFreeItsOwnWatcher) {
    Watcher* target = new Watcher("target");
    Watcher* a = new Watcher("a");
    Watched<Watcher> reference(a);
    a->watch(*target);
    a->onLost = [a](Component&) { a->free(); };

    target->free();

    EXPECT_FALSE(reference);
}

TEST_F(OnFreeing, ASiblingStillWholeIsToldButTheOwnerFreeingThemIsNot) {
    Watcher* owner = new Watcher("owner");
    Watcher* first = owner->createOwned<Watcher>("first");
    Watcher* second = owner->createOwned<Watcher>("second");
    first->watch(*second);
    owner->watch(*second);

    owner->free();

    EXPECT_EQ(told(), (std::vector<std::string>{"first lost second"})) << "the owner's subscriptions end as its teardown starts";
}

TEST_F(OnFreeing, DeletingAnUnownedComponentStillTellsItsWatchers) {
    Watcher* watcher = new Watcher("watcher");
    {
        Watcher target("target");
        watcher->watch(target);
    }
    EXPECT_EQ(told(), (std::vector<std::string>{"watcher lost target"}));
    watcher->free();
}

TEST_F(OnFreeing, DestroyingAViewFiresItOnce) {
    Watcher* watcher = new Watcher("watcher");
    auto* view = new newui::SubView();
    view->setName("view");
    watcher->watch(*view);

    view->destroy();
    delete view;

    EXPECT_EQ(told(), (std::vector<std::string>{"watcher lost view"}));
    watcher->free();
}

TEST_F(OnFreeing, FiresBeforeBeforeDestruction) {
    Watcher* target = new Watcher("target");
    target->onFreeing().add([](Component& gone) {
        g_told.push_back("event " + gone.name());
        return newui::SyncReturn::Handled;
    });
    target->onBeforeDestruction = []() { g_told.push_back("before target"); };

    target->free();

    EXPECT_EQ(told(), (std::vector<std::string>{"event target", "before target"}));
}

// ---- Callback ----

TEST(Callback, StartsUnsetAndReturnsTheFallback) {
    Callback<int(int)> callback;
    EXPECT_FALSE(callback);
    EXPECT_EQ(callback.call(-1, 5), -1);
}

TEST(Callback, CallsTheListenerWhileItsOwnerLives) {
    Component* owner = new Component();
    Callback<int(int, int)> callback;
    callback.set(*owner, [](int a, int b) { return a + b; });

    ASSERT_TRUE(callback);
    EXPECT_EQ(callback(2, 3), 5);
    EXPECT_EQ(callback.call(-1, 4, 5), 9);
    owner->free();
}

TEST(Callback, IsUnsetOnceItsOwnerIsFreed) {
    Component* owner = new Component();
    int calls = 0;
    Callback<std::string(const std::string&)> callback;
    callback.set(*owner, [&calls](const std::string& text) {
        ++calls;
        return text + "!";
    });

    owner->free();

    EXPECT_FALSE(callback);
    EXPECT_EQ(callback.call("none", "hello"), "none");
    EXPECT_EQ(calls, 0);
}

TEST(Callback, IsUnsetAlreadyWhileItsOwnerIsBeingFreed) {
    class Owner : public Component {
    public:
        Callback<int()> callback;
        bool unset = false;
        bool* result = nullptr;

    protected:
        void beforeDestruction() override { *result = !callback && callback.call(7) == 7; }
    };
    bool unsetDuringFree = false;
    Owner* owner = new Owner();
    owner->result = &unsetDuringFree;
    owner->callback.set(*owner, []() { return 1; });

    owner->free();

    EXPECT_TRUE(unsetDuringFree);
}

TEST(Callback, SettingAgainReplacesTheListenerAndTheOwner) {
    Component* first = new Component();
    Component* second = new Component();
    Callback<int()> callback;
    callback.set(*first, []() { return 1; });
    callback.set(*second, []() { return 2; });

    first->free();
    ASSERT_TRUE(callback) << "the first owner no longer matters";
    EXPECT_EQ(callback(), 2);
    second->free();
    EXPECT_FALSE(callback);
}

TEST(Callback, ClearAndAnEmptyFunctionLeaveItUnset) {
    Component* owner = new Component();
    Callback<int()> callback;
    callback.set(*owner, []() { return 1; });
    callback.clear();
    EXPECT_FALSE(callback);
    callback.set(*owner, []() { return 1; });
    callback.set(*owner, std::function<int()>());
    EXPECT_FALSE(callback);
    owner->free();
}

TEST(Callback, MayClearItselfWhileRunning) {
    Component* owner = new Component();
    Callback<std::string()> callback;
    const std::string kept(100, 'x');
    callback.set(*owner, [&callback, kept]() {
        callback.clear();
        return kept;
    });

    EXPECT_EQ(callback(), kept);
    EXPECT_FALSE(callback);
    owner->free();
}

TEST(Callback, CanReturnVoidAndPassReferencesThrough) {
    Component* owner = new Component();
    Callback<void(int&)> callback;
    callback.set(*owner, [](int& value) { value += 1; });
    int value = 1;
    callback(value);
    EXPECT_EQ(value, 2);
    owner->free();
}

TEST(Callback, CanTakeAMoveOnlyArgument) {
    Component* owner = new Component();
    Callback<int(std::unique_ptr<int>)> callback;
    callback.set(*owner, [](std::unique_ptr<int> value) { return *value; });
    EXPECT_EQ(callback(std::make_unique<int>(4)), 4);
    EXPECT_EQ(callback.call(0, std::make_unique<int>(5)), 5);
    owner->free();
}

TEST(Callback, CallingAnUnsetOneIsRefused) {
    Callback<int()> callback;
    EXPECT_DEBUG_DEATH(callback(), "");
#ifdef NDEBUG
    EXPECT_EQ(callback(), 0);
#endif
}
