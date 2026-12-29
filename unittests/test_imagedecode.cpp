#include <gtest/gtest.h>

#include "newui/imagedecode.h"

#include <cstdint>
#include <string>
#include <thread>
#include <vector>

using namespace newui;

namespace {

// A 3x2 picture: the first pixel red, the last one blue, the others green (lossless); a 16x8 JPEG, red on the left and green on the right, whose
// EXIF orientation is 6; and a red PNG, one pixel half transparent, with a profile that has the red and the green of sRGB the wrong way round.
const unsigned char kTiff[] = {
    73, 73, 42, 0, 8, 0, 0, 0, 10, 0, 0, 1, 4, 0, 1, 0, 0, 0, 3, 0, 0, 0, 1, 1,
    4, 0, 1, 0, 0, 0, 2, 0, 0, 0, 2, 1, 3, 0, 3, 0, 0, 0, 134, 0, 0, 0, 3, 1,
    3, 0, 1, 0, 0, 0, 1, 0, 0, 0, 6, 1, 3, 0, 1, 0, 0, 0, 2, 0, 0, 0, 17, 1,
    4, 0, 1, 0, 0, 0, 140, 0, 0, 0, 21, 1, 3, 0, 1, 0, 0, 0, 3, 0, 0, 0, 22, 1,
    4, 0, 1, 0, 0, 0, 2, 0, 0, 0, 23, 1, 4, 0, 1, 0, 0, 0, 18, 0, 0, 0, 28, 1,
    3, 0, 1, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, 8, 0, 8, 0, 8, 0, 255, 0, 0, 0,
    255, 0, 0, 255, 0, 0, 255, 0, 0, 255, 0, 0, 0, 255,
};
const unsigned char kWebp[] = {
    82, 73, 70, 70, 42, 0, 0, 0, 87, 69, 66, 80, 86, 80, 56, 76, 30, 0, 0, 0, 47, 2, 64, 0,
    0, 23, 32, 16, 72, 218, 31, 122, 141, 249, 23, 16, 20, 249, 63, 218, 252, 7, 95, 10, 94, 96, 17, 209,
    255, 8,
};
const unsigned char kTurnedJpeg[] = {
    255, 216, 255, 224, 0, 16, 74, 70, 73, 70, 0, 1, 1, 0, 0, 1, 0, 1, 0, 0, 255, 225, 0, 34,
    69, 120, 105, 102, 0, 0, 77, 77, 0, 42, 0, 0, 0, 8, 0, 1, 1, 18, 0, 3, 0, 0, 0, 1,
    0, 6, 0, 0, 0, 0, 0, 0, 255, 219, 0, 67, 0, 13, 9, 10, 11, 10, 8, 13, 11, 10, 11, 14,
    14, 13, 15, 19, 32, 21, 19, 18, 18, 19, 39, 28, 30, 23, 32, 46, 41, 49, 48, 46, 41, 45, 44, 51,
    58, 74, 62, 51, 54, 70, 55, 44, 45, 64, 87, 65, 70, 76, 78, 82, 83, 82, 50, 62, 90, 97, 90, 80,
    96, 74, 81, 82, 79, 255, 219, 0, 67, 1, 14, 14, 14, 19, 17, 19, 38, 21, 21, 38, 79, 53, 45, 53,
    79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79,
    79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79, 79,
    79, 79, 255, 192, 0, 17, 8, 0, 8, 0, 16, 3, 1, 34, 0, 2, 17, 1, 3, 17, 1, 255, 196, 0,
    31, 0, 0, 1, 5, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5,
    6, 7, 8, 9, 10, 11, 255, 196, 0, 181, 16, 0, 2, 1, 3, 3, 2, 4, 3, 5, 5, 4, 4, 0,
    0, 1, 125, 1, 2, 3, 0, 4, 17, 5, 18, 33, 49, 65, 6, 19, 81, 97, 7, 34, 113, 20, 50, 129,
    145, 161, 8, 35, 66, 177, 193, 21, 82, 209, 240, 36, 51, 98, 114, 130, 9, 10, 22, 23, 24, 25, 26, 37,
    38, 39, 40, 41, 42, 52, 53, 54, 55, 56, 57, 58, 67, 68, 69, 70, 71, 72, 73, 74, 83, 84, 85, 86,
    87, 88, 89, 90, 99, 100, 101, 102, 103, 104, 105, 106, 115, 116, 117, 118, 119, 120, 121, 122, 131, 132, 133, 134,
    135, 136, 137, 138, 146, 147, 148, 149, 150, 151, 152, 153, 154, 162, 163, 164, 165, 166, 167, 168, 169, 170, 178, 179,
    180, 181, 182, 183, 184, 185, 186, 194, 195, 196, 197, 198, 199, 200, 201, 202, 210, 211, 212, 213, 214, 215, 216, 217,
    218, 225, 226, 227, 228, 229, 230, 231, 232, 233, 234, 241, 242, 243, 244, 245, 246, 247, 248, 249, 250, 255, 196, 0,
    31, 1, 0, 3, 1, 1, 1, 1, 1, 1, 1, 1, 1, 0, 0, 0, 0, 0, 0, 1, 2, 3, 4, 5,
    6, 7, 8, 9, 10, 11, 255, 196, 0, 181, 17, 0, 2, 1, 2, 4, 4, 3, 4, 7, 5, 4, 4, 0,
    1, 2, 119, 0, 1, 2, 3, 17, 4, 5, 33, 49, 6, 18, 65, 81, 7, 97, 113, 19, 34, 50, 129, 8,
    20, 66, 145, 161, 177, 193, 9, 35, 51, 82, 240, 21, 98, 114, 209, 10, 22, 36, 52, 225, 37, 241, 23, 24,
    25, 26, 38, 39, 40, 41, 42, 53, 54, 55, 56, 57, 58, 67, 68, 69, 70, 71, 72, 73, 74, 83, 84, 85,
    86, 87, 88, 89, 90, 99, 100, 101, 102, 103, 104, 105, 106, 115, 116, 117, 118, 119, 120, 121, 122, 130, 131, 132,
    133, 134, 135, 136, 137, 138, 146, 147, 148, 149, 150, 151, 152, 153, 154, 162, 163, 164, 165, 166, 167, 168, 169, 170,
    178, 179, 180, 181, 182, 183, 184, 185, 186, 194, 195, 196, 197, 198, 199, 200, 201, 202, 210, 211, 212, 213, 214, 215,
    216, 217, 218, 226, 227, 228, 229, 230, 231, 232, 233, 234, 242, 243, 244, 245, 246, 247, 248, 249, 250, 255, 218, 0,
    12, 3, 1, 0, 2, 17, 3, 17, 0, 63, 0, 229, 107, 163, 162, 138, 240, 177, 29, 13, 120, 195, 254, 92,
    255, 0, 219, 223, 251, 105, 255, 217,
};
const unsigned char kSwappedPng[] = {
    137, 80, 78, 71, 13, 10, 26, 10, 0, 0, 0, 13, 73, 72, 68, 82, 0, 0, 0, 3, 0, 0, 0, 2,
    8, 6, 0, 0, 0, 157, 116, 102, 26, 0, 0, 0, 219, 105, 67, 67, 80, 73, 67, 67, 32, 80, 114, 111,
    102, 105, 108, 101, 0, 0, 120, 156, 99, 96, 96, 124, 194, 0, 4, 76, 2, 12, 12, 185, 121, 37, 69, 65,
    238, 78, 10, 17, 145, 81, 10, 236, 175, 24, 24, 129, 16, 12, 18, 147, 139, 11, 24, 240, 130, 111, 215, 32,
    106, 47, 235, 226, 87, 135, 21, 112, 166, 164, 22, 39, 3, 233, 15, 64, 156, 146, 92, 80, 84, 194, 192, 192,
    24, 2, 100, 11, 148, 151, 20, 128, 216, 41, 64, 182, 72, 17, 208, 81, 64, 118, 5, 136, 157, 14, 97, 247,
    128, 216, 73, 16, 246, 2, 176, 154, 144, 32, 103, 32, 123, 11, 72, 111, 58, 132, 125, 4, 196, 78, 130, 176,
    175, 128, 216, 80, 187, 64, 128, 35, 184, 60, 177, 160, 32, 53, 133, 12, 39, 227, 7, 37, 169, 21, 37, 32,
    58, 47, 63, 47, 21, 68, 131, 194, 19, 34, 131, 8, 39, 132, 88, 210, 52, 6, 134, 237, 237, 12, 12, 18,
    119, 16, 98, 249, 75, 24, 24, 44, 190, 49, 48, 48, 247, 35, 196, 84, 22, 49, 48, 240, 55, 51, 48, 108,
    59, 159, 92, 90, 84, 6, 181, 138, 145, 201, 152, 129, 129, 16, 31, 0, 251, 82, 60, 129, 177, 130, 0, 149,
    0, 0, 0, 26, 73, 68, 65, 84, 120, 156, 45, 193, 49, 1, 0, 0, 8, 192, 32, 108, 110, 243, 249, 8,
    162, 216, 104, 34, 239, 0, 128, 175, 7, 123, 200, 221, 205, 226, 0, 0, 0, 0, 73, 69, 78, 68, 174, 66,
    96, 130,
};

std::uint32_t pixelAt(const BLImage& image, int x, int y) {
    BLImageData data;
    if (image.get_data(&data) != BL_SUCCESS) {
        return 0;
    }
    return reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + std::intptr_t(y) * data.stride)[x];
}

