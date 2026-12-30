// Text whose characters the font lacks (font.h: textWidth, fillText, addTextOutlines, fontRuns). What a system has fonts for differs, so
// the characters a test needs are looked for first; Windows has them all.
#include "newui/font.h"
#include "newui/fontmanager.h"
#include "newui/shapes.h"
#include "newui/text.h"

#include <gtest/gtest.h>

#include <algorithm>
#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <string>
#include <vector>

using namespace newui;

namespace {

    const char kLatin[] = "Layer ";
    const char kGreek[] = "\xCE\xA9\xCE\xBC\xCE\xAD\xCE\xB3\xCE\xB1 ";                         // Omega...
    const char kChinese[] = "\xE4\xB8\xAD\xE6\x96\x87";                                        // zhong wen
    const char kJapanese[] = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E\xE3\x81\xAE\xE5\x90\x8D\xE5\x89\x8D";   // nihongo no namae
    const char kArabic[] = "\xD8\xB3\xD9\x84\xD8\xA7\xD9\x85";                                 // salam
    const char kEmoji[] = "\xF0\x9F\x98\x80";                                                  // grinning face
    const char kFamily[] = "\xF0\x9F\x91\xA9\xE2\x80\x8D\xF0\x9F\x91\xA7";                     // woman, joiner, girl
    const char kNobodyHasIt[] = "\xF4\x8F\xBF\xBD";                                            // U+10FFFD, private use

    const BLFont& uiFont() {
        static const Font font = FontManager::uiFont();
        return *font.blFont();
    }

    std::size_t missingGlyphs(const FontRun& run) {
        BLGlyphBuffer glyphs;
        glyphs.set_utf8_text(run.text.c_str(), run.text.size());
        run.font.shape(glyphs);
        std::size_t missing = 0;
        for (std::size_t i = 0; i < glyphs.size(); ++i) {
            missing += glyphs.content()[i] == 0 ? 1 : 0;
        }
        return missing;
    }

    std::size_t missingGlyphs(const std::string& text) {
        std::size_t missing = 0;
        for (const FontRun& run : fontRuns(uiFont(), text)) {
            missing += missingGlyphs(run);
        }
        return missing;
    }

    std::string joined(const std::vector<FontRun>& runs) {
        std::string text;
        for (const FontRun& run : runs) {
            text += run.text;
        }
        return text;
    }

    template<typename Draw>
    BLImage drawn(const Draw& draw) {
        BLImage image(400, 40, BL_FORMAT_PRGB32);
        BLContext ctx(image);
        ctx.clear_all();
        ctx.set_fill_style(BLRgba32(0xFF000000));
        draw(ctx);
        ctx.end();
        return image;
    }

    bool same(const BLImage& a, const BLImage& b) {
        BLImageData x, y;
        a.get_data(&x);
        b.get_data(&y);
        for (int row = 0; row < x.size.h; ++row) {
            if (std::memcmp(static_cast<const char*>(x.pixel_data) + row * x.stride, static_cast<const char*>(y.pixel_data) + row * y.stride,
                    std::size_t(x.size.w) * 4) != 0) {
                return false;
            }
        }
        return true;
    }

