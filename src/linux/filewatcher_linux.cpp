// The Linux half of FileWatcher: inotify (docs/linux-wayland-port-plan.md 7.17).
//
// inotify watches one folder, not a tree: a recursive watch adds a watch for every subfolder, including ones that
// appear later (whose existing contents are reported as Added, since they may have been filled before the watch was in
// place). A rename is IN_MOVED_FROM / IN_MOVED_TO with a shared cookie; one without the other is a move into or out of
// what's watched. The worker waits in poll() on the inotify fd and an eventfd that stopFileWatch() signals.
#include "../filewatcher_platform.h"
#include "newui/utils.h"

#include <poll.h>
#include <sys/eventfd.h>
#include <sys/inotify.h>
#include <unistd.h>

#include <cerrno>
#include <climits>
#include <cstdint>
#include <cstring>
#include <filesystem>
#include <unordered_map>

namespace newui {
namespace detail {

    namespace {
        constexpr std::uint32_t kFolderMask = IN_CREATE | IN_DELETE | IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE |
                                              IN_MOVED_FROM | IN_MOVED_TO | IN_DELETE_SELF | IN_MOVE_SELF |
                                              IN_ONLYDIR | IN_EXCL_UNLINK;
    }

    struct FileWatchSource {
        std::string root;
        bool recursive = true;
        int inotifyFd = -1;
        int stopFd = -1;
        int rootWatch = -1;
        std::unordered_map<int, std::string> folders;   // watch descriptor -> folder path

        // A move seen leaving a folder, waiting for its arrival half (same cookie) in the next event.
        std::uint32_t movedCookie = 0;
        std::string movedFrom;

        ~FileWatchSource() {
            if (inotifyFd >= 0) ::close(inotifyFd);   // drops every watch
            if (stopFd >= 0) ::close(stopFd);
        }

        bool addFolder(const std::string& path) {
            const int wd = ::inotify_add_watch(inotifyFd, path.c_str(), kFolderMask);
            if (wd < 0) {
                return false;
            }
            folders[wd] = path;
            return true;
        }

        // Watches path's subfolders (all the way down). report: also report what's in them as Added.
        void addTree(const std::string& path, bool report, std::vector<RawFileEvent>& events) {
            std::error_code ec;
            for (std::filesystem::directory_iterator it(path, ec), end; !ec && it != end; it.increment(ec)) {
                const std::string child = path + "/" + it->path().filename().string();
                if (report) {
                    events.push_back({ RawFileEvent::Kind::Added, child });
                }
                std::error_code typeError;
                if (it->is_directory(typeError) && !it->is_symlink(typeError) && addFolder(child)) {
                    addTree(child, report, events);
                }
            }
        }

        void flushMove(std::vector<RawFileEvent>& events) {
            if (!movedFrom.empty()) {
                events.push_back({ RawFileEvent::Kind::Removed, movedFrom });
                movedFrom.clear();
                movedCookie = 0;
            }
        }
    };

    void FileWatchSourceDeleter::operator()(FileWatchSource* source) const { delete source; }

    FileWatchSourcePtr openFileWatch(const std::string& folder, bool recursive) {
        FileWatchSourcePtr source(new FileWatchSource());
        source->root = folder;
        source->recursive = recursive;
        source->inotifyFd = ::inotify_init1(IN_NONBLOCK | IN_CLOEXEC);
        source->stopFd = ::eventfd(0, EFD_NONBLOCK | EFD_CLOEXEC);
        if (source->inotifyFd < 0 || source->stopFd < 0) {
            return nullptr;
        }
        // Watched here, on the caller's thread, so a missing folder fails watch() at once and nothing changed after
        // watch() returns is missed.
        if (!source->addFolder(folder)) {
            return nullptr;
        }
        source->rootWatch = source->folders.begin()->first;
        if (recursive) {
            std::vector<RawFileEvent> none;
            source->addTree(folder, false, none);
        }
        return source;
    }

    bool startFileWatch(FileWatchSource&) { return true; }

