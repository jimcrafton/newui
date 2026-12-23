#pragma once
// What Windows and Linux supply to FileWatcher's worker thread (src/filewatcher_thread.cpp): a folder's raw change
// notifications. macOS has a worker of its own (src/macos/filewatcher_macos.cpp) and supplies only fileKey(). Implemented in
// src/win32/filewatcher_win32.cpp (ReadDirectoryChangesW) and src/linux/filewatcher_linux.cpp (inotify). Coalescing,
// debouncing and delivery are shared. Internal: not installed with the public headers.
#include <chrono>
#include <memory>
#include <string>
#include <vector>

namespace newui {
namespace detail {

    // One watched folder's OS side. Defined per platform.
    struct FileWatchSource;
    struct FileWatchSourceDeleter {
        void operator()(FileWatchSource* source) const;
    };
    using FileWatchSourcePtr = std::unique_ptr<FileWatchSource, FileWatchSourceDeleter>;

    // A notification as the OS gives it, with a full path ('/' separators). A rename is RenamedFrom followed by
    // RenamedTo; either can come alone when a file moves in from, or out to, somewhere not watched.
    struct RawFileEvent {
        enum class Kind { Added, Removed, Modified, RenamedFrom, RenamedTo };
        Kind kind = Kind::Modified;
        std::string path;
    };

    enum class FileWatchWait {
        Events,     // appended to the caller's vector
        Overflow,   // the OS dropped events: the folder needs a rescan
        Timeout,
        Stopped,    // stopFileWatch() was called
        Failed      // the watch can't go on (its folder went away, say)
    };

    // Opens folder (normalized, '/' separators) on the calling thread; null if it can't be watched.
    FileWatchSourcePtr openFileWatch(const std::string& folder, bool recursive);

    // The worker thread, before its first wait: changes from here on are reported. False: the watch can't run.
    bool startFileWatch(FileWatchSource& source);

    // The worker thread: waits up to timeout (negative: no limit) for notifications.
    FileWatchWait waitForFileEvents(FileWatchSource& source, std::chrono::milliseconds timeout,
                                    std::vector<RawFileEvent>& events);

    // Any thread: makes the worker's current or next wait return Stopped.
    void stopFileWatch(FileWatchSource& source);

    // The worker thread, after its last wait: ends what startFileWatch() began.
    void finishFileWatch(FileWatchSource& source);

    // What watchFile() compares paths by: lower-cased where the file system ignores case (Windows, macOS), as is elsewhere.
    std::string fileKey(const std::string& path);

}  // namespace detail
}  // namespace newui
