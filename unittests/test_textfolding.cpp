#include "newui/textfolding.h"
#include "clipboardturn.h"
#include "newui/clipboardmgr.h"
#include "newui/win32/winheaders.h"
#include "newui/utils.h"
#include "newui/fontmanager.h"
#include "newui/uicolormanager.h"

#include <gtest/gtest.h>

#include "testowner.h"

using namespace newui;

namespace {
    // "a {" / "  b" / "}" / "c", with [3, 8) foldable.
    text::TextFold blockFold(bool collapsed) {
        text::TextFold fold;
        fold.start = 3;
        fold.length = 5;
        fold.collapsed = collapsed;
        return fold;
    }

    void setUp(TextFoldingControl& control, bool collapsed) {
        control.setBounds(Rect(0, 0, 300, 200));
        control.setText(u"a {\n  b\n}\nc");
        control.setFolds({ blockFold(collapsed) });
    }
}

TEST(TextFoldingControl, ACollapsedFoldIsLaidOutAsOneLine) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.controller().ensureLayoutUpToDate();
    EXPECT_EQ(control.controller().layoutEngine().lineCount(), 2u);

    control.setFoldCollapsed(0, false);
    control.controller().ensureLayoutUpToDate();
    EXPECT_EQ(control.controller().layoutEngine().lineCount(), 4u);
}

TEST(TextFoldingControl, APlainTextControlHasNoFolding) {
    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a {\n  b\n}\nc");
    control.controller().ensureLayoutUpToDate();
    EXPECT_EQ(control.controller().layoutEngine().lineCount(), 4u);
}

TEST(TextFoldingControl, TextInsertedBeforeAFoldMovesIt) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.model().insert(0, u"xy");
    ASSERT_EQ(control.folds().size(), 1u);
    EXPECT_EQ(control.folds()[0].start, 5u);
    EXPECT_EQ(control.folds()[0].length, 5u);
    EXPECT_TRUE(control.folds()[0].collapsed);

    control.model().insert(0, u"z");   // a single character: the Char event path
    EXPECT_EQ(control.folds()[0].start, 6u);
}

TEST(TextFoldingControl, TextAfterAFoldLeavesItAlone) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.model().insert(8, u"!");   // right at its end
    control.model().remove(text::TextRange(10, 2));
    ASSERT_EQ(control.folds().size(), 1u);
    EXPECT_EQ(control.folds()[0].start, 3u);
    EXPECT_EQ(control.folds()[0].length, 5u);
}

TEST(TextFoldingControl, AnEditInsideAFoldResizesAndExpandsIt) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.model().insert(6, u"bbb");
    ASSERT_EQ(control.folds().size(), 1u);
    EXPECT_EQ(control.folds()[0].length, 8u);
    EXPECT_FALSE(control.folds()[0].collapsed);
}

TEST(TextFoldingControl, AnEditAcrossAFoldsEdgeDropsIt) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, false);
    control.model().remove(text::TextRange(1, 4));
    EXPECT_TRUE(control.folds().empty());
}

TEST(TextFoldingControl, ReplacingAllTheTextDropsEveryFold) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.setText(u"something else entirely");
    EXPECT_TRUE(control.folds().empty());
}

TEST(TextFoldingControl, TheCaretNeverRestsInsideACollapsedFold) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, false);
    control.caret().setPosition(text::TextPosition(6));

    // Collapsing around the caret moves it to the fold's start.
    control.setFoldCollapsed(0, true);
    EXPECT_EQ(control.caret().position().offset(), 3u);

    // Setting collapsed folds around the caret expands them.
    control.setFoldCollapsed(0, false);
    control.caret().setPosition(text::TextPosition(6));
    control.setFolds({ blockFold(true) });
    EXPECT_FALSE(control.folds()[0].collapsed);

    TextFoldingController* folding = control.foldingController();
    ASSERT_NE(folding, nullptr);
    control.setFoldCollapsed(0, true);
    EXPECT_TRUE(folding->expandFoldsAt(5));
    EXPECT_FALSE(control.folds()[0].collapsed);
    EXPECT_FALSE(folding->expandFoldsAt(3)) << "its edges are not inside it";
}

TEST(TextFoldingControl, FoldsAreSortedOutermostFirst) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setText(u"0123456789");
    text::TextFold inner;
    inner.start = 2;
    inner.length = 2;
    text::TextFold outer;
    outer.start = 2;
    outer.length = 6;
    text::TextFold first;
    first.start = 0;
    first.length = 1;
    text::TextFold empty;
    empty.start = 5;
    control.setFolds({ inner, outer, first, empty });
    ASSERT_EQ(control.folds().size(), 3u);
    EXPECT_EQ(control.folds()[0].start, 0u);
    EXPECT_EQ(control.folds()[1].length, 6u);
    EXPECT_EQ(control.folds()[2].length, 2u);
}

namespace {
    // Red pixels at or below y, painting control into a 300x200 image.
    std::size_t redPixelsFrom(TextFoldingControl& control, int fromY) {
        BLImage image(300, 200, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.clear_all();
            control.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        std::size_t count = 0;
        for (int y = fromY; y < 200; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < 300; ++x) {
                const std::uint32_t px = row[x];
                const std::uint32_t r = (px >> 16) & 0xFF, g = (px >> 8) & 0xFF, b = px & 0xFF;
                count += (r > 120 && g < 60 && b < 60) ? 1 : 0;
            }
        }
        return count;
    }
}

// Collapsed, the block's lines aren't drawn: nothing red below the first line.
TEST(TextFoldingControl, ACollapsedFoldHidesItsLinesWhenPainted) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"WWW {\nWWWWWW\nWWWWWW\n} WWW");
    control.setTextColor(Color(1.0f, 0.0f, 0.0f, 1.0f));
    text::TextFold fold;
    fold.start = 5;
    fold.length = 15;
    control.setFolds({ fold });
    control.controller().ensureLayoutUpToDate();
    const int belowFirstLine = static_cast<int>(control.getClientBounds().top() + control.controller().layoutEngine().lineHeight(0)) + 2;

    EXPECT_GT(redPixelsFrom(control, belowFirstLine), 20u);
    control.setFoldCollapsed(0, true);
    EXPECT_EQ(redPixelsFrom(control, belowFirstLine), 0u);
    EXPECT_GT(redPixelsFrom(control, 0), 20u) << "the first line, with the text after the fold, still draws";
}

TEST(TextFoldingControl, TheGutterSitsLeftOfTheTextAndWidensWithTheLineCount) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, false);
    const Rect client = control.getClientBounds();
    const Rect area = control.controller().textArea();
    EXPECT_GT(area.left(), client.left() + 10.0f);
    EXPECT_NEAR(area.right(), client.right(), 0.5f);

    std::u16string many;
    for (int i = 0; i < 1500; ++i) {
        many += u"x\n";
    }
    control.setText(many);
    EXPECT_GT(control.controller().textArea().left(), area.left()) << "four digits need more room than two";

    control.setGutterVisible(false);
    EXPECT_NEAR(control.controller().textArea().left(), client.left(), 0.5f);
}

