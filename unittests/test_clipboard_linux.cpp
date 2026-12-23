// The Wayland ClipboardManager (src/linux/wayland/clipboard_wayland.cpp): its contract, with the clipboard kept in the
// app (NEWUI_CLIPBOARD=private, set below for the whole test binary, so running the tests leaves the user's clipboard
// alone), and the wire formats other programs see. Exchanging with other programs needs one with the keyboard focus:
// by hand (docs/linuxport-handoff.md, Phase 2a step 8).
#include "clipboard_wayland.h"

#include "newui/clipboardmgr.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/mouse_constants.h"
#include "newui/rootview.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdlib>
#include <string>

using newui::ClipboardManager;
using namespace newui::detail;

namespace {

    class PrivateClipboard : public testing::Environment {
    public:
        void SetUp() override { setenv("NEWUI_CLIPBOARD", "private", 1); }
    };
    const testing::Environment* const kPrivateClipboard = testing::AddGlobalTestEnvironment(new PrivateClipboard);

    bool has(const std::vector<std::wstring>& types, const wchar_t* mime) {
        return std::find(types.begin(), types.end(), mime) != types.end();
    }

    std::vector<std::uint8_t> bytes(const std::string& s) {
        return std::vector<std::uint8_t>(s.begin(), s.end());
    }

}

TEST(LinuxClipboard, TextRoundTripsAndNoTextLeavesTheOutputAlone) {
    ASSERT_TRUE(ClipboardManager::setText(u"Hello, 世界! é 😀"));
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"Hello, 世界! é 😀");
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"text/plain"));

    ASSERT_TRUE(ClipboardManager::setText(u""));
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"");

    ASSERT_TRUE(ClipboardManager::setMimeData(L"application/x-newui-test", bytes("x")));
    text = u"unchanged";
    EXPECT_FALSE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"unchanged");
}

TEST(LinuxClipboard, CustomMimeTypesAreListedByNameAndReplaceTheContent) {
    const auto format = ClipboardManager::registerCustomFormat(L"application/x-newui-linux-test");
    ASSERT_NE(format, 0u);
    EXPECT_EQ(ClipboardManager::formatName(format), L"application/x-newui-linux-test");
    EXPECT_EQ(ClipboardManager::getOrRegisterFormat(L"application/x-newui-linux-test"), format);

    ASSERT_TRUE(ClipboardManager::setText(u"before"));
    ASSERT_TRUE(ClipboardManager::setCustomData(format, bytes("custom")));
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(ClipboardManager::getCustomData(format, out));
    EXPECT_EQ(out, bytes("custom"));
    const auto types = ClipboardManager::getAvailableMimeTypes();
    EXPECT_TRUE(has(types, L"application/x-newui-linux-test"));
    EXPECT_FALSE(has(types, L"text/plain"));   // replaced
}

TEST(LinuxClipboard, AMimeDataSetPutsEveryFormatOnAtOnce) {
    ASSERT_TRUE(ClipboardManager::setMimeDataSet({ { L"application/x-newui-cells", bytes("A1;B2") },
                                                   { L"text/plain", ClipboardManager::textMimeData(u"A1\tB2") } }));
    std::vector<std::uint8_t> cells;
    ASSERT_TRUE(ClipboardManager::getMimeData(L"application/x-newui-cells", cells));
    EXPECT_EQ(cells, bytes("A1;B2"));
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"A1\tB2");
    EXPECT_FALSE(ClipboardManager::setMimeDataSet({}));
}

TEST(LinuxClipboard, FileListsKeepTheDropEffect) {
    EXPECT_FALSE(ClipboardManager::setFileList({}));
    ASSERT_TRUE(ClipboardManager::setFileList({ L"/tmp/a b.txt", L"/tmp/é.txt" }, ClipboardManager::DropEffect::Move));
    std::vector<std::wstring> paths;
    ASSERT_TRUE(ClipboardManager::getFileList(paths));
    EXPECT_EQ(paths, (std::vector<std::wstring>{ L"/tmp/a b.txt", L"/tmp/é.txt" }));
    EXPECT_EQ(ClipboardManager::getPreferredDropEffect(), ClipboardManager::DropEffect::Move);
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"application/x-file-list"));

    ASSERT_TRUE(ClipboardManager::setText(u"no files now"));
    EXPECT_FALSE(ClipboardManager::getFileList(paths));
    EXPECT_EQ(ClipboardManager::getPreferredDropEffect(), ClipboardManager::DropEffect::None);
}

