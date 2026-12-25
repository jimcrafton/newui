// Portable TextLayoutEngine tests (no Direct2D/DirectWrite types), built on every platform.
#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <random>
#include <string>
#include <vector>

#include "newui/text.h"
#include "newui/font.h"
#include "newui/fontmanager.h"

using newui::text::TextFold;
using newui::text::TextFontRun;
using newui::text::TextInlay;
using newui::text::TextLayoutEngine;
using newui::text::TextPosition;
using newui::text::TextRange;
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

// ---- What an update() keeps. ----

namespace {
    TextFontRun boldRun(std::size_t start, std::size_t length) {
        TextFontRun run;
        run.start = start;
        run.length = length;
        run.bold = true;
        return run;
    }

    // Everything a line is laid out from, and where it ended up, against a from-scratch layout of the same input.
    void expectSameAsFresh(const TextLayoutEngine& engine, const TextStorage& storage, const newui::Font& font,
            const std::vector<TextFontRun>& runs, const std::vector<TextFold>& folds = {}, const std::vector<TextInlay>& inlays = {}) {
        TextLayoutEngine fresh;
        ASSERT_TRUE(fresh.update(storage, font, 500.0f, 200.0f, false, runs, folds, 4, inlays));
        ASSERT_EQ(engine.lineCount(), fresh.lineCount());
        for (std::size_t i = 0; i < fresh.lineCount(); ++i) {
            SCOPED_TRACE("line " + std::to_string(i));
            const TextLayoutEngine::LineContent a = engine.lineContent(i);
            const TextLayoutEngine::LineContent b = fresh.lineContent(i);
            EXPECT_EQ(engine.lineStart(i), fresh.lineStart(i));
            EXPECT_EQ(engine.lineLength(i), fresh.lineLength(i));
            EXPECT_EQ(engine.lineNumber(i), fresh.lineNumber(i));
            EXPECT_TRUE(a.text == b.text);
            EXPECT_TRUE(a.fontRuns == b.fontRuns);
            ASSERT_EQ(a.segments.size(), b.segments.size());
            for (std::size_t k = 0; k < a.segments.size(); ++k) {
                EXPECT_EQ(a.segments[k].textStart, b.segments[k].textStart);
                EXPECT_EQ(a.segments[k].layoutStart, b.segments[k].layoutStart);
                EXPECT_EQ(a.segments[k].length, b.segments[k].length);
            }
            EXPECT_FLOAT_EQ(engine.lineTop(i), fresh.lineTop(i));
            EXPECT_FLOAT_EQ(engine.lineHeight(i), fresh.lineHeight(i));
        }
        EXPECT_FLOAT_EQ(engine.contentWidth(), fresh.contentWidth());
        EXPECT_FLOAT_EQ(engine.contentHeight(), fresh.contentHeight());
    }

    std::vector<std::size_t> layoutIds(const TextLayoutEngine& engine) {
        std::vector<std::size_t> ids;
        for (std::size_t i = 0; i < engine.lineCount(); ++i) {
            ids.push_back(engine.lineContent(i).layoutId);
        }
        return ids;
    }

    // The lines whose layout is another one than in before (same line count).
    std::vector<std::size_t> relaidLines(const TextLayoutEngine& engine, const std::vector<std::size_t>& before) {
        const std::vector<std::size_t> now = layoutIds(engine);
        std::vector<std::size_t> lines;
        for (std::size_t i = 0; i < now.size(); ++i) {
            if (i >= before.size() || now[i] != before[i]) {
                lines.push_back(i);
            }
        }
        return lines;
    }

    // Ten lines of nine characters and a break: line n starts at 10 * n.
    std::u16string tenLines() {
        std::u16string text;
        for (int i = 0; i < 10; ++i) {
            text += u"abc defgh";
            text += i < 9 ? u"\n" : u"";
        }
        return text;
    }
}

