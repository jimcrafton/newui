// The desktop's light/dark choice and accent colour in UIColorManager (src/linux/uicolormanager_linux.cpp), without a
// portal: what it reports is handed in. Over D-Bus: test_portal_linux.cpp.
#include "../src/linux/appearance_linux.h"
#include "../src/linux/portal_linux.h"

#include "newui/uicolormanager.h"

#include <gtest/gtest.h>

#include <cstdlib>

using namespace newui;
using namespace newui::detail;

namespace {

    // The whole test binary keeps off the user's session bus: the results must not depend on their desktop being dark.
    // (test_portal_linux.cpp puts a bus of its own there.)
    class NoSessionBus : public testing::Environment {
    public:
        void SetUp() override { setenv("DBUS_SESSION_BUS_ADDRESS", "unix:path=/nonexistent/newui-tests", 1); }
    };
    const testing::Environment* const kNoSessionBus = testing::AddGlobalTestEnvironment(new NoSessionBus);

    PortalAppearance scheme(std::uint32_t value) {
        PortalAppearance a;
        a.colorScheme = value;
        return a;
    }

    PortalAppearance accent(double r, double g, double b) {
        PortalAppearance a;
        a.accent = PortalAppearance::Rgb{ r, g, b };
        return a;
    }

    class LinuxAppearance : public testing::Test {
    protected:
        void SetUp() override { reset(); }
        void TearDown() override { reset(); }
        static void reset() {
            UIColorManager::setDarkModeOverride(std::nullopt);
            UIColorManager::isDarkMode();   // the first read, if nothing made it yet
            adoptAppearance(scheme(0));
            adoptAppearance(accent(-1, -1, -1));
        }
    };

}

TEST_F(LinuxAppearance, OnlyTheDarkSchemeIsDark) {
    EXPECT_FALSE(UIColorManager::isDarkMode());
    const Color light = UIColorManager::colorFor(UIColorRole::WindowBackground);
    EXPECT_TRUE(adoptAppearance(scheme(1)).mode);
    EXPECT_TRUE(UIColorManager::isDarkMode());
    EXPECT_NE(UIColorManager::colorFor(UIColorRole::WindowBackground), light);
    EXPECT_FALSE(adoptAppearance(scheme(1)).mode) << "no change";
    EXPECT_TRUE(adoptAppearance(scheme(2)).mode);
    EXPECT_FALSE(UIColorManager::isDarkMode());
    EXPECT_FALSE(adoptAppearance(scheme(0)).mode);
}

TEST_F(LinuxAppearance, AnOverrideWinsOverTheDesktop) {
    adoptAppearance(scheme(1));
    UIColorManager::setDarkModeOverride(false);
    EXPECT_FALSE(UIColorManager::isDarkMode());
    UIColorManager::setDarkModeOverride(std::nullopt);
    EXPECT_TRUE(UIColorManager::isDarkMode());
}

TEST_F(LinuxAppearance, TheAccentIsTheHighlightWithReadableText) {
    const Color fallback = UIColorManager::colorFor(UIColorRole::HighlightBackground);
    EXPECT_TRUE(adoptAppearance(accent(0.0, 0.0, 0.4)).accent);
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightBackground), Color(0x000066u, false));
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightText), Color(0xFFFFFFu, false));
    EXPECT_TRUE(adoptAppearance(accent(1.0, 1.0, 0.0)).accent);
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightText), Color(0x000000u, false));
    EXPECT_FALSE(adoptAppearance(scheme(2)).accent) << "not reported: kept";
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightBackground), Color(0xFFFF00u, false));
    EXPECT_TRUE(adoptAppearance(accent(2.0, 0.0, 0.0)).accent) << "out of range: none chosen";
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightBackground), fallback);
}

TEST_F(LinuxAppearance, BlackIsAnAccentToo) {
    EXPECT_TRUE(adoptAppearance(accent(0.0, 0.0, 0.0)).accent);
    EXPECT_EQ(UIColorManager::colorFor(UIColorRole::HighlightBackground), Color(0x000000u, false));
}
