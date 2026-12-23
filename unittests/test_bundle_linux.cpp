// Bundle on Linux: laid out like a Windows program (Resources/ and Info.json beside the executable), against a
// throwaway layout in the temp directory.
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

    class LinuxBundle : public testing::Test {
    protected:
        void SetUp() override {
            root_ = fs::temp_directory_path() / ("newui_bundle_" + std::to_string(getpid()));
            fs::remove_all(root_);
            write(root_ / "Info.json", R"({ "name": "Sample Name", "version": "2.5", "company": "Acme" })");
            write(root_ / "Resources" / "data" / "plain.txt", "plain");
            newui::Bundle::instance().setExecutableDirOverride(root_.string());
        }
        void TearDown() override {
            newui::Bundle::instance().setExecutableDirOverride("");
            fs::remove_all(root_);
        }
        fs::path root_;
    };

}

TEST(LinuxBundleLocation, ExecutableDirIsTheRunningProgramsFolder) {
    const newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(fs::path(bundle.executableDir()), fs::canonical("/proc/self/exe").parent_path());
    EXPECT_EQ(bundle.resourcesDir(), bundle.executableDir() + "/Resources");
}

TEST_F(LinuxBundle, ResourcesAreBesideTheExecutable) {
    newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(fs::path(bundle.resourcesDir()), root_ / "Resources");
    EXPECT_EQ(bundle.loadTextFile("data/plain.txt"), "plain");
    EXPECT_EQ(bundle.resourcePath("missing.txt"), "");
}

TEST_F(LinuxBundle, MetadataComesFromInfoJson) {
    newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(bundle.appName(), "Sample Name");
    EXPECT_EQ(bundle.appVersion(), "2.5");
    EXPECT_EQ(bundle.company(), "Acme");
}

// Info.json's "identifier": the windows' app id (wayland: detail::applicationId()); "" without the key, no fallback.
TEST_F(LinuxBundle, AppIdentifierComesFromInfoJsonOnly) {
    newui::Bundle& bundle = newui::Bundle::instance();
    EXPECT_EQ(bundle.appIdentifier(), "");
    write(root_ / "Info.json", R"({ name: "Sample Name", identifier: "org.example.Sample" })");
    bundle.setExecutableDirOverride(root_.string());   // read again
    EXPECT_EQ(bundle.appIdentifier(), "org.example.Sample");
    EXPECT_EQ(bundle.appName(), "Sample Name");
    fs::remove(root_ / "Info.json");
    bundle.setExecutableDirOverride(root_.string());
    EXPECT_EQ(bundle.appIdentifier(), "");
}
