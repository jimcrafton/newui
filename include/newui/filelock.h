#pragma once

#include <string>

namespace newui {

// An exclusive hold on a file: while a FileLock holds path, nobody else (another process, or another
// FileLock in this one) can open it. The hold is an open handle, so the system lets go of it when the
// process ends, a crash included: a lock file says "someone is using this" without ever going stale.
// The lock file is created when missing and deleted on release(); one a crash left behind is not held.
//
// Move-only; destroying a FileLock releases it. Paths are UTF-8.
//@reflect ignore=true
class FileLock {
public:
    FileLock() = default;
    ~FileLock();
    FileLock(FileLock&& other) noexcept;
    FileLock& operator=(FileLock&& other) noexcept;
    FileLock(const FileLock&) = delete;
    FileLock& operator=(const FileLock&) = delete;

    // Takes the hold on path (creating the file, not its folder). False when someone else holds it or it
    // cannot be created; a lock already held by this object is released first.
    bool acquire(const std::string& path);
    // Lets go and deletes the lock file. Nothing when not held.
    void release();

    bool held() const { return handle_ != nullptr; }
    const std::string& path() const { return path_; }

private:
    void* handle_ = nullptr;
    std::string path_;
};

// Whether someone holds a FileLock on path now. A missing file, or one left by a process that ended, is not held.
bool fileLockHeld(const std::string& path);

}
