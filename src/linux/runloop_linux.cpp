// The Linux half of RunLoop (docs/linux-wayland-port-plan.md section 6). Everything platform-independent (task/idle
// queues, timer bookkeeping, registered actions) is in src/runloop.cpp.
//
// Each loop waits in poll() on an eventfd that post()/postIdle()/quit() write to from any thread. postDelayed() timers
// are a table on the loop's own thread: poll()'s timeout is the time until the next one is due, so no timerfd is
// needed. Between waits one idle task runs (the same round-robin idleProcessing() the other platforms use), and while
// idle work is pending the wait is only a short slice.
// The loop on the thread that connected to the display also waits on the display's fd (displaysource.h: the Wayland
// backend's prepare_read / flush / poll / read_events or cancel_read / dispatch_pending).
// Other fds join the same poll() as PollWatches (displaysource.h): the portals' D-Bus connection (portal_linux.cpp).
#include "newui/runloop.h"
#include "displaysource.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <unistd.h>

#include <algorithm>
#include <atomic>
#include <cerrno>
#include <cstdint>
#include <stdexcept>
#include <unordered_map>
#include <vector>

namespace newui {

    namespace {

        using Clock = std::chrono::steady_clock;

        struct Timer {
            std::chrono::milliseconds interval;
            Clock::time_point due;
        };

        // Everything the platform half needs per RunLoop. Created by the constructor, so on the loop's own thread.
        struct LinuxPlatform {
            int wakeFd = -1;                                         // eventfd: post()/quit() from any thread
            std::atomic<bool> quitRequested{false};
            std::unordered_map<RunLoop::TimerHandle, Timer> timers;  // loop thread only
            RunLoop::TimerHandle nextTimer = 1;

            ~LinuxPlatform() {
                if (wakeFd >= 0) {
                    ::close(wakeFd);
                }
            }

            void wake() const {
                const std::uint64_t one = 1;
                // Only fails if the counter would overflow, which still leaves the fd readable: the wake-up isn't lost.
                [[maybe_unused]] const ssize_t written = ::write(wakeFd, &one, sizeof(one));
            }
        };

        LinuxPlatform& state(const std::shared_ptr<void>& platform) { return *static_cast<LinuxPlatform*>(platform.get()); }

        constexpr std::chrono::milliseconds kIdleSlice(1);   // how long to wait before giving pending idle work another turn

        // The display connection and the thread whose loop serves it (displaysource.h).
        detail::DisplaySource* displaySource = nullptr;
        size_t displayThread = 0;

        // Each thread's poll watches (displaysource.h).
        thread_local std::vector<detail::PollWatch*> pollWatches;

    }

    namespace detail {

        void setDisplaySource(DisplaySource* source) {
            displaySource = source;
            displayThread = source != nullptr ? static_cast<size_t>(::gettid()) : 0;
        }

        void addPollWatch(PollWatch* watch) {
            if (std::find(pollWatches.begin(), pollWatches.end(), watch) == pollWatches.end()) {
                pollWatches.push_back(watch);
            }
        }

        void removePollWatch(PollWatch* watch) {
            pollWatches.erase(std::remove(pollWatches.begin(), pollWatches.end(), watch), pollWatches.end());
        }

    }

    void RunLoop::initPlatform() {
        auto platform = std::make_shared<LinuxPlatform>();
        platform->wakeFd = ::eventfd(0, EFD_CLOEXEC | EFD_NONBLOCK);
        if (platform->wakeFd < 0) {
            throw std::runtime_error("RunLoop: eventfd() failed");
        }
        platform_ = std::move(platform);
    }

    size_t RunLoop::currentThreadId() {
        return static_cast<size_t>(::gettid());
    }