    FileWatchWait waitForFileEvents(FileWatchSource& source, std::chrono::milliseconds timeout,
                                    std::vector<RawFileEvent>& events) {
        pollfd fds[2] = { { source.stopFd, POLLIN, 0 }, { source.inotifyFd, POLLIN, 0 } };
        const int ready = ::poll(fds, 2, timeout.count() < 0 ? -1 : static_cast<int>(timeout.count()));
        if (ready < 0) {
            return errno == EINTR ? FileWatchWait::Timeout : FileWatchWait::Failed;
        }
        if ((fds[0].revents & POLLIN) != 0) {
            return FileWatchWait::Stopped;
        }
        if (ready == 0) {
            source.flushMove(events);   // the arrival half never came: the file left the watched folders
            return events.empty() ? FileWatchWait::Timeout : FileWatchWait::Events;
        }

        using Kind = RawFileEvent::Kind;
        bool overflow = false;
        bool rootGone = false;
        alignas(inotify_event) char buffer[64 * 1024];
        for (;;) {
            const ssize_t length = ::read(source.inotifyFd, buffer, sizeof(buffer));
            if (length <= 0) {
                break;   // EAGAIN: drained
            }
            for (ssize_t offset = 0; offset < length;) {
                const auto* event = reinterpret_cast<const inotify_event*>(buffer + offset);
                offset += static_cast<ssize_t>(sizeof(inotify_event) + event->len);

                if ((event->mask & IN_Q_OVERFLOW) != 0) {
                    overflow = true;
                    continue;
                }
                const auto folder = source.folders.find(event->wd);
                if ((event->mask & IN_IGNORED) != 0) {
                    if (folder != source.folders.end()) {
                        rootGone = rootGone || event->wd == source.rootWatch;
                        source.folders.erase(folder);
                    }
                    continue;
                }
                if (folder == source.folders.end()) {
                    continue;
                }
                if ((event->mask & (IN_DELETE_SELF | IN_MOVE_SELF)) != 0) {
                    // The folder itself went: its parent reports that, or it's the root and the watch ends.
                    if (event->wd == source.rootWatch) {
                        rootGone = true;
                    }
                    continue;
                }
                if (event->len == 0) {
                    continue;
                }
                const std::string path = folder->second + "/" + event->name;
                const bool isFolder = (event->mask & IN_ISDIR) != 0;

                // A move's leaving half is held for one event: if the next is its arrival, it's a rename.
                if ((event->mask & IN_MOVED_TO) != 0 && !source.movedFrom.empty() && event->cookie == source.movedCookie) {
                    events.push_back({ Kind::RenamedFrom, source.movedFrom });
                    events.push_back({ Kind::RenamedTo, path });
                    source.movedFrom.clear();
                    source.movedCookie = 0;
                    if (isFolder && source.recursive) {
                        // A folder renamed within the tree keeps its watches; only their paths changed.
                        const std::string oldPrefix = events[events.size() - 2].path;
                        for (auto& entry : source.folders) {
                            if (entry.second == oldPrefix || entry.second.compare(0, oldPrefix.size() + 1, oldPrefix + "/") == 0) {
                                entry.second = path + entry.second.substr(oldPrefix.size());
                            }
                        }
                    }
                    continue;
                }
                source.flushMove(events);

                if ((event->mask & IN_MOVED_FROM) != 0) {
                    source.movedFrom = path;
                    source.movedCookie = event->cookie;
                } else if ((event->mask & (IN_CREATE | IN_MOVED_TO)) != 0) {
                    events.push_back({ Kind::Added, path });
                    if (isFolder && source.recursive && source.addFolder(path)) {
                        source.addTree(path, true, events);
                    }
                } else if ((event->mask & IN_DELETE) != 0) {
                    events.push_back({ Kind::Removed, path });
                } else if ((event->mask & (IN_MODIFY | IN_ATTRIB | IN_CLOSE_WRITE)) != 0 && !isFolder) {
                    events.push_back({ Kind::Modified, path });
                }
            }
        }
        if (rootGone) {
            source.flushMove(events);
            return FileWatchWait::Failed;
        }
        if (overflow) {
            return FileWatchWait::Overflow;
        }
        return FileWatchWait::Events;
    }

    void stopFileWatch(FileWatchSource& source) {
        const std::uint64_t one = 1;
        [[maybe_unused]] const ssize_t written = ::write(source.stopFd, &one, sizeof(one));
    }

    void finishFileWatch(FileWatchSource&) {}

    std::string fileKey(const std::string& path) {
        return path;
    }

}  // namespace detail
}  // namespace newui