    // The rightmost column with ink, plus one.
    int inkRight(const BLImage& image) {
        BLImageData data;
        image.get_data(&data);
        int right = 0;
        for (int row = 0; row < data.size.h; ++row) {
            const auto* pixels = reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(data.pixel_data) + row * data.stride);
            for (int x = right; x < data.size.w; ++x) {
                right = (pixels[x] >> 24) > 40 ? x + 1 : right;
            }
        }
        return right;
    }

    template<typename Visit>
    void eachPixel(const BLImage& image, const Visit& visit) {
        BLImageData data;
        image.get_data(&data);
        for (int row = 0; row < data.size.h; ++row) {
            const auto* pixels = reinterpret_cast<const std::uint32_t*>(static_cast<const char*>(data.pixel_data) + row * data.stride);
            for (int x = 0; x < data.size.w; ++x) {
                visit(pixels[x]);
            }
        }
    }

    // How many pixels are neither black nor a grey.
    int colourful(const BLImage& image) {
        int count = 0;
        eachPixel(image, [&count](std::uint32_t pixel) {
            const int r = int(pixel >> 16 & 0xFF), g = int(pixel >> 8 & 0xFF), b = int(pixel & 0xFF);
            count += std::max({ r, g, b }) - std::min({ r, g, b }) > 60 ? 1 : 0;
        });
        return count;
    }

    // The highest alpha.
    int strongest(const BLImage& image) {
        int found = 0;
        eachPixel(image, [&found](std::uint32_t pixel) { found = std::max(found, int(pixel >> 24)); });
        return found;
    }

    bool systemDraws(const std::string& text) { return missingGlyphs(text) == 0; }

}

TEST(FontFallback, TextTheFontHasIsDrawnAndMeasuredAsBlend2DDoes) {
    const std::string text = "Layer 1: \xC3\xA9t\xC3\xA9, fi AV";
    const std::vector<FontRun> runs = fontRuns(uiFont(), text);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].text, text);
    EXPECT_EQ(runs[0].font.face().unique_id(), uiFont().face().unique_id());

    BLGlyphBuffer glyphs;
    BLTextMetrics metrics;
    glyphs.set_utf8_text(text.c_str(), text.size());
    uiFont().shape(glyphs);
    uiFont().get_text_metrics(glyphs, metrics);
    EXPECT_DOUBLE_EQ(textWidth(uiFont(), text), metrics.advance.x);
    EXPECT_TRUE(same(drawn([&](BLContext& ctx) { fillText(ctx, BLPoint(4, 25), uiFont(), text); }),
                     drawn([&](BLContext& ctx) { ctx.fill_utf8_text(BLPoint(4, 25), uiFont(), text.c_str(), text.size()); })));
}

TEST(FontFallback, NothingIsNoRunsAndNoWidth) {
    EXPECT_TRUE(fontRuns(uiFont(), "").empty());
    EXPECT_EQ(textWidth(uiFont(), ""), 0.0);
}

TEST(FontFallback, EachPartIsSetInAFontThatHasIt) {
    for (const char* part : { kGreek, kChinese, kJapanese, kArabic, kEmoji }) {
        if (!systemDraws(part)) {
#ifdef _WIN32
            ADD_FAILURE() << "no font for " << part;
#endif
            GTEST_SKIP() << "this system has no font for " << part;
        }
    }
    const std::string text = std::string(kLatin) + kGreek + kChinese + " " + kArabic + " " + kEmoji + " end";
    const std::vector<FontRun> runs = fontRuns(uiFont(), text);
    EXPECT_GE(runs.size(), 5u);   // Segoe UI has Greek and Arabic
    EXPECT_EQ(joined(runs), text);
    EXPECT_EQ(missingGlyphs(text), 0u);
    EXPECT_EQ(runs.front().font.face().unique_id(), uiFont().face().unique_id());
    EXPECT_EQ(runs.back().font.face().unique_id(), uiFont().face().unique_id());

    double sum = 0.0;
    for (const FontRun& run : runs) {
        EXPECT_FLOAT_EQ(run.font.size(), uiFont().size());
        sum += textWidth(run.font, run.text);
    }
    EXPECT_NEAR(textWidth(uiFont(), text), sum, 0.001);
}

TEST(FontFallback, WhatIsMeasuredIsWhatIsDrawn) {
    if (!systemDraws(kChinese)) {
        GTEST_SKIP() << "no Chinese font";
    }
    const std::string text = std::string(kLatin) + kChinese + kChinese + "|";
    const BLImage image = drawn([&](BLContext& ctx) { fillText(ctx, BLPoint(10, 25), uiFont(), text); });
    EXPECT_NEAR(inkRight(image), 10.0 + textWidth(uiFont(), text), 3.0);
    EXPECT_FALSE(same(image, drawn([&](BLContext& ctx) { ctx.fill_utf8_text(BLPoint(10, 25), uiFont(), text.c_str(), text.size()); })));
    EXPECT_FLOAT_EQ(FontManager::uiFont().measureText(text).width, float(textWidth(uiFont(), text)));
}