TEST(TextFoldingControl, LineNumbersCountHiddenLines) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, true);
    control.controller().ensureLayoutUpToDate();
    const text::TextLayoutEngine& engine = control.controller().layoutEngine();
    ASSERT_EQ(engine.lineCount(), 2u);
    EXPECT_EQ(engine.lineNumber(0), 0u);
    EXPECT_EQ(engine.lineNumber(1), 3u);
    EXPECT_GT(engine.lineBaseline(0), 0.0f);
    EXPECT_LT(engine.lineBaseline(0), engine.lineHeight(0));
}

TEST(TextFoldingControl, AFoldsMarkerIsOnTheLineItStartsOn) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, false);
    control.controller().ensureLayoutUpToDate();
    TextFoldingController* folding = control.foldingController();
    ASSERT_NE(folding, nullptr);
    EXPECT_EQ(folding->markerFold(0), 0u);
    EXPECT_EQ(folding->markerFold(1), TextFoldingController::kNoFold);
    EXPECT_EQ(folding->markerFold(3), TextFoldingController::kNoFold);

    control.setFoldCollapsed(0, true);
    control.controller().ensureLayoutUpToDate();
    EXPECT_EQ(folding->markerFold(0), 0u);
    EXPECT_EQ(folding->markerFold(1), TextFoldingController::kNoFold);

    // A fold within one line has no marker.
    text::TextFold inline_;
    inline_.start = 0;
    inline_.length = 2;
    control.setFolds({ inline_ });
    control.controller().ensureLayoutUpToDate();
    EXPECT_EQ(folding->markerFold(0), TextFoldingController::kNoFold);
}

// The gutter really draws: ink in it, beyond its plain background.
TEST(TextFoldingControl, TheGutterPaintsNumbersAndMarkers) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    setUp(control, false);
    // Left of the gutter's edge lines, so only numbers and markers count.
    const int gutterRight = static_cast<int>(control.controller().textArea().left()) - 6;
    BLImage image(300, 200, BL_FORMAT_PRGB32);
    {
        BLContext ctx(image);
        ctx.clear_all();
        control.paint(ctx);
        ctx.end();
    }
    BLImageData data{};
    image.get_data(&data);
    auto pixel = [&](int x, int y) {
        return reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride)[x];
    };
    const std::uint32_t background = pixel(gutterRight - 1, 190);
    std::size_t ink = 0;
    const Rect client = control.getClientBounds();   // inside the control's border
    for (int y = static_cast<int>(client.top()) + 1; y < static_cast<int>(client.bottom()) - 1; ++y) {
        for (int x = static_cast<int>(client.left()) + 1; x < gutterRight; ++x) {
            ink += pixel(x, y) != background ? 1 : 0;
        }
    }
    EXPECT_GT(ink, 40u);
}

// Return inserts a newline only in a multi-line controller - a swapped-in one must be too.
TEST(TextFoldingControl, ItsControllerIsMultiLine) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    EXPECT_TRUE(control.controller().isMultiline());

    auto& plain = *owner.make<TextControl>();
    plain.setController(new TextController(plain));
    EXPECT_TRUE(plain.controller().isMultiline());
}

// The gutter is set apart: its own background, not the text's.
TEST(TextFoldingControl, TheGutterHasItsOwnBackground) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"");
    BLImage image(300, 200, BL_FORMAT_PRGB32);
    {
        BLContext ctx(image);
        ctx.clear_all();
        control.paint(ctx);
        ctx.end();
    }
    BLImageData data{};
    image.get_data(&data);
    auto pixel = [&](int x, int y) {
        return reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride)[x];
    };
    const Rect client = control.getClientBounds();
    const int y = static_cast<int>(client.bottom()) - 5;
    EXPECT_NE(pixel(static_cast<int>(client.left()) + 2, y), pixel(static_cast<int>(client.right()) - 5, y));
}

TEST(FontManagerMonospace, IsInstalledAndReallyMonospaced) {
    const Font font = FontManager::monospaceFont(14.0f);
    EXPECT_TRUE(FontManager::isInstalled(font.name()));
    EXPECT_EQ(font.size(), 14.0f);
    ASSERT_NE(font.blFont(), nullptr);
    EXPECT_NEAR(font.measureText("iiii").width, font.measureText("WWWW").width, 0.5f);
}

// Windows registers some families as "<name> Regular" (Cascadia Mono) - found either way.
TEST(FontManagerMonospace, AFamilyIsFoundWithoutItsRegularSuffix) {
    for (const SystemFontInfo& info : FontManager::listFonts()) {
        const std::string suffix = " Regular";
        if (info.name.size() > suffix.size() && info.name.compare(info.name.size() - suffix.size(), suffix.size(), suffix) == 0) {
            const std::string family = info.name.substr(0, info.name.size() - suffix.size());
            EXPECT_TRUE(FontManager::isInstalled(family)) << family;
            BLFont font;
            EXPECT_TRUE(FontManager::createFont(family, 12.0f, font)) << family;
            return;
        }
    }
    GTEST_SKIP() << "no \"<name> Regular\" font installed";
}

TEST(TextFoldingControl, DefaultsToTheMonospaceFont) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    EXPECT_EQ(control.font().name(), FontManager::monospaceFont().name());
    EXPECT_EQ(control.font().size(), FontManager::monospaceFont().size());
}

// A multi-line editor types Tab; a single-line field lets it move focus.
TEST(TextControlTab, TextControlsTakeTabAndTextFieldsDoNot) {
    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    EXPECT_TRUE(control.wantsTabKey());
    auto& folding = *owner.make<TextFoldingControl>();
    EXPECT_TRUE(folding.wantsTabKey());
    auto& field = *owner.make<TextField>();
    EXPECT_FALSE(field.wantsTabKey());
}

// Tab stops land every tabWidth digits.
TEST(TextControlTab, TabStopsAreCountedInCharacters) {
    const Font font = FontManager::monospaceFont(14.0f);
    const float digit = font.measureText("0000").width / 4.0f;
    text::TextStorage storage(u"	X");
    auto afterTab = [&](std::size_t tabWidth) {
        text::TextLayoutEngine engine;
        engine.update(storage, font, 500.0f, 100.0f, true, {}, {}, tabWidth);
        Point topLeft;
        float height = 0.0f;
        engine.hitTestPosition(text::TextPosition(1), topLeft, height);
        return topLeft.x;
    };
    EXPECT_NEAR(afterTab(4), 4.0f * digit, 1.0f);
    EXPECT_NEAR(afterTab(2), 2.0f * digit, 1.0f);
    EXPECT_NEAR(afterTab(8), 8.0f * digit, 1.0f);

    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    EXPECT_EQ(control.tabWidth(), 4u);
    control.setTabWidth(2);
    EXPECT_EQ(control.controller().tabWidth(), 2u);
}

