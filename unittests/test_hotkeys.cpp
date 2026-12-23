#include "newui/action.h"
#include "newui/actioncontext.h"
#include "newui/frame.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/toolframe.h"
#include "newui/uiinputmanager.h"
#ifdef _WIN32
#include "newui/win32/nativehandles.h"
#endif

#include <gtest/gtest.h>

#include "testowner.h"

#include <atomic>
#include <deque>
#include <thread>
#include <vector>

namespace {

    constexpr std::uint32_t key(newui::VirtualKeyCode code) {
        return static_cast<std::uint32_t>(code);
    }

    // The manager is the process's: every action a test registers is unregistered again, and a wait for a second key is ended.
    class HotkeyTest : public ::testing::Test {
    protected:
        newui::UIInputManager& input = newui::UIInputManager::instance();
        std::deque<newui::Action> actions;
        std::vector<int> performed;
        std::vector<newui::ActionContext> active;
        std::vector<bool> waitEvents;
        newui::ScopedConnection asking;
        newui::ScopedConnection waiting;

        void SetUp() override {
            input.setContextParent(newui::ActionContext("hotkeyCanvas"), newui::ActionContext::global());
            asking = input.activeContexts.add([this](newui::UIInputManager&, const newui::View*, std::vector<newui::ActionContext>& contexts) {
                contexts = active;
                return newui::SyncReturn(newui::SyncReturn::Handled);
            });
            waiting = input.onWaitingForSecondKey.add([this](newui::UIInputManager&, bool started, std::uint32_t, std::uint32_t) {
                waitEvents.push_back(started);
                return newui::SyncReturn(newui::SyncReturn::Handled);
            });
        }

        void TearDown() override {
            if (input.waitingForSecondKey()) {
                input.routeHotkeyDown(nullptr, 0, key(newui::vkEscape));
            }
            for (newui::Action& action : actions) {
                input.unregisterAction(&action);
            }
        }

        newui::Action& add(const newui::ActionBinding& binding, const newui::View* scope = nullptr) {
            newui::Action& action = actions.emplace_back("hotkey test");
            action.addBinding(binding);
            const int index = int(actions.size()) - 1;
            action.onActionPerformed.add([this, index](newui::Action&) {
                performed.push_back(index);
                return newui::SyncReturn(newui::SyncReturn::Handled);
            });
            input.registerAction(&action, scope);
            return action;
        }

        newui::Action& addGlobal(newui::VirtualKeyCode code, std::uint32_t mask = newui::kmUndefined) {
            return add(newui::ActionBinding{newui::ActionContext::global(), code, mask});
        }

        // A key that goes to no window: only Actions without a scope see it.
        bool route(std::uint32_t mask, std::uint32_t vk) {
            return input.routeHotkeyDown(nullptr, mask, vk);
        }
    };

    // Two real top-level windows, the way an app with two workspace windows has them.
    class HotkeyWindowsTest : public HotkeyTest {
    protected:
        TestOwner owner;
        newui::Frame* first = nullptr;
        newui::Frame* second = nullptr;

        void SetUp() override {
            HotkeyTest::SetUp();
            asking.disconnect();
            first = owner.make<newui::Frame>();
            second = owner.make<newui::Frame>();
#ifndef _WIN32
            if (!first->initialize()) {
                GTEST_SKIP() << "no window system to make windows on";
            }
#else
            ASSERT_TRUE(first->initialize());
#endif
            ASSERT_TRUE(second->initialize());
        }

        // The view a key sent to the frame's window goes to.
        static const newui::View* rootOf(newui::Frame& frame) {
            return &frame.rootView();
        }
    };

}

TEST_F(HotkeyTest, aRegisteredHotkeyRunsItsActionAndTheKeyIsUsed) {
    addGlobal(newui::vkF9, newui::kmCtrl);
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkF9)));
    EXPECT_EQ(performed, std::vector<int>{0});
    EXPECT_FALSE(route(newui::kmUndefined, key(newui::vkF9))) << "another mask is another key";
    EXPECT_EQ(performed.size(), 1u);
}

