// Bundle's Apple .app layout, against a throwaway bundle built in the temp directory.
#include "newui/bundle.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>
#include <string>
#include <unistd.h>

namespace fs = std::filesystem;

namespace {

    void write(const fs::path& path, const std::string& text) {
        fs::create_directories(path.parent_path());
        std::ofstream(path) << text;
    }

    class AppleBundle : public testing::Test {
    protected:
        void SetUp() override {
            root_ = fs::temp_directory_path() / ("newui_bundle_" + std::to_string(getpid()));
            fs::remove_all(root_);
            const fs::path contents = root_ / "Sample.app" / "Contents";
            write(contents / "MacOS" / "Sample", "");
            write(contents / "Info.plist",
                "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>"
                "<key>CFBundleIdentifier</key><string>org.newui.tests.sample</string>"
                "<key>CFBundleDevelopmentRegion</key><string>en</string>"
                "<key>CFBundleName</key><string>Sample Name</string>"
                "<key>CFBundleShortVersionString</key><string>2.5</string>"
                "<key>NewuiCompanyName</key><string>Acme</string>"
                "</dict></plist>");
            write(contents / "Resources" / "data" / "plain.txt", "plain");
            write(contents / "Resources" / "en.lproj" / "greeting.txt", "hello");
            newui::Bundle::instance().setExecutableDirOverride((contents / "MacOS").string());
        }
        void TearDown() override {
            newui::Bundle::instance().setExecutableDirOverride("");
            fs::remove_all(root_);
        }
        fs::path root_;
    };

}

TEST_F(AppleBundle, ResourcesAreInContentsResources) {
    newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(fs::path(bundle.resourcesDir()), root_ / "Sample.app" / "Contents" / "Resources");
    EXPECT_EQ(bundle.loadTextFile("data/plain.txt"), "plain");
    EXPECT_EQ(bundle.loadTextFile("greeting.txt"), "hello");   // from en.lproj
    EXPECT_EQ(bundle.resourcePath("missing.txt"), "");
}

TEST_F(AppleBundle, MetadataComesFromInfoPlist) {
    newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(bundle.appName(), "Sample Name");
    EXPECT_EQ(bundle.appVersion(), "2.5");
    EXPECT_EQ(bundle.company(), "Acme");
}

TEST(AppleUnbundled, AProgramOutsideAnAppKeepsResourcesBesideItself) {
    const newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(bundle.resourcesDir(), bundle.executableDir() + "/Resources");
}