TEST(TextWhitespace, SpacesTabsAndLineEndingsAreFound) {
    text::TextLayoutEngine engine;
    const Font font = FontManager::monospaceFont(14.0f);
    text::TextStorage storage(u"a\tb c\r\nd\ne");
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f));
    const std::vector<text::WhitespaceMark> marks = engine.whitespaceMarks(0.0f, 1000.0f);
    ASSERT_EQ(marks.size(), 4u);
    EXPECT_EQ(marks[0].kind, text::WhitespaceKind::Tab);
    EXPECT_EQ(marks[1].kind, text::WhitespaceKind::Space);
    EXPECT_EQ(marks[2].kind, text::WhitespaceKind::CarriageReturnLineFeed);
    EXPECT_EQ(marks[3].kind, text::WhitespaceKind::LineFeed);
    EXPECT_GT(marks[1].rect.width(), 0.0f);
    EXPECT_NEAR(marks[0].rect.width(), 3.0f * marks[1].rect.width(), 1.0f) << "column 1 to the stop at 4";
    EXPECT_GT(marks[3].rect.top(), marks[2].rect.top());
}

TEST(TextWhitespace, HiddenTextHasNoMarks) {
    text::TextLayoutEngine engine;
    const Font font = FontManager::monospaceFont(14.0f);
    text::TextStorage storage(u"{\n  a b\n}");
    text::TextFold fold;
    fold.start = 1;
    fold.length = 7;   // the break, "  a b" and the next break
    fold.collapsed = true;
    ASSERT_TRUE(engine.update(storage, font, 500.0f, 200.0f, true, {}, { fold }));
    EXPECT_TRUE(engine.whitespaceMarks(0.0f, 1000.0f).empty());
}

