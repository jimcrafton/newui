#include "newui/filewatcher.h"
#include "../filewatcher_internal.h"
#include "newui/runloop.h"
#include "newui/utils.h"

#include <CoreServices/CoreServices.h>
#include <dispatch/dispatch.h>
#include <sys/stat.h>

#include <algorithm>
#include <chrono>
#include <climits>
#include <cstdlib>
#include <filesystem>
#include <unordered_set>

// FileWatcher on macOS: one FSEvents stream per watch. Its callbacks and a debounce timer run on a private serial
// queue (so the worker's state needs no lock), and a batch is posted to the RunLoop once things go quiet, exactly
// like the worker thread of the other platforms (filewatcher_thread.cpp).
//
// FSEvents differs from ReadDirectoryChangesW in ways the worker papers over:
//  * it is always recursive and reports real paths (/tmp is /private/tmp): events are filtered to the watch's
//    options and the path is rewritten from the real root back to the root the caller gave;
//  * a path's flags are cumulative, and include events from just before the stream started (a file written, then
//    watched, then written again arrives as Created|Modified; a file created and removed inside one window as
//    Created|Removed, the same as a real removal), so flags cannot tell "added" from "modified" or "removed" from
//    "never was". Instead each worker keeps the set of paths that exist (a scan when the watch starts) and decides by
//    that and by lstat NOW: present and known = modified, present and new = added, gone and known = removed, gone and
//    never seen = nothing;
//  * a rename is two events, the old name (gone) and the new name (present), told apart the same way.

namespace newui {

using namespace filewatch;

namespace detail {
    // macOS file systems ignore case unless formatted otherwise.
    std::string fileKey(const std::string& path) { return toLowerCase(path); }
}

namespace {

    constexpr CFTimeInterval kStreamLatency = 0.05;   // FSEvents' own batching; ours (Options::debounce) is on top

    bool exists(const std::string& path)
    {
        struct stat info;
        return ::lstat(path.c_str(), &info) == 0;
    }

    std::string realPathOf(const std::string& path)
    {
        char buffer[PATH_MAX];
        if (::realpath(path.c_str(), buffer) == nullptr) return std::string();
        return buffer;
    }

    // Everything the callbacks and the timer touch; owned by Native, used only on `queue`.
    struct Worker {
        FileWatcher::Watch* watch = nullptr;
        std::shared_ptr<FileWatcher::State> state;
        RunLoop* loop = nullptr;
        FileWatcher* self = nullptr;
        std::string realRoot;   // what FSEvents reports
        PathFilter accepts;

        std::unordered_set<std::string> known;   // reported (real) paths that exist, as far as the events have told us
        Pending pending;
        std::string pendingOld;       // a rename's old name, waiting for the new one
        FSEventStreamEventId pendingOldId = 0;
        bool pendingOverflow = false;
        std::chrono::steady_clock::time_point firstPending;
        dispatch_source_t timer = nullptr;
        bool timerRunning = false;
        std::function<void()> deliver;   // posts a batch to the loop (set by startWatch: it needs FileWatcher's private task)

        void flush()
        {
            using Action = FileWatcher::Action;
            dropUnmatchedRename();
            FileWatcher::Changes batch = pending.take();
            if (pendingOverflow) batch.push_back(FileWatcher::Change{ Action::Overflow, watch->root, std::string() });
            pendingOverflow = false;
            if (batch.empty()) return;
            {
                std::lock_guard<std::mutex> lock(state->mutex);
                state->ready.insert(state->ready.end(), batch.begin(), batch.end());
            }
            deliver();
        }

        // A rename's old name that never got a new name: the file left the watched folder.
        void dropUnmatchedRename()
        {
            if (!pendingOld.empty() && accepts(pendingOld)) pending.add(FileWatcher::Action::Removed, pendingOld);
            pendingOld.clear();
        }

        // The debounce: wait for `debounce` of quiet, but never longer than kMaxDelayFactor times it in all.
        void armTimer()
        {
            using Clock = std::chrono::steady_clock;
            const std::chrono::milliseconds debounce = watch->options.debounce;
            const std::chrono::milliseconds waited = std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - firstPending);
            const std::chrono::milliseconds left = debounce * kMaxDelayFactor - waited;
            const std::chrono::milliseconds wait = std::max(std::chrono::milliseconds(0), std::min(left, debounce));
            dispatch_source_set_timer(timer, dispatch_time(DISPATCH_TIME_NOW, wait.count() * NSEC_PER_MSEC), DISPATCH_TIME_FOREVER,
                                      NSEC_PER_MSEC);
            if (!timerRunning) {
                timerRunning = true;
                dispatch_resume(timer);
            }
        }

