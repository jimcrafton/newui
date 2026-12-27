// Lines of text shaped for documents (textshaping.h). The fonts are the machine's: a test whose font is not installed skips.
#include "newui/textshaping.h"
#include "newui/font.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <string>

using namespace newui;

namespace {

    const char* const kChinese = "\xE4\xB8\xAD\xE6\x96\x87";
    const char* const kArabic = "\xD8\xB9\xD8\xB1\xD8\xA8\xD9\x8A";

    // Not a stand-in for it: Linux has one for each of the usual names.
    bool fontNamed(const char* name, BLFont& font) {
        return FontManager::isAvailable(name) && FontManager::createFont(name, 1000.0f, font) && font.face().family_name() == name;
    }

    double width(const BLFont& font, const std::string& text, bool kerning = true) {
        ShapingOptions options;
        options.kerning = kerning;
        return shapeLine(font, text, options).width;
    }

}

#define NEED_FONT(font, name)                          \
    BLFont font;                                       \
    if (!fontNamed(name, font)) {                      \
        GTEST_SKIP() << name << " is not installed";   \
    }

TEST(TextShaping, PairsAreKernedAsTheFontSays) {
    NEED_FONT(arial, "Arial");
    EXPECT_NEAR(width(arial, "AV", false), width(arial, "A") + width(arial, "V"), 0.01);
    EXPECT_NEAR(width(arial, "AV") - width(arial, "AV", false), -152.0 / 2048.0 * 1000.0, 0.5);
    EXPECT_LT(width(arial, "To"), width(arial, "To", false));
}

TEST(TextShaping, KerningInExtensionLookupsAndPlainOnesBothWork) {
    int checked = 0;
    for (const char* name : { "Segoe UI", "Times New Roman", "Verdana", "Calibri" }) {
        BLFont font;
        if (fontNamed(name, font)) {
            EXPECT_LT(width(font, "AV"), width(font, "AV", false) - 5.0) << name;
            ++checked;
        }
    }
    if (checked == 0) {
        GTEST_SKIP() << "none of the fonts is installed";
    }
}

TEST(TextShaping, ALigatureIsOneGlyphAndCanBeOff) {
    NEED_FONT(calibri, "Calibri");
    EXPECT_EQ(shapeLine(calibri, "fi").glyphs.size(), 1u);
    ShapingOptions options;
    options.ligatures = false;
    EXPECT_EQ(shapeLine(calibri, "fi", options).glyphs.size(), 2u);
    const ShapedLine line = shapeLine(calibri, "afib");
    ASSERT_EQ(line.glyphs.size(), 3u);
    EXPECT_EQ(line.glyphs[1].character, 1u);
    EXPECT_EQ(line.glyphs[2].character, 3u);
}

TEST(TextShaping, AnAccentGoesOnItsLetter) {
    NEED_FONT(segoe, "Segoe UI");
    EXPECT_NEAR(width(segoe, "e\xCC\x81"), width(segoe, "\xC3\xA9"), 0.01);
    const ShapedLine line = shapeLine(segoe, "x\xCC\x81" "y");   // there is no such letter in one piece
    ASSERT_EQ(line.glyphs.size(), 3u);
    EXPECT_NEAR(line.glyphs[2].x, width(segoe, "x"), 0.01);
    EXPECT_EQ(line.glyphs[1].character, 0u);
}

TEST(TextShaping, GlyphsFollowEachOther) {
    const BLFont& font = *FontManager::uiFont().blFont();
    const ShapedLine line = shapeLine(font, "Hello world");
    ASSERT_EQ(line.characters, 11u);
    double x = 0.0;
    for (const TextGlyph& glyph : line.glyphs) {
        EXPECT_NEAR(glyph.x, x, 1e-9);
        x += glyph.advance;
    }
    EXPECT_NEAR(line.width, x, 1e-9);
    ASSERT_EQ(line.fonts.size(), 1u);
    EXPECT_EQ(line.fonts[0].face().unique_id(), font.face().unique_id());
}

TEST(TextShaping, LinesWrapWhereUnicodeAllows) {
    const auto startsOf = [](const std::string& text) {
        std::vector<std::size_t> at;
        const std::vector<bool> starts = lineBreaks(textCharacters(text));
        for (std::size_t i = 0; i < starts.size(); ++i) {
            if (starts[i]) {
                at.push_back(i);
            }
        }
        return at;
    };
    using At = std::vector<std::size_t>;
    EXPECT_TRUE(lineBreaks({}).empty());
    EXPECT_EQ(startsOf("one two  three"), (At{4, 9})) << "after the spaces";
    EXPECT_EQ(startsOf("well-made"), (At{5}));
    EXPECT_EQ(startsOf("a\xC2\xA0" "b"), At{}) << "not at a no-break space";
    EXPECT_EQ(startsOf(kChinese), (At{1})) << "between ideographs";
}

TEST(TextShaping, OnlyCharactersCount) {
    const BLFont& font = *FontManager::uiFont().blFont();
    EXPECT_TRUE(shapeLine(font, "").glyphs.empty());
    EXPECT_TRUE(shapeLine(BLFont(), "a").glyphs.empty());
    EXPECT_EQ(textCharacters(std::string("a") + kChinese).size(), 3u);
}

TEST(TextShaping, ACharacterTheFontLacksIsInAnother) {
    const BLFont& font = *FontManager::uiFont().blFont();
    const ShapedLine line = shapeLine(font, std::string("A") + kChinese + "B");
    if (std::any_of(line.glyphs.begin(), line.glyphs.end(), [](const TextGlyph& g) { return g.id == 0; })) {
        GTEST_SKIP() << "no Chinese font";
    }
    ASSERT_EQ(line.glyphs.size(), 4u);
    ASSERT_EQ(line.fonts.size(), 2u);
    EXPECT_EQ(line.glyphs[0].font, line.glyphs[3].font);
    EXPECT_NE(line.glyphs[1].font, line.glyphs[0].font);
    EXPECT_EQ(line.glyphs[3].character, 3u);
}

TEST(TextShaping, ArabicLettersJoinAndRunRightToLeft) {
    NEED_FONT(segoe, "Segoe UI");
    const ShapedLine line = shapeLine(segoe, kArabic);
    ASSERT_GE(line.glyphs.size(), 4u);
    EXPECT_GT(line.glyphs.front().character, line.glyphs.back().character);
    EXPECT_NE(line.glyphs.back().id, shapeLine(segoe, "\xD8\xB9").glyphs.front().id) << "the first letter has its joined form";
}

#ifdef _WIN32
TEST(TextShaping, AFontInACollectionFileHasItsOwnName) {
    BLFont text, math;
    EXPECT_TRUE(fontNamed("Cambria", text));
    EXPECT_TRUE(fontNamed("Cambria Math", math));
    EXPECT_TRUE(FontManager::isAvailable("Cambria & Cambria Math")) << "the name it had before still finds it";
}
#endif