TEST_F(HotkeyTest, aClaimedKeySkipsTheHotkeysAndGoesOnToTheViews) {
    addGlobal(newui::vkLetterB);
    bool claim = true;
    std::vector<std::uint32_t> asked;
    newui::ScopedConnection claiming = input.keyClaimed.add([&](newui::UIInputManager&, const newui::View*, std::uint32_t, std::uint32_t vk, bool& claimed) {
        asked.push_back(vk);
        claimed = claim;
        return newui::SyncReturn(newui::SyncReturn::Handled);
    });
    EXPECT_FALSE(route(0, key(newui::vkLetterB))) << "claimed: not used here, so the window gets it";
    EXPECT_TRUE(performed.empty());
    claim = false;
    EXPECT_TRUE(route(0, key(newui::vkLetterB)));
    EXPECT_EQ(performed, std::vector<int>{0});
    EXPECT_EQ(asked, (std::vector<std::uint32_t>{key(newui::vkLetterB), key(newui::vkLetterB)}));
}

TEST_F(HotkeyTest, theSecondKeyOfASequenceIsNeverOfferedForAClaim) {
    add(newui::ActionBinding{newui::ActionContext::global(), newui::vkLetterK, newui::kmCtrl, newui::vkLetterB, 0});
    bool askedForB = false;
    newui::ScopedConnection claiming = input.keyClaimed.add([&](newui::UIInputManager&, const newui::View*, std::uint32_t, std::uint32_t vk, bool& claimed) {
        askedForB = askedForB || vk == key(newui::vkLetterB);
        claimed = vk == key(newui::vkLetterB);
        return newui::SyncReturn(newui::SyncReturn::Handled);
    });
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkLetterK)));
    EXPECT_TRUE(route(0, key(newui::vkLetterB)));
    EXPECT_FALSE(askedForB);
    EXPECT_EQ(performed, std::vector<int>{0});
}

TEST_F(HotkeyTest, registeringTwiceRunsOnceAndAnUnregisteredActionNoLongerRuns) {
    newui::Action& action = addGlobal(newui::vkF9);
    input.registerAction(&action);
    route(0, key(newui::vkF9));
    EXPECT_EQ(performed.size(), 1u);
    input.unregisterAction(&action);
    EXPECT_FALSE(input.isRegistered(&action));
    EXPECT_FALSE(route(0, key(newui::vkF9)));
    EXPECT_EQ(performed.size(), 1u);
}

TEST_F(HotkeyTest, aContextBindingRunsOnlyWhileTheQueryNamesItsContext) {
    add(newui::ActionBinding{newui::ActionContext("hotkeyCanvas"), newui::vkF9, 0});
    EXPECT_FALSE(route(0, key(newui::vkF9)));
    active = {newui::ActionContext("hotkeyCanvas")};
    EXPECT_TRUE(route(0, key(newui::vkF9)));
    EXPECT_EQ(performed.size(), 1u);
    EXPECT_TRUE(input.contexts().inherits(newui::ActionContext("hotkeyCanvas"), newui::ActionContext::global()));
}

TEST_F(HotkeyTest, aKeySequenceWaitsForItsSecondKeyAndSaysSo) {
    add(newui::ActionBinding{newui::ActionContext::global(), newui::vkLetterK, newui::kmCtrl, newui::vkLetterC, newui::kmCtrl});
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkLetterK)));
    EXPECT_TRUE(input.waitingForSecondKey());
    EXPECT_TRUE(performed.empty());
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkCtrl))) << "a modifier alone keeps waiting";
    EXPECT_TRUE(input.waitingForSecondKey());
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkLetterC)));
    EXPECT_FALSE(input.waitingForSecondKey());
    EXPECT_EQ(performed, std::vector<int>{0});
    EXPECT_EQ(waitEvents, (std::vector<bool>{true, false}));
}

TEST_F(HotkeyTest, anyOtherKeyEndsTheWaitAndIsUsedWithoutRunningAnything) {
    add(newui::ActionBinding{newui::ActionContext::global(), newui::vkLetterK, newui::kmCtrl, newui::vkLetterC, newui::kmCtrl});
    route(newui::kmCtrl, key(newui::vkLetterK));
    EXPECT_TRUE(route(0, key(newui::vkEscape)));
    EXPECT_FALSE(input.waitingForSecondKey());
    EXPECT_TRUE(performed.empty());
    EXPECT_EQ(waitEvents, (std::vector<bool>{true, false}));
}

TEST_F(HotkeyTest, aKeyCombinationBindingWinsOverAKeySequenceThatStartsWithIt) {
    add(newui::ActionBinding{newui::ActionContext::global(), newui::vkLetterK, newui::kmCtrl, newui::vkLetterC, newui::kmCtrl});
    addGlobal(newui::vkLetterK, newui::kmCtrl);
    EXPECT_TRUE(route(newui::kmCtrl, key(newui::vkLetterK)));
    EXPECT_FALSE(input.waitingForSecondKey());
    EXPECT_EQ(performed, std::vector<int>{1});
}