        // The path as the caller knows it, or empty when it is outside the watch (or is the watched folder itself).
        std::string callerPath(const std::string& reported) const
        {
            if (reported.size() <= realRoot.size() || reported.compare(0, realRoot.size(), realRoot) != 0) return std::string();
            std::string relative = reported.substr(realRoot.size());
            if (relative.front() != '/') {
                if (realRoot.back() != '/') return std::string();   // /foo/barbaz is not under /foo/bar
            } else {
                relative.erase(0, 1);
            }
            if (relative.empty()) return std::string();
            if (!watch->options.recursive && relative.find('/') != std::string::npos) return std::string();
            return normalizePath(watch->root + "/" + relative);
        }

        // The paths that exist now (what the events are classified against). Which ones a worker needs follows its
        // options: one folder level unless recursive, and a watchFile() watch only ever asks about its own files.
        void scan()
        {
            namespace fs = std::filesystem;
            std::error_code error;
            if (watch->options.recursive && !watch->filesOnly) {
                fs::recursive_directory_iterator it(realRoot, fs::directory_options::skip_permission_denied, error);
                for (; !error && it != fs::recursive_directory_iterator(); it.increment(error)) known.insert(it->path().generic_string());
            } else {
                fs::directory_iterator it(realRoot, fs::directory_options::skip_permission_denied, error);
                for (; !error && it != fs::directory_iterator(); it.increment(error)) known.insert(it->path().generic_string());
            }
        }

        void handle(const char* reported, FSEventStreamEventFlags flags, FSEventStreamEventId id)
        {
            using Action = FileWatcher::Action;
            if ((flags & (kFSEventStreamEventFlagMustScanSubDirs | kFSEventStreamEventFlagUserDropped |
                          kFSEventStreamEventFlagKernelDropped)) != 0) {
                pendingOverflow = true;
                return;
            }
            const std::string path = callerPath(reported);
            if (path.empty()) return;
            const bool renamed = (flags & kFSEventStreamEventFlagItemRenamed) != 0;
            const bool changed = (flags & (kFSEventStreamEventFlagItemCreated | kFSEventStreamEventFlagItemRemoved |
                                           kFSEventStreamEventFlagItemModified)) != 0;
            const bool present = exists(reported);
            const std::string key = reported;

            if (renamed) {
                if (!present) {   // the old name
                    known.erase(key);
                    dropUnmatchedRename();
                    pendingOld = path;
                    pendingOldId = id;
                    return;
                }
                // the new name: a rename can move a file into or out of what is accepted
                known.insert(key);
                const bool newAccepted = accepts(path);
                const bool oldAccepted = !pendingOld.empty() && accepts(pendingOld);
                if (newAccepted && oldAccepted) pending.add(Action::Renamed, path, pendingOld);
                else if (newAccepted) pending.add(Action::Added, path);
                else if (oldAccepted) pending.add(Action::Removed, pendingOld);
                pendingOld.clear();
                return;
            }
            dropUnmatchedRename();
            if (!changed) return;   // extended attributes, ownership, Finder info...
            const bool wasKnown = known.count(key) != 0;
            if (present) known.insert(key); else known.erase(key);
            if (!accepts(path)) return;
            if (present) pending.add(wasKnown ? Action::Modified : Action::Added, path);
            else if (wasKnown) pending.add(Action::Removed, path);
        }

        void onEvents(std::size_t count, char** paths, const FSEventStreamEventFlags* flags, const FSEventStreamEventId* ids)
        {
            using Clock = std::chrono::steady_clock;
            const bool wasQuiet = pending.empty() && !pendingOverflow && pendingOld.empty();
            for (std::size_t i = 0; i < count; ++i) handle(paths[i], flags[i], ids[i]);
            if (pending.empty() && !pendingOverflow && pendingOld.empty()) return;
            if (wasQuiet) firstPending = Clock::now();
            armTimer();
        }
    };

