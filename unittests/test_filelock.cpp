#include "newui/filelock.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <utility>

#include <windows.h>

using newui::FileLock;
using newui::fileLockHeld;

namespace {

std::string lockPath(const char* name) {
    return (std::filesystem::temp_directory_path() / (std::string("newuiFileLock-") + std::to_string(::GetCurrentProcessId()) + "-" + name)).u8string();
}

}

TEST(FileLock, AHeldLockShutsOthersOutAndAReleasedOneLetsThemIn) {
    const std::string path = lockPath("held.lock");
    std::filesystem::remove(path);
    EXPECT_FALSE(fileLockHeld(path)) << "a missing file is not held";

    FileLock first;
    ASSERT_TRUE(first.acquire(path));
    EXPECT_TRUE(first.held());
    EXPECT_TRUE(std::filesystem::exists(path));
    EXPECT_TRUE(fileLockHeld(path));
    FileLock second;
    EXPECT_FALSE(second.acquire(path)) << "only one holder";
    EXPECT_FALSE(second.held());

    first.release();
    EXPECT_FALSE(first.held());
    EXPECT_FALSE(std::filesystem::exists(path)) << "release deletes the lock file";
    EXPECT_FALSE(fileLockHeld(path));
    EXPECT_TRUE(second.acquire(path));
}

TEST(FileLock, ALockFileNobodyHoldsIsNotHeldAndCanBeTaken) {
    const std::string path = lockPath("stale.lock");
    std::ofstream(std::filesystem::u8path(path)) << "left by a process that crashed";
    EXPECT_FALSE(fileLockHeld(path));
    FileLock lock;
    EXPECT_TRUE(lock.acquire(path));
    EXPECT_TRUE(fileLockHeld(path));
}

TEST(FileLock, DestroyingOrMovingKeepsTheHoldInOnePlace) {
    const std::string path = lockPath("moved.lock");
    {
        FileLock lock;
        ASSERT_TRUE(lock.acquire(path));
        FileLock moved(std::move(lock));
        EXPECT_FALSE(lock.held());
        EXPECT_TRUE(moved.held());
        EXPECT_TRUE(fileLockHeld(path));
    }
    EXPECT_FALSE(fileLockHeld(path)) << "the destructor released it";
}
