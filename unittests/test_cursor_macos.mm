// Cursor on NSCursor. unittests/test_cursor.cpp is the Windows counterpart.
#import <AppKit/AppKit.h>

#include "newui/bundle.h"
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

    NSCursor* native(const newui::Cursor& cursor) { return (__bridge NSCursor*)cursor.handle(); }

}

TEST(MacCursor, SystemKindsResolveToAppKitShapes) {
    [NSApplication sharedApplication];  // AppKit has no shapes before there is one
    ASSERT_NE(NSCursor.pointingHandCursor, nil);
    EXPECT_EQ(native(newui::Cursor(newui::CursorKind::Hand)), NSCursor.pointingHandCursor);
    EXPECT_EQ(native(newui::Cursor(newui::CursorKind::IBeam)), NSCursor.IBeamCursor);
    EXPECT_NE(native(newui::Cursor(newui::CursorKind::Wait)), nil);
    EXPECT_NE(native(newui::Cursor(newui::CursorKind::SizeNWSE)), nil);
}

TEST(MacCursor, AnImageBecomesAnOwnedCursorAtOnePointPerPixel) {
    newui::Cursor cursor;
    ASSERT_TRUE(cursor.setImage(solid(24, 16), 3, 5));
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Custom);
    EXPECT_TRUE(cursor.ownsHandle());
    EXPECT_EQ(native(cursor).image.size.width, 24);
    EXPECT_EQ(native(cursor).image.size.height, 16);
    EXPECT_EQ(native(cursor).hotSpot.x, 3);
    EXPECT_EQ(native(cursor).hotSpot.y, 5);

    newui::Cursor moved(std::move(cursor));
    EXPECT_EQ(moved.kind(), newui::CursorKind::Custom);
    EXPECT_TRUE(cursor.isNull());
    moved.setCursorKind(newui::CursorKind::Cross);
    EXPECT_EQ(native(moved), NSCursor.crosshairCursor);
}

TEST(MacCursor, TooBigOrEmptyImagesLeaveTheCursorUnchanged) {
    newui::Cursor cursor(newui::CursorKind::Wait);
    EXPECT_FALSE(cursor.setImage(solid(40, 16)));
    EXPECT_FALSE(cursor.setImage(BLImage()));
    EXPECT_FALSE(cursor.loadPath("no such cursor.png"));
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Wait);
}

TEST(MacCursor, PngAndSvgFilesLoadAndClearingThePathGoesBack) {
    [NSApplication sharedApplication];
    const std::string png = temporary("newui_cursor.png");
    ASSERT_EQ(solid(16, 16).write_to_file(png.c_str()), BL_SUCCESS);
    const std::string svg = temporary("newui_cursor.svg");
    std::ofstream(svg) << R"(<svg xmlns="http://www.w3.org/2000/svg" width="32" height="32"><rect width="32" height="32" fill="red"/></svg>)";

    newui::Cursor cursor(newui::CursorKind::Hand);
    cursor.setPath(png);
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Custom);
    EXPECT_EQ(native(cursor).image.size.width, 16);

    cursor.setPath(svg);
    EXPECT_EQ(cursor.path(), svg);
    EXPECT_EQ(native(cursor).image.size.width, 32);

    cursor.setPath("");
    EXPECT_EQ(cursor.kind(), newui::CursorKind::Hand);
    std::filesystem::remove(png);
    std::filesystem::remove(svg);
}