TEST(FontFallback, AWordIsNotSetInTwoFonts) {
    if (!systemDraws(kJapanese)) {
        GTEST_SKIP() << "no Japanese font";
    }
    EXPECT_EQ(fontRuns(uiFont(), kJapanese).size(), 1u);
}

TEST(FontFallback, AnEmojiSequenceStaysTogether) {
#ifndef _WIN32
    if (!systemDraws(kEmoji) || !systemDraws(kFamily)) {
        GTEST_SKIP() << "no emoji font";
    }
#endif
    const std::vector<FontRun> runs = fontRuns(uiFont(), kFamily);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(missingGlyphs(runs[0]), 0u);
    EXPECT_GT(inkRight(drawn([&](BLContext& ctx) { fillText(ctx, BLPoint(4, 25), uiFont(), kEmoji); })), 8);
}

TEST(FontFallback, TheSignsOfAnEmojiSequenceAreJoined) {
    const char thumb[] = "\xF0\x9F\x91\x8D", tone[] = "\xF0\x9F\x8F\xBD";
    if (!systemDraws(kEmoji) || !systemDraws(thumb) || !systemDraws(tone)) {
        GTEST_SKIP() << "no emoji font";
    }
    const double one = textWidth(uiFont(), thumb);
    EXPECT_GT(one, 0.0);
    EXPECT_NEAR(textWidth(uiFont(), std::string(thumb) + tone), one, one * 0.1);
    EXPECT_NEAR(textWidth(uiFont(), std::string("a") + thumb + tone + "b"), textWidth(uiFont(), "ab") + one, one * 0.1 + 1.0);
    const BLImage image = drawn([&](BLContext& ctx) { fillText(ctx, BLPoint(4, 25), uiFont(), std::string(thumb) + tone); });
    EXPECT_LT(inkRight(image), 4.0 + one * 1.2);
    EXPECT_FALSE(same(image, drawn([&](BLContext& ctx) { fillText(ctx, BLPoint(4, 25), uiFont(), thumb); }))) << "the skin tone shows";
}

TEST(FontFallback, EmojiAreInColour) {
    if (!systemDraws(kEmoji)) {
        GTEST_SKIP() << "no emoji font";
    }
    const auto text = [](std::uint32_t fill, const std::string& what) {
        return drawn([&](BLContext& ctx) {
            ctx.set_fill_style(BLRgba32(fill));
            fillText(ctx, BLPoint(4, 25), uiFont(), what);
        });
    };
#ifndef _WIN32
    if (colourful(text(0xFF000000, kEmoji)) == 0) {
        GTEST_SKIP() << "the font this system has for emoji is not a colour font";
    }
#endif
    EXPECT_GT(colourful(text(0xFF000000, kEmoji)), 20);
    EXPECT_EQ(colourful(text(0xFF000000, std::string(kLatin) + kChinese)), 0);
    EXPECT_EQ(strongest(text(0xFF000000, kEmoji)), 255);
    EXPECT_NEAR(strongest(text(0x60000000, kEmoji)), 0x60, 2);   // as faint as the text it is in
}

#ifdef _WIN32
TEST(FontFallback, EmojiInATextFieldAreInColourToo) {
    const auto field = [](const std::u16string& what) {
        return drawn([&](BLContext& ctx) { text::TextRenderer().render(ctx, 400, 40, what, FontManager::uiFont(), Color(0.0f, 0.0f, 0.0f, 1.0f)); });
    };
    EXPECT_GT(colourful(field(u"\U0001F600")), 20);
    EXPECT_EQ(colourful(field(u"Layer")), 0);
}
#endif