    RunLoop::TimerHandle RunLoop::startTimer(std::chrono::milliseconds interval) {
        LinuxPlatform& p = state(platform_);
        const TimerHandle handle = p.nextTimer++;
        // Periodic, as on the other platforms; a zero interval would never let the loop wait.
        const std::chrono::milliseconds period = std::max(interval, std::chrono::milliseconds(1));
        p.timers[handle] = Timer{ period, Clock::now() + period };
        return handle;
    }

    void RunLoop::stopTimer(TimerHandle handle) {
        state(platform_).timers.erase(handle);
    }

    void RunLoop::postTaskMsg() const {
        state(platform_).wake();
    }

    void RunLoop::postQuitMsg() const {
        LinuxPlatform& p = state(platform_);
        p.quitRequested = true;
        p.wake();
    }

    namespace {

        // One wait-and-dispatch pass on loop's own thread: sleeps until the wake fd is signalled, a timer is due, or
        // limit passes (a negative limit waits for one of the first two), then runs posted tasks and due timers.
        void pumpOnce(RunLoop& loop, LinuxPlatform& p, std::chrono::milliseconds limit,
                      void (RunLoop::*drain)(), void (*fire)(RunLoop::TimerHandle)) {
            int timeout = limit.count() < 0 ? -1 : static_cast<int>(limit.count());
            if (!p.timers.empty()) {
                Clock::time_point next = Clock::time_point::max();
                for (const auto& entry : p.timers) {
                    next = std::min(next, entry.second.due);
                }
                const auto untilNext = std::chrono::ceil<std::chrono::milliseconds>(next - Clock::now());
                const int timerTimeout = static_cast<int>(std::max<std::chrono::milliseconds::rep>(untilNext.count(), 0));
                timeout = timeout < 0 ? timerTimeout : std::min(timeout, timerTimeout);
            }

            // fds[0]: the wake fd; fds[1]: the display (or unused); then one per poll watch.
            std::vector<pollfd> fds = { { p.wakeFd, POLLIN, 0 }, { -1, 0, 0 } };
            detail::DisplaySource* display = displaySource != nullptr && displayThread == static_cast<size_t>(::gettid())
                ? displaySource : nullptr;
            if (display != nullptr) {
                bool wantWrite = false;
                const int fd = display->prepare(wantWrite);
                if (fd >= 0) {
                    fds[1] = { fd, short(POLLIN | (wantWrite ? POLLOUT : 0)), 0 };
                } else {
                    display = nullptr;
                }
            }
            const std::vector<detail::PollWatch*> watches = pollWatches;
            for (detail::PollWatch* watch : watches) {
                short events = 0;
                int watchTimeout = -1;
                const int fd = watch->prepare(events, watchTimeout);
                fds.push_back({ fd, events, 0 });
                if (watchTimeout >= 0) {
                    timeout = timeout < 0 ? watchTimeout : std::min(timeout, watchTimeout);
                }
            }
            // poll() ignores negative fds, so an unused display slot is harmless.
            const int ready = ::poll(fds.data(), nfds_t(fds.size()), timeout);
            if (display != nullptr) {
                // Events first: input and configures that arrived with the tasks are older than what the tasks do.
                display->finish(ready > 0 && (fds[1].revents & (POLLIN | POLLERR | POLLHUP)) != 0);
            }
            for (std::size_t i = 0; i < watches.size(); ++i) {
                // One may have gone (removed by an earlier one's work).
                if (std::find(pollWatches.begin(), pollWatches.end(), watches[i]) != pollWatches.end()) {
                    watches[i]->ready(ready > 0 ? fds[2 + i].revents : 0);
                }
            }
            if (ready > 0 && (fds[0].revents & POLLIN) != 0) {
                std::uint64_t count = 0;
                [[maybe_unused]] const ssize_t got = ::read(p.wakeFd, &count, sizeof(count));
                (loop.*drain)();
            }

            // Due timers, collected first: a timer's task can start or stop timers (its own included).
            const Clock::time_point now = Clock::now();
            std::vector<RunLoop::TimerHandle> due;
            for (const auto& entry : p.timers) {
                if (entry.second.due <= now) {
                    due.push_back(entry.first);
                }
            }
            std::sort(due.begin(), due.end());   // oldest first, for a stable order
            for (RunLoop::TimerHandle handle : due) {
                auto it = p.timers.find(handle);
                if (it == p.timers.end()) {
                    continue;   // stopped by an earlier timer's task
                }
                // Re-armed from now, not from when it was due, so a loop that fell behind doesn't fire a burst.
                it->second.due = now + it->second.interval;
                fire(handle);
            }
            // Read again: a task may have closed the connection.
            if (displaySource != nullptr && displayThread == static_cast<size_t>(::gettid())) {
                displaySource->flush();
            }
        }

    }

