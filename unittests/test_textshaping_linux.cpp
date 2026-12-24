// The Linux text engine beyond Latin: shaping, fallback fonts, grapheme clusters, line breaking and bidirectional text
// (src/linux/textshaping_linux.h, text_linux.cpp). The fonts are the machine's: a test whose script none covers skips.
#include <gtest/gtest.h>

#include "../src/linux/textshaping_linux.h"
#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/text.h"

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

using namespace newui;
using namespace newui::text;

namespace {

    Font uiFont(float size = 20.0f) { return Font(FontManager::uiFont().name(), size); }

    bool haveFontFor(char32_t c) { return detail::fallbackFont(c, uiFont().name(), 20.0f, false, false).font != nullptr; }

    float xAt(const TextLayoutEngine& e, std::size_t offset) {
        Point p;
        float h = 0.0f;
        e.hitTestPosition(TextPosition(offset), p, h);
        return p.x;
    }
    float yAt(const TextLayoutEngine& e, std::size_t offset) {
        Point p;
        float h = 0.0f;
        e.hitTestPosition(TextPosition(offset), p, h);
        return p.y;
    }

    void layOut(TextLayoutEngine& e, const std::u16string& text, float width = 5000.0f) {
        TextStorage storage(text);
        ASSERT_TRUE(e.update(storage, uiFont(), width, 400.0f, true));
    }

    constexpr char16_t kHebrew[] = u"\u05E9\u05DC\u05D5\u05DD";   // shalom

}

TEST(TextShapingLinux, MissingCharactersComeFromAnotherFont) {
    const Font font = uiFont();
    ASSERT_NE(font.blFont(), nullptr);
    EXPECT_TRUE(detail::fontCovers(*font.blFont(), u"a", 0, 1));
    EXPECT_FALSE(detail::fontCovers(*font.blFont(), u"\u05E9", 0, 1));
    if (!haveFontFor(0x5E9)) { GTEST_SKIP() << "no font with Hebrew"; }
    const detail::FallbackFont other = detail::fallbackFont(0x5E9, font.name(), 20.0f, false, false);
    EXPECT_TRUE(detail::fontCovers(*other.font, u"\u05E9", 0, 1));
    EXPECT_FLOAT_EQ(other.font->size(), 20.0f);
    EXPECT_EQ(detail::fallbackFont(0x5E9, font.name(), 20.0f, false, false).font, other.font);   // kept
    // A private use character nobody has: the text's own font draws its box.
    EXPECT_EQ(detail::fallbackFont(0x10FFFD, font.name(), 20.0f, false, false).font, nullptr);
}

TEST(TextShapingLinux, ArabicLettersJoin) {
    if (!haveFontFor(0x628)) { GTEST_SKIP() << "no font with Arabic"; }
    const BLFont& font = *detail::fallbackFont(0x628, "", 20.0f, false, false).font;
    const std::uint32_t arab = detail::scriptRuns(u"\u0628").front().script;
    std::vector<detail::ShapedGlyph> one, three;
    detail::shapeText(font, u"\u0628", 0, 1, true, arab, one);
    detail::shapeText(font, u"\u0628\u0628\u0628", 0, 3, true, arab, three);
    ASSERT_FALSE(one.empty());
    ASSERT_FALSE(three.empty());
    // A letter is one glyph or several: some fonts draw the dot on its own. Joined, it isn't drawn as it is alone.
    const auto glyphsOf = [](const std::vector<detail::ShapedGlyph>& glyphs, std::size_t letter) {
        std::vector<std::uint32_t> ids;
        for (const auto& glyph : glyphs) {
            if (glyph.cluster == letter) { ids.push_back(glyph.id); }
        }
        return ids;
    };
    const std::vector<std::uint32_t> alone = glyphsOf(one, 0);
    for (std::size_t letter = 0; letter < 3; ++letter) {
        const std::vector<std::uint32_t> joined = glyphsOf(three, letter);
        EXPECT_FALSE(joined.empty()) << letter;
        EXPECT_EQ(std::count(joined.begin(), joined.end(), 0u), 0) << letter;
        EXPECT_NE(joined, alone) << letter;
    }
    // Left to right on the page: the last letter comes first.
    EXPECT_EQ(three.front().cluster, 2u);
    EXPECT_EQ(three.back().cluster, 0u);
}

