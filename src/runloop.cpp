#include "newui/runloop.h"
#include "newui/action.h"
#include "newui/keyboard_constants.h"
#include "newui/uiinputmanager.h"
#include <algorithm>
#include <unordered_map>


namespace newui {

    std::mutex g_runLoopMapMutex;
    std::unordered_map<size_t, RunLoop*> g_runLoopMap;


    RunLoop::RunLoop()
    {
        threadId_ = currentThreadId();
        initPlatform();
        std::lock_guard<std::mutex> lock(g_runLoopMapMutex);
        g_runLoopMap.emplace(threadId_, this);
    }

    RunLoop::~RunLoop()
    {
        std::lock_guard<std::mutex> lock(g_runLoopMapMutex);
        g_runLoopMap.erase(threadId_);
    }

    void RunLoop::drainTasks() {
        // One at a time, so a task that cancels another's posts (by freeing its owner) withdraws them before they run.
        // Only what was queued when the drain began: anything posted meanwhile waits for the next drain.
        std::uint64_t last = 0;
        {
            std::lock_guard<std::mutex> lock(mutex_);
            last = taskSequence_;
        }
        for (;;) {
            std::function<void()> fn;
            {
                std::lock_guard<std::mutex> lock(mutex_);
                if (tasks_.empty() || tasks_.front().sequence > last) {
                    return;
                }
                fn = std::move(tasks_.front().fn);
                tasks_.pop_front();
            }
            if (fn) {
                fn();
            }
        }
    }

    void RunLoop::cancelPosts(const void* owner) {
        if (owner == nullptr) {
            return;
        }
        {
            std::lock_guard<std::mutex> lock(mutex_);
            tasks_.erase(std::remove_if(tasks_.begin(), tasks_.end(),
                [owner](const Task& task) { return task.owner == owner; }), tasks_.end());
            idleTasks_.erase(std::remove_if(idleTasks_.begin(), idleTasks_.end(),
                [owner](const IdleTask& task) { return task.owner == owner; }), idleTasks_.end());
            if (runningOwner_ == owner) {
                runningCancelled_ = true;
            }
        }
        for (auto it = timerTasks_.begin(); it != timerTasks_.end();) {
            if (it->second.owner == owner) {
                stopTimer(it->first);
                it = timerTasks_.erase(it);
            } else {
                ++it;
            }
        }
    }

    void RunLoop::waitForStart()
    {
        std::unique_lock<std::mutex> lock(mutex_);
        if (!started_) {
            startedCv_.wait(lock, [this] { return started_; });
        }   
    }

    RunLoop& RunLoop::current()
    {
        thread_local RunLoop currentThreadRunLoop;
        return currentThreadRunLoop;
    }

    RunLoop::RunLoopThread RunLoop::runThreaded()
    {
        std::promise<RunLoop*> loopPromise;
        std::future<RunLoop*> loopFuture = loopPromise.get_future();

        std::thread t([promise = std::move(loopPromise)]() mutable {
            RunLoop& loop = RunLoop::current();
            // threadId_ is already set (RunLoop::current()'s constructor
            // ran above) - safe to hand the pointer out now, before
            // run() itself has actually started pumping.
            promise.set_value(&loop);
            loop.run();
            });

        RunLoop* loop = loopFuture.get();
        return RunLoopThread{ loop, std::move(t) };
    }

    RunLoop* RunLoop::runLoopFromThread(size_t threadId)
    {
        RunLoop* result = nullptr;

        std::lock_guard<std::mutex> lock(g_runLoopMapMutex);
        auto found = g_runLoopMap.find(threadId);
        if (found != g_runLoopMap.end()) {
            result = found->second;
        }

        return result;
    }

    void RunLoop::checkCalledFromLoopThread(const char* what) {
        {
            std::lock_guard<std::mutex> lock(mutex_);
            if (!started_) {
                throw std::runtime_error(std::string("newui::RunLoop::") + what + " called before run()");
            }
        }
        if (currentThreadId() != threadId_) {
            throw std::runtime_error(std::string("newui::RunLoop::") + what + " called from a different thread than run()");
        }
    }

    RunLoop::TimerHandle RunLoop::postDelayed(const void* owner, std::chrono::milliseconds interval, std::function<bool()> task) {
        checkCalledFromLoopThread("postDelayed");

        TimerHandle handle = startTimer(interval);
        if (handle == kInvalidTimerHandle) {
            throw std::runtime_error("newui::RunLoop::postDelayed: could not start the platform timer");
        }

        timerTasks_[handle] = TimerTask{ owner, std::move(task) };
        return handle;
    }

    void RunLoop::cancelDelayed(TimerHandle handle) {
        checkCalledFromLoopThread("cancelDelayed");

        if (handle == kInvalidTimerHandle) {
            return;
        }

        auto it = timerTasks_.find(handle);
        if (it == timerTasks_.end()) {
            return;
        }

        stopTimer(handle);
        timerTasks_.erase(it);
    }

    void RunLoop::timerFired(TimerHandle idEvent) {
        auto& loop = RunLoop::current();
        if (!loop) {
            return;
        }
        auto it = loop.timerTasks_.find(idEvent);
        if (it == loop.timerTasks_.end()) {
            return;
        }

        // Copied out rather than invoked in place - task itself may call
        // postDelayed()/cancelDelayed() (e.g. rescheduling itself, or
        // cancelling a *different* still-live timer), either of which
        // would otherwise mutate timerTasks_ out from under the iterator
        // this holds. The map's own entry for idEvent, if task() leaves it
        // alone, still holds the real std::function untouched throughout.
        std::function<bool()> task = it->second.fn;
        bool finished = task();
        if (finished) {
            loop.stopTimer(idEvent);
            loop.timerTasks_.erase(idEvent);
        }
        // Not finished: the platform timer is periodic and re-arms itself at the same interval - nothing further to do.
    }

    bool RunLoop::dispatchHotkey(const View* target, std::uint32_t virtualKey, std::uint32_t keyMask) {
        return UIInputManager::instance().routeHotkeyDown(target, keyMask, virtualKey);
    }

	void RunLoop::idleProcessing()
	{
		IdleTask task;
		{
			std::lock_guard<std::mutex> lock(mutex_);
			if (idleTasks_.empty()) {
				return;
			}
			task = std::move(idleTasks_.front());
			idleTasks_.pop_front();
			runningOwner_ = task.owner;
			runningCancelled_ = false;
		}

		if (!task.fn) {
			return;
		}

		bool complete = task.fn();
		std::lock_guard<std::mutex> lock(mutex_);
		if (!complete && !(runningCancelled_ && runningOwner_ == task.owner)) {
			idleTasks_.push_back(std::move(task));
		}
		runningOwner_ = nullptr;
		runningCancelled_ = false;
	}

	bool RunLoop::hasIdleTasks()
	{
		std::lock_guard<std::mutex> lock(mutex_);
		return !idleTasks_.empty();
	}

}
