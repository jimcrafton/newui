// The Windows half of FileWatcher: ReadDirectoryChangesW, overlapped, on the watch's worker thread.
#include "../filewatcher_platform.h"
#include "newui/utils.h"
#include "newui/win32/winheaders.h"

namespace newui {
namespace detail {

    namespace {
        constexpr DWORD kBufferWords = 16384;   // 64 KB of FILE_NOTIFY_INFORMATION
    }

    struct FileWatchSource {
        std::string root;
        bool recursive = true;
        HANDLE directory = INVALID_HANDLE_VALUE;
        HANDLE stopEvent = nullptr;
        OVERLAPPED overlapped{};
        std::vector<DWORD> buffer = std::vector<DWORD>(kBufferWords);
        bool reading = false;   // a read is outstanding

        ~FileWatchSource() {
            if (overlapped.hEvent != nullptr) ::CloseHandle(overlapped.hEvent);
            if (stopEvent != nullptr) ::CloseHandle(stopEvent);
            if (directory != INVALID_HANDLE_VALUE) ::CloseHandle(directory);
        }

        bool issue() {
            constexpr DWORD filter = FILE_NOTIFY_CHANGE_FILE_NAME | FILE_NOTIFY_CHANGE_DIR_NAME |
                                     FILE_NOTIFY_CHANGE_SIZE | FILE_NOTIFY_CHANGE_LAST_WRITE | FILE_NOTIFY_CHANGE_CREATION;
            ::ResetEvent(overlapped.hEvent);
            reading = ::ReadDirectoryChangesW(directory, buffer.data(), kBufferWords * sizeof(DWORD),
                                              recursive ? TRUE : FALSE, filter, nullptr, &overlapped, nullptr) != FALSE;
            return reading;
        }
    };

    void FileWatchSourceDeleter::operator()(FileWatchSource* source) const { delete source; }

    FileWatchSourcePtr openFileWatch(const std::string& folder, bool recursive) {
        FileWatchSourcePtr source(new FileWatchSource());
        source->root = folder;
        source->recursive = recursive;
        source->directory = ::CreateFileW(utf8ToWide(folder).c_str(), FILE_LIST_DIRECTORY,
                                          FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                          OPEN_EXISTING, FILE_FLAG_BACKUP_SEMANTICS | FILE_FLAG_OVERLAPPED, nullptr);
        if (source->directory == INVALID_HANDLE_VALUE) return nullptr;
        source->stopEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        if (source->stopEvent == nullptr) return nullptr;
        return source;
    }

    // The first read is issued on the worker thread: a thread's outstanding overlapped I/O ends with the thread.
    bool startFileWatch(FileWatchSource& source) {
        source.overlapped.hEvent = ::CreateEventW(nullptr, TRUE, FALSE, nullptr);
        return source.overlapped.hEvent != nullptr && source.issue();
    }

    FileWatchWait waitForFileEvents(FileWatchSource& source, std::chrono::milliseconds timeout,
                                    std::vector<RawFileEvent>& events) {
        if (!source.reading) return FileWatchWait::Failed;
        const HANDLE handles[2] = { source.stopEvent, source.overlapped.hEvent };
        const DWORD wait = timeout.count() < 0 ? INFINITE : static_cast<DWORD>(timeout.count());
        const DWORD result = ::WaitForMultipleObjects(2, handles, FALSE, wait);
        if (result == WAIT_OBJECT_0) return FileWatchWait::Stopped;
        if (result == WAIT_TIMEOUT) return FileWatchWait::Timeout;
        if (result != WAIT_OBJECT_0 + 1) return FileWatchWait::Failed;

        DWORD bytes = 0;
        if (!::GetOverlappedResult(source.directory, &source.overlapped, &bytes, FALSE)) {
            source.reading = false;
            return FileWatchWait::Failed;
        }
        if (bytes == 0) {
            source.issue();
            return FileWatchWait::Overflow;   // the buffer overflowed and the events were dropped
        }

        using Kind = RawFileEvent::Kind;
        const BYTE* cursor = reinterpret_cast<const BYTE*>(source.buffer.data());
        for (;;) {
            const auto* info = reinterpret_cast<const FILE_NOTIFY_INFORMATION*>(cursor);
            const std::wstring name(info->FileName, info->FileNameLength / sizeof(WCHAR));
            const std::string path = normalizePath(source.root + "/" + wideToUtf8(name));
            switch (info->Action) {
            case FILE_ACTION_ADDED: events.push_back({ Kind::Added, path }); break;
            case FILE_ACTION_REMOVED: events.push_back({ Kind::Removed, path }); break;
            case FILE_ACTION_MODIFIED: events.push_back({ Kind::Modified, path }); break;
            case FILE_ACTION_RENAMED_OLD_NAME: events.push_back({ Kind::RenamedFrom, path }); break;
            case FILE_ACTION_RENAMED_NEW_NAME: events.push_back({ Kind::RenamedTo, path }); break;
            default: break;
            }
            if (info->NextEntryOffset == 0) break;
            cursor += info->NextEntryOffset;
        }
        source.issue();   // a failure shows as Failed on the next wait
        return FileWatchWait::Events;
    }

    void stopFileWatch(FileWatchSource& source) {
        ::SetEvent(source.stopEvent);
    }

    void finishFileWatch(FileWatchSource& source) {
        if (source.reading) {
            ::CancelIoEx(source.directory, &source.overlapped);
            DWORD unused = 0;
            ::GetOverlappedResult(source.directory, &source.overlapped, &unused, TRUE);
            source.reading = false;
        }
    }

    std::string fileKey(const std::string& path) {
        return toLowerCase(path);
    }

}  // namespace detail
}  // namespace newui