// The marks really paint, and only when switched on.
TEST(TextWhitespace, MarksPaintOnlyWhenShown) {
    auto ink = [](TextControl& control) {
        BLImage image(300, 60, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.clear_all();
            control.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        std::vector<std::uint32_t> pixels;
        for (int y = 0; y < 60; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            pixels.insert(pixels.end(), row, row + 300);
        }
        return pixels;
    };
    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    control.setBounds(Rect(0, 0, 300, 60));
    control.setText(u"    \t\n");   // only whitespace: nothing else draws
    const std::vector<std::uint32_t> hidden = ink(control);
    control.setShowsWhitespace(true);
    EXPECT_TRUE(control.showsWhitespace());
    const std::vector<std::uint32_t> shown = ink(control);
    std::size_t differing = 0;
    for (std::size_t i = 0; i < hidden.size(); ++i) {
        differing += hidden[i] != shown[i] ? 1 : 0;
    }
    EXPECT_GT(differing, 20u);
}

namespace {
    // Pixels whose channels differ a lot - ClearType's colored fringes on black-on-white text.
    std::size_t fringePixels(TextControl& control, double offsetX) {
        BLImage image(300, 60, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            ctx.translate(offsetX, 0.0);
            control.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        std::size_t count = 0;
        for (int y = 0; y < 60; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < 300; ++x) {
                const int r = (row[x] >> 16) & 0xFF, g = (row[x] >> 8) & 0xFF, b = row[x] & 0xFF;
                const int high = r > g ? (r > b ? r : b) : (g > b ? g : b);
                const int low = r < g ? (r < b ? r : b) : (g < b ? g : b);
                count += high - low > 40 ? 1 : 0;
            }
        }
        return count;
    }
}

// On whole pixels the text is drawn opaque, over what's under it, with ClearType (when the system
// uses it); off them it falls back to grayscale over a transparent bitmap.
TEST(TextRendererClearType, OpaqueOnWholePixelsGrayscaleOtherwise) {
#ifdef _WIN32
    UINT smoothing = 0;
    ::SystemParametersInfoW(SPI_GETFONTSMOOTHINGTYPE, 0, &smoothing, 0);
    if (smoothing != FE_FONTSMOOTHINGCLEARTYPE) {
        GTEST_SKIP() << "ClearType is off on this machine";
    }
#else
    GTEST_SKIP() << "ClearType is a Windows text mode";
#endif
    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    control.setBounds(Rect(0, 0, 300, 60));
    control.setText(u"meta: { author: \"x\" }");
    control.setTextColor(Color(0.0f, 0.0f, 0.0f, 1.0f));
    EXPECT_GT(fringePixels(control, 0.0), 50u);
    EXPECT_EQ(fringePixels(control, 0.5), 0u);
}

// A left-aligned Label starts at its left edge; a centered one well in from it.
TEST(LabelAlignment, LeftAlignedTextStartsAtTheLeft) {
    auto firstInkColumn = [](Label& label) {
        BLImage image(300, 30, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            label.paintStyle(ctx);   // LabelStyle draws the text
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        for (int x = 0; x < 300; ++x) {
            for (int y = 0; y < 30; ++y) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
                if ((row[x] & 0xFF) < 128) {
                    return x;
                }
            }
        }
        return 300;
    };
    TestOwner owner;
    auto& label = *owner.make<Label>();
    label.setBounds(Rect(0, 0, 300, 30));
    label.setText("Ln 1, Ch 1");
    label.setTextColor(BLRgba32(0xFF000000u));
    EXPECT_EQ(label.textAlignment(), TextAlignment::Center);
    EXPECT_GT(firstInkColumn(label), 80);
    label.setTextAlignment(TextAlignment::Left);
    EXPECT_LT(firstInkColumn(label), 10);
    label.setTextAlignment(TextAlignment::Right);
    EXPECT_GT(firstInkColumn(label), 200);
}

// Edits carry color runs and decorations along, so they stay on their characters until reset.
TEST(TextControlRuns, EditsMoveRunsAndDecorations) {
    TestOwner owner;
    auto& control = *owner.make<TextControl>();
    control.setText(u"alpha beta gamma");
    const Color red(1.0f, 0.0f, 0.0f, 1.0f);
    control.setColorRuns({ text::TextColorRun{ 0, 5, red }, text::TextColorRun{ 6, 4, red }, text::TextColorRun{ 11, 5, red } });
    text::TextDecoration squiggle;
    squiggle.start = 11;
    squiggle.length = 5;
    control.setDecorations({ squiggle });

    control.model().insert(0, u"xx");   // before everything: all shift
    ASSERT_EQ(control.colorRuns().size(), 3u);
    EXPECT_EQ(control.colorRuns()[0].start, 2u);
    EXPECT_EQ(control.colorRuns()[2].start, 13u);
    EXPECT_EQ(control.decorations()[0].start, 13u);

    control.model().insert(10, u"!");   // inside "beta" (now 8..12): it grows
    EXPECT_EQ(control.colorRuns()[1].start, 8u);
    EXPECT_EQ(control.colorRuns()[1].length, 5u);
    EXPECT_EQ(control.colorRuns()[2].start, 14u);

    control.model().remove(text::TextRange(8, 5));   // all of "be!ta": its run goes
    ASSERT_EQ(control.colorRuns().size(), 2u);
    EXPECT_EQ(control.colorRuns()[1].start, 9u);
    EXPECT_EQ(control.colorRuns()[1].length, 5u);

    control.model().remove(text::TextRange(5, 6));   // across the end of "alpha" into "gamma"
    ASSERT_EQ(control.colorRuns().size(), 2u);
    EXPECT_EQ(control.colorRuns()[0].start, 2u);
    EXPECT_EQ(control.colorRuns()[0].length, 3u);
    EXPECT_EQ(control.colorRuns()[1].start, 5u);
    EXPECT_EQ(control.colorRuns()[1].length, 3u);
    EXPECT_EQ(control.decorations()[0].start, 5u);
    EXPECT_EQ(control.decorations()[0].length, 3u);
}

namespace {
    // Lays text out from scratch and compares every line with engine's.
    void expectSameAsFresh(const text::TextLayoutEngine& engine, const std::u16string& value,
            const std::vector<text::TextFontRun>& runs, const std::vector<text::TextFold>& folds, const char* step) {
        const Font font = FontManager::monospaceFont(14.0f);
        text::TextLayoutEngine fresh;
        text::TextStorage storage(value);
        ASSERT_TRUE(fresh.update(storage, font, 500.0f, 400.0f, true, runs, folds));
        ASSERT_EQ(engine.lineCount(), fresh.lineCount()) << step;
        for (std::size_t i = 0; i < fresh.lineCount(); ++i) {
            EXPECT_EQ(engine.lineStart(i), fresh.lineStart(i)) << step << " line " << i;
            EXPECT_EQ(engine.lineLength(i), fresh.lineLength(i)) << step << " line " << i;
            EXPECT_EQ(engine.lineNumber(i), fresh.lineNumber(i)) << step << " line " << i;
            EXPECT_FLOAT_EQ(engine.lineTop(i), fresh.lineTop(i)) << step << " line " << i;
        }
        EXPECT_FLOAT_EQ(engine.contentHeight(), fresh.contentHeight()) << step;
        EXPECT_EQ(engine.whitespaceMarks(0.0f, 100000.0f).size(), fresh.whitespaceMarks(0.0f, 100000.0f).size()) << step;
        EXPECT_EQ(engine.placeholderRects(0.0f, 100000.0f).size(), fresh.placeholderRects(0.0f, 100000.0f).size()) << step;
    }
}

// An edit re-lays out only the lines it touched - and ends up exactly where laying everything out
// again would.
TEST(TextLayoutEngineEdits, EditsMatchAFreshLayout) {
    const Font font = FontManager::monospaceFont(14.0f);
    text::TextLayoutEngine engine;
    std::u16string value;
    for (int i = 0; i < 60; ++i) {
        value += u"line " + newui::utf8ToUtf16(std::to_string(i)) + u" {\r\n  body\n}\n";
    }
    std::vector<text::TextFontRun> runs;
    std::vector<text::TextFold> folds;
    text::TextFold fold;   // the second block, collapsed
    fold.start = value.find(u"{", value.find(u"line 1 ")) + 1;
    fold.length = value.find(u"}", fold.start) - fold.start;
    fold.collapsed = true;
    folds.push_back(fold);

    auto apply = [&](const char* step) {
        text::TextStorage storage(value);
        ASSERT_TRUE(engine.update(storage, font, 500.0f, 400.0f, true, runs, folds));
        expectSameAsFresh(engine, value, runs, folds, step);
    };
    apply("initial");

    auto edit = [&](std::size_t at, std::size_t removed, const std::u16string& inserted) {
        value.replace(at, removed, inserted);
        const std::ptrdiff_t delta = static_cast<std::ptrdiff_t>(inserted.size()) - static_cast<std::ptrdiff_t>(removed);
        for (text::TextFold& f : folds) {
            if (f.start >= at + removed) {
                f.start = static_cast<std::size_t>(static_cast<std::ptrdiff_t>(f.start) + delta);
            }
        }
    };

    edit(value.find(u"line 30") + 4, 0, u"X");
    apply("typing mid-document");
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 1u);

    edit(value.find(u"line 40") + 7, 0, u"\n");
    apply("inserting a line break");
    EXPECT_EQ(engine.layoutsBuiltLastUpdate(), 2u);

    const std::size_t joinAt = value.find(u"\n", value.find(u"line 45"));
    edit(joinAt - 1, 2, u"");   // the \r\n
    apply("deleting a CRLF, joining lines");

    edit(0, 0, u"// top\n");
    apply("inserting before everything (and the fold)");

    edit(value.size() - 2, 2, u"");
    apply("deleting at the end");

    edit(folds[0].start - 1, 0, u"Y");   // just before the collapsed fold's line content
    apply("typing on the fold's line");

    runs.push_back(text::TextFontRun{ value.find(u"line 50"), 4, true });
    apply("a font run added");
    edit(value.find(u"line 50") + 2, 0, u"Z");
    runs[0].length += 1;
    apply("typing inside a font run");

    folds[0].collapsed = false;
    apply("fold expanded");
}

// Top, middle and bottom put the text block at the top, the middle and the bottom of a Label's height.
TEST(LabelAlignment, VerticalAlignmentPlacesTheTextBlock) {
    auto firstInkRow = [](Label& label) {
        BLImage image(300, 60, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            label.paintStyle(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 300; ++x) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
                if ((row[x] & 0xFF) < 128) {
                    return y;
                }
            }
        }
        return 60;
    };
    TestOwner owner;
    auto& label = *owner.make<Label>();
    label.setBounds(Rect(0, 0, 300, 60));
    label.setText("Hxg");
    label.setTextColor(BLRgba32(0xFF000000u));
    EXPECT_EQ(label.verticalTextAlignment(), VerticalTextAlignment::Middle);
    const int middle = firstInkRow(label);
    label.setVerticalTextAlignment(VerticalTextAlignment::Top);
    const int top = firstInkRow(label);
    label.setVerticalTextAlignment(VerticalTextAlignment::Bottom);
    const int bottom = firstInkRow(label);
    EXPECT_LT(top, 10);
    EXPECT_GT(middle, top + 10);
    EXPECT_GT(bottom, middle + 10);
}

