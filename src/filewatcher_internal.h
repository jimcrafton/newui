#pragma once
// Shared by filewatcher.cpp and the workers (filewatcher_thread.cpp for Windows and Linux, macos/filewatcher_macos.cpp).
#include "newui/filewatcher.h"
#include "newui/utils.h"
#include "filewatcher_platform.h"

#include <atomic>
#include <functional>
#include <map>
#include <memory>
#include <mutex>
#include <string>

namespace newui {

// Shared by the watcher and every posted delivery task, so a task that runs after the watcher is
// gone finds alive == false and does nothing.
struct FileWatcher::State {
    std::atomic<bool> alive{ true };
    std::mutex mutex;
    Changes ready;   // batches from the workers not yet handed to onChanged
};

// One watched folder. The worker's file defines Native (the OS handles and the worker), the constructor and the
// destructor (which stops the worker), and FileWatcher::startWatch().
struct FileWatcher::Watch {
    WatchId id = kInvalidWatch;
    std::string root;
    Options options;

    // watchFile() watches: only these files (by detail::fileKey()) are reported, each with the number of
    // watchFile() calls holding it. Read by the worker, so guarded.
    bool filesOnly = false;
    std::mutex filesMutex;
    std::map<std::string, int> files;

    bool tracks(const std::string& path)
    {
        std::lock_guard<std::mutex> lock(filesMutex);
        return files.count(detail::fileKey(path)) != 0;
    }

    struct Native;
    std::unique_ptr<Native> native;

    Watch();
    ~Watch();
};

namespace filewatch {

    // The most latency debouncing may add before a batch goes out regardless: a steady stream of
    // events must not postpone delivery forever.
    constexpr int kMaxDelayFactor = 10;

    // Merges raw events into one pending change per path.
    class Pending {
    public:
        bool empty() const { return changes_.empty(); }

        void add(FileWatcher::Action action, const std::string& path, const std::string& oldPath = std::string())
        {
            using Action = FileWatcher::Action;
            auto found = changes_.find(path);
            if (found == changes_.end()) {
                changes_[path] = FileWatcher::Change{ action, path, oldPath };
                return;
            }
            FileWatcher::Change& current = found->second;
            switch (action) {
            case Action::Added:
                // removed then re-created: the content changed
                current.action = current.action == Action::Removed ? Action::Modified : Action::Added;
                break;
            case Action::Removed:
                if (current.action == Action::Added) changes_.erase(found);   // came and went
                else current.action = Action::Removed;
                break;
            case Action::Modified:
                break;   // an Added/Renamed/Modified entry already covers it
            default:
                current = FileWatcher::Change{ action, path, oldPath };
                break;
            }
        }

        FileWatcher::Changes take()
        {
            FileWatcher::Changes out;
            out.reserve(changes_.size());
            for (auto& entry : changes_) out.push_back(std::move(entry.second));
            changes_.clear();
            return out;
        }

    private:
        std::map<std::string, FileWatcher::Change> changes_;
    };

    using PathFilter = std::function<bool(const std::string&)>;

}
}