TEST(LinuxClipboard, ImagesRoundTripThroughPng) {
    BLImage image(6, 3, BL_FORMAT_PRGB32);
    {
        BLContext ctx(image);
        ctx.fill_all(BLRgba32(0xFF336699));
        ctx.end();
    }
    BLImage empty;
    EXPECT_FALSE(ClipboardManager::setImage(empty));
    ASSERT_TRUE(ClipboardManager::setImage(image));
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"image/png"));
    BLImage out;
    ASSERT_TRUE(ClipboardManager::getImage(out));
    EXPECT_EQ(out.width(), 6);
    EXPECT_EQ(out.height(), 3);
    BLImageData data;
    ASSERT_EQ(out.get_data(&data), BL_SUCCESS);
    EXPECT_EQ(static_cast<const std::uint32_t*>(data.pixel_data)[0], 0xFF336699u);

    ASSERT_TRUE(ClipboardManager::setText(u"no image"));
    EXPECT_FALSE(ClipboardManager::getImage(out));
}

TEST(LinuxClipboard, ADelayedRendererRunsOnlyWhenSomebodyAsksAndANewSetReplacesIt) {
    const auto format = ClipboardManager::getOrRegisterFormat(L"application/x-newui-delayed");
    int calls = 0;
    ASSERT_TRUE(ClipboardManager::setDelayedRenderer(format, [&calls]() {
        ++calls;
        return bytes("rendered");
    }, nullptr));
    EXPECT_EQ(calls, 0);
    EXPECT_TRUE(has(ClipboardManager::getAvailableMimeTypes(), L"application/x-newui-delayed"));
    std::vector<std::uint8_t> out;
    ASSERT_TRUE(ClipboardManager::getMimeData(L"application/x-newui-delayed", out));
    EXPECT_EQ(out, bytes("rendered"));
    EXPECT_EQ(calls, 1);

    EXPECT_FALSE(ClipboardManager::setDelayedRenderer(format, nullptr, nullptr));
    ASSERT_TRUE(ClipboardManager::setText(u"plain"));
    EXPECT_FALSE(ClipboardManager::getMimeData(L"application/x-newui-delayed", out));
    EXPECT_EQ(calls, 1);
}

TEST(LinuxClipboard, PathsBecomeFileUrisAndBack) {
    EXPECT_EQ(clipboardFileUri(L"/home/me/notes.txt"), "file:///home/me/notes.txt");
    EXPECT_EQ(clipboardFileUri(L"/tmp/a b#%é.txt"), "file:///tmp/a%20b%23%25%C3%A9.txt");
    EXPECT_EQ(clipboardPathsFromUriList("file:///tmp/a%20b.txt\r\n# a comment\r\nhttps://example.com/x\r\n\r\nfile:///tmp/c\r\n"),
              (std::vector<std::wstring>{ L"/tmp/a b.txt", L"/tmp/c" }));
    EXPECT_EQ(clipboardPathsFromUriList("file:///one\nfile:///two"), (std::vector<std::wstring>{ L"/one", L"/two" }));
    EXPECT_TRUE(clipboardPathsFromUriList("").empty());
}

TEST(LinuxClipboard, GnomeFileListsCarryCutOrCopy) {
    EXPECT_EQ(clipboardGnomeFileList({ L"/tmp/a b.txt", L"/tmp/c.txt" }, true), "cut\nfile:///tmp/a%20b.txt\nfile:///tmp/c.txt");
    EXPECT_EQ(clipboardGnomeFileList({ L"/x" }, false), "copy\nfile:///x");
    bool cut = false;
    EXPECT_EQ(clipboardPathsFromGnomeFileList("cut\nfile:///tmp/a%20b.txt\nfile:///tmp/c.txt\n", &cut),
              (std::vector<std::wstring>{ L"/tmp/a b.txt", L"/tmp/c.txt" }));
    EXPECT_TRUE(cut);
    EXPECT_EQ(clipboardPathsFromGnomeFileList("copy\nfile:///x", &cut), (std::vector<std::wstring>{ L"/x" }));
    EXPECT_FALSE(cut);
    EXPECT_TRUE(clipboardPathsFromGnomeFileList("file:///x", &cut).empty());   // no action line: not this format
}

