// The Apple half of RunLoop, built on CFRunLoop. Everything platform-independent (task/idle queues, timer bookkeeping,
// registered actions) is in src/runloop.cpp.
//
// run() drives the calling thread's CFRunLoop in short slices: a version-0 source wakes it for post()/quit(), CFRunLoopTimers
// back postDelayed(), and between slices one idle task runs (the same round-robin idleProcessing() the Windows pump uses).
// When the application has registered its event pump (mainloop.h), the main thread's run() hands over to it instead
// (-[NSApp run] on macOS): the same source, timers and idle tasks are then serviced by AppKit's run loop.
// Hotkey Actions are matched by the views that get the keys (rootview_macos.mm), through dispatchHotkey().
// TODO(macport): runModal()'s owner-disabling.
#include "newui/runloop.h"
#include "mainloop.h"

#include <CoreFoundation/CoreFoundation.h>
#include <pthread.h>

#include <atomic>
#include <unordered_map>

namespace newui {

    namespace detail {

        namespace {
            const MainEventLoop* registeredMainEventLoop = nullptr;
        }

        void setMainEventLoop(const MainEventLoop* loop) { registeredMainEventLoop = loop; }
        const MainEventLoop* mainEventLoop() { return registeredMainEventLoop; }

    }

    namespace {

        // Everything the platform half needs per RunLoop. Created by the constructor, so on the loop's own thread:
        // loop is that thread's CFRunLoop.
        struct ApplePlatform {
            RunLoop* owner = nullptr;
            CFRunLoopRef loop = nullptr;
            CFRunLoopSourceRef source = nullptr;
            std::atomic<bool> quitRequested{false};
            int modalDepth = 0;  // loop thread only
            const detail::MainEventLoop* mainLoop = nullptr;  // set while run() is driven by the application's pump
            std::unordered_map<RunLoop::TimerHandle, CFRunLoopTimerRef> timers;  // loop thread only
            RunLoop::TimerHandle nextTimer = 1;

            ~ApplePlatform() {
                for (auto& entry : timers) {
                    CFRunLoopTimerInvalidate(entry.second);
                    CFRelease(entry.second);
                }
                if (source != nullptr) {
                    CFRunLoopSourceInvalidate(source);
                    CFRelease(source);
                }
                if (loop != nullptr) {
                    CFRelease(loop);
                }
            }
        };

        ApplePlatform& state(const std::shared_ptr<void>& platform) { return *static_cast<ApplePlatform*>(platform.get()); }

        constexpr CFTimeInterval kForever = 1.0e10;
        constexpr CFTimeInterval kIdleSlice = 0.001;  // how long to wait before giving pending idle work another turn

    }

    void RunLoop::initPlatform() {
        auto platform = std::make_shared<ApplePlatform>();
        platform->owner = this;
        platform->loop = CFRunLoopGetCurrent();
        CFRetain(platform->loop);

        CFRunLoopSourceContext context = {};
        context.info = platform.get();
        // Runs on the loop's thread whenever post()/postIdle()/quit() signalled it: drain the posted tasks.
        context.perform = [](void* info) {
            auto* p = static_cast<ApplePlatform*>(info);
            p->owner->drainTasks();
            // Under the application's pump nothing else looks at a quit request, so it is answered here.
            if (p->mainLoop != nullptr && p->modalDepth == 0 && p->quitRequested.exchange(false)) {
                bool canQuit = true;
                p->owner->onEnding(*p->owner, canQuit);
                if (canQuit) {
                    p->mainLoop->stop();
                }
            }
        };
        platform->source = CFRunLoopSourceCreate(kCFAllocatorDefault, 0, &context);
        CFRunLoopAddSource(platform->loop, platform->source, kCFRunLoopCommonModes);

        platform_ = std::move(platform);
    }

    size_t RunLoop::currentThreadId() {
        std::uint64_t id = 0;
        pthread_threadid_np(nullptr, &id);
        return static_cast<size_t>(id);
    }

    RunLoop::TimerHandle RunLoop::startTimer(std::chrono::milliseconds interval) {
        ApplePlatform& p = state(platform_);
        TimerHandle handle = p.nextTimer++;

        CFRunLoopTimerContext context = {};
        context.info = reinterpret_cast<void*>(handle);
        CFTimeInterval seconds = static_cast<CFTimeInterval>(interval.count()) / 1000.0;
        CFRunLoopTimerRef timer = CFRunLoopTimerCreate(
            kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + seconds, seconds, 0, 0,
            [](CFRunLoopTimerRef, void* info) { RunLoop::timerFired(reinterpret_cast<TimerHandle>(info)); }, &context);
        if (timer == nullptr) {
            return kInvalidTimerHandle;
        }
        CFRunLoopAddTimer(p.loop, timer, kCFRunLoopCommonModes);
        p.timers[handle] = timer;
        return handle;
    }

    void RunLoop::stopTimer(TimerHandle handle) {
        ApplePlatform& p = state(platform_);
        auto it = p.timers.find(handle);
        if (it == p.timers.end()) {
            return;
        }
        CFRunLoopTimerInvalidate(it->second);
        CFRelease(it->second);
        p.timers.erase(it);
    }