TEST(TextLayoutEngine, AFontRunChangeRelaysOnlyItsLines) {
    TextLayoutEngine engine;
    newui::Font font = testFont();
    TextStorage storage(tenLines());
    std::vector<TextFontRun> runs = { boldRun(10, 3), boldRun(50, 3), boldRun(84, 5) };
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(engine.fullLayouts(), 1u);

    // One line.
    std::vector<std::size_t> before = layoutIds(engine);
    runs[1].italic = true;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(relaidLines(engine, before), (std::vector<std::size_t>{ 5 }));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 1u);
    expectSameAsFresh(engine, storage, font, runs);

    // Two distant ones, one of them taller now.
    before = layoutIds(engine);
    runs[0].fontSize = 40.0f;
    runs[2].length = 2;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(relaidLines(engine, before), (std::vector<std::size_t>{ 1, 8 }));
    expectSameAsFresh(engine, storage, font, runs);

    // A run added, over a line break, and one taken away.
    before = layoutIds(engine);
    runs.erase(runs.begin());
    runs.push_back(boldRun(25, 10));
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(relaidLines(engine, before), (std::vector<std::size_t>{ 1, 2, 3 }));
    expectSameAsFresh(engine, storage, font, runs);
    EXPECT_EQ(engine.fullLayouts(), 1u);
}

TEST(TextLayoutEngine, TheSameLookFromOtherFontRunsRelaysNothing) {
    TextLayoutEngine engine;
    newui::Font font = testFont();
    TextStorage storage(tenLines());
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, { boldRun(30, 9), boldRun(40, 9) }));
    const std::vector<std::size_t> before = layoutIds(engine);
    // One run over both lines and the break between them.
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, { boldRun(30, 19) }));
    EXPECT_TRUE(relaidLines(engine, before).empty());
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 0u);
    EXPECT_EQ(engine.fullLayouts(), 1u);
}

TEST(TextLayoutEngine, AnEditAndAFontRunChangeElsewhereKeepTheOtherLines) {
    TextLayoutEngine engine;
    newui::Font font = testFont();
    TextStorage storage(tenLines());
    std::vector<TextFontRun> runs = { boldRun(0, 3), boldRun(40, 3), boldRun(80, 3), boldRun(94, 5) };
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));

    // A letter in line 4; the runs after it move along, and those in lines 0 and 8 change.
    std::vector<std::size_t> before = layoutIds(engine);
    storage.insert(45, u"x");
    runs = { boldRun(0, 2), boldRun(40, 3), boldRun(83, 3), boldRun(95, 5) };
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(relaidLines(engine, before), (std::vector<std::size_t>{ 0, 4, 8 }));
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 3u);
    EXPECT_EQ(engine.fullLayouts(), 1u);
    expectSameAsFresh(engine, storage, font, runs);

    // Enter in line 4, and line 7 loses its bold: the lines after the edit move down one.
    before = layoutIds(engine);
    storage.insert(43, u"\n");
    runs = { boldRun(0, 2), boldRun(40, 3), boldRun(96, 5) };
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(engine.fullLayouts(), 1u);
    const std::vector<std::size_t> after = layoutIds(engine);
    ASSERT_EQ(after.size(), before.size() + 1);
    EXPECT_EQ(std::vector<std::size_t>(after.begin(), after.begin() + 4), std::vector<std::size_t>(before.begin(), before.begin() + 4));
    EXPECT_EQ(std::vector<std::size_t>(after.begin() + 6, after.begin() + 9), std::vector<std::size_t>(before.begin() + 5, before.begin() + 8));
    EXPECT_NE(after[9], before[8]);
    EXPECT_EQ(after[10], before[9]);
    expectSameAsFresh(engine, storage, font, runs);
}

TEST(TextLayoutEngine, AFontRunOverAFoldStylesTheTextAroundItsPlaceholder) {
    TextLayoutEngine engine;
    newui::Font font = testFont();
    TextStorage storage(tenLines());
    const std::vector<TextFold> folds = { { 34, 20, u"...", true } };   // lines 3 to 5 are one
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, {}, folds));
    ASSERT_EQ(engine.lineCount(), 8u);

    // From before the fold to past it.
    std::vector<std::size_t> before = layoutIds(engine);
    std::vector<TextFontRun> runs = { boldRun(32, 25) };
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs, folds));
    EXPECT_EQ(relaidLines(engine, before), (std::vector<std::size_t>{ 3 }));
    EXPECT_EQ(engine.lineContent(3).fontRuns, (std::vector<TextFontRun>{ boldRun(2, 2), boldRun(7, 3) }));
    expectSameAsFresh(engine, storage, font, runs, folds);

    // Only in the hidden text: nothing to see.
    before = layoutIds(engine);
    runs.push_back(boldRun(40, 5));
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs, folds));
    EXPECT_TRUE(relaidLines(engine, before).empty());
    EXPECT_EQ(engine.fullLayouts(), 1u);

    // Another fold is a full layout.
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs, {}));
    EXPECT_EQ(engine.fullLayouts(), 2u);
    expectSameAsFresh(engine, storage, font, runs);
}