TEST_F(HotkeyTest, anActionMayRegisterAnotherWhileItRuns) {
    newui::Action& first = addGlobal(newui::vkF9);
    newui::Action& second = actions.emplace_back("added by the first");
    first.onActionPerformed.add([this, &second](newui::Action&) {
        input.registerAction(&second);
        return newui::SyncReturn(newui::SyncReturn::Handled);
    });
    route(0, key(newui::vkF9));
    EXPECT_TRUE(input.isRegistered(&second));
}

TEST_F(HotkeyTest, actionsRegisteredFromAnotherThreadWhileKeysAreRoutedAreSafe) {
    addGlobal(newui::vkF9);
    std::deque<newui::Action> others(50);
    std::atomic<bool> stop{false};
    std::thread registering([this, &others, &stop]() {
        while (!stop) {
            for (newui::Action& other : others) {
                input.registerAction(&other);
            }
            for (newui::Action& other : others) {
                input.unregisterAction(&other);
            }
        }
    });
    for (int i = 0; i < 2000; ++i) {
        route(0, key(newui::vkF9));
    }
    stop = true;
    registering.join();
    EXPECT_EQ(performed.size(), 2000u);
}

TEST_F(HotkeyWindowsTest, eachWindowsActionRunsOnlyForKeysSentToThatWindow) {
    const newui::ActionBinding f9{newui::ActionContext::global(), newui::vkF9, 0};
    add(f9, &first->rootView());
    add(f9, &second->rootView());
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*second), 0, key(newui::vkF9)));
    EXPECT_EQ(performed, std::vector<int>{1});
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*first), 0, key(newui::vkF9)));
    EXPECT_EQ(performed, (std::vector<int>{1, 0}));
    EXPECT_FALSE(input.routeHotkeyDown(nullptr, 0, key(newui::vkF9))) << "a key sent to no window reaches no scoped Action";
}

TEST_F(HotkeyWindowsTest, aWindowTheScopesFrameOwnsCountsAsItsWindow) {
    newui::ToolFrame* tool = first->createOwned<newui::ToolFrame>();
    ASSERT_TRUE(tool->initialize(first->frameHandle()));
    EXPECT_TRUE(newui::UIInputManager::inWindowOf(&tool->rootView(), first->rootView()));
    EXPECT_FALSE(newui::UIInputManager::inWindowOf(&tool->rootView(), second->rootView()));
    EXPECT_FALSE(newui::UIInputManager::inWindowOf(&first->rootView(), tool->rootView())) << "the owner is not in the tool's window";
    EXPECT_FALSE(newui::UIInputManager::inWindowOf(nullptr, first->rootView()));
    newui::SubView loose;
    EXPECT_FALSE(newui::UIInputManager::inWindowOf(&loose, first->rootView())) << "a view in no window";
}

TEST_F(HotkeyWindowsTest, eachListenerAnswersOnlyForItsOwnWindow) {
    auto answerFor = [this](newui::Frame& frame, std::vector<newui::ActionContext> contexts) {
        return input.activeContexts.add([&frame, contexts](newui::UIInputManager&, const newui::View* target, std::vector<newui::ActionContext>& out) {
            if (!newui::UIInputManager::inWindowOf(target, frame.rootView())) {
                return newui::SyncReturn(newui::SyncReturn::Ignored);
            }
            out = contexts;
            return newui::SyncReturn(newui::SyncReturn::Handled);
        });
    };
    newui::ScopedConnection firstAnswers = answerFor(*first, {});
    newui::ScopedConnection secondAnswers = answerFor(*second, {newui::ActionContext("hotkeyCanvas")});
    add(newui::ActionBinding{newui::ActionContext("hotkeyCanvas"), newui::vkF9, 0});
    EXPECT_FALSE(input.routeHotkeyDown(rootOf(*first), 0, key(newui::vkF9))) << "the first window, registered first, has no canvas context";
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*second), 0, key(newui::vkF9)));
    EXPECT_EQ(performed, std::vector<int>{0});
}