// A Button's text follows its alignment both ways; centered is unchanged.
TEST(LabelAlignment, ButtonTextAlignsBothWays) {
    auto inkBox = [](Button& button, int& left, int& top) {
        BLImage image(300, 60, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            button.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        left = 300;
        top = 60;
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 300; ++x) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
                if ((row[x] & 0xFF) < 128) {
                    left = std::min(left, x);
                    top = std::min(top, y);
                }
            }
        }
    };
    TestOwner owner;
    auto& button = *owner.make<Button>();
    button.setBounds(Rect(0, 0, 300, 60));
    button.setText("Hxg");
    button.setTextColor(BLRgba32(0xFF000000u));
    int centerLeft = 0, centerTop = 0, left = 0, top = 0;
    inkBox(button, centerLeft, centerTop);
    EXPECT_GT(centerLeft, 100);
    button.setTextAlignment(TextAlignment::Left);
    button.setVerticalTextAlignment(VerticalTextAlignment::Top);
    inkBox(button, left, top);
    EXPECT_LT(left, 12);
    EXPECT_LT(top, centerTop - 10);
    button.setTextAlignment(TextAlignment::Right);
    button.setVerticalTextAlignment(VerticalTextAlignment::Bottom);
    inkBox(button, left, top);
    EXPECT_GT(left, 200);
    EXPECT_GT(top, centerTop + 10);
}

namespace {
    template <typename Painted>
    void inkOf(Painted& view, int& left, int& top, int& right) {
        BLImage image(300, 60, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            view.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        left = 300;
        top = 60;
        right = -1;
        for (int y = 0; y < 60; ++y) {
            for (int x = 0; x < 300; ++x) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
                if ((row[x] & 0xFF) < 128) {
                    left = std::min(left, x);
                    top = std::min(top, y);
                    right = std::max(right, x);
                }
            }
        }
    }
}

TEST(LabelAlignment, ToolbarButtonTextAlignsBothWays) {
    TestOwner owner;
    auto& button = *owner.make<ToolbarButton>();
    button.setBounds(Rect(0, 0, 300, 60));
    button.setText("Hxg");
    button.setTextColor(BLRgba32(0xFF000000u));
    int centerLeft, centerTop, left, top, right;
    inkOf(button, centerLeft, centerTop, right);
    EXPECT_GT(centerLeft, 100);
    button.setTextAlignment(TextAlignment::Left);
    button.setVerticalTextAlignment(VerticalTextAlignment::Top);
    inkOf(button, left, top, right);
    EXPECT_LT(left, 12);
    EXPECT_LT(top, centerTop - 10);
    button.setTextAlignment(TextAlignment::Right);
    button.setVerticalTextAlignment(VerticalTextAlignment::Bottom);
    inkOf(button, left, top, right);
    EXPECT_GT(left, 200);
    EXPECT_GT(top, centerTop + 10);
}

TEST(LabelAlignment, TextFieldTextAlignsBothWays) {
    TestOwner owner;
    auto& field = *owner.make<TextField>();
    field.setBounds(Rect(0, 0, 300, 60));
    field.setText(u"Hxg");
    int topLeft, topTop, left, top, right;
    inkOf(field, topLeft, topTop, right);   // the default: top-left, as the field has always drawn
    EXPECT_LT(topLeft, 12);
    EXPECT_LT(topTop, 12);
    field.setTextAlignment(TextAlignment::Center);
    field.setVerticalTextAlignment(VerticalTextAlignment::Middle);
    inkOf(field, left, top, right);
    EXPECT_GT(left, 100);
    EXPECT_LT(right, 200);
    EXPECT_GT(top, topTop + 10);
    field.setTextAlignment(TextAlignment::Right);
    field.setVerticalTextAlignment(VerticalTextAlignment::Bottom);
    inkOf(field, left, top, right);
    EXPECT_GT(left, 200);
    EXPECT_GT(top, 35);
    // A click where the text now is lands in the text, not at its old place.
    field.controller().handleMouseDown(Point(float(right) - 2.0f, float(top) + 4.0f), 1u, 0u);
    EXPECT_GT(field.controller().caret().position().offset(), size_t(0));
}

TEST(LabelAlignment, ToggleGlyphIsPlacedInsideTheView) {
    auto paintedBox = [](Toggle& toggle, int& left, int& top, int& right, int& bottom) {
        BLImage image(100, 40, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.fill_all(BLRgba32(0xFFFFFFFFu));
            toggle.paintStyle(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        left = 100;
        top = 40;
        right = -1;
        bottom = -1;
        for (int y = 0; y < 40; ++y) {
            for (int x = 0; x < 100; ++x) {
                const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
                if (row[x] != 0xFFFFFFFFu) {
                    left = std::min(left, x);
                    top = std::min(top, y);
                    right = std::max(right, x);
                    bottom = std::max(bottom, y);
                }
            }
        }
    };
    TestOwner owner;
    auto& toggle = *owner.make<Toggle>();
    toggle.setStyle(std::make_unique<FluentCheckBoxStyle>());
    toggle.setBounds(Rect(0, 0, 100, 40));
    toggle.setChecked(true);
    int left, top, right, bottom;
    paintedBox(toggle, left, top, right, bottom);
    EXPECT_GE(right - left, 90);   // unchanged: fills the whole view
    toggle.setGlyphAlignment(TextAlignment::Left);
    toggle.setVerticalGlyphAlignment(VerticalTextAlignment::Top);
    paintedBox(toggle, left, top, right, bottom);
    EXPECT_LE(left, 2);
    EXPECT_LE(top, 2);
    EXPECT_LE(right, 42);
    EXPECT_LE(bottom, 42);
    toggle.setGlyphAlignment(TextAlignment::Right);
    toggle.setVerticalGlyphAlignment(VerticalTextAlignment::Bottom);
    paintedBox(toggle, left, top, right, bottom);
    EXPECT_GE(left, 58);
    EXPECT_GE(right, 97);
    toggle.setGlyphAlignment(TextAlignment::Center);
    toggle.setVerticalGlyphAlignment(VerticalTextAlignment::Middle);
    paintedBox(toggle, left, top, right, bottom);
    EXPECT_GE(left, 28);
    EXPECT_LE(right, 72);
}

TEST(TextFoldingControl, TheMarkColumnWidensTheGutterAndIsOffByDefault) {
    TextFoldingControl control;
    setUp(control, false);
    EXPECT_FALSE(control.markColumnVisible());
    const float before = control.foldingController()->gutterWidth();
    control.setMarkColumnVisible(true);
    EXPECT_TRUE(control.markColumnVisible());
    EXPECT_GT(control.foldingController()->gutterWidth(), before);
    control.setMarkColumnVisible(false);
    EXPECT_EQ(control.foldingController()->gutterWidth(), before);
}

TEST(TextFoldingControl, ClickingTheMarkColumnReportsTheTextLine) {
    TextFoldingControl control;
    setUp(control, false);
    control.setMarkColumnVisible(true);
    control.setGutterMarks({ { 1, GutterMarkKind::Breakpoint }, { 2, GutterMarkKind::CurrentLine } });
    ASSERT_EQ(control.gutterMarks().size(), 2u);

    std::vector<std::size_t> clicked;
    control.foldingController()->onMarginClicked.add([&](TextFoldingController&, std::size_t line) {
        clicked.push_back(line);
        return SyncReturn::Handled;
    });
    control.controller().ensureLayoutUpToDate();
    const text::TextLayoutEngine& engine = control.controller().layoutEngine();
    const float y = engine.lineTop(2) + engine.lineHeight(2) * 0.5f;   // third line, "}"
    control.controller().handleMouseDown(Point(4.0f, y), 1, 0);
    ASSERT_EQ(clicked.size(), 1u);
    EXPECT_EQ(clicked[0], 2u);

    // Past the mark column (on the line numbers) it is a line selection, not a margin click.
    control.controller().handleMouseDown(Point(30.0f, y), 1, 0);
    EXPECT_EQ(clicked.size(), 1u);
}

namespace {
    // Pixels painting control into a 300x200 image that pass `match` (r, g, b).
    template <typename Match>
    std::size_t pixelsWhere(TextFoldingControl& control, Match match) {
        BLImage image(300, 200, BL_FORMAT_PRGB32);
        {
            BLContext ctx(image);
            ctx.clear_all();
            control.paint(ctx);
            ctx.end();
        }
        BLImageData data{};
        image.get_data(&data);
        std::size_t count = 0;
        for (int y = 0; y < 200; ++y) {
            const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + y * data.stride);
            for (int x = 0; x < 300; ++x) {
                const std::uint32_t px = row[x];
                count += match((px >> 16) & 0xFF, (px >> 8) & 0xFF, px & 0xFF) ? 1 : 0;
            }
        }
        return count;
    }
}

// The inlay really paints: its text in its own color over its own background (real pixels, not state).
TEST(TextFoldingControl, AnInlayPaintsItsTextAndBackground) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"x = old;");
    auto red = [](std::uint32_t r, std::uint32_t g, std::uint32_t b) { return r > 150 && g < 80 && b < 80; };
    auto green = [](std::uint32_t r, std::uint32_t g, std::uint32_t b) { return g > 150 && r < 80 && b < 80; };
    EXPECT_EQ(pixelsWhere(control, red), 0u);
    EXPECT_EQ(pixelsWhere(control, green), 0u);

    text::TextInlay inlay;
    inlay.offset = 7;
    inlay.text = u"WWWW";
    inlay.color = Color(1.0f, 0.0f, 0.0f, 1.0f);
    inlay.background = Color(0.0f, 0.8f, 0.0f, 1.0f);
    control.setInlays({ inlay });
    EXPECT_GT(pixelsWhere(control, red), 20u) << "the inlay's text, in its color";
    EXPECT_GT(pixelsWhere(control, green), 50u) << "its background";

    control.setInlays({});
    EXPECT_EQ(pixelsWhere(control, red), 0u);
    EXPECT_EQ(pixelsWhere(control, green), 0u);
}

