// Portable TextLayoutEngine tests (no Direct2D/DirectWrite types), built on every platform.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <vector>

#include "newui/text.h"
#include "newui/font.h"
#include "newui/fontmanager.h"

using newui::text::TextLayoutEngine;
using newui::text::TextPosition;
using newui::text::TextStorage;

TEST(TextLayoutEngine, WordWrapMakesTallerContentAndKeepsOneLineEntry) {
    TextStorage storage(u"alpha beta gamma delta epsilon zeta eta theta");
    const auto& fonts = newui::FontManager::listFonts();
    ASSERT_GT(fonts.size(), 0u);
    newui::Font font(fonts[0].name, 16.0f);
    ASSERT_NE(font.blFont(), nullptr);
    TextLayoutEngine wide, narrow;
    ASSERT_TRUE(wide.update(storage, font, 5000.0f, 200.0f, true));
    ASSERT_TRUE(narrow.update(storage, font, 80.0f, 200.0f, true));

    EXPECT_EQ(narrow.lineCount(), 1u);
    EXPECT_GT(narrow.contentHeight(), wide.contentHeight());
    EXPECT_LE(narrow.contentWidth(), 80.5f);

    // The end of the text sits on a lower row than the start.
    newui::Point start, end;
    float h = 0.0f;
    narrow.hitTestPosition(TextPosition(0), start, h);
    narrow.hitTestPosition(TextPosition(storage.text().size()), end, h);
    EXPECT_GT(end.y, start.y);
}


namespace {
    newui::Font testFont(float size = 16.0f) {
        const auto& fonts = newui::FontManager::listFonts();
        return newui::Font(fonts.empty() ? std::string() : fonts[0].name, size);
    }
    float xAt(TextLayoutEngine& e, std::size_t offset) {
        newui::Point p;
        float h = 0.0f;
        e.hitTestPosition(TextPosition(offset), p, h);
        return p.x;
    }
}

TEST(TextLayoutEngine, TabAdvancesToTheNextTabStop) {
    newui::Font font = testFont();
    TextLayoutEngine digits, tab;
    TextStorage d(u"0000"), t(u"\tA");
    ASSERT_TRUE(digits.update(d, font, 5000.0f, 200.0f, true, {}, {}, 4));
    ASSERT_TRUE(tab.update(t, font, 5000.0f, 200.0f, true, {}, {}, 4));
    // A tab at the start of a line reaches four digit widths.
    EXPECT_NEAR(xAt(tab, 1), xAt(digits, 4), 1.0f);
}

TEST(TextLayoutEngine, FontRunWithALargerSizeWidensTheText) {
    newui::Font font = testFont();
    TextStorage storage(u"abcdef");
    TextLayoutEngine plain, styled;
    ASSERT_TRUE(plain.update(storage, font, 5000.0f, 200.0f));
    newui::text::TextFontRun run;
    run.start = 0;
    run.length = 3;
    run.fontSize = 32.0f;
    ASSERT_TRUE(styled.update(storage, font, 5000.0f, 200.0f, true, { run }));
    EXPECT_GT(xAt(styled, 6), xAt(plain, 6) + 5.0f);
    EXPECT_GT(styled.lineHeight(0), plain.lineHeight(0));
}

TEST(TextLayoutEngine, HitTestPointFindsTheColumnUnderTheX) {
    newui::Font font = testFont();
    TextStorage storage(u"abcdef");
    TextLayoutEngine e;
    ASSERT_TRUE(e.update(storage, font, 5000.0f, 200.0f));
    const float x3 = xAt(e, 3);
    EXPECT_EQ(e.hitTestPoint(newui::Point(x3 + 0.5f, 4.0f)).offset(), 3u);
    EXPECT_EQ(e.hitTestPoint(newui::Point(-20.0f, 4.0f)).offset(), 0u);
    EXPECT_EQ(e.hitTestPoint(newui::Point(5000.0f, 4.0f)).offset(), 6u);
}

// "abc", three Hebrew letters (drawn right to left), "def": the letters' range is between the "c" and the "d".
TEST(TextLayoutEngine, RightToLeftTextInALeftToRightLineHasItsOwnRect) {
    newui::Font font = testFont();
    TextStorage storage(u"abc\u05D0\u05D1\u05D2def");
    TextLayoutEngine e;
    ASSERT_TRUE(e.update(storage, font, 5000.0f, 200.0f));
    EXPECT_NEAR(xAt(e, 3), xAt(e, 6), 0.05f) << "before the first letter is its right edge, the left of the d";
    EXPECT_GT(xAt(e, 4), xAt(e, 5));

    const std::vector<newui::Rect> latin = e.hitTestRange(newui::text::TextRange(0, 3));
    const std::vector<newui::Rect> hebrew = e.hitTestRange(newui::text::TextRange(3, 3));
    ASSERT_FALSE(latin.empty());
    ASSERT_FALSE(hebrew.empty());
    float left = hebrew[0].left(), right = hebrew[0].right();
    for (const newui::Rect& r : hebrew) {
        left = std::min(left, r.left());
        right = std::max(right, r.right());
    }
    EXPECT_NEAR(left, latin.back().right(), 0.05f);
    EXPECT_NEAR(right, xAt(e, 6), 0.05f);
    EXPECT_GT(right, left + 5.0f);
}

