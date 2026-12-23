// RunLoop behaviour that doesn't need a window, run off Windows (test_runloop.cpp drives its modal/hotkey cases through real
// Win32 windows). Every loop runs on its own thread via runThreaded(), the same way the Windows tests do.
#include <gtest/gtest.h>

#include "newui/runloop.h"

#include <atomic>
#include <chrono>
#include <future>
#include <vector>

using namespace newui;
using namespace std::chrono_literals;

namespace {

    // Quits the loop and joins its thread when the test body ends, even if an assertion bailed out early.
    struct LoopGuard {
        RunLoop::RunLoopThread loopThread = RunLoop::runThreaded();
        RunLoop& loop = *loopThread.loop;
        LoopGuard() { loop.waitForStart(); }
        ~LoopGuard() {
            // The loop object lives in its thread's thread_local storage, so once that thread is joined it's gone:
            // only touch it while the thread is still there to ask.
            if (loopThread.thread.joinable()) {
                loop.quit();
                loopThread.thread.join();
            }
        }
    };

    template <typename Pred>
    bool waitFor(Pred pred, std::chrono::milliseconds timeout = 2000ms) {
        auto deadline = std::chrono::steady_clock::now() + timeout;
        while (!pred()) {
            if (std::chrono::steady_clock::now() > deadline) {
                return false;
            }
            std::this_thread::sleep_for(1ms);
        }
        return true;
    }

}

TEST(RunLoopCommon, StartsReportsRunningAndEndsOnQuit) {
    LoopGuard guard;
    EXPECT_TRUE(guard.loop.isRunning());

    guard.loop.quit();
    guard.loopThread.thread.join();   // returns only because run() ended
    EXPECT_FALSE(guard.loopThread.thread.joinable());
}

TEST(RunLoopCommon, PostRunsOnTheLoopThreadNotTheCaller) {
    LoopGuard guard;
    std::promise<size_t> ranOn;
    guard.loop.post([&] { ranOn.set_value(RunLoop::current().threadId()); });

    auto future = ranOn.get_future();
    ASSERT_EQ(future.wait_for(2s), std::future_status::ready);
    EXPECT_EQ(future.get(), guard.loop.threadId());
}

TEST(RunLoopCommon, PostedTasksRunInTheOrderPosted) {
    LoopGuard guard;
    std::vector<int> order;
    std::atomic<int> count{0};
    for (int i = 0; i < 50; ++i) {
        guard.loop.post([&order, &count, i] { order.push_back(i); ++count; });
    }
    ASSERT_TRUE(waitFor([&] { return count == 50; }));
    for (int i = 0; i < 50; ++i) {
        EXPECT_EQ(order[i], i);
    }
}

TEST(RunLoopCommon, PostAndWaitReturnsTheTasksValue) {
    LoopGuard guard;
    int result = guard.loop.postAndWait([] { return 42; });
    EXPECT_EQ(result, 42);
}

TEST(RunLoopCommon, PostIdleKeepsRunningUntilItReportsDone) {
    LoopGuard guard;
    std::atomic<int> calls{0};
    guard.loop.postIdle([&] { return ++calls >= 5; });
    ASSERT_TRUE(waitFor([&] { return calls >= 5; }));
    std::this_thread::sleep_for(30ms);
    EXPECT_EQ(calls, 5);  // done means it isn't run again
}

TEST(RunLoopCommon, IdleTasksInterleaveRoundRobin) {
    LoopGuard guard;
    std::vector<char> order;
    std::atomic<int> total{0};
    // Both tasks only touch order on the loop thread, one at a time.
    guard.loop.post([&] {
        int a = 0, b = 0;
        guard.loop.postIdle([&, a]() mutable { order.push_back('a'); ++total; return ++a >= 3; });
        guard.loop.postIdle([&, b]() mutable { order.push_back('b'); ++total; return ++b >= 3; });
    });
    ASSERT_TRUE(waitFor([&] { return total == 6; }));
    EXPECT_EQ(std::string(order.begin(), order.end()), "ababab");
}