int red(std::uint32_t pixel) { return int((pixel >> 16) & 0xFF); }
int green(std::uint32_t pixel) { return int((pixel >> 8) & 0xFF); }

BLImage numbered(int w, int h) {
    BLImage image(w, h, BL_FORMAT_PRGB32);
    BLImageData data;
    image.make_mutable(&data);
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            reinterpret_cast<std::uint32_t*>(static_cast<std::uint8_t*>(data.pixel_data) + std::intptr_t(y) * data.stride)[x] =
                0xFF000000u | std::uint32_t(y * w + x);
        }
    }
    return image;
}

// An 8x8 CMYK JPEG as Photoshop writes it: cyan on the left, black on the right.
const unsigned char kInkJpeg[] = {
    255, 216, 255, 238, 0, 14, 65, 100, 111, 98, 101, 0, 100, 0, 0, 0, 0, 0, 255, 219, 0, 67, 0, 3,
    2, 2, 3, 2, 2, 3, 3, 3, 3, 4, 3, 3, 4, 5, 8, 5, 5, 4, 4, 5, 10, 7, 7, 6,
    8, 12, 10, 12, 12, 11, 10, 11, 11, 13, 14, 18, 16, 13, 14, 17, 14, 11, 11, 16, 22, 16, 17, 19,
    20, 21, 21, 21, 12, 15, 23, 24, 22, 20, 24, 18, 20, 21, 20, 255, 192, 0, 20, 8, 0, 8, 0, 8,
    4, 67, 17, 0, 77, 17, 0, 89, 17, 0, 75, 17, 0, 255, 196, 0, 21, 0, 1, 1, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 1, 9, 255, 196, 0, 24, 16, 0, 2, 3, 0, 0, 0, 0,
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 9, 71, 133, 196, 255, 218, 0, 14, 4, 67, 0, 77, 0, 89,
    0, 75, 0, 0, 63, 0, 17, 140, 217, 73, 188, 170, 101, 83, 7, 157, 9, 221, 224, 63, 255, 217,
};

}  // namespace

