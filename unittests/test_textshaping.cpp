// Lines of text shaped for documents (textshaping.h). The fonts are the machine's: a test whose font is not installed skips.
#include "newui/textshaping.h"
#include "newui/font.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cmath>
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

// ---- Variable fonts ----

namespace {

    // The first of the variable fonts Windows comes with that has a weight and is here; empty when there is none.
    std::string weightedFont(BLFont& font) {
        for (const char* name : { "Bahnschrift", "Segoe UI Variable", "Cascadia Mono" }) {
            if (fontNamed(name, font)) {
                const std::vector<FontAxis> axes = fontAxes(font.face());
                if (std::any_of(axes.begin(), axes.end(), [](const FontAxis& axis) { return axis.tag == "wght"; })) {
                    return name;
                }
            }
        }
        return std::string();
    }

    double areaOf(const BLPath& path) {
        double area = 0.0;
        BLPoint start, last;
        const BLPathView view = path.view();
        for (std::size_t i = 0; i < view.size; ++i) {
            if (view.command_data[i] == BL_PATH_CMD_MOVE) {
                start = last = view.vertex_data[i];
            } else {
                const BLPoint to = view.command_data[i] == BL_PATH_CMD_CLOSE ? start : view.vertex_data[i];
                area += last.x * to.y - to.x * last.y;
                last = to;
            }
        }
        return std::fabs(area) * 0.5;
    }

    std::uint32_t glyphOf(const BLFont& font, const char* letter) { return shapeLine(font, letter).glyphs.at(0).id; }

}

TEST(TextShaping, AVariableFontTellsItsAxes) {
    NEED_FONT(font, "Bahnschrift");
    const std::vector<FontAxis> axes = fontAxes(font.face());
    ASSERT_EQ(axes.size(), 2u);
    EXPECT_EQ(axes[0].tag, "wght");
    EXPECT_EQ(axes[0].name, "Weight");
    EXPECT_EQ(axes[0].lowest, 300.0);
    EXPECT_EQ(axes[0].standard, 400.0);
    EXPECT_EQ(axes[0].highest, 700.0);
    EXPECT_FALSE(axes[0].hidden);
    EXPECT_EQ(axes[1].tag, "wdth");
}

TEST(TextShaping, OtherFontsHaveNoAxes) {
    EXPECT_TRUE(fontAxes(BLFontFace()).empty());
    NEED_FONT(arial, "Arial");
    EXPECT_TRUE(fontAxes(arial.face()).empty());
}

TEST(TextShaping, AnOutlineIsBlend2DsAtTheFontsOwnValues) {
    const BLFont& ui = *FontManager::uiFont().blFont();
    BLFont font;
    ASSERT_EQ(font.create_from_face(ui.face(), 1000.0f), BL_SUCCESS);
    for (const char* letter : { "H", "g", "8" }) {
        const std::uint32_t glyph = glyphOf(font, letter);
        BLPath blend, own;
        ASSERT_EQ(font.get_glyph_outlines(glyph, blend), BL_SUCCESS);
        addGlyphOutline(own, font.face(), glyph, 1000.0);
        BLBox a, b;
        ASSERT_EQ(blend.get_bounding_box(&a), BL_SUCCESS);
        ASSERT_EQ(own.get_bounding_box(&b), BL_SUCCESS);
        EXPECT_NEAR(a.x0, b.x0, 0.6) << letter;
        EXPECT_NEAR(a.y0, b.y0, 0.6) << letter;
        EXPECT_NEAR(a.x1, b.x1, 0.6) << letter;
        EXPECT_NEAR(a.y1, b.y1, 0.6) << letter;
    }
}

TEST(TextShaping, AWeightChangesTheOutlineAndTheNextCallIsUnweightedAgain) {
    BLFont font;
    if (weightedFont(font).empty()) {
        GTEST_SKIP() << "no variable font is installed";
    }
    const std::uint32_t glyph = glyphOf(font, "H");
    const auto area = [&](const std::vector<FontAxisValue>& axes) {
        BLPath path;
        addGlyphOutline(path, font.face(), glyph, 1000.0, axes);
        return areaOf(path);
    };
    const double plain = area({});
    EXPECT_GT(plain, 0.0);
    EXPECT_GT(area({ { "wght", 700.0 } }), plain * 1.2);
    EXPECT_LT(area({ { "wght", 300.0 } }), plain * 0.85);
    EXPECT_NEAR(area({ { "wght", 5000.0 } }), area({ { "wght", 700.0 } }), 1.0) << "kept in the font's range";
    EXPECT_EQ(area({}), plain);
}

TEST(TextShaping, ALineIsAsWideAsItsAxesMakeIt) {
    NEED_FONT(font, "Bahnschrift");
    const double plain = width(font, "Hamburg");
    ShapingOptions narrow;
    narrow.axes = { { "wdth", 75.0 } };
    EXPECT_LT(shapeLine(font, "Hamburg", narrow).width, plain * 0.95);
    EXPECT_EQ(width(font, "Hamburg"), plain);
}