TEST(TextLayoutEngine, FontRunsChangingOnMostLinesAreAFullLayout) {
    TextLayoutEngine engine;
    newui::Font font = testFont();
    TextStorage storage(tenLines());
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false));

    std::vector<TextFontRun> runs;
    for (std::size_t line = 0; line < 5; ++line) {
        runs.push_back(boldRun(line * 10, 3));
    }
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(engine.fullLayouts(), 1u) << "half of them is not most";
    expectSameAsFresh(engine, storage, font, runs);

    for (std::size_t line = 0; line < 10; ++line) {
        runs.push_back(boldRun(line * 10 + 4, 2));
    }
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(engine.fullLayouts(), 2u);
    expectSameAsFresh(engine, storage, font, runs);

    // With an edit too.
    runs.clear();
    storage.insert(5, u"x");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs));
    EXPECT_EQ(engine.fullLayouts(), 3u);
    expectSameAsFresh(engine, storage, font, runs);
}

TEST(TextLayoutEngine, RandomEditsAndFontRunsMatchAFreshLayout) {
    std::mt19937 random(20261225);
    const auto pick = [&](std::size_t below) { return static_cast<std::size_t>(random() % below); };
    const auto randomRun = [&](std::size_t size) {
        TextFontRun run = boldRun(pick(size + 1), pick(4) == 0 ? pick(60) : pick(9));
        run.bold = pick(2) == 0;
        run.italic = pick(2) == 0;
        run.underline = pick(4) == 0;
        run.fontSize = pick(4) == 0 ? 20.0f : 0.0f;
        return run;
    };
    const std::u16string inserts[] = { u"x", u"a", u"\n", u"\r", u"\r\n", u"one\ntwo\n", u"", u"abc defgh" };

    newui::Font font = testFont();
    TextStorage storage(tenLines() + u"\n" + tenLines() + u"\r\n" + tenLines());
    std::vector<TextFontRun> runs;
    for (int i = 0; i < 20; ++i) {
        runs.push_back(randomRun(storage.length()));
    }
    std::vector<TextFold> folds = { { 150, 25, u"...", true } };
    std::vector<TextInlay> inlays = { { 42, u"hint", newui::Color(), newui::Color() } };
    TextLayoutEngine engine;
    std::size_t updates = 0;
    for (int round = 0; round < 300; ++round) {
        SCOPED_TRACE("round " + std::to_string(round));
        const std::size_t what = pick(4);
        if (what != 0) {   // an edit: what follows it moves along, as a TextController does it
            const std::size_t at = pick(storage.length() + 1);
            const std::size_t left = storage.length() - at;
            const std::size_t removed = pick(3) == 0 ? pick((left < 12 ? left : 12) + 1) : 0;
            const std::u16string& inserted = inserts[pick(8)];
            storage.replace(TextRange(at, removed), inserted);
            const auto moved = [&](std::size_t p) {
                return p < at ? p : p >= at + removed ? p - removed + inserted.size() : at + inserted.size();
            };
            for (TextFontRun& run : runs) {
                const std::size_t end = moved(run.start + run.length);
                run.start = moved(run.start);
                run.length = end - run.start;
            }
            for (TextFold& fold : folds) {
                const std::size_t end = moved(fold.end());
                fold.start = moved(fold.start);
                fold.length = end - fold.start;
            }
            for (TextInlay& inlay : inlays) {
                inlay.offset = moved(inlay.offset);
            }
        }
        if (what != 1) {   // a few runs change
            for (std::size_t n = pick(3) + 1; n > 0; --n) {
                runs[pick(runs.size())] = randomRun(storage.length());
            }
        }
        ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, false, runs, folds, 4, inlays));
        ++updates;
        expectSameAsFresh(engine, storage, font, runs, folds, inlays);
        if (::testing::Test::HasFailure()) {
            return;
        }
    }
#ifdef _WIN32
    // Elsewhere a fold or inlay after an edit is a full layout.
    EXPECT_LT(engine.fullLayouts(), updates / 4);
#endif
}
