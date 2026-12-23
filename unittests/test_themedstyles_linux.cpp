// The Linux Themed* styles (src/linux/themedstyles_fluent.cpp): the Fluent look as each control's default style.
#include <gtest/gtest.h>

#include "newui/themedstyles.h"

#include <algorithm>
#include <cstdint>

using namespace newui;

namespace {

    // The bounding box of every pixel painted with more than a trace of alpha.
    struct Ink {
        int left = 1 << 20, top = 1 << 20, right = -1, bottom = -1;
    };

    Ink inkOf(const ViewStyle& style, int width, int height) {
        BLImage image(width, height, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.clear_all();
            Rect clientBounds;
            style.paint(ctx, Size(float(width), float(height)), false, clientBounds);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        Ink ink;
        for (int y = 0; y < height; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < width; ++x) {
                if ((row[x] >> 24) > 0x20) {
                    ink.left = std::min(ink.left, x);
                    ink.top = std::min(ink.top, y);
                    ink.right = std::max(ink.right, x);
                    ink.bottom = std::max(ink.bottom, y);
                }
            }
        }
        return ink;
    }

}

// controls1's checkbox: 16 wide, stretched to its row's 24. The box stays a 16px square, centred, its border inside it.
TEST(LinuxThemedCheckBoxStyle, IsASquareCentredInATallerView) {
    for (bool checked : { false, true }) {
        ThemedCheckBoxStyle style;
        style.checked = checked;
        const Ink ink = inkOf(style, 16, 24);
        EXPECT_EQ(ink.left, 0) << "checked " << checked;
        EXPECT_EQ(ink.right, 15) << "checked " << checked;
        EXPECT_EQ(ink.top, 4) << "checked " << checked;
        EXPECT_EQ(ink.bottom, 19) << "checked " << checked;
    }
}

// A big view doesn't make a big box: 16px at most, in the middle.
TEST(LinuxThemedCheckBoxStyle, StaysAtMostSixteenPixels) {
    ThemedCheckBoxStyle style;
    style.checked = true;
    const Ink ink = inkOf(style, 100, 40);
    EXPECT_EQ(ink.right - ink.left + 1, 16);
    EXPECT_EQ(ink.bottom - ink.top + 1, 16);
    EXPECT_EQ(ink.left, 42);
    EXPECT_EQ(ink.top, 12);
}
