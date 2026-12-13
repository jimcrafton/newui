#pragma once

#include "newui/newui.h"
#include "newui/platform.h"
#include "newui/custom_message_constants.h"
#include "newui/delegate.h"

#include <chrono>
#include <cstdint>
#include <condition_variable>
#include <deque>
#include <functional>
#include <future>
#include <memory>
#include <mutex>
#include <stdexcept>
#include <thread>
#include <type_traits>
#include <unordered_map>
#include <utility>
#include <vector>


namespace newui {

class Action;

// A Win32 message-loop-backed run loop. run() pumps the calling thread's
// message queue; post() enqueues a task from any thread and wakes the loop
// so it drains the queue on the loop's own thread, in the order posted.
//
// post()/quit() require run() to already be executing (on whatever thread
// is going to own the loop) - a thread's message queue only exists once it
// has started pumping messages, so posting before then has nothing to wake.
// Call waitUntilStarted() from another thread to block until that's true.
class RunLoop {
public:

    typedef Delegate<RunLoop> RunLoopDelegate;
    typedef Delegate<RunLoop, bool&> RunLoopEndingDelegate;

    size_t threadId() const { return threadId_; }

    bool started() const { return started_; }
    bool isRunning() const { return started(); }

    operator bool() const {
        return isRunning();
    }

    void run();

    // Returned by runThreaded() - loop is the new thread's own
    // RunLoop::current(), thread is the std::thread actually running it
    // (owned by the caller; move-only, same as std::thread itself). A
    // plain struct rather than std::pair<RunLoop*, std::thread> so
    // callers get named .loop/.thread instead of .first/.second.
    struct RunLoopThread {
        RunLoop* loop = nullptr;
        std::thread thread;
    };

    // Variation on run(): spawns a new std::thread that becomes that
    // thread's RunLoop::current() and run()s it, returning as soon as
    // the pointer is valid (not once the loop has actually started
    // pumping - call waitForStart() on it first before post()/postIdle()).
    static RunLoopThread runThreaded();

    // The RunLoop actively pumping messages on the calling thread right
    // now, or nullptr if none is - thread-local, set for the whole
    // duration of whichever RunLoop instance's run() is executing on this
    // thread (see run()'s own implementation). Works the same regardless
    // of who owns that instance - Application's own runLoop_ member (the
    // usual case), or a standalone RunLoop a caller constructs and runs
    // itself on its own dedicated thread with no Application/Frame
    // involved at all (e.g. a RootView hosted inside another process's
    // HWND). Lets code that needs "whatever loop is live right now"
    // (scheduleRepaint()'s idle task, Caret's blink timer, ScrollBar/
    // Stepper auto-repeat, hotkey Action registration, ...) work
    // correctly in either configuration without hardcoding
    // Application::instance().runLoop().
    static RunLoop& current();

    static RunLoop* runLoopFromThread(size_t threadId);

    void waitForStart();

