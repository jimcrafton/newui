// The NSPasteboard-backed ClipboardManager, against a private pasteboard (NEWUI_PASTEBOARD, set below) so running the tests
// leaves the user's clipboard alone. AppKit is used directly to play the part of "another application".
#import <AppKit/AppKit.h>

#include "newui/clipboardmgr.h"
#include "newui/frame.h"
#include "newui/rootview.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <string>
#include <unistd.h>

using newui::ClipboardManager;

namespace {

    class PrivatePasteboard : public testing::Environment {
    public:
        void SetUp() override {
            const std::string name = "org.newui.tests." + std::to_string(getpid());
            setenv("NEWUI_PASTEBOARD", name.c_str(), 1);
        }
    };
    const testing::Environment* const kPrivatePasteboard = testing::AddGlobalTestEnvironment(new PrivatePasteboard);

    NSPasteboard* board() {
        return [NSPasteboard pasteboardWithName:[NSString stringWithUTF8String:std::getenv("NEWUI_PASTEBOARD")]];
    }

    bool has(const std::vector<std::wstring>& types, const wchar_t* mime) {
        return std::find(types.begin(), types.end(), mime) != types.end();
    }

}

TEST(MacClipboard, TextIsSharedWithOtherApplicationsBothWays) {
    ASSERT_TRUE(ClipboardManager::setText(u"Hello, 世界! é 😀"));
    EXPECT_EQ(std::string([board() stringForType:NSPasteboardTypeString].UTF8String), "Hello, 世界! é 😀");

    [board() clearContents];
    [board() setString:@"from elsewhere" forType:NSPasteboardTypeString];
    std::u16string read;
    ASSERT_TRUE(ClipboardManager::getText(read));
    EXPECT_EQ(read, u"from elsewhere");
}

TEST(MacClipboard, EmptyTextRoundTripsAndNoTextLeavesTheOutputAlone) {
    ASSERT_TRUE(ClipboardManager::setText(u""));
    std::u16string read = u"unchanged";
    ASSERT_TRUE(ClipboardManager::getText(read));
    EXPECT_EQ(read, u"");

    [board() clearContents];
    read = u"unchanged";
    EXPECT_FALSE(ClipboardManager::getText(read));
    EXPECT_EQ(read, u"unchanged");
}

TEST(MacClipboard, CustomMimeTypesAreListedByNameAndReplaceTheContent) {
    ASSERT_TRUE(ClipboardManager::setText(u"old"));
    const std::vector<std::uint8_t> data = { 1, 2, 3, 0, 250 };
    ASSERT_TRUE(ClipboardManager::setMimeData(L"application/x-newui-test", data));

    std::vector<std::uint8_t> read;
    ASSERT_TRUE(ClipboardManager::getMimeData(L"application/x-newui-test", read));
    EXPECT_EQ(read, data);
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"application/x-newui-test"));
    std::u16string text;
    EXPECT_FALSE(ClipboardManager::getText(text));
}

TEST(MacClipboard, AMimeDataSetPutsEveryFormatOnAtOnce) {
    ASSERT_TRUE(ClipboardManager::setMimeDataSet({
        { L"application/x-newui-test", { 'a' } },
        { L"text/plain", ClipboardManager::textMimeData(u"plain") },
    }));
    std::vector<std::uint8_t> read;
    ASSERT_TRUE(ClipboardManager::getMimeData(L"application/x-newui-test", read));
    EXPECT_EQ(read, std::vector<std::uint8_t>{ 'a' });
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"plain");
    EXPECT_FALSE(ClipboardManager::setMimeDataSet({}));
}

TEST(MacClipboard, FileListsAreFileURLsAndKeepTheDropEffect) {
    const std::vector<std::wstring> paths = { L"/tmp/a file.txt", L"/tmp/世界.txt" };
    ASSERT_TRUE(ClipboardManager::setFileList(paths, ClipboardManager::DropEffect::Move));

    std::vector<std::wstring> read;
    ASSERT_TRUE(ClipboardManager::getFileList(read));
    EXPECT_EQ(read, paths);
    EXPECT_EQ(ClipboardManager::getPreferredDropEffect(), ClipboardManager::DropEffect::Move);
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"application/x-file-list"));

    ASSERT_TRUE(ClipboardManager::setText(u"not files"));
    EXPECT_FALSE(ClipboardManager::getFileList(read));
    EXPECT_EQ(ClipboardManager::getPreferredDropEffect(), ClipboardManager::DropEffect::Copy);
    EXPECT_FALSE(ClipboardManager::setFileList({}));
}

TEST(MacClipboard, ImagesRoundTripThroughPng) {
    BLImage written(4, 4, BL_FORMAT_PRGB32);
    {
        BLContext ctx(written);
        ctx.set_fill_style(BLRgba32(0xFFFF3300));
        ctx.fill_all();
        ctx.end();
    }
    ASSERT_TRUE(ClipboardManager::setImage(written));

    BLImage read;
    ASSERT_TRUE(ClipboardManager::getImage(read));
    ASSERT_EQ(read.size().w, 4);
    ASSERT_EQ(read.size().h, 4);
    BLImageData data;
    ASSERT_EQ(read.get_data(&data), BL_SUCCESS);
    const auto* pixel = static_cast<const std::uint8_t*>(data.pixel_data);
    EXPECT_EQ(pixel[0], 0x00);
    EXPECT_EQ(pixel[1], 0x33);
    EXPECT_EQ(pixel[2], 0xFF);
    EXPECT_FALSE(ClipboardManager::setImage(BLImage()));
}

TEST(MacClipboard, ADelayedRendererNeedsARealWindow) {
    const auto format = ClipboardManager::registerCustomFormat(L"application/x-newui-test-delayed");
    EXPECT_FALSE(ClipboardManager::setDelayedRenderer(format, [] { return std::vector<std::uint8_t>{ 1 }; }, nullptr));
}

TEST(MacClipboard, ADelayedRendererRunsOnlyWhenSomebodyAsks) {
    [NSApplication sharedApplication];
    newui::Frame frame;
    ASSERT_TRUE(frame.initialize());

    const auto format = ClipboardManager::registerCustomFormat(L"application/x-newui-test-delayed");
    int renders = 0;
    ASSERT_TRUE(ClipboardManager::setDelayedRenderer(
        format, [&renders] { ++renders; return std::vector<std::uint8_t>{ 9, 8, 7 }; }, &frame.rootView()));
    EXPECT_EQ(renders, 0);

    std::vector<std::uint8_t> read;
    ASSERT_TRUE(ClipboardManager::getCustomData(format, read));
    EXPECT_EQ(read, (std::vector<std::uint8_t>{ 9, 8, 7 }));
    EXPECT_EQ(renders, 1);

    ClipboardManager::clearDelayedRenderer(format);
    [(__bridge NSWindow*)frame.frameHandle() close];
}