    void RunLoop::run() {
        LinuxPlatform& p = state(platform_);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = true;
        }
        startedCv_.notify_all();
        onStart(*this);

        bool done = false;
        while (!done) {
            // Sleep until something (a posted task, a timer, quit()) needs us - or, while idle work is pending, only
            // briefly, so it keeps getting turns without spinning.
            pumpOnce(*this, p, hasIdleTasks() ? kIdleSlice : std::chrono::milliseconds(-1), &RunLoop::drainTasks,
                     &RunLoop::timerFired);
            idleProcessing();

            if (p.quitRequested.exchange(false)) {
                // The only place a quit request is seen, as with the Windows pump's WM_QUIT: a subscriber can veto it,
                // which just means keep pumping (the request is consumed, not retried).
                bool canQuit = true;
                onEnding(*this, canQuit);
                done = canQuit;
            }
        }

        // Timers still outstanding belong to a loop that's no longer being pumped.
        p.timers.clear();
        timerTasks_.clear();

        onEnd(*this);

        {
            std::lock_guard<std::mutex> lock(mutex_);
            started_ = false;
        }
    }

    // A nested pump. On the display's thread the display shows the modal window and makes the owner refuse input for
    // the duration (Wayland: WaylandConnection::beginModal()); without one there is only the pump.
    bool RunLoop::runModal(NativeWindowHandle modalHandle, NativeWindowHandle ownerHandle, std::function<bool()> isDone) {
        checkCalledFromLoopThread("runModal");
        LinuxPlatform& p = state(platform_);

        onModalStart(*this);

        detail::DisplaySource* display =
            displaySource != nullptr && displayThread == static_cast<size_t>(::gettid()) ? displaySource : nullptr;
        if (display != nullptr) {
            display->beginModal(modalHandle, ownerHandle);
        }

        bool quitSeen = false;
        while (!isDone()) {
            pumpOnce(*this, p, hasIdleTasks() ? kIdleSlice : std::chrono::milliseconds(50), &RunLoop::drainTasks,
                     &RunLoop::timerFired);
            idleProcessing();
            if (p.quitRequested.load()) {
                // Leave the request in place so the outer run() still sees it once this call unwinds.
                quitSeen = true;
                break;
            }
        }

        // Read again: the connection may have gone meanwhile.
        if (display != nullptr && display == displaySource) {
            display->endModal();
        }

        onModalEnd(*this);

        return !quitSeen;
    }

    void RunLoop::runTillNotified(std::condition_variable& cv, std::mutex& mtx) {
        LinuxPlatform& p = state(platform_);
        for (;;) {
            std::unique_lock<std::mutex> lock(mtx);
            auto waitUntil = std::chrono::steady_clock::now() + std::chrono::milliseconds(100);
            if (cv.wait_until(lock, waitUntil) == std::cv_status::no_timeout) {
                return;
            }
            lock.unlock();

            // Called on the loop's own thread, which is blocked here: keep servicing it so posted work can run.
            pumpOnce(*this, p, std::chrono::milliseconds(0), &RunLoop::drainTasks, &RunLoop::timerFired);
        }
    }

}
