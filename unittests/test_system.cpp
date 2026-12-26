// system.h where every platform answers (test_system_win32.cpp: keys, windows and what Windows alone tells).
#include "newui/system.h"
#include "newui/uicolormanager.h"

#include <gtest/gtest.h>

#include <atomic>
#include <filesystem>
#include <optional>
#include <string>
#include <thread>

namespace {

    bool inside(const newui::Rect& inner, const newui::Rect& outer) {
        return inner.left() >= outer.left() && inner.top() >= outer.top() && inner.right() <= outer.right() && inner.bottom() <= outer.bottom();
    }

}

TEST(System, TheExecutablePathIsThisProgram) {
    const std::filesystem::path path = std::filesystem::u8path(newui::executablePath());
    EXPECT_TRUE(path.is_absolute());
    EXPECT_TRUE(std::filesystem::is_regular_file(path));
    EXPECT_EQ(path.stem().u8string(), "newui_tests");
}

TEST(System, EveryScreenHasItsWorkAreaInsideIt) {
    int primaries = 0;
    for (const newui::Screen& screen : newui::screens()) {
        EXPECT_FALSE(screen.name.empty());
        EXPECT_FALSE(screen.workArea.empty());
        EXPECT_TRUE(inside(screen.workArea, screen.bounds)) << screen.name;
        primaries += screen.primary ? 1 : 0;
    }
    EXPECT_EQ(primaries, newui::screens().empty() ? 0 : 1);
}

TEST(System, TheProcessHasMemoryAndOneThreadMoreWhileOneRuns) {
    EXPECT_GT(newui::processMemoryBytes(), 100000u);
    const unsigned before = newui::processThreadCount();
    EXPECT_GE(before, 1u);
    std::atomic<bool> stop{false};
    std::thread other([&stop] {
        while (!stop) {
            std::this_thread::yield();
        }
    });
    const unsigned during = newui::processThreadCount();
    stop = true;
    other.join();
    EXPECT_GE(during, 2u);
}

TEST(System, OpeningAFolderGoesThroughTheOpener) {
    std::string opened;
    newui::setFolderOpener([&opened](const std::string& path) {
        opened = path;
        return false;
    });
    EXPECT_FALSE(newui::openFolder("C:/some folder/\xC3\xA9"));
    newui::setFolderOpener(nullptr);
    EXPECT_EQ(opened, "C:/some folder/\xC3\xA9");
}

TEST(System, TheDarkModeOverrideLeavesTheSystemsSettingAlone) {
    const std::optional<bool> system = newui::UIColorManager::systemDarkMode();
    newui::UIColorManager::setDarkModeOverride(!system.value_or(false));
    EXPECT_EQ(newui::UIColorManager::systemDarkMode(), system);
    EXPECT_NE(newui::UIColorManager::isDarkMode(), system.value_or(false));
    newui::UIColorManager::setDarkModeOverride(std::nullopt);
    EXPECT_EQ(newui::UIColorManager::isDarkMode(), system.value_or(false));
}