TEST(LinuxClipboard, WireTypesForTextFilesImagesAndCustomTypes) {
    EXPECT_EQ(clipboardWireTypes({ L"text/plain" }, false),
              (std::vector<std::string>{ "text/plain;charset=utf-8", "UTF8_STRING", "text/plain", "STRING", "TEXT" }));
    EXPECT_EQ(clipboardWireTypes({}, true), (std::vector<std::string>{ "text/uri-list", "x-special/gnome-copied-files" }));
    EXPECT_EQ(clipboardWireTypes({ L"image/png" }, false), (std::vector<std::string>{ "image/png", "image/bmp" }));
    EXPECT_EQ(clipboardWireTypes({ L"image/png", L"image/bmp" }, false), (std::vector<std::string>{ "image/png", "image/bmp" }));
    EXPECT_EQ(clipboardWireTypes({ L"application/x-cells" }, false), (std::vector<std::string>{ "application/x-cells" }));
}

TEST(LinuxClipboard, ThePrimarySelectionIsSeparateFromTheClipboard) {
    EXPECT_TRUE(ClipboardManager::hasPrimarySelection());
    ClipboardManager::setPrimaryText(u"selected");
    ASSERT_TRUE(ClipboardManager::setText(u"copied"));
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getPrimaryText(text));
    EXPECT_EQ(text, u"selected");
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"copied");
    ClipboardManager::setPrimaryText(u"selected again");   // while ours: only the text changes
    ASSERT_TRUE(ClipboardManager::getPrimaryText(text));
    EXPECT_EQ(text, u"selected again");
}

namespace {

    // A text field in a RootView (no window), focused, so its selection counts.
    struct FocusedField {
        newui::Frame frame;
        newui::TextField* field = new newui::TextField();
        FocusedField() {
            field->setBounds(newui::Rect(0.0f, 0.0f, 300.0f, 24.0f));
            frame.rootView().addChild(field);
            frame.rootView().setFocusedSubView(field);
        }
    };

}

TEST(LinuxClipboard, AFocusedTextControlsSelectionBecomesThePrimarySelection) {
    FocusedField f;
    f.field->setText(u"hello world");
    ASSERT_TRUE(f.field->isFocused());
    ClipboardManager::setPrimaryText(u"before");
    f.field->controller().selection().setRange(newui::text::TextRange(6, 5));
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getPrimaryText(text));
    EXPECT_EQ(text, u"world");
    ASSERT_TRUE(ClipboardManager::setText(u"clipboard untouched"));
    f.field->controller().selection().setRange(newui::text::TextRange(0, 5));
    ASSERT_TRUE(ClipboardManager::getPrimaryText(text));
    EXPECT_EQ(text, u"hello");
    ASSERT_TRUE(ClipboardManager::getText(text));
    EXPECT_EQ(text, u"clipboard untouched");
}

TEST(LinuxClipboard, ASecureFieldsSelectionNeverBecomesThePrimarySelection) {
    FocusedField f;
    f.field->inputTraits().setSecureTextEntry(true);
    f.field->setText(u"secret");
    ClipboardManager::setPrimaryText(u"before");
    f.field->controller().selection().setRange(newui::text::TextRange(0, 6));
    std::u16string text;
    ASSERT_TRUE(ClipboardManager::getPrimaryText(text));
    EXPECT_EQ(text, u"before");
}

TEST(LinuxClipboard, AMiddleClickPastesThePrimarySelectionAtThePoint) {
    FocusedField f;
    f.field->setText(u"abc");
    f.field->controller().selection().setRange(newui::text::TextRange(0, 1));   // also makes "a" the primary selection
    ClipboardManager::setPrimaryText(u"XY");
    // Past the end of the text: it goes in at the end; the selection is dropped, not replaced.
    f.field->onMouseDown(*f.field, newui::Point(290.0f, 12.0f), newui::mbmMiddleButton, 0);
    EXPECT_EQ(f.field->text(), u"abcXY");
    EXPECT_TRUE(f.field->controller().selection().isEmpty());
    EXPECT_EQ(f.field->controller().caret().position().offset(), 5u);

    f.field->inputTraits().setReadOnly(true);
    f.field->onMouseDown(*f.field, newui::Point(290.0f, 12.0f), newui::mbmMiddleButton, 0);
    EXPECT_EQ(f.field->text(), u"abcXY");
}