#if defined(_WIN32) || defined(__APPLE__)

TEST(ImageDecode, TheInksOfACmykJpegAreReadAsTheyAre) {
    std::vector<std::uint8_t> inks;
    int width = 0, height = 0;
    ASSERT_TRUE(decodeInks(kInkJpeg, sizeof(kInkJpeg), inks, width, height));
    ASSERT_EQ(width, 8);
    ASSERT_EQ(height, 8);
    ASSERT_EQ(inks.size(), 256u);
    const int cyan[] = {255, 0, 0, 0}, black[] = {0, 0, 0, 255};
    for (int i = 0; i < 4; ++i) {
        EXPECT_NEAR(inks[std::size_t(4 * 8 + 1) * 4 + i], cyan[i], 6) << i;
        EXPECT_NEAR(inks[std::size_t(4 * 8 + 6) * 4 + i], black[i], 6) << i;
    }
    EXPECT_FALSE(decodeInks(kTurnedJpeg, sizeof(kTurnedJpeg), inks, width, height)) << "it has no inks";
}

TEST(ImageDecode, ReadsTiff) {
    BLImage image;
    ASSERT_TRUE(decodeImage(kTiff, sizeof(kTiff), image));
    EXPECT_EQ(image.width(), 3);
    EXPECT_EQ(image.height(), 2);
    EXPECT_EQ(image.format(), BL_FORMAT_PRGB32);
    EXPECT_EQ(pixelAt(image, 0, 0), 0xFFFF0000u);
    EXPECT_EQ(pixelAt(image, 1, 0), 0xFF00FF00u);
    EXPECT_EQ(pixelAt(image, 2, 1), 0xFF0000FFu);
}

TEST(ImageDecode, ReadsWebp) {
    BLImage image;
    if (!decodeImage(kWebp, sizeof(kWebp), image)) {
        GTEST_SKIP() << "this system has no WebP codec";
    }
    EXPECT_EQ(image.width(), 3);
    EXPECT_EQ(pixelAt(image, 0, 0), 0xFFFF0000u);
    EXPECT_EQ(pixelAt(image, 2, 1), 0xFF0000FFu);
}

