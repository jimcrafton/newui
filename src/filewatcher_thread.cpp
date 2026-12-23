// FileWatcher's worker on Windows and Linux: one thread per watch, which waits for the OS's notifications
// (filewatcher_platform.h), coalesces and debounces them. macOS has its own (macos/filewatcher_macos.cpp).
#include "newui/filewatcher.h"
#include "filewatcher_internal.h"
#include "filewatcher_platform.h"
#include "newui/runloop.h"
#include "newui/utils.h"

#include <chrono>
#include <future>
#include <thread>
#include <vector>

namespace newui {

using namespace filewatch;

struct FileWatcher::Watch::Native {
    detail::FileWatchSourcePtr source;
    std::thread thread;
};

FileWatcher::Watch::Watch() : native(std::make_unique<Native>()) {}

FileWatcher::Watch::~Watch()
{
    if (native->thread.joinable()) {
        detail::stopFileWatch(*native->source);
        native->thread.join();
    }
}

namespace {

    void parse(const std::vector<detail::RawFileEvent>& events, std::string& pendingOld,
               const PathFilter& accepts, Pending& pending)
    {
        using Action = FileWatcher::Action;
        using Kind = detail::RawFileEvent::Kind;
        for (const detail::RawFileEvent& event : events) {
            const std::string& path = event.path;
            switch (event.kind) {
            case Kind::Added:
                if (accepts(path)) pending.add(Action::Added, path);
                break;
            case Kind::Removed:
                if (accepts(path)) pending.add(Action::Removed, path);
                break;
            case Kind::Modified:
                if (accepts(path)) pending.add(Action::Modified, path);
                break;
            case Kind::RenamedFrom:
                if (!pendingOld.empty() && accepts(pendingOld)) pending.add(Action::Removed, pendingOld);   // moved away
                pendingOld = path;
                break;
            case Kind::RenamedTo: {
                // a rename can move a file into or out of what is accepted
                const bool newAccepted = accepts(path);
                const bool oldAccepted = !pendingOld.empty() && accepts(pendingOld);
                if (newAccepted && oldAccepted) pending.add(Action::Renamed, path, pendingOld);
                else if (newAccepted) pending.add(Action::Added, path);
                else if (oldAccepted) pending.add(Action::Removed, pendingOld);
                pendingOld.clear();
                break;
            }
            }
        }
    }

}

FileWatcher::Watch* FileWatcher::startWatch(const std::string& folder, const Options& options, bool filesOnly)
{
    auto created = std::make_unique<Watch>();
    created->root = normalizePath(folder);
    created->options = options;
    created->filesOnly = filesOnly;
    created->native->source = detail::openFileWatch(created->root, options.recursive);
    if (!created->native->source) return nullptr;

    Watch* raw = created.get();
    std::shared_ptr<State> state = state_;
    RunLoop* loop = &loop_;
    FileWatcher* self = this;

    // The worker: reads OS notifications, coalesces them, and once things go quiet posts the batch.
    std::promise<void> listeningPromise;
    std::future<void> listening = listeningPromise.get_future();
    raw->native->thread = std::thread([raw, state, loop, self, listeningPromise = std::move(listeningPromise)]() mutable {
        detail::FileWatchSource& source = *raw->native->source;
        using Clock = std::chrono::steady_clock;
        const std::chrono::milliseconds debounce = raw->options.debounce;
        const PathFilter accepts = [raw](const std::string& path) {
            if (raw->filesOnly && !raw->tracks(path)) return false;
            return !(raw->options.ignore && raw->options.ignore(path));
        };
        Pending pending;
        std::string pendingOld;
        Clock::time_point firstPending;
        bool pendingOverflow = false;

        auto flush = [&]() {
            // A rename whose other half never came moved the file out of the watched folder.
            if (!pendingOld.empty()) {
                if (accepts(pendingOld)) pending.add(Action::Removed, pendingOld);
                pendingOld.clear();
            }
            FileWatcher::Changes batch = pending.take();
            if (pendingOverflow) batch.push_back(FileWatcher::Change{ Action::Overflow, raw->root, std::string() });
            pendingOverflow = false;
            if (batch.empty()) return;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->ready.insert(state->ready.end(), batch.begin(), batch.end());
            }
            // Runs on the loop's thread: hands everything ready to onChanged.
            loop->post(fireOnChangedTask(state, self));
        };

        const bool started = detail::startFileWatch(source);
        listeningPromise.set_value();
        std::vector<detail::RawFileEvent> events;
        bool running = started;
        while (running) {
            std::chrono::milliseconds timeout(-1);
            if (!pending.empty() || pendingOverflow || !pendingOld.empty()) {
                const std::chrono::milliseconds waited =
                    std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - firstPending);
                const std::chrono::milliseconds left = debounce * kMaxDelayFactor - waited;
                const std::chrono::milliseconds wait = left < debounce ? left : debounce;
                timeout = wait.count() > 0 ? wait : std::chrono::milliseconds(0);
            }
            events.clear();
            switch (detail::waitForFileEvents(source, timeout, events)) {
            case detail::FileWatchWait::Stopped:
            case detail::FileWatchWait::Failed:
                running = false;
                break;
            case detail::FileWatchWait::Timeout:
                flush();
                break;
            case detail::FileWatchWait::Overflow:
                if (pending.empty() && !pendingOverflow && pendingOld.empty()) firstPending = Clock::now();
                pendingOverflow = true;
                break;
            case detail::FileWatchWait::Events:
                if (pending.empty() && !pendingOverflow && pendingOld.empty()) firstPending = Clock::now();
                parse(events, pendingOld, accepts, pending);
                break;
            }
        }
        if (started) detail::finishFileWatch(source);
    });
    listening.wait();   // events before the first read is posted would be lost

    watches_.push_back(std::move(created));
    return raw;
}

}
