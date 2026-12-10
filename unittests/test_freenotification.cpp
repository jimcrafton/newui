// Being told that a component goes (onFreeing), and a query Delegate whose answer ends with the component that gave it.

#include "newui/component.h"
#include "newui/delegate.h"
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

// ---- A query Delegate: the answer is the last parameter, the caller fills in the fallback and calls syncCallFirst ----

namespace {

struct Asker {
    newui::Delegate<Asker, int, std::string&> describe;

    std::string ask(int row, const std::string& fallback) {
        std::string answer = fallback;
        describe.syncCallFirst(*this, row, answer);
        return answer;
    }
};

// Answers through connect(), so its answer ends with it.
class Answerer : public Component {
public:
    void answer(Asker& asker, const std::string& text) {
        connect(asker.describe, [text](Asker&, int row, std::string& answer) {
            answer = text + std::to_string(row);
            return newui::SyncReturn::Handled;
        });
    }
};

}  // namespace

TEST(QueryDelegate, TheFallbackStaysWhenNobodyAnswers) {
    Asker asker;
    EXPECT_EQ(asker.ask(3, "-"), "-");
    std::string answer;
    EXPECT_FALSE(asker.describe.syncCallFirst(asker, 3, answer).handled());
}

TEST(QueryDelegate, TheFirstListenerThatAnswersWinsAndTheRestAreNotAsked) {
    Asker asker;
    std::vector<std::string> asked;
    asker.describe += [&asked](Asker&, int, std::string&) {
        asked.push_back("ignores");
        return newui::SyncReturn(newui::SyncReturn::Ignored);
    };
    asker.describe += [&asked](Asker&, int row, std::string& answer) {
        asked.push_back("answers");
        answer = "row " + std::to_string(row);
        return newui::SyncReturn(newui::SyncReturn::Handled);
    };
    asker.describe += [&asked](Asker&, int, std::string& answer) {
        asked.push_back("too late");
        answer = "late";
        return newui::SyncReturn(newui::SyncReturn::Handled);
    };

    EXPECT_EQ(asker.ask(2, "-"), "row 2");
    EXPECT_EQ(asked, (std::vector<std::string>{"ignores", "answers"}));
}

TEST(QueryDelegate, TheAnswerEndsWithTheComponentThatGaveIt) {
    Asker asker;
    Answerer* answerer = new Answerer();
    answerer->answer(asker, "row ");
    EXPECT_EQ(asker.ask(4, "-"), "row 4");

    answerer->free();

    EXPECT_EQ(asker.ask(4, "-"), "-");
}