// ---- multi-cursor (TextController::setCursors) ----

TEST(TextControllerCursors, SetCursorsMakesTheFirstThePrimaryAndKeepsTheRestInOrder) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"aa bb aa cc aa");
    TextController& c = control.controller();
    c.setCursors({ { 6, 8 }, { 0, 2 }, { 12, 14 } });
    ASSERT_TRUE(c.hasExtraCursors());
    const auto all = c.cursors();
    ASSERT_EQ(all.size(), 3u);
    EXPECT_EQ(all[0], (text::TextCursor{ 6, 8 })) << "the primary";
    EXPECT_EQ(all[1], (text::TextCursor{ 0, 2 }));
    EXPECT_EQ(all[2], (text::TextCursor{ 12, 14 }));
    EXPECT_EQ(c.caret().position().offset(), 8u);
    ASSERT_FALSE(c.selection().isEmpty());
    EXPECT_EQ(c.selection().ranges()[0].start(), 6u);
    EXPECT_EQ(c.selection().ranges()[0].length(), 2u);

    c.clearExtraCursors();
    EXPECT_FALSE(c.hasExtraCursors());
    EXPECT_EQ(c.caret().position().offset(), 8u) << "the primary stays";
}

TEST(TextControllerCursors, OverlappingCursorsMergeAndOutOfRangeOnesAreClamped) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"0123456789");
    TextController& c = control.controller();
    c.setCursors({ { 0, 0 }, { 2, 6 }, { 4, 8 }, { 3, 3 }, { 50, 50 }, { 0, 0 } });
    const auto all = c.cursors();
    ASSERT_EQ(all.size(), 3u) << "[2,6) [4,8) and the caret at 3 are one; the two at 0 are one";
    EXPECT_EQ(all[0], (text::TextCursor{ 0, 0 }));
    EXPECT_EQ(all[1], (text::TextCursor{ 2, 8 }));
    EXPECT_EQ(all[2], (text::TextCursor{ 10, 10 }));
}

TEST(TextControllerCursors, ExtraCursorsMoveWithSomeoneElsesEditAndASetTextDropsThem) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"x = a; y = a;");
    TextController& c = control.controller();
    c.setCursors({ { 4, 5 }, { 11, 12 } });
    control.controller().model().insert(0, u"// ");
    const auto all = c.cursors();
    ASSERT_EQ(all.size(), 2u);
    EXPECT_EQ(all[1], (text::TextCursor{ 14, 15 })) << "after the insert, shifted";

    control.setText(u"something else");
    EXPECT_FALSE(c.hasExtraCursors());
}

TEST(TextControllerCursors, CtrlDSelectsTheWordThenAddsEachNextWholeWordOccurrenceWrapping) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"x = ax + x;\nx++;");
    TextController& c = control.controller();
    c.caret().setPosition(text::TextPosition(9));   // at the third "x" ("x = ax + x;": offset 9)
    ASSERT_TRUE(c.addCursorAtNextMatch());
    EXPECT_FALSE(c.hasExtraCursors()) << "the first press only selects the word";
    EXPECT_EQ(c.cursors()[0], (text::TextCursor{ 9, 10 }));

    ASSERT_TRUE(c.addCursorAtNextMatch());
    EXPECT_EQ(c.cursors()[0], (text::TextCursor{ 12, 13 })) << "the next whole-word x, now the primary";
    ASSERT_TRUE(c.addCursorAtNextMatch());
    EXPECT_EQ(c.cursors()[0], (text::TextCursor{ 0, 1 })) << "wrapped to the top; the x inside ax is skipped";
    EXPECT_FALSE(c.addCursorAtNextMatch()) << "every whole-word x has a cursor";
    EXPECT_EQ(c.cursors().size(), 3u);
}

TEST(TextControllerCursors, CtrlDFromASelectionMatchesInsideWordsToo) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"ab xab ab");
    TextController& c = control.controller();
    c.setCursors({ { 0, 2 } });   // a selection the user made, not a Ctrl+D word
    ASSERT_TRUE(c.addCursorAtNextMatch());
    EXPECT_EQ(c.cursors()[0], (text::TextCursor{ 4, 6 })) << "the ab inside xab counts";
}

