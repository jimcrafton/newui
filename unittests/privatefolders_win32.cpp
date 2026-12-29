// Gives this test process folders of its own: TEMP, the current folder and the Bundle's executable folder (so its Resources). Several
// newui_tests processes can then run at the same time, as shards or as a Debug and a Release build, without writing each other's files.
#include "newui/bundle.h"
#include "newui/win32/winheaders.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <string>
#include <system_error>

namespace {

    class PrivateFolders : public ::testing::Environment {
    public:
        void SetUp() override {
            started_ = std::filesystem::current_path();
            systemTemp_ = std::filesystem::temp_directory_path();
            executableDir_ = newui::Bundle::instance().executableDir();
            folder_ = systemTemp_ / ("newuiTests-" + std::to_string(::GetCurrentProcessId()));
            std::error_code ignored;
            std::filesystem::remove_all(folder_, ignored);
            std::filesystem::create_directories(folder_ / "temp");
            std::filesystem::create_directories(folder_ / "app");
            ASSERT_TRUE(::SetEnvironmentVariableW(L"TEMP", (folder_ / "temp").c_str()));
            ASSERT_TRUE(::SetEnvironmentVariableW(L"TMP", (folder_ / "temp").c_str()));
            std::filesystem::current_path(folder_ / "temp");
            newui::Bundle::instance().setExecutableDirOverride((folder_ / "app").u8string());
        }

        void TearDown() override {
            std::error_code ignored;
            std::filesystem::current_path(started_, ignored);
            ::SetEnvironmentVariableW(L"TEMP", systemTemp_.c_str());
            ::SetEnvironmentVariableW(L"TMP", systemTemp_.c_str());
            newui::Bundle::instance().setExecutableDirOverride(executableDir_);
            std::filesystem::remove_all(folder_, ignored);
        }

    private:
        std::filesystem::path started_, systemTemp_, folder_;
        std::string executableDir_;
    };

    const ::testing::Environment* const kPrivateFolders = ::testing::AddGlobalTestEnvironment(new PrivateFolders);

}