TEST(TextShapingLinux, GraphemeClustersAreOneCaretStop) {
    std::vector<std::uint8_t> stops;
    detail::graphemeStops(u"e\u0301x\U0001F468\u200D\U0001F469y", stops);   // e + acute, x, man + joiner + woman, y
    EXPECT_EQ(stops, (std::vector<std::uint8_t>{ 1, 0, 1, 1, 0, 0, 0, 0, 1, 1 }));

    TextLayoutEngine e;
    layOut(e, u"e\u0301x");
    EXPECT_FLOAT_EQ(xAt(e, 1), xAt(e, 2));   // the accent adds no width
    EXPECT_GT(xAt(e, 3), xAt(e, 2));
    for (float x = 0.0f; x < xAt(e, 3) + 5.0f; x += 0.5f) {
        EXPECT_NE(e.hitTestPoint(Point(x, 4.0f)).offset(), 1u) << x;
    }
}

TEST(TextShapingLinux, RightToLeftTextRunsLeftwards) {
    TextLayoutEngine e;
    layOut(e, kHebrew);
    for (std::size_t i = 0; i < 4; ++i) { EXPECT_GT(xAt(e, i), xAt(e, i + 1)) << i; }
    EXPECT_NEAR(xAt(e, 0), e.contentWidth(), 0.01f);
    EXPECT_NEAR(xAt(e, 4), 0.0f, 0.01f);
    for (std::size_t i = 0; i <= 4; ++i) { EXPECT_EQ(e.hitTestPoint(Point(xAt(e, i), 4.0f)).offset(), i); }
    EXPECT_EQ(e.hitTestPoint(Point(-50.0f, 4.0f)).offset(), 4u);
    EXPECT_EQ(e.hitTestPoint(Point(5000.0f, 4.0f)).offset(), 0u);
}

TEST(TextShapingLinux, MixedDirectionsGiveSeveralRangeRects) {
    const std::u16string text = std::u16string(u"abc ") + kHebrew + u" def";
    TextLayoutEngine e;
    layOut(e, text);
    EXPECT_EQ(e.hitTestRange(TextRange(0, text.size())).size(), 1u);   // everything touches
    // "c", the space and the first two Hebrew letters: those stand at the right end of the Hebrew.
    const auto rects = e.hitTestRange(TextRange(2, 4));
    ASSERT_EQ(rects.size(), 2u);
    EXPECT_GT(rects[1].left(), rects[0].left() + rects[0].width() + 1.0f);
    EXPECT_NEAR(rects[1].left() + rects[1].width(), xAt(e, 8), 0.01f);   // where " def" begins
    EXPECT_LT(xAt(e, 8), xAt(e, 9));
    EXPECT_LT(xAt(e, 9), xAt(e, 12));
}

TEST(TextShapingLinux, NumbersInRightToLeftTextKeepTheirOrder) {
    TextLayoutEngine e;
    layOut(e, std::u16string(kHebrew) + u" 123");
    // The number is left of the word, and its digits run left to right.
    EXPECT_LT(xAt(e, 6), xAt(e, 3));
    EXPECT_LT(xAt(e, 6), xAt(e, 7));
}

TEST(TextShapingLinux, WrappedRightToLeftRowsFitAndCoverTheText) {
    std::u16string text;
    for (int i = 0; i < 12; ++i) { text += std::u16string(kHebrew) + u" "; }
    TextLayoutEngine e;
    layOut(e, text, 120.0f);
    EXPECT_LE(e.contentWidth(), 120.0f);
    EXPECT_GT(yAt(e, text.size() - 1), yAt(e, 0));
    for (std::size_t i = 0; i < 4; ++i) { EXPECT_GT(xAt(e, i), xAt(e, i + 1)); }
    // Every row begins with a word, and its first letter stands at the row's right edge.
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (yAt(e, i) > yAt(e, i - 1)) { EXPECT_EQ(i % 5, 0u) << i; }
    }
}

TEST(TextShapingLinux, LinesBreakWhereUnicodeAllows) {
    std::vector<std::uint8_t> breaks;
    detail::lineBreaks(u"a b-c", breaks);
    EXPECT_EQ(breaks, (std::vector<std::uint8_t>{ 0, 0, 1, 0, 1, 1 }));
    detail::lineBreaks(u"\u65E5\u672C\u8A9E\u3002\u6587", breaks);   // between ideographs, not before the full stop
    EXPECT_EQ(breaks, (std::vector<std::uint8_t>{ 0, 1, 1, 0, 1, 1 }));

    // No spaces, yet it wraps at the row's width; no row begins with the full stop.
    std::u16string text;
    for (int i = 0; i < 10; ++i) { text += u"\u65E5\u672C\u8A9E\u3002"; }
    TextLayoutEngine e;
    layOut(e, text, 130.0f);
    EXPECT_LE(e.contentWidth(), 130.0f);
    for (std::size_t i = 1; i < text.size(); ++i) {
        if (yAt(e, i) > yAt(e, i - 1)) { EXPECT_NE(text[i], u'\u3002') << i; }
    }
}