TEST(ImageDecode, AColourProfileIsConvertedToSrgb) {
    BLImage image;
    ASSERT_TRUE(decodeImage(kSwappedPng, sizeof(kSwappedPng), image));
    const std::uint32_t pixel = pixelAt(image, 0, 0);
    EXPECT_LT(red(pixel), 24);
    EXPECT_GT(green(pixel), 230);
    const std::uint32_t half = pixelAt(image, 1, 0);
    EXPECT_NEAR(int(half >> 24), 128, 1) << "the transparency stays";
    EXPECT_NEAR(green(half), 128, 12) << "premultiplied";
}

#endif

TEST(ImageDecode, AJpegIsTurnedAsItsExifSays) {
    EXPECT_EQ(jpegOrientation(kTurnedJpeg, sizeof(kTurnedJpeg)), 6);
    BLImage image;
    ASSERT_TRUE(decodeImage(kTurnedJpeg, sizeof(kTurnedJpeg), image));
    ASSERT_EQ(image.width(), 8);
    ASSERT_EQ(image.height(), 16);
    // Orientation 6 is a quarter turn clockwise: the left half goes to the top.
    EXPECT_GT(red(pixelAt(image, 4, 2)), 150);
    EXPECT_GT(green(pixelAt(image, 4, 13)), 150);
}

TEST(ImageDecode, EveryOrientationComesUpright) {
    // Where the stored picture's first pixel goes, and where its second one does, for a 3x2 picture.
    const struct {
        int orientation, width, x0, y0, x1, y1;
    } cases[] = {{1, 3, 0, 0, 1, 0}, {2, 3, 2, 0, 1, 0}, {3, 3, 2, 1, 1, 1}, {4, 3, 0, 1, 1, 1},
                 {5, 2, 0, 0, 0, 1}, {6, 2, 1, 0, 1, 1}, {7, 2, 1, 2, 1, 1}, {8, 2, 0, 2, 0, 1}};
    const BLImage stored = numbered(3, 2);
    for (const auto& each : cases) {
        const BLImage upright = uprightImage(stored, each.orientation);
        EXPECT_EQ(upright.width(), each.width) << each.orientation;
        EXPECT_EQ(pixelAt(upright, each.x0, each.y0), 0xFF000000u) << each.orientation;
        EXPECT_EQ(pixelAt(upright, each.x1, each.y1), 0xFF000001u) << each.orientation;
    }
}

TEST(ImageDecode, WhatIsNoPictureIsRefusedWithAReason) {
    BLImage image;
    std::string error;
    EXPECT_FALSE(decodeImage(nullptr, 0, image, &error));
    EXPECT_FALSE(error.empty());
    error.clear();
    const std::string text = "just some words, not a picture at all";
    EXPECT_FALSE(decodeImage(text.data(), text.size(), image, &error));
    EXPECT_FALSE(error.empty());
    EXPECT_FALSE(decodeImage(kTurnedJpeg, 40, image)) << "cut short in its header";
    for (std::size_t size = 0; size < sizeof(kTurnedJpeg); ++size) {
        (void)jpegOrientation(kTurnedJpeg, size);
    }
}

// Blend2D's PNG writer needs a right zlib checksum: a strict reader loses the last rows of the picture without it.
TEST(ImageDecode, ReadsEveryRowOfWhatBlend2dWrites) {
    for (const int width : {1, 3, 40, 257}) {
        for (const int height : {1, 20, 21, 300}) {
            BLImage drawn(width, height, BL_FORMAT_PRGB32);
            BLImageData to;
            ASSERT_EQ(BL_SUCCESS, drawn.make_mutable(&to));
            uint32_t seed = 7;
            for (int y = 0; y < height; ++y) {
                auto* row = reinterpret_cast<uint32_t*>(static_cast<uint8_t*>(to.pixel_data) + y * to.stride);
                for (int x = 0; x < width; ++x) {
                    seed = seed * 1664525u + 1013904223u;
                    row[x] = 0xFF000000u | (seed >> 8);
                }
            }
            BLImageCodec codec;
            BLArray<uint8_t> png;
            ASSERT_EQ(BL_SUCCESS, codec.find_by_name("PNG"));
            ASSERT_EQ(BL_SUCCESS, drawn.write_to_data(png, codec));
            BLImage read;
            ASSERT_TRUE(decodeImage(png.data(), png.size(), read));
            EXPECT_TRUE(read.equals(drawn)) << width << " x " << height;
        }
    }
}

TEST(ImageDecode, WorksOnAnotherThread) {
    bool read = false;
    int width = 0;
    std::thread([&]() {
        BLImage image;
        read = decodeImage(kTurnedJpeg, sizeof(kTurnedJpeg), image);
        width = image.width();
    }).join();
    EXPECT_TRUE(read);
    EXPECT_EQ(width, 8);
}