TEST(TextControllerCursors, ToggleCursorAtAddsAPrimaryCursorAndTakesAnExtraOneAway) {
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"one\ntwo\nthree");
    TextController& c = control.controller();
    c.caret().setPosition(text::TextPosition(1));
    c.toggleCursorAt(5);
    ASSERT_EQ(c.cursors().size(), 2u);
    EXPECT_EQ(c.cursors()[0], (text::TextCursor{ 5, 5 })) << "the new one is primary";
    c.toggleCursorAt(10);
    EXPECT_EQ(c.cursors().size(), 3u);
    c.toggleCursorAt(1);   // the old primary, now an extra cursor: removed
    const auto all = c.cursors();
    ASSERT_EQ(all.size(), 2u);
    EXPECT_EQ(all[0], (text::TextCursor{ 10, 10 }));
    EXPECT_EQ(all[1], (text::TextCursor{ 5, 5 }));
}

TEST(TextControllerCursors, APasteWithOneLinePerCursorGivesEachCursorItsLine) {
    ClipboardTurn turn;
    ASSERT_EQ(turn.problem(), "");
    TextFoldingControl control;
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a = _;\nb = _;\nc = _;");
    TextController& c = control.controller();
    c.setCursors({ { 4, 5 }, { 11, 12 }, { 18, 19 } });
    ASSERT_TRUE(ClipboardTurn::whenFree([&] { return newui::ClipboardManager::setText(u"1\r\n2\r\n3\r\n"); }));
    ASSERT_TRUE(ClipboardTurn::whenFree([&] { return c.paste(); }));
    EXPECT_EQ(control.text(), u"a = 1;\nb = 2;\nc = 3;");

    control.setText(u"x x");
    c.setCursors({ { 0, 1 }, { 2, 3 } });
    ASSERT_TRUE(ClipboardTurn::whenFree([&] { return newui::ClipboardManager::setText(u"p\nq\nr"); }));   // three lines, two cursors
    ASSERT_TRUE(ClipboardTurn::whenFree([&] { return c.paste(); }));
    EXPECT_EQ(control.text(), u"p\nq\nr p\nq\nr") << "the whole text at each";
}

TEST(TextFoldingControl, GutterLabelsStandInForTheLineNumbers) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0.0f, 0.0f, 300.0f, 100.0f));
    control.setText(u"a\nb\n");
    TextFoldingController& folding = *control.foldingController();
    const float plain = folding.gutterWidth();
    folding.setGutterLabels({ { { "1200", "" }, "-" }, { { "", "1201" }, "+" } });
    const float two = folding.gutterWidth();
    EXPECT_GT(two, plain);
    folding.setGutterLabels({ { { "1200" }, "" }, { { "1201" }, "" } });
    EXPECT_LT(folding.gutterWidth(), two);
    folding.setGutterLabels({});
    EXPECT_EQ(folding.gutterWidth(), plain);
}

TEST(TextFoldingControl, ClickableGutterLabelsAreAutomationItems) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0.0f, 0.0f, 300.0f, 100.0f));
    control.setText(u"a\nb\nc\n");
    TextFoldingController& folding = *control.foldingController();
    std::vector<GutterLabel> labels(3);
    labels[0].sign = "+";
    labels[1].sign = "\xE2\x9C\x93";
    labels[1].clickable = true;
    folding.setGutterLabels(std::move(labels));
    folding.ensureLayoutUpToDate();
    std::vector<AutomationItem> items;
    control.automationItems(items);
    std::vector<AutomationItem> signs;
    for (const AutomationItem& item : items) {
        if (item.kind == "sign") {
            signs.push_back(item);
        }
    }
    ASSERT_EQ(signs.size(), 1u);
    EXPECT_EQ(signs[0].detail, "2");
    EXPECT_EQ(signs[0].text, "\xE2\x9C\x93");
    EXPECT_GT(signs[0].bounds.width(), 0.0f);
    EXPECT_LE(signs[0].bounds.right(), folding.gutterWidth());
}

TEST(TextFoldingControl, ACopyIsWhatTheListenerMakesOfIt) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setText(u"one two");
    std::u16string got;
    control.controller().onCopying.add([&got](TextController&, const text::TextRange& range, std::u16string& copied) {
        got = copied + (range.start() == 4 ? u"!" : u"?");
        copied.clear();   // no copy: the user's clipboard stays
        return SyncReturn::Handled;
    });
    control.selection().setRange(text::TextRange(4, 3));
    EXPECT_FALSE(control.copy());
    EXPECT_EQ(got, u"two!");
}

TEST(TextFoldingControl, ChangeLaneTakesItsOwnWidthAndClicks) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a\nb\nc\nd\ne");
    TextFoldingController& folding = *control.foldingController();
    const float before = folding.gutterWidth();
    folding.setChangeLaneVisible(true);
    EXPECT_GT(folding.gutterWidth(), before);
    folding.setChangeMarks({ { 1, 2, ChangeMarkKind::Changed }, { 4, 0, ChangeMarkKind::Deleted } });
    EXPECT_EQ(folding.changeMarkAt(0), nullptr);
    ASSERT_NE(folding.changeMarkAt(2), nullptr);
    EXPECT_EQ(folding.changeMarkAt(2)->line, 1u);
    ASSERT_NE(folding.changeMarkAt(3), nullptr) << "the line above a deletion answers too";
    EXPECT_EQ(folding.changeMarkAt(3)->kind, ChangeMarkKind::Deleted);
    EXPECT_EQ(folding.changeMarkAt(4)->kind, ChangeMarkKind::Deleted);
    std::vector<AutomationItem> items;
    folding.ensureLayoutUpToDate();
    control.automationItems(items);
    ASSERT_EQ(items.size(), 2u);
    EXPECT_EQ(items[0].kind, "changed");
    EXPECT_EQ(items[0].text, "2");
    EXPECT_EQ(items[1].text, "5");
    EXPECT_GE(items[0].bounds.left(), folding.changeLane().left());
}

TEST(TextFoldingControl, LineLinksSitAtTheRightEdgeAndMoveWithTheirLine) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 400, 200));
    control.setText(u"a\nb\nc\nd");
    TextFoldingController& folding = *control.foldingController();
    folding.setLineLinks({ { 2, 7, { "One", "Two" } }, { 6, 8, { "Three" } } });
    folding.ensureLayoutUpToDate();
    const auto places = folding.linkPlaces();
    ASSERT_EQ(places.size(), 3u);
    EXPECT_FLOAT_EQ(places[1].bounds.right(), folding.textArea().right());
    EXPECT_FLOAT_EQ(places[0].bounds.right(), places[1].bounds.left());
    EXPECT_GT(places[2].bounds.top(), places[0].bounds.top());
    folding.setLineLinkMargin(20.0f);
    EXPECT_FLOAT_EQ(folding.linkPlaces()[1].bounds.right(), folding.textArea().right() - 20.0f);
    std::vector<AutomationItem> items;
    control.automationItems(items);
    ASSERT_EQ(items.size(), 3u);
    EXPECT_EQ(items[1].text, "Two");
    EXPECT_EQ(items[1].detail, "2");

    control.model().insert(0, u"new\n");
    ASSERT_EQ(folding.lineLinks().size(), 2u);
    EXPECT_EQ(folding.lineLinks()[0].offset, 6u);
    control.model().remove(text::TextRange(4, 4));   // "a" and "b"
    ASSERT_EQ(folding.lineLinks().size(), 1u) << "its line is gone";
    EXPECT_EQ(folding.lineLinks()[0].id, 8u);
    EXPECT_EQ(folding.lineLinks()[0].offset, 6u);
}