TEST(TextShapingLinux, WordWiderThanTheRowBreaksBetweenCharacters) {
    std::u16string text;
    for (int i = 0; i < 20; ++i) { text += u"e\u0301"; }
    TextLayoutEngine e;
    layOut(e, text, 40.0f);
    EXPECT_LE(e.contentWidth(), 40.0f);
    EXPECT_GT(yAt(e, text.size()), yAt(e, 0));
    for (std::size_t i = 1; i < text.size(); i += 2) { EXPECT_FLOAT_EQ(yAt(e, i), yAt(e, i - 1)) << i; }   // accents stay
    layOut(e, text, 1.0f);   // narrower than a character: one each, and it ends
    EXPECT_GT(yAt(e, text.size()), yAt(e, text.size() - 2) - 0.5f);
}

TEST(TextShapingLinux, EditingARightToLeftLineMatchesAFreshLayout) {
    TextStorage storage(std::u16string(u"one\n") + kHebrew + u" two\nthree");
    TextLayoutEngine edited, fresh;
    ASSERT_TRUE(edited.update(storage, uiFont(), 500.0f, 400.0f));
    storage.insert(6, u"\u05D0x");
    ASSERT_TRUE(edited.update(storage, uiFont(), 500.0f, 400.0f));
    EXPECT_LT(edited.layoutsBuiltLastUpdate(), 3u);
    ASSERT_TRUE(fresh.update(storage, uiFont(), 500.0f, 400.0f));
    for (std::size_t i = 0; i <= storage.length(); ++i) {
        EXPECT_FLOAT_EQ(xAt(edited, i), xAt(fresh, i)) << i;
        EXPECT_FLOAT_EQ(yAt(edited, i), yAt(fresh, i)) << i;
    }
}

namespace {

    // Pixels of each colour, and the mean x of each.
    struct Ink { int red = 0, blue = 0; double redX = 0, blueX = 0; };
    Ink inkOf(const std::u16string& text, const std::vector<TextColorRun>& runs) {
        BLImage image(300, 50, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        TextRenderer renderer;
        renderer.render(ctx, 300, 50, text, uiFont(28.0f), Color(1.0f, 0.0f, 0.0f, 1.0f), 0.0f, true, runs);
        ctx.end();
        BLImageData data{};
        image.get_data(&data);
        Ink ink;
        for (int y = 0; y < 50; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < 300; ++x) {
                if (((row[x] >> 16) & 0xFF) > 100) { ++ink.red; ink.redX += x; }
                if ((row[x] & 0xFF) > 100) { ++ink.blue; ink.blueX += x; }
            }
        }
        if (ink.red > 0) { ink.redX /= ink.red; }
        if (ink.blue > 0) { ink.blueX /= ink.blue; }
        return ink;
    }

}

TEST(TextShapingLinux, ColourRunsFollowRightToLeftText) {
    // The first two letters of a Hebrew word are the right half of it.
    const Ink ink = inkOf(kHebrew, { TextColorRun{ 0, 2, Color(0.0f, 0.0f, 1.0f, 1.0f) } });
    EXPECT_GT(ink.red, 20);
    EXPECT_GT(ink.blue, 20);
    EXPECT_GT(ink.blueX, ink.redX);
    // Runs of the text's own colour change nothing.
    const Ink whole = inkOf(kHebrew, {}), split = inkOf(kHebrew, { TextColorRun{ 1, 1, Color(1.0f, 0.0f, 0.0f, 1.0f) } });
    EXPECT_EQ(whole.red, split.red);
}

