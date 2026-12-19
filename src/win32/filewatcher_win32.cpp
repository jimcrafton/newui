#include "newui/filewatcher.h"
#include "../filewatcher_internal.h"
#include "newui/runloop.h"
#include "newui/utils.h"
#include "newui/win32/winheaders.h"

#include <future>
#include <thread>

// FileWatcher's worker on Windows: one thread per watch, blocked in ReadDirectoryChangesW.

namespace newui {

using namespace filewatch;

namespace {
    constexpr DWORD kBufferWords = 16384;   // 64 KB of FILE_NOTIFY_INFORMATION
}

struct FileWatcher::Watch::Native {
    HANDLE directory = INVALID_HANDLE_VALUE;
    HANDLE stopEvent = nullptr;
    std::thread thread;
};

FileWatcher::Watch::Watch() : native(std::make_unique<Native>()) {}

FileWatcher::Watch::~Watch()
{
    if (native->thread.joinable()) {
        ::SetEvent(native->stopEvent);
        native->thread.join();
    }
    if (native->stopEvent != nullptr) ::CloseHandle(native->stopEvent);
    if (native->directory != INVALID_HANDLE_VALUE) ::CloseHandle(native->directory);
}

namespace {

    void parse(const BYTE* buffer, std::string& pendingOld, const std::string& root,
               const PathFilter& accepts, Pending& pending)
    {
        using Action = FileWatcher::Action;
        const BYTE* cursor = buffer;
        for (;;) {
            const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(cursor);
            const std::wstring name(info->FileName, info->FileNameLength / sizeof(WCHAR));
            const std::string path = normalizePath(root + "/" + wideToUtf8(name));
            switch (info->Action) {
            case FILE_ACTION_ADDED:
                if (accepts(path)) pending.add(Action::Added, path);
                break;
            case FILE_ACTION_REMOVED:
                if (accepts(path)) pending.add(Action::Removed, path);
                break;
            case FILE_ACTION_MODIFIED:
                if (accepts(path)) pending.add(Action::Modified, path);
                break;
            case FILE_ACTION_RENAMED_OLD_NAME:
                pendingOld = path;
                break;
            case FILE_ACTION_RENAMED_NEW_NAME: {
                // a rename can move a file into or out of what is accepted
                const bool newAccepted = accepts(path);
                const bool oldAccepted = !pendingOld.empty() && accepts(pendingOld);
                if (newAccepted && oldAccepted) pending.add(Action::Renamed, path, pendingOld);
                else if (newAccepted) pending.add(Action::Added, path);
                else if (oldAccepted) pending.add(Action::Removed, pendingOld);
                pendingOld.clear();
                break;
            }
            default:
                break;
            }
            if (info->NextEntryOffset == 0) break;
            cursor += info->NextEntryOffset;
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
    created->native->directory = ::CreateFileW(utf8ToWide(folder).c_str(), FILE_LIST_DIRECTORY,
                                       FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                       OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
    if (created->native->directory == INVALID_HANDLE_VALUE) return nullptr;
    created->native->stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
    if (created->native->stopEvent == nullptr) return nullptr;

    Watch* raw = created.get();
    std::shared_ptr<State> state = state_;
    RunLoop* loop = &loop_;
    FileWatcher* self = this;

    // The worker: reads OS notifications, coalesces them, and once things go quiet posts the batch.
    std::promise<void> listeningPromise;
    std::future<void> listening = listeningPromise.get_future();
    raw->native->thread = std::thread([raw, state, loop, self, listeningPromise = std::move(listeningPromise)]() mutable {
        std::vector<DWORD> buffer(kBufferWords);
        OVERLAPPED overlapped{};
        overlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                 FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
        auto issue = [&]() {
            ::ResetEvent(overlapped.hEvent);
            return ::ReadDirectoryChangesW(raw->native->directory, buffer.data(), kBufferWords * sizeof(DWORD),
                                           raw->options.recursive ? TRUE : FALSE, filter, nullptr, &overlapped, nullptr) != FALSE;
        };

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

        bool reading = issue();
        listeningPromise.set_value();
        const HANDLE handles[2] = { raw->native->stopEvent, overlapped.hEvent };
        while (reading) {
            DWORD timeout = INFINITE;
            if (!pending.empty() || pendingOverflow) {
                const std::chrono::milliseconds waited =
                    std::chrono::duration_cast<std::chrono::milliseconds>(Clock::now() - firstPending);
                const std::chrono::milliseconds left = debounce * kMaxDelayFactor - waited;
                const std::chrono::milliseconds wait = left < debounce ? left : debounce;
                timeout = wait.count() > 0 ? static_cast<DWORD>(wait.count()) : 0;
            }
            const DWORD result = ::WaitForMultipleObjects(2, handles, FALSE, timeout);
            if (result == WAIT_OBJECT_0) break;   // stop requested
            if (result == WAIT_TIMEOUT) {
                flush();
                continue;
            }
            if (result != WAIT_OBJECT_0 + 1) break;

            DWORD bytes = 0;
            if (!::GetOverlappedResult(raw->native->directory, &overlapped, &bytes, FALSE)) break;
            if (pending.empty() && !pendingOverflow) firstPending = Clock::now();
            if (bytes == 0) {
                pendingOverflow = true;   // the buffer overflowed and the events were dropped
            } else {
                parse(reinterpret_cast<const BYTE*>(buffer.data()), pendingOld, raw->root, accepts, pending);
            }
            reading = issue();
        }

        ::CancelIoEx(raw->native->directory, &overlapped);
        DWORD unused = 0;
        ::GetOverlappedResult(raw->native->directory, &overlapped, &unused, TRUE);
        ::CloseHandle(overlapped.hEvent);
    });
    listening.wait();   // events before the first read is posted would be lost

    watches_.push_back(std::move(created));
    return raw;
}

}