    void RunLoop::postTaskMsg() const {
        ApplePlatform& p = state(platform_);
        CFRunLoopSourceSignal(p.source);
        CFRunLoopWakeUp(p.loop);
    }

    void RunLoop::postQuitMsg() const {
        ApplePlatform& p = state(platform_);
        p.quitRequested = true;
        CFRunLoopSourceSignal(p.source);
        CFRunLoopWakeUp(p.loop);
    }

    void RunLoop::run() {
        ApplePlatform& p = state(platform_);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = true;
        }
        startedCv_.notify_all();
        onStart(*this);

        const detail::MainEventLoop* mainLoop = pthread_main_np() ? detail::mainEventLoop() : nullptr;
        if (mainLoop != nullptr) {
            // Idle work gets one turn each time the loop is about to sleep, i.e. when no input is waiting. While more is
            // pending, this timer (otherwise never due) wakes the loop again shortly.
            CFRunLoopTimerRef wake = CFRunLoopTimerCreate(
                kCFAllocatorDefault, CFAbsoluteTimeGetCurrent() + kForever, kForever, 0, 0,
                [](CFRunLoopTimerRef, void*) {}, nullptr);
            CFRunLoopAddTimer(p.loop, wake, kCFRunLoopCommonModes);

            struct Idle { RunLoop* owner; CFRunLoopTimerRef wake; } idle{this, wake};
            CFRunLoopObserverContext context = {};
            context.info = &idle;
            CFRunLoopObserverRef observer = CFRunLoopObserverCreate(
                kCFAllocatorDefault, kCFRunLoopBeforeWaiting, true, 0,
                [](CFRunLoopObserverRef, CFRunLoopActivity, void* info) {
                    auto* i = static_cast<Idle*>(info);
                    i->owner->idleProcessing();
                    if (i->owner->hasIdleTasks()) {
                        CFRunLoopTimerSetNextFireDate(i->wake, CFAbsoluteTimeGetCurrent() + kIdleSlice);
                    }
                }, &context);
            CFRunLoopAddObserver(p.loop, observer, kCFRunLoopCommonModes);

            p.mainLoop = mainLoop;
            mainLoop->run();
            p.mainLoop = nullptr;

            CFRunLoopObserverInvalidate(observer);
            CFRelease(observer);
            CFRunLoopTimerInvalidate(wake);
            CFRelease(wake);
        }

        bool done = mainLoop != nullptr;
        while (!done) {
            // Sleep until something (a posted task, a timer, quit()) needs us - or, while idle work is pending, only
            // briefly, so it keeps getting turns without spinning.
            CFRunLoopRunInMode(kCFRunLoopDefaultMode, hasIdleTasks() ? kIdleSlice : kForever, true);
            idleProcessing();

            if (p.quitRequested.exchange(false)) {
                // The only place a quit request is seen, same as the Windows pump's WM_QUIT: a subscriber can veto it,
                // which just means keep pumping (the request is consumed, not retried).
                bool canQuit = true;
                onEnding(*this, canQuit);
                done = canQuit;
            }
        }

        // Timers still outstanding belong to a loop that's no longer being pumped.
        for (auto& entry : p.timers) {
            CFRunLoopTimerInvalidate(entry.second);
            CFRelease(entry.second);
        }
        p.timers.clear();
        timerTasks_.clear();

        onEnd(*this);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = false;
        }
    }

    // The window side (sheet or modal session, Escape, vetoes) is the application's: without one there is only the nested pump.
    bool RunLoop::runModal(NativeWindowHandle modal, NativeWindowHandle owner, std::function<bool()> isDone) {
        checkCalledFromLoopThread("runModal");
        ApplePlatform& p = state(platform_);

        onModalStart(*this);

        const detail::MainEventLoop* app = pthread_main_np() ? detail::mainEventLoop() : nullptr;
        void* session = app != nullptr ? app->beginModal(modal, owner) : nullptr;
        ++p.modalDepth;

        bool quitSeen = false;
        while (!isDone()) {
            if (session != nullptr) {
                app->pumpModal(session, hasIdleTasks());
            } else {
                CFRunLoopRunInMode(kCFRunLoopDefaultMode, hasIdleTasks() ? kIdleSlice : 0.05, true);
            }
            idleProcessing();
            if (p.quitRequested.load()) {
                // Leave the request in place so the outer run() still sees it once this call unwinds.
                quitSeen = true;
                break;
            }
        }

        --p.modalDepth;
        if (session != nullptr) {
            app->endModal(session);
        }
        if (p.quitRequested.load()) {
            postQuitMsg();  // for run(), which left it alone meanwhile
        }

        onModalEnd(*this);

        return !quitSeen;
    }

    void RunLoop::runTillNotified(std::condition_variable& cv, std::mutex& mtx) {
        for (;;) {
            std::unique_lock<std::mutex> lock(mtx);
            auto waitUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
            if (cv.wait_until(lock, waitUntil) == std::cv_status::no_timeout) {
                return;
            }
            lock.unlock();

            // Called on the loop's own thread, which is blocked here: keep servicing it so posted work can run.
            while (CFRunLoopRunInMode(kCFRunLoopDefaultMode, 0, true) == kCFRunLoopRunHandledSource) {
            }
        }
    }

}