    void onStreamEvents(ConstFSEventStreamRef, void* info, std::size_t count, void* paths, const FSEventStreamEventFlags flags[],
                        const FSEventStreamEventId ids[])
    {
        static_cast<Worker*>(info)->onEvents(count, static_cast<char**>(paths), flags, ids);
    }

    void onTimer(void* context)
    {
        static_cast<Worker*>(context)->flush();
    }

}

struct FileWatcher::Watch::Native {
    FSEventStreamRef stream = nullptr;
    dispatch_queue_t queue = nullptr;
    std::unique_ptr<Worker> worker;
};

FileWatcher::Watch::Watch() : native(std::make_unique<Native>()) {}

FileWatcher::Watch::~Watch()
{
    Native& n = *native;
    if (n.worker != nullptr && n.worker->timer != nullptr) {
        dispatch_source_cancel(n.worker->timer);
        if (!n.worker->timerRunning) dispatch_resume(n.worker->timer);   // a suspended source cannot be released
    }
    if (n.stream != nullptr) {
        FSEventStreamStop(n.stream);
        FSEventStreamInvalidate(n.stream);
        FSEventStreamRelease(n.stream);
    }
    if (n.queue != nullptr) {
        dispatch_sync_f(n.queue, nullptr, [](void*) {});   // a callback already running finishes before the worker goes
    }
    if (n.worker != nullptr && n.worker->timer != nullptr) dispatch_release(n.worker->timer);
    if (n.queue != nullptr) dispatch_release(n.queue);
}

FileWatcher::Watch* FileWatcher::startWatch(const std::string& folder, const Options& options, bool filesOnly)
{
    auto created = std::make_unique<Watch>();
    created->root = normalizePath(folder);
    created->options = options;
    created->filesOnly = filesOnly;

    struct stat info;
    if (::stat(folder.c_str(), &info) != 0 || !S_ISDIR(info.st_mode)) return nullptr;
    const std::string realRoot = realPathOf(folder);
    if (realRoot.empty()) return nullptr;

    Watch* raw = created.get();
    auto worker = std::make_unique<Worker>();
    worker->watch = raw;
    worker->state = state_;
    worker->loop = &loop_;
    worker->self = this;
    worker->realRoot = normalizePath(realRoot);
    worker->accepts = [raw](const std::string& path) {
        if (raw->filesOnly && !raw->tracks(path)) return false;
        return !(raw->options.ignore && raw->options.ignore(path));
    };
    Worker* w = worker.get();
    std::shared_ptr<State> state = state_;
    RunLoop* loop = &loop_;
    FileWatcher* self = this;
    // Runs on the stream's queue: posts the task that hands everything ready to onChanged on the loop's thread.
    worker->deliver = [state, loop, self]() { loop->post(fireOnChangedTask(state, self)); };

    Watch::Native& n = *created->native;
    n.queue = dispatch_queue_create("newui.filewatcher", DISPATCH_QUEUE_SERIAL);
    w->timer = dispatch_source_create(DISPATCH_SOURCE_TYPE_TIMER, 0, 0, n.queue);
    dispatch_set_context(w->timer, w);
    dispatch_source_set_event_handler_f(w->timer, onTimer);

    CFStringRef path = CFStringCreateWithCString(nullptr, realRoot.c_str(), kCFStringEncodingUTF8);
    CFArrayRef paths = CFArrayCreate(nullptr, reinterpret_cast<const void**>(&path), 1, &kCFTypeArrayCallBacks);
    FSEventStreamContext context = { 0, w, nullptr, nullptr, nullptr };
    n.stream = FSEventStreamCreate(nullptr, &onStreamEvents, &context, paths, kFSEventStreamEventIdSinceNow, kStreamLatency,
                                   kFSEventStreamCreateFlagFileEvents | kFSEventStreamCreateFlagNoDefer);
    CFRelease(paths);
    CFRelease(path);
    n.worker = std::move(worker);
    if (n.stream == nullptr) return nullptr;
    FSEventStreamSetDispatchQueue(n.stream, n.queue);
    // Events that arrive while the folder is scanned wait on the queue, so they are classified against the scan.
    dispatch_suspend(n.queue);
    const bool started = FSEventStreamStart(n.stream);
    if (started) w->scan();
    dispatch_resume(n.queue);
    if (!started) return nullptr;

    watches_.push_back(std::move(created));
    return raw;
}

}
