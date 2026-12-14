#include "newui/filelock.h"

#include "newui/utils.h"

#include <windows.h>

#include <utility>

namespace newui {

FileLock::~FileLock() {
    release();
}

FileLock::FileLock(FileLock&& other) noexcept : handle_(other.handle_), path_(std::move(other.path_)) {
    other.handle_ = nullptr;
    other.path_.clear();
}

FileLock& FileLock::operator=(FileLock&& other) noexcept {
    if (this != &other) {
        release();
        handle_ = other.handle_;
        path_ = std::move(other.path_);
        other.handle_ = nullptr;
        other.path_.clear();
    }
    return *this;
}

bool FileLock::acquire(const std::string& path) {
    release();
    // No sharing at all: every other open of the file fails with a sharing violation while this handle lives.
    HANDLE handle = ::CreateFileW(utf8ToWide(path).c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle == INVALID_HANDLE_VALUE) {
        return false;
    }
    handle_ = handle;
    path_ = path;
    return true;
}

void FileLock::release() {
    if (handle_ == nullptr) {
        return;
    }
    ::CloseHandle(static_cast<HANDLE>(handle_));
    handle_ = nullptr;
    ::DeleteFileW(utf8ToWide(path_).c_str());
    path_.clear();
}

bool fileLockHeld(const std::string& path) {
    HANDLE handle = ::CreateFileW(utf8ToWide(path).c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                                  OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (handle != INVALID_HANDLE_VALUE) {
        ::CloseHandle(handle);
        return false;
    }
    return ::GetLastError() == ERROR_SHARING_VIOLATION;
}

}