TEST(TextFoldingControl, ChangeMarksMoveWithLinesAddedAndTakenOut) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a\nb\nc\nd\ne");
    TextFoldingController& folding = *control.foldingController();
    folding.setChangeMarks({ { 1, 1, ChangeMarkKind::Changed }, { 3, 1, ChangeMarkKind::Added } });
    control.model().insert(4, u"x\ny\n");   // before "c", line 2
    EXPECT_EQ(folding.changeMarks()[0].line, 1u);
    EXPECT_EQ(folding.changeMarks()[1].line, 5u);
    control.model().remove(text::TextRange(4, 4));
    EXPECT_EQ(folding.changeMarks()[1].line, 3u);
    control.model().remove(text::TextRange(0, 6));   // "a" to "c"
    EXPECT_EQ(folding.changeMarks()[1].line, 0u);
}

TEST(TextFoldingControl, HeatLaneIsAsWideAsItsLabelsAndTellsItsLines) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a\nb\nc\nd\ne");
    TextFoldingController& folding = *control.foldingController();
    folding.setMarkColumnVisible(true);
    folding.setChangeLaneVisible(true);
    const float before = folding.gutterWidth();
    folding.setHeatMarks({ { 1, 3, 0.5f, "31%" }, { 1, 1, 0.1f, "4%" }, { 2, 1, 0.4f, "4.1%" } });
    EXPECT_FLOAT_EQ(folding.gutterWidth(), before) << "off until it is asked for";
    EXPECT_FALSE(folding.heatLineAt(Point(20.0f, 5.0f)));
    EXPECT_FLOAT_EQ(folding.heatLane().width(), 0.0f);
    folding.setHeatLaneVisible(true);
    const Rect lane = folding.heatLane();
    EXPECT_NEAR(folding.gutterWidth(), before + lane.width(), 1.01f);
    EXPECT_GE(lane.left(), 16.0f) << "right of the mark column, which stays";
    EXPECT_LT(lane.right(), folding.changeLane().left());
    folding.setHeatMarks({ { 1, 3, 0.5f, "31%" }, { 1, 1, 0.1f, "4%" }, { 2, 1, 0.4f, "4%" } });
    EXPECT_LT(folding.heatLane().width(), lane.width());

    folding.ensureLayoutUpToDate();
    const float x = folding.heatLane().left() + 2.0f;
    const float height = folding.layoutEngine().lineTop(1);
    EXPECT_EQ(folding.heatLineAt(Point(x, height * 2.5f)), 2u);
    EXPECT_FALSE(folding.heatLineAt(Point(x, height * 5.5f))) << "below the text";
    EXPECT_FALSE(folding.heatLineAt(Point(folding.textArea().left() + 2.0f, height * 2.5f)));

    std::vector<AutomationItem> items;
    control.automationItems(items);
    ASSERT_EQ(items.size(), 3u);
    EXPECT_EQ(items[0].kind, "heat");
    EXPECT_EQ(items[0].text, "31%");
    EXPECT_EQ(items[0].detail, "2-4");
    EXPECT_EQ(items[2].detail, "3");
    EXPECT_GE(items[0].bounds.left(), folding.heatLane().left());

    // It is drawn: the line's strip has the heat's color, a line without a mark hasn't.
    BLImage image(300, 200, BL_FORMAT_PRGB32);
    BLContext ctx(image);
    folding.drawGutter(ctx);
    ctx.end();
    BLImageData data;
    ASSERT_EQ(image.get_data(&data), BL_SUCCESS);
    const auto pixel = [&](float px, float py) {
        return BLRgba32(reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + static_cast<int>(py) * data.stride)[static_cast<int>(px)]);
    };
    const float strip = folding.heatLane().left() + 6.0f;
    EXPECT_GT(static_cast<int>(pixel(strip, height * 2.5f).r()) - static_cast<int>(pixel(strip, height * 2.5f).b()), 60);
    EXPECT_LT(std::abs(static_cast<int>(pixel(strip, height * 4.5f).r()) - static_cast<int>(pixel(strip, height * 4.5f).b())), 30);
}

TEST(TextFoldingControl, HeatMarksMoveWithLinesAddedAndTakenOut) {
    TestOwner owner;
    auto& control = *owner.make<TextFoldingControl>();
    control.setBounds(Rect(0, 0, 300, 200));
    control.setText(u"a\nb\nc\nd\ne");
    TextFoldingController& folding = *control.foldingController();
    folding.setHeatMarks({ { 1, 3, 0.5f, "31%" }, { 3, 1, 0.5f, "4%" } });
    control.model().insert(4, u"x\ny\n");   // before "c", in the three lines
    EXPECT_EQ(folding.heatMarks()[0].line, 1u);
    EXPECT_EQ(folding.heatMarks()[0].count, 5u);
    EXPECT_EQ(folding.heatMarks()[1].line, 5u);
    control.model().insert(0, u"new\n");
    EXPECT_EQ(folding.heatMarks()[0].line, 2u);
    EXPECT_EQ(folding.heatMarks()[0].count, 5u);
    control.model().remove(text::TextRange(0, control.model().length()));
    EXPECT_EQ(folding.heatMarks()[0].line, 0u);
    EXPECT_EQ(folding.heatMarks()[0].count, 1u);
}

TEST(TextControllerSecure, LaysOutDotsNotTheText) {
    TestOwner owner;
    auto& field = *owner.make<TextField>();
    field.setBounds(Rect(0, 0, 300, 30));
    field.setText(u"iWiW");
    field.inputTraits().setSecureTextEntry(true);
    field.controller().ensureLayoutUpToDate();
    const float one = field.controller().documentRectAt(1).left() - field.controller().documentRectAt(0).left();
    EXPECT_GT(one, 0.0f);
    for (std::size_t i = 1; i < 4; ++i) {   // "i" is as wide as "W"
        EXPECT_NEAR(field.controller().documentRectAt(i + 1).left() - field.controller().documentRectAt(i).left(), one, 0.6f);
    }
    field.setText(u"mm");
    field.controller().ensureLayoutUpToDate();
    EXPECT_NEAR(field.controller().documentRectAt(2).left() - field.controller().documentRectAt(0).left(), 2.0f * one, 0.6f);
}