TEST(TextRenderer, DrawsAColorRunOverRightToLeftTextInItsColor) {
    newui::Font font = testFont(20.0f);
    TextStorage storage(u"abc\u05D0\u05D1\u05D2def");
    TextLayoutEngine e;
    ASSERT_TRUE(e.update(storage, font, 200.0f, 40.0f));
    newui::text::TextColorRun red;
    red.start = 3;
    red.length = 3;
    red.color = newui::Color(1.0f, 0.0f, 0.0f, 1.0f);
    BLImage image(200, 40, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.fill_all(BLRgba32(0xFFFFFFFFu));
    newui::text::TextRenderer renderer;
    renderer.render(ctx, 200, 40, e, newui::Color(0.0f, 0.0f, 0.0f, 1.0f), 0.0f, { red });
    ctx.end();
    BLImageData data{};
    ASSERT_EQ(image.get_data(&data), BL_SUCCESS);
    int redPixels = 0;
    for (int y = 0; y < 40; ++y) {
        const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
        for (int x = 0; x < 200; ++x) {
            const int r = (row[x] >> 16) & 0xFF, g = (row[x] >> 8) & 0xFF, b = row[x] & 0xFF;
            if (r > 180 && g < 100 && b < 100) { ++redPixels; }
        }
    }
    EXPECT_GT(redPixels, 10);
}

TEST(TextRenderer, DrawsSomePixelsIntoTheContext) {
    newui::Font font = testFont(20.0f);
    BLImage image(120, 40, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.clear_all();
    newui::text::TextRenderer renderer;
    renderer.render(ctx, 120, 40, std::u16string(u"Hello"), font, newui::Color(1.0f, 1.0f, 1.0f, 1.0f));
    ctx.end();
    BLImageData data{};
    ASSERT_EQ(image.get_data(&data), BL_SUCCESS);
    bool any = false;
    for (int y = 0; y < 40 && !any; ++y) {
        const std::uint32_t* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
        for (int x = 0; x < 120; ++x) { if (row[x] != 0) { any = true; break; } }
    }
    EXPECT_TRUE(any);
}

TEST(TextLayoutEngine, CollapsedFoldJoinsLinesAndShowsAPlaceholder) {
    newui::Font font = testFont();
    TextStorage storage(u"ab\ncd\nef");
    newui::text::TextFold fold;
    fold.start = 1;
    fold.length = 6;   // "b\ncd\ne"
    fold.placeholder = u"...";
    fold.collapsed = true;
    TextLayoutEngine open, closed;
    ASSERT_TRUE(open.update(storage, font, 5000.0f, 200.0f));
    ASSERT_TRUE(closed.update(storage, font, 5000.0f, 200.0f, true, {}, { fold }));

    EXPECT_EQ(open.lineCount(), 3u);
    EXPECT_EQ(closed.lineCount(), 1u);
    EXPECT_EQ(closed.lineLength(0), 8u);   // the hidden text counts

    const auto rects = closed.placeholderRects(0.0f, 100.0f);
    ASSERT_EQ(rects.size(), 1u);
    std::size_t foldStart = 99;
    const newui::Rect& r = rects[0];
    EXPECT_TRUE(closed.foldAtPoint(newui::Point(r.left() + r.width() * 0.5f, r.top() + r.height() * 0.5f), foldStart));
    EXPECT_EQ(foldStart, 1u);
    EXPECT_FALSE(closed.foldAtPoint(newui::Point(r.left() - 5.0f, r.top() + 1.0f), foldStart));

    // The text after the fold sits to the right of the placeholder; a position inside it maps to the fold's start.
    EXPECT_GT(xAt(closed, 7), xAt(closed, 1));
    EXPECT_NEAR(xAt(closed, 3), xAt(closed, 1), 0.01f);
}

TEST(TextLayoutEngine, LineLengthExcludesTheLineBreak) {
    newui::Font font = testFont();
    TextStorage storage(u"ab\r\ncd");
    TextLayoutEngine e;
    ASSERT_TRUE(e.update(storage, font, 5000.0f, 200.0f));
    ASSERT_EQ(e.lineCount(), 2u);
    EXPECT_EQ(e.lineLength(0), 2u);
    EXPECT_EQ(e.lineStart(1), 4u);
}

TEST(TextRenderer, DrawsInTheGivenColourAndColourRunsOverrideIt) {
    newui::Font font = testFont(20.0f);
    auto redAndBlue = [&](std::vector<newui::text::TextColorRun> runs) {
        BLImage image(160, 40, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        newui::text::TextRenderer renderer;
        renderer.render(ctx, 160, 40, std::u16string(u"WWWW WWWW"), font, newui::Color(1.0f, 0.0f, 0.0f, 1.0f), 0.0f, true, runs);
        ctx.end();
        BLImageData data{};
        image.get_data(&data);
        std::pair<int, int> counts{ 0, 0 };
        for (int y = 0; y < 40; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < 160; ++x) {
                const std::uint32_t r = (row[x] >> 16) & 0xFF, b = row[x] & 0xFF;
                counts.first += (r > 100 && b < 40) ? 1 : 0;
                counts.second += (b > 100 && r < 40) ? 1 : 0;
            }
        }
        return counts;
    };
    auto plain = redAndBlue({});
    EXPECT_GT(plain.first, 20);
    EXPECT_EQ(plain.second, 0);
    auto mixed = redAndBlue({ newui::text::TextColorRun{ 0, 4, newui::Color(0.0f, 0.0f, 1.0f, 1.0f) } });
    EXPECT_GT(mixed.second, 20);
    EXPECT_GT(mixed.first, 20);
}