TEST(FontFallback, EmojiSample) {
    const char* dir = std::getenv("NEWUI_GALLERY_DIR");
    if (dir == nullptr) {
        GTEST_SKIP() << "set NEWUI_GALLERY_DIR to write label_emoji.png";
    }
    const std::string text = std::string(kLatin) + kJapanese + " " + kEmoji + "\xF0\x9F\x91\x8D\xF0\x9F\x91\x8D\xF0\x9F\x8F\xBD" + kFamily +
        "\xE2\x9D\xA4\xEF\xB8\x8F" "1\xEF\xB8\x8F\xE2\x83\xA3 end";
    BLImage image(1000, 240, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    ctx.fill_all(BLRgba32(0xFF202020));
    double y = 40.0;
    for (const double scale : { 1.0, 1.5, 3.0 }) {
        ctx.save();
        ctx.scale(scale);
        ctx.set_fill_style(BLRgba32(0xFFF0F0F0));
        fillText(ctx, BLPoint(10.0 / scale, y / scale), uiFont(), text);
        ctx.restore();
        y += 40.0 * scale;
    }
    ctx.set_fill_style(BLRgba32(0x60F0F0F0));
    fillText(ctx, BLPoint(10.0, 220.0), uiFont(), text);
    ctx.end();
    EXPECT_EQ(image.write_to_file((std::string(dir) + "/label_emoji.png").c_str()), BL_SUCCESS);
}

TEST(FontFallback, ACharacterNoFontHasDrawsOneBoxOfTheFontItself) {
    const std::string text = std::string("a") + kNobodyHasIt + "\xCC\x81" + "b";   // with an accent on it
    const std::vector<FontRun> runs = fontRuns(uiFont(), text);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(runs[0].font.face().unique_id(), uiFont().face().unique_id());
    EXPECT_EQ(missingGlyphs(runs[0]), 1u);
}

TEST(FontFallback, CharactersThatAreNeverShownDrawNoBox) {
    EXPECT_EQ(missingGlyphs("a\xEF\xB8\x8F" "b"), 0u);     // a variation selector
    EXPECT_EQ(missingGlyphs("a\xE2\x81\xA0" "b"), 0u);     // a word joiner
    EXPECT_DOUBLE_EQ(textWidth(uiFont(), "a\xEF\xB8\x8F" "b"), textWidth(uiFont(), "ab"));
}

TEST(FontFallback, BoldTextFallsBackToo) {
    const Font bold = FontManager::uiFont(ControlSize::Regular, true);
    if (!systemDraws(kChinese)) {
        GTEST_SKIP() << "no Chinese font";
    }
    const std::vector<FontRun> runs = fontRuns(*bold.blFont(), kChinese);
    ASSERT_EQ(runs.size(), 1u);
    EXPECT_EQ(missingGlyphs(runs[0]), 0u);
#ifdef _WIN32
    EXPECT_NE(runs[0].font.face().unique_id(), fontRuns(uiFont(), kChinese)[0].font.face().unique_id());
#endif
}

TEST(FontFallback, OutlinesAreTheTextsOwnShape) {
    if (!systemDraws(kChinese)) {
        GTEST_SKIP() << "no Chinese font";
    }
    const std::string text = std::string("ab") + kChinese;
    BLPath path;
    const double width = addTextOutlines(path, BLMatrix2D::make_translation(100.0, 50.0), uiFont(), text);
    EXPECT_DOUBLE_EQ(width, textWidth(uiFont(), text));
    BLBox box;
    ASSERT_EQ(path.get_bounding_box(&box), BL_SUCCESS);
    EXPECT_NEAR(box.x0, 100.0, 2.0);
    EXPECT_NEAR(box.x1, 100.0 + width, 3.0);
    EXPECT_LT(box.y0, 50.0);
}
