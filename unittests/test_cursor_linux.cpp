// Cursor on Wayland (src/linux/wayland/cursor_wayland.cpp): a custom cursor's handle is a WaylandCursorImage; system
// kinds have none (the connection shows them by shape or from the theme). The Mac's counterpart is test_cursor_macos.mm.
// Needs no compositor: nothing here is shown.
#include "wayland.h"
#include "newui/cursor.h"

#include <gtest/gtest.h>

#include <filesystem>
#include <fstream>

namespace {

    BLImage solid(int width, int height) {
        BLImage image(width, height, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.fill_all(BLRgba32(255, 0, 0, 128));
        ctx.end();
        return image;
    }

    std::string temporary(const char* name) { return (std::filesystem::temp_directory_path() / name).string(); }

    const newui::detail::WaylandCursorImage* native(const newui::Cursor& cursor) {
        return static_cast<const newui::detail::WaylandCursorImage*>(cursor.handle());
    }

}

TEST(WaylandCursor, SystemKindsHaveNoHandle) {
    EXPECT_EQ(newui::Cursor(newui::CursorKind::Hand).handle(), nullptr);
    EXPECT_EQ(newui::Cursor(newui::CursorKind::Wait).handle(), nullptr);
}

TEST(WaylandCursor, AnImageBecomesAnOwnedCursorAtOneUnitPerPixel) {
    newui::Cursor cursor;
    ASSERT_TRUE(cursor.setImage(solid(24, 16), 3, 5));
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Custom);
    EXPECT_TRUE(cursor.ownsHandle());
    ASSERT_NE(native(cursor), nullptr);
    EXPECT_EQ(native(cursor)->image.width(), 24);
    EXPECT_EQ(native(cursor)->image.height(), 16);
    EXPECT_EQ(native(cursor)->hotspotX, 3);
    EXPECT_EQ(native(cursor)->hotspotY, 5);
    EXPECT_EQ(native(cursor)->bufferScale, 1);
    EXPECT_EQ(native(cursor)->buffer, nullptr);   // made the first time it is shown

    newui::Cursor moved(std::move(cursor));
    EXPECT_EQ(moved.kind(), newui::CursorKind::Custom);
    EXPECT_TRUE(cursor.isNull());
    moved.setCursorKind(newui::CursorKind::Cross);
    EXPECT_EQ(moved.handle(), nullptr);
}

TEST(WaylandCursor, AHotspotOutsideTheImageIsKeptInside) {
    newui::Cursor cursor;
    ASSERT_TRUE(cursor.setImage(solid(16, 16), 40, -2));
    EXPECT_EQ(native(cursor)->hotspotX, 15);
    EXPECT_EQ(native(cursor)->hotspotY, 0);
}

TEST(WaylandCursor, TooBigOrEmptyImagesLeaveTheCursorUnchanged) {
    newui::Cursor cursor(newui::CursorKind::Wait);
    EXPECT_FALSE(cursor.setImage(solid(40, 16)));
    EXPECT_FALSE(cursor.setImage(BLImage()));
    EXPECT_FALSE(cursor.setImage(solid(16, 16), 0, 0, newui::Cursor::MaxCursorSize + 1));
    EXPECT_FALSE(cursor.loadPath("no such cursor.png"));
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Wait);
}

TEST(WaylandCursor, PngAndSvgFilesLoadAndClearingThePathGoesBack) {
    const std::string png = temporary("newui_cursor_linux.png");
    ASSERT_EQ(solid(16, 16).write_to_file(png.c_str()), BL_SUCCESS);
    const std::string svg = temporary("newui_cursor_linux.svg");
    std::ofstream(svg) << R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><rect width="32" height="32" fill="red"/></svg>)";

    newui::Cursor cursor(newui::CursorKind::Hand);
    cursor.setPath(png);
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Custom);
    ASSERT_NE(native(cursor), nullptr);
    EXPECT_EQ(native(cursor)->image.width(), 16);
    EXPECT_EQ(native(cursor)->bufferScale, 1);

    // SVG art: rendered at twice the size and shown at two pixels per unit, so it is 32 units on screen.
    cursor.setPath(svg);
    EXPECT_EQ(cursor.path(), svg);
    ASSERT_NE(native(cursor), nullptr);
    EXPECT_EQ(native(cursor)->image.width(), 64);
    EXPECT_EQ(native(cursor)->bufferScale, 2);

    cursor.setPath("");
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Hand);
    std::filesystem::remove(png);
    std::filesystem::remove(svg);
}
