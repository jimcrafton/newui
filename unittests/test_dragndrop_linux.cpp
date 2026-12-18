// Drag and drop on Wayland (src/linux/wayland/dragndrop_wayland.cpp): the plain pieces. Drags themselves are checked
// end to end by examples/tests/gui/test_dragdrop1_gui.py (in the app, through injected input) and by hand with GNOME
// Files (docs/linuxport-handoff.md, Phase 2b step 3).
#include "dragndrop_wayland.h"

#include <wayland-client-protocol.h>

#include <gtest/gtest.h>

using newui::DropEffect;
using namespace newui::detail;

TEST(DragAndDropLinux, AVirtualFileNameStaysAName) {
    EXPECT_EQ(dragFileName(L"notes.txt"), L"notes.txt");
    EXPECT_EQ(dragFileName(L"../../etc/passwd"), L"passwd");
    EXPECT_EQ(dragFileName(L"/abs/path/a b.txt"), L"a b.txt");
    EXPECT_EQ(dragFileName(L"dir/"), L"untitled");
    EXPECT_EQ(dragFileName(L""), L"untitled");
    EXPECT_EQ(dragFileName(L".."), L"untitled");
    EXPECT_EQ(dragFileName(L"."), L"untitled");
    EXPECT_EQ(dragFileName(std::wstring(L"a\0b", 3)), L"ab");
}

TEST(DragAndDropLinux, ActionsBecomeEffects) {
    EXPECT_EQ(dragEffect(WL_DATA_DEVICE_MANAGER_DND_ACTION_COPY), DropEffect::Copy);
    EXPECT_EQ(dragEffect(WL_DATA_DEVICE_MANAGER_DND_ACTION_MOVE), DropEffect::Move);
    EXPECT_EQ(dragEffect(WL_DATA_DEVICE_MANAGER_DND_ACTION_ASK), DropEffect::None);
    EXPECT_EQ(dragEffect(WL_DATA_DEVICE_MANAGER_DND_ACTION_NONE), DropEffect::None);
}

TEST(DragAndDropLinux, TextFromAnEditor) {
    // GNOME Text Editor (GTK 4).
    const DragOfferKinds kinds = dragOfferKinds({ "text/plain;charset=utf-8", "text/plain", "TEXT", "STRING" });
    EXPECT_FALSE(kinds.files);
    EXPECT_FALSE(kinds.image);
    EXPECT_TRUE(kinds.text);
    EXPECT_EQ(kinds.textType, "text/plain;charset=utf-8");
}

TEST(DragAndDropLinux, TheBestTextTypeIsRead) {
    EXPECT_EQ(dragOfferKinds({ "STRING", "UTF8_STRING" }).textType, "UTF8_STRING");
    EXPECT_EQ(dragOfferKinds({ "TEXT" }).textType, "TEXT");
}

TEST(DragAndDropLinux, FilesFromAFileManagerAreOnlyFiles) {
    // GNOME Files offers the names as text too; they drop as files, as on Windows and the Mac.
    const DragOfferKinds kinds = dragOfferKinds({ "x-special/gnome-icon-list", "text/uri-list", "text/plain;charset=utf-8" });
    EXPECT_TRUE(kinds.files);
    EXPECT_FALSE(kinds.text);
    EXPECT_FALSE(kinds.image);
}

TEST(DragAndDropLinux, AnImageFromABrowser) {
    // A browser's image drag: its web address as a uri-list (not a file, so the drop falls through to the image), and
    // the picture.
    const DragOfferKinds kinds = dragOfferKinds({ "text/x-moz-url", "text/uri-list", "image/jpeg", "image/png" });
    EXPECT_TRUE(kinds.files);
    EXPECT_TRUE(kinds.image);
    EXPECT_EQ(kinds.imageType, "image/png");
    EXPECT_EQ(dragOfferKinds({ "image/jpeg", "image/gif" }).imageType, "image/jpeg");
}

TEST(DragAndDropLinux, NothingWeRead) {
    const DragOfferKinds kinds = dragOfferKinds({ "application/x-color", "image/gif" });
    EXPECT_FALSE(kinds.files);
    EXPECT_FALSE(kinds.image);
    EXPECT_FALSE(kinds.text);
}
