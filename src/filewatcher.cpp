#include "newui/filewatcher.h"
#include "filewatcher_internal.h"
#include "filewatcher_platform.h"
#include "newui/runloop.h"
#include "newui/utils.h"

// The portable half of FileWatcher: delivery to the loop and the bookkeeping of watches and watched files. The
// workers (FileWatcher::startWatch) are in filewatcher_thread.cpp (Windows, Linux) and macos/filewatcher_macos.cpp.

namespace newui {

std::function<void()> FileWatcher::fireOnChangedTask(const std::shared_ptr<State>& state, FileWatcher* self)
{
    return [state, self]() {
        if (!state->alive) return;
        Changes ready;
        {
            std::lock_guard<std::mutex> lock(state->mutex);
            ready.swap(state->ready);
        }
        if (!ready.empty()) self->onChanged(*self, ready);
    };
}

FileWatcher::FileWatcher(RunLoop& loop)
    : state_(std::make_shared<State>())
    , loop_(loop)
{
}

FileWatcher::~FileWatcher()
{
    state_->alive = false;
    unwatchAll();
}

FileWatcher::WatchId FileWatcher::watch(const std::string& folder)
{
    return watch(folder, Options());
}

FileWatcher::WatchId FileWatcher::watch(const std::string& folder, const Options& options)
{
    Watch* started = startWatch(folder, options, false);
    if (started == nullptr) return kInvalidWatch;
    started->id = nextId_++;
    return started->id;
}

FileWatcher::WatchId FileWatcher::watchFile(const std::string& file)
{
    return watchFile(file, Options());
}

FileWatcher::WatchId FileWatcher::watchFile(const std::string& file, const Options& options)
{
    const std::string path = normalizePath(file);
    const std::size_t slash = path.find_last_of('/');
    if (slash == std::string::npos || slash + 1 >= path.size()) return kInvalidWatch;
    const std::string folder = slash == 0 ? "/" : path.substr(0, slash);
    const std::string key = detail::fileKey(path);

    Watch* target = nullptr;
    for (const auto& existing : watches_) {
        if (existing->filesOnly && detail::fileKey(existing->root) == detail::fileKey(folder)) target = existing.get();
    }
    if (target == nullptr) {
        Options folderOptions = options;
        folderOptions.recursive = false;
        target = startWatch(folder, folderOptions, true);
        if (target == nullptr) return kInvalidWatch;
    }
    {
        std::lock_guard<std::mutex> lock(target->filesMutex);
        ++target->files[key];
    }
    const WatchId id = nextId_++;
    files_[id] = FileEntry{ target, key };
    return id;
}

void FileWatcher::unwatch(WatchId id)
{
    auto file = files_.find(id);
    if (file != files_.end()) {
        Watch* target = file->second.watch;
        bool empty = false;
        {
            std::lock_guard<std::mutex> lock(target->filesMutex);
            auto count = target->files.find(file->second.key);
            if (count != target->files.end() && --count->second == 0) target->files.erase(count);
            empty = target->files.empty();
        }
        files_.erase(file);
        if (empty) {   // the folder's last file: stop its worker
            for (auto it = watches_.begin(); it != watches_.end(); ++it) {
                if (it->get() == target) {
                    watches_.erase(it);
                    break;
                }
            }
        }
        return;
    }
    for (auto it = watches_.begin(); it != watches_.end(); ++it) {
        if ((*it)->id == id) {
            watches_.erase(it);   // ~Watch stops and joins the worker
            return;
        }
    }
}

void FileWatcher::unwatchAll()
{
    files_.clear();
    watches_.clear();
}

}
