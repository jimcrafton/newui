// Portable TextLayoutEngine tests (no Direct2D/DirectWrite types), built on every platform.
#include <gtest/gtest.h>

#include "newui/text.h"
#include "newui/font.h"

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