TEST(TextShapingLinux, Sample) {
    const char* dir = std::getenv("NEWUI_GALLERY_DIR");
    if (dir == nullptr) { GTEST_SKIP() << "set NEWUI_GALLERY_DIR to write text_sample.png"; }
    const std::u16string text =
        u"Latin: office affluent fjord, AVATAR To We\tTab\n"
        u"Accents: e\u0301 a\u0308 n\u0303 o\u0302\u0323 \u1EC7\n"
        u"Hebrew: \u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD 123 (abc) end\n"
        u"\u05E9\u05DC\u05D5\u05DD \u05E2\u05D5\u05DC\u05DD, newui 2.0!\n"
        u"Arabic: \u0627\u0644\u0633\u0644\u0627\u0645 \u0639\u0644\u064A\u0643\u0645 \u0645\u0631\u062D\u0628\u0627\n"
        u"\u0627\u0644\u0644\u063A\u0629 \u0627\u0644\u0639\u0631\u0628\u064A\u0629 \u062C\u0645\u064A\u0644\u0629 \u0648\u0647\u0630\u0627 \u0633\u0637\u0631 \u0637\u0648\u064A\u0644 \u064A\u0644\u062A\u0641 \u0625\u0644\u0649 \u0633\u0637\u0631 \u062B\u0627\u0646\n"
        u"Greek \u0395\u03BB\u03BB\u03B7\u03BD\u03B9\u03BA\u03AC, Cyrillic \u0420\u0443\u0441\u0441\u043A\u0438\u0439, arrows \u2190 \u2192, maths \u2211 \u221E\n"
        u"Missing: \u65E5\u672C\u8A9E \U0001F600";
    BLImage image(460, 380, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.fill_all(BLRgba32(0xFFFFFFFF));
    TextStorage storage(text);
    TextLayoutEngine e;
    e.update(storage, uiFont(22.0f), 440.0f, 380.0f, true);
    const std::size_t from = text.find(u"Hebrew") + 5;
    for (const Rect& r : e.hitTestRange(TextRange(from, 7))) {
        ctx.fill_rect(BLRect(r.left(), r.top(), r.width(), r.height()), BLRgba32(0xFFB0D0FF));
    }
    TextRenderer renderer;
    renderer.render(ctx, 460, 380, e, Color(0.0f, 0.0f, 0.0f, 1.0f), 0.0f,
        { TextColorRun{ text.find(u"\u0639\u0644\u064A"), 3, Color(0.8f, 0.0f, 0.0f, 1.0f) } });
    ctx.end();
    image.write_to_file((std::string(dir) + "/text_sample.png").c_str());
}

// ---- Colour emoji (src/linux/colorglyphs_linux.cpp). The machine's emoji font: without one these skip. ----

TEST(TextShapingLinux, EmojiPresentation) {
    const auto wants = [](const std::u16string& s) { return detail::wantsEmoji(s, 0, s.size()); };
    EXPECT_TRUE(wants(u"\U0001F600"));                       // grinning face: an emoji by default
    EXPECT_TRUE(wants(u"\U0001F44D\U0001F3FD"));             // thumbs up, skin tone
    EXPECT_TRUE(wants(u"\U0001F468\u200D\U0001F469\u200D\U0001F467"));   // family (ZWJ)
    EXPECT_TRUE(wants(u"\U0001F1EC\U0001F1E7"));             // flag: regional indicators
    EXPECT_TRUE(wants(u"\u2764\uFE0F"));                     // heart, asked for as emoji
    EXPECT_TRUE(wants(u"1\uFE0F\u20E3"));                    // keycap
    EXPECT_TRUE(wants(u"\u2B50"));                           // star: an emoji by default
    EXPECT_FALSE(wants(u"\u2764"));                          // heart: text by default
    EXPECT_FALSE(wants(u"\U0001F600\uFE0E"));                // asked for as text
    EXPECT_FALSE(wants(u"A"));
    EXPECT_FALSE(wants(u"\u263A"));                          // white smiling face: text by default
}

namespace {

    // The image text comes out as, in black on white.
    BLImage drawn(const std::u16string& text, float size, int w, int h, double scale = 1.0) {
        BLImage image(w, h, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.fill_all(BLRgba32(0xFFFFFFFF));
        ctx.scale(scale);
        TextStorage storage(text);
        TextLayoutEngine e;
        e.update(storage, uiFont(size), float(w / scale), float(h / scale), true);
        TextRenderer renderer;
        renderer.render(ctx, int(w / scale), int(h / scale), e, Color(0.0f, 0.0f, 0.0f, 1.0f), 0.0f, {});
        ctx.end();
        return image;
    }

    // Pixels that are neither white, black nor a grey between: colour.
    int colourful(const BLImage& image) {
        BLImageData data{};
        image.get_data(&data);
        int count = 0;
        for (int y = 0; y < data.size.h; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < data.size.w; ++x) {
                const int r = (row[x] >> 16) & 0xFF, g = (row[x] >> 8) & 0xFF, b = row[x] & 0xFF;
                count += std::max({ r, g, b }) - std::min({ r, g, b }) > 60;
            }
        }
        return count;
    }

}

TEST(TextShapingLinux, EmojiComeInColour) {
    if (detail::emojiFont(20.0f) == nullptr) { GTEST_SKIP() << "no colour emoji font"; }
    EXPECT_TRUE(detail::isColorFont(*detail::emojiFont(20.0f)));
    EXPECT_FALSE(detail::isColorFont(*detail::fallbackFont(U'A', uiFont().name(), 20.0f, false, false).font));
    EXPECT_GT(colourful(drawn(u"\U0001F600", 24.0f, 60, 40)), 50);
    EXPECT_GT(colourful(drawn(u"\u2764\uFE0F", 24.0f, 60, 40)), 50);
    EXPECT_EQ(colourful(drawn(u"Abc", 24.0f, 60, 40)), 0);
    // Twice the pixels at twice the scale, drawn at the device's size rather than enlarged.
    const int once = colourful(drawn(u"\U0001F600", 24.0f, 60, 40));
    const int twice = colourful(drawn(u"\U0001F600", 24.0f, 120, 80, 2.0));
    EXPECT_GT(twice, once * 3);
    EXPECT_LT(twice, once * 5);
}

TEST(TextShapingLinux, EmojiClustersAreOneCaretStop) {
    if (detail::emojiFont(20.0f) == nullptr) { GTEST_SKIP() << "no colour emoji font"; }
    const std::u16string family = u"a\U0001F468\u200D\U0001F469\u200D\U0001F467b";
    TextLayoutEngine e;
    layOut(e, family);
    const std::size_t b = family.size() - 1;
    // One glyph wide, as wide as a single face.
    TextLayoutEngine single;
    layOut(single, u"a\U0001F600b");
    EXPECT_NEAR(xAt(e, b) - xAt(e, 1), xAt(single, 3) - xAt(single, 1), 1.0f);
}

TEST(TextShapingLinux, EmojiSample) {
    const char* dir = std::getenv("NEWUI_GALLERY_DIR");
    if (dir == nullptr) { GTEST_SKIP() << "set NEWUI_GALLERY_DIR to write emoji_sample.png"; }
    const std::u16string text =
        u"Faces \U0001F600\U0001F602\U0001F60D\U0001F914\U0001F631 hands \U0001F44D\U0001F44D\U0001F3FD\U0001F44B\U0001F3FF\n"
        u"Family \U0001F468\u200D\U0001F469\u200D\U0001F467 flags \U0001F1EC\U0001F1E7\U0001F1EF\U0001F1F5 keycap 1\uFE0F\u20E3\n"
        u"Heart \u2764 vs \u2764\uFE0F star \u2B50 fire \U0001F525 rainbow \U0001F308\n"
        u"Food \U0001F355\U0001F363\U0001F369 \U0001F680\U0001F30D\U0001F3B8 in text, then on.";
    const char* name[] = { "emoji_sample.png", "emoji_sample_2x.png" };
    for (int i = 0; i < 2; ++i) {
        const double scale = i + 1.0;
        BLImage image = drawn(text, 20.0f, int(520 * scale), int(150 * scale), scale);
        image.write_to_file((std::string(dir) + "/" + name[i]).c_str());
    }
}

// Fonts that Windows and Mac documents name resolve to a lookalike, as fontconfig gives other apps, and stay out of
// listFonts(). Segoe UI is the bundled Selawik.
TEST(TextShapingLinux, WindowsFontNamesResolveToALookalike) {
    for (const char* name : { "Segoe UI", "Segoe UI Bold", "Segoe UI Semibold", "Consolas", "Consolas Bold",
                              "Consolas Italic", "Arial", "Times New Roman Bold Italic" }) {
        BLFont font;
        EXPECT_TRUE(newui::FontManager::createFont(name, 12.0f, font)) << name;
    }
    const auto& fonts = newui::FontManager::listFonts();
    const auto selawik = std::find_if(fonts.begin(), fonts.end(), [](const auto& f) { return f.name == "Selawik"; });
    ASSERT_NE(selawik, fonts.end());
    if (!newui::FontManager::isInstalled("Segoe UI")) {
        EXPECT_TRUE(std::none_of(fonts.begin(), fonts.end(), [](const auto& f) { return f.name == "Segoe UI"; }));
        BLFont segoe;
        BLFont plain;
        ASSERT_TRUE(newui::FontManager::createFont("Segoe UI", 12.0f, segoe));
        ASSERT_TRUE(newui::FontManager::createFont("Selawik", 12.0f, plain));
        EXPECT_EQ(segoe.face().full_name().data(), std::string(plain.face().full_name().data()));
    }
    // A monospaced substitute for a monospaced font: "i" and "W" are as wide.
    BLFont mono;
    ASSERT_TRUE(newui::FontManager::createFont("Menlo", 12.0f, mono));
    BLGlyphBuffer gb;
    gb.set_utf8_text("iW");
    mono.shape(gb);
    ASSERT_EQ(gb.size(), 2u);
    EXPECT_EQ(gb.placement_data()[0].advance.x, gb.placement_data()[1].advance.x);
}