TEST_F(HotkeyWindowsTest, aKeySequenceStartedInOneWindowIsNotCompletedInAnother) {
    add(newui::ActionBinding{newui::ActionContext::global(), newui::vkLetterK, newui::kmCtrl, newui::vkLetterC, newui::kmCtrl});
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*first), newui::kmCtrl, key(newui::vkLetterK)));
    EXPECT_TRUE(input.waitingForSecondKey());
    EXPECT_FALSE(input.routeHotkeyDown(rootOf(*second), newui::kmCtrl, key(newui::vkLetterC))) << "it ends the wait and goes on as an ordinary key";
    EXPECT_FALSE(input.waitingForSecondKey());
    EXPECT_TRUE(performed.empty());
    EXPECT_EQ(waitEvents, (std::vector<bool>{true, false}));
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*first), newui::kmCtrl, key(newui::vkLetterK)));
    EXPECT_TRUE(input.routeHotkeyDown(rootOf(*first), newui::kmCtrl, key(newui::vkLetterC)));
    EXPECT_EQ(performed, std::vector<int>{0}) << "within one window it still completes";
}

#ifdef _WIN32   // Linux: test_uiinputmanager_linux.cpp
namespace {

    // Windows' display count for the pointer on this thread, read without changing it.
    int pointerDisplayCount() {
        const int count = ::ShowCursor(TRUE);
        ::ShowCursor(FALSE);
        return count - 1;
    }

}

TEST(UIInputManagerPointer, hideAndShowAreBalancedWhateverTheCallsDo) {
    newui::UIInputManager& input = newui::UIInputManager::instance();
    ASSERT_FALSE(input.pointerHidden());
    const int start = pointerDisplayCount();

    input.showPointer();
    EXPECT_EQ(start, pointerDisplayCount()) << "a show without a hide does nothing";
    input.hidePointer();
    EXPECT_TRUE(input.pointerHidden());
    EXPECT_EQ(start - 1, pointerDisplayCount());
    input.hidePointer();
    EXPECT_EQ(start - 1, pointerDisplayCount()) << "a second hide does not hide it deeper";
    input.showPointer();
    EXPECT_FALSE(input.pointerHidden());
    EXPECT_EQ(start, pointerDisplayCount()) << "one show brings it back";
    input.showPointer();
    EXPECT_EQ(start, pointerDisplayCount());
}

TEST(UIInputManagerPointer, thePointerIsPutWhereItIsAskedToGoInScreenPixels) {
    newui::UIInputManager& input = newui::UIInputManager::instance();
    const newui::Point before = input.pointerScreenPosition();
    const newui::Point target(before.x < 200.0f ? before.x + 40.0f : before.x - 40.0f, before.y < 200.0f ? before.y + 30.0f : before.y - 30.0f);
    if (!input.setPointerScreenPosition(target)) {
        GTEST_SKIP() << "Windows does not let this session move the pointer";
    }
    const newui::Point now = input.pointerScreenPosition();
    EXPECT_FLOAT_EQ(target.x, now.x);
    EXPECT_FLOAT_EQ(target.y, now.y);
    EXPECT_TRUE(input.setPointerScreenPosition(before));
}

namespace {
    class FakePointer : public newui::PointerDevice {
    public:
        newui::Point position() const override { return at; }
        bool setPosition(const newui::Point& screen) override {
            at = screen;
            ++moves;
            return true;
        }
        void setVisible(bool shown) override { visible = shown; }

        newui::Point at{500.0f, 400.0f};
        int moves = 0;
        bool visible = true;
    };
}

TEST(UIInputManagerPointer, anInstalledDeviceTakesEveryPointerCallAndTheRealPointerIsLeftAlone) {
    newui::UIInputManager& input = newui::UIInputManager::instance();
    ASSERT_FALSE(input.pointerHidden());
    const int start = pointerDisplayCount();

    FakePointer fake;
    input.setPointerDevice(&fake);
    EXPECT_EQ(&fake, input.pointerDevice());
    EXPECT_FLOAT_EQ(500.0f, input.pointerScreenPosition().x);
    EXPECT_TRUE(input.setPointerScreenPosition(newui::Point(3.0f, 4.0f)));
    EXPECT_FLOAT_EQ(3.0f, fake.at.x);
    EXPECT_FLOAT_EQ(4.0f, fake.at.y);
    input.hidePointer();
    EXPECT_FALSE(fake.visible);
    EXPECT_EQ(start, pointerDisplayCount()) << "the real pointer stays shown";

    input.setPointerDevice(nullptr);
    EXPECT_TRUE(fake.visible) << "the device's pointer is shown again before the switch";
    EXPECT_TRUE(input.pointerHidden()) << "and it stays hidden, now on Windows";
    EXPECT_EQ(start - 1, pointerDisplayCount());
    input.showPointer();
    EXPECT_EQ(start, pointerDisplayCount());
    EXPECT_EQ(nullptr, input.pointerDevice());
    EXPECT_EQ(1, fake.moves);
}
#endif