    // Enqueues task to run on the loop's thread and wakes the loop.
    void post(std::function<void()> task) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks_.push_back(std::move(task));
        }
        postTaskMsg();
    }



    //a blocking post that allows one thread to wait for the post to complete
    //and cau return a value if the function (Func) returns one.
    template <typename Func>
    auto postAndWait(Func&& funcPtr) {
        using ReturnType = decltype(funcPtr());
        std::mutex mtx;
        std::condition_variable cv;
        if constexpr (std::is_void_v<ReturnType>) {
            post([&funcPtr, &cv, &mtx]() {
                    funcPtr();
                    std::lock_guard<std::mutex> lock(mtx);
                    cv.notify_all();
                });

            runTillNotified(cv, mtx);
        }
        else {
            ReturnType result{};

            post([&funcPtr, &result, &cv, &mtx]() {
                    result = funcPtr();
                    std::lock_guard<std::mutex> lock(mtx);
                    cv.notify_all();                    
                });

            runTillNotified(cv, mtx);
            return result;
        }
    }

    // Enqueues task to run on the loop's own thread every time the loop is
    // idle (no pending Windows messages) - see idleProcessing() - until it
    // reports it's done
    void postIdle(std::function<bool()> task) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            idleTasks_.push_back(std::move(task));
        }
        postTaskMsg();
    }

    // Opaque handle to a still-running postDelayed() timer - accepted by
    // cancelDelayed(). kInvalidTimerHandle is never a real handle
    // postDelayed() itself returns.
    using TimerHandle = std::uintptr_t;
    static constexpr TimerHandle kInvalidTimerHandle = 0;

    // Like postIdle(), but task only actually runs once per interval has
    // elapsed, rather than on every idle tick 
    TimerHandle postDelayed(std::chrono::milliseconds interval, std::function<bool()> task);

    // Cancels a timer started via postDelayed() before it finishes on its
    // own - a no-op if handle is kInvalidTimerHandle or already
    // finished/cancelled. Same thread restriction as postDelayed() itself.
    void cancelDelayed(TimerHandle handle);

    // Internal: called by the platform timer callback when a postDelayed() timer fires. Not for application code.
    static void timerFired(TimerHandle idEvent);

    // Asks the loop to exit; run() returns once it processes this.
    void quit() {
        postQuitMsg();
    }

    // Registers action so run()'s own message pump matches its
    // hotkey()/hotkeyMask() (see Action::matchesHotkey()) against every
    // incoming WM_KEYDOWN/WM_SYSKEYDOWN and calls its perform() on a
    // match - see run()'s WM_KEYDOWN/WM_SYSKEYDOWN case. Not owned - a
    // caller whose Action is about to be destroyed must unregisterAction()
    // it first. Registering the same action twice is a no-op.
    void registerAction(Action* action);

    // Undoes registerAction() - a no-op if action isn't currently
    // registered (or is nullptr).
    void unregisterAction(Action* action);

    // Performs the first registerAction()'d Action whose hotkey matches, and says whether one did - the key is then
    // used up, even if that Action is disabled. For the platform's key handling (the Windows pump, the Mac's views);
    // applications don't call it.
    bool dispatchHotkey(std::uint32_t virtualKey, std::uint32_t keyMask);

    // Runs a nested modal message loop directly on the calling thread -
    
    bool runModal(NativeWindowHandle modalHandle, NativeWindowHandle ownerHandle, std::function<bool()> isDone);

    // Fired right as run()'s own message pump starts/ends - see run().
    RunLoopDelegate onStart;

    // Fired exactly once, the one place run() ever sees WM_QUIT (see
    // run()'s comment on why every other "quit" path funnels through
    // there too). canQuit starts true; a subscriber that sets it false
    // vetoes ending run() - since WM_QUIT itself is already consumed by
    // the time this fires, "vetoing" just means run() keeps pumping as
    // if nothing happened, not that the quit request is somehow retried
    // later.
    RunLoopEndingDelegate onEnding;

    // Fired right before run() returns, once its pump has actually ended.
    RunLoopDelegate onEnd;

    // Fired right as runModal() starts/ends - see runModal().
    RunLoopDelegate onModalStart;

    // Fired when modalHandle is about to receive a WM_CLOSE runModal()
    // is watching for (see runModal()'s modalHandle parameter) - covers
    // both a real titlebar X click and Escape (translated into the same
    // WM_CLOSE). canClose starts true; a subscriber that sets it false
    // vetoes it: the WM_CLOSE is swallowed before ever reaching
    // modalHandle's own WndProc, so nothing closes and the modal loop
    // keeps running.
    RunLoopEndingDelegate onModalEnding;

    // Fired right before runModal() returns, once its loop has actually
    // ended and owner has been re-enabled.
    RunLoopDelegate onModalEnd;
private:

    RunLoop();
    ~RunLoop();

    void drainTasks();

    size_t threadId_ = 0;

    std::mutex mutex_;
    std::condition_variable startedCv_;
    bool started_ = false;
    std::deque<std::function<void()>> tasks_;
    std::deque<std::function<bool()>> idleTasks_;

    // postDelayed()'s live timers, keyed by the handle ::SetTimer()
    // returned. Only ever touched from this RunLoop's own thread (see
    // postDelayed()'s own doc comment on why it doesn't support being
    // called cross-thread the way tasks_/idleTasks_ do) - no mutex_
    // guarding this one.
    std::unordered_map<TimerHandle, std::function<bool()>> timerTasks_;

    // registerAction()'d Actions - checked against every WM_KEYDOWN/
    // WM_SYSKEYDOWN in run(). Not owned; see registerAction()'s own doc
    // comment. Only ever touched from this RunLoop's own thread, same
    // as timerTasks_ above.
    std::vector<Action*> actions_;
    

    void checkCalledFromLoopThread(const char* what);

    void postTaskMsg() const ;
    void postQuitMsg() const ;

    // Platform hooks, implemented in src/win32/runloop_win32.cpp and src/apple/runloop_apple.cpp. Everything else in
    // RunLoop (task/idle queues, timer bookkeeping, actions) is shared in src/runloop.cpp.
    void initPlatform();                                                   // called by the constructor, on the loop's thread
    static size_t currentThreadId();                                       // id of the calling thread, as threadId_ stores it
    TimerHandle startTimer(std::chrono::milliseconds interval);            // periodic; returns kInvalidTimerHandle on failure
    void stopTimer(TimerHandle handle);

    // Opaque per-platform state, created by the constructor on the loop's own thread (null on Windows).
    std::shared_ptr<void> platform_;

    // Runs a single queued idle task, if any - not the whole queue at
    // once. run()'s idle loop calls this repeatedly (see hasIdleTasks()),
    // checking for a pending Windows message between each call, so a long
    // run of idle work stays interruptible instead of hogging the loop
    // until it's all done. The task is popped from the front and, if it
    // reports it isn't finished (returns false), pushed back onto the
    // back of the queue rather than left in place - so with more than one
    // idle task queued, they interleave round-robin instead of one
    // starving the rest until it completes.
    void idleProcessing();

    // Whether any idle tasks are still queued; drives run()'s idle loop -
    // it keeps calling idleProcessing() while this is true.
    bool hasIdleTasks();


    void runTillNotified(std::condition_variable& cv, std::mutex& mtx);

};

}