TEST(RunLoopCommon, PostDelayedFiresRepeatedlyUntilDone) {
    LoopGuard guard;
    std::atomic<int> fired{0};
    std::atomic<RunLoop::TimerHandle> handle{RunLoop::kInvalidTimerHandle};
    guard.loop.postAndWait([&] {
        handle = guard.loop.postDelayed(5ms, [&] { return ++fired >= 3; });
        return 0;
    });
    EXPECT_NE(handle.load(), RunLoop::kInvalidTimerHandle);
    ASSERT_TRUE(waitFor([&] { return fired >= 3; }));
    std::this_thread::sleep_for(50ms);
    EXPECT_EQ(fired, 3);
}

TEST(RunLoopCommon, CancelDelayedStopsTheTimer) {
    LoopGuard guard;
    std::atomic<int> fired{0};
    guard.loop.postAndWait([&] {
        RunLoop::TimerHandle h = guard.loop.postDelayed(5ms, [&] { ++fired; return false; });
        guard.loop.cancelDelayed(h);
        guard.loop.cancelDelayed(h);                              // already cancelled: a no-op
        guard.loop.cancelDelayed(RunLoop::kInvalidTimerHandle);   // never a real handle: a no-op
        return 0;
    });
    std::this_thread::sleep_for(60ms);
    EXPECT_EQ(fired, 0);
}

TEST(RunLoopCommon, PostDelayedFromAnotherThreadThrows) {
    LoopGuard guard;
    EXPECT_THROW(guard.loop.postDelayed(5ms, [] { return true; }), std::runtime_error);
}

TEST(RunLoopCommon, OnStartAndOnEndFire) {
    std::atomic<int> started{0};
    std::atomic<int> ended{0};
    {
        std::promise<RunLoop*> created;
        std::thread t([&] {
            RunLoop& loop = RunLoop::current();
            loop.onStart.add([&](RunLoop&) { ++started; return SyncReturn::Handled; });
            loop.onEnd.add([&](RunLoop&) { ++ended; return SyncReturn::Handled; });
            created.set_value(&loop);
            loop.run();
        });
        RunLoop* loop = created.get_future().get();
        loop->waitForStart();
        EXPECT_EQ(started, 1);
        loop->quit();
        t.join();
    }
    EXPECT_EQ(ended, 1);
}

TEST(RunLoopCommon, OnEndingCanVetoQuit) {
    std::atomic<int> endingCalls{0};
    std::promise<RunLoop*> created;
    std::thread t([&] {
        RunLoop& loop = RunLoop::current();
        loop.onEnding.add([&](RunLoop&, bool& canQuit) { canQuit = ++endingCalls >= 2; return SyncReturn::Handled; });
        created.set_value(&loop);
        loop.run();
    });
    RunLoop* loop = created.get_future().get();
    loop->waitForStart();

    loop->quit();
    ASSERT_TRUE(waitFor([&] { return endingCalls >= 1; }));
    EXPECT_TRUE(loop->isRunning());   // vetoed: still pumping

    loop->quit();
    t.join();
    EXPECT_EQ(endingCalls, 2);
}

TEST(RunLoopCommon, RunLoopFromThreadFindsTheLoopByThreadId) {
    LoopGuard guard;
    EXPECT_EQ(RunLoop::runLoopFromThread(guard.loop.threadId()), &guard.loop);
    EXPECT_EQ(RunLoop::runLoopFromThread(0), nullptr);
}

TEST(RunLoopCommon, RunModalPumpsUntilDone) {
    LoopGuard guard;
    std::atomic<int> idleRuns{0};
    bool returned = guard.loop.postAndWait([&] {
        guard.loop.postIdle([&] { ++idleRuns; return true; });
        int polls = 0;
        return guard.loop.runModal(nullptr, nullptr, [&] { return ++polls > 20 || idleRuns > 0; });
    });
    EXPECT_TRUE(returned);
    EXPECT_GE(idleRuns, 1);   // idle work still gets its turn inside the nested loop
}
