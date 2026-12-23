// The message box newui draws on Linux (src/common/messagebox.h) without a compositor: its buttons and what each
// gives, how text wraps, and the views and closing rules buildMessageBox() sets up. Showing one needs a compositor:
// examples/tests/gui/test_dialogs1_gui.py.
#include "newui/controls.h"
#include "newui/dialogs.h"
#include "newui/fontmanager.h"
#include "newui/rootview.h"
#include "../src/common/messagebox.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace newui;

namespace {

    View* findNamed(View& view, const std::string& name) {
        if (view.name() == name) {
            return &view;
        }
        for (View* child : view.childViews()) {
            if (View* found = findNamed(*child, name)) {
                return found;
            }
        }
        return nullptr;
    }

    Button* button(Dialog& dialog, const std::string& name) {
        return dynamic_cast<Button*>(findNamed(dialog.rootView(), name));
    }

    Font font() { return FontManager::uiFont(ControlSize::Regular); }

}

TEST(LinuxMessageBox, ButtonsAreInTheWindowsOrderWithTheirResults) {
    const auto choices = detail::messageBoxChoices(MessageBoxButtons::YesNoCancel);
    ASSERT_EQ(choices.size(), 3u);
    EXPECT_EQ(choices[0].label, "Yes");
    EXPECT_EQ(choices[0].result, DialogResult::Yes);
    EXPECT_EQ(choices[1].result, DialogResult::No);
    EXPECT_EQ(choices[2].result, DialogResult::Cancel);
    EXPECT_EQ(choices[2].name, "messageBoxCancel");

    const auto ari = detail::messageBoxChoices(MessageBoxButtons::AbortRetryIgnore);
    ASSERT_EQ(ari.size(), 3u);
    EXPECT_EQ(ari[0].result, DialogResult::Abort);
    EXPECT_EQ(ari[1].result, DialogResult::Retry);
    EXPECT_EQ(ari[2].result, DialogResult::Ignore);
    EXPECT_EQ(detail::messageBoxChoices(MessageBoxButtons::Ok).size(), 1u);
}

TEST(LinuxMessageBox, EscapeGivesCancelOrOkOrNothing) {
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::Ok), DialogResult::Ok);
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::OkCancel), DialogResult::Cancel);
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::YesNoCancel), DialogResult::Cancel);
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::RetryCancel), DialogResult::Cancel);
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::YesNo), DialogResult::None);
    EXPECT_EQ(detail::messageBoxDismissResult(MessageBoxButtons::AbortRetryIgnore), DialogResult::None);
}

TEST(LinuxMessageBox, ClosingAnOkBoxIsOk) {
    EXPECT_EQ(detail::messageBoxResult(MessageBoxButtons::Ok, DialogResult::Cancel), DialogResult::Ok);
    EXPECT_EQ(detail::messageBoxResult(MessageBoxButtons::OkCancel, DialogResult::Cancel), DialogResult::Cancel);
    EXPECT_EQ(detail::messageBoxResult(MessageBoxButtons::YesNoCancel, DialogResult::No), DialogResult::No);
    EXPECT_EQ(detail::messageBoxResult(MessageBoxButtons::YesNo, DialogResult::Cancel), DialogResult::Cancel);   // app quitting
}

TEST(LinuxMessageBox, ShortTextIsOneLine) {
    const auto lines = detail::wrapText("Save the changes?", font(), 400.0f);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "Save the changes?");
}

TEST(LinuxMessageBox, EmptyTextIsOneEmptyLine) {
    const auto lines = detail::wrapText("", font(), 400.0f);
    ASSERT_EQ(lines.size(), 1u);
    EXPECT_EQ(lines[0], "");
}

TEST(LinuxMessageBox, LineBreaksAreKept) {
    const auto lines = detail::wrapText("one\r\ntwo\n\nfour", font(), 400.0f);
    ASSERT_EQ(lines.size(), 4u);
    EXPECT_EQ(lines[0], "one");
    EXPECT_EQ(lines[1], "two");
    EXPECT_EQ(lines[2], "");
    EXPECT_EQ(lines[3], "four");
}

TEST(LinuxMessageBox, LongTextWrapsBetweenWordsWithinTheWidth) {
    const Font f = font();
    const std::string text = "The quick brown fox jumps over the lazy dog and keeps on running past the edge of the line";
    const float width = 150.0f;
    const auto lines = detail::wrapText(text, f, width);
    ASSERT_GT(lines.size(), 1u);
    std::string joined;
    for (const std::string& line : lines) {
        EXPECT_LE(f.measureText(line).width, width) << line;
        EXPECT_FALSE(line.empty());
        EXPECT_NE(line.front(), ' ') << line;
        joined += (joined.empty() ? "" : " ") + line;
    }
    EXPECT_EQ(joined, text);
}

TEST(LinuxMessageBox, AWordWiderThanALineIsBrokenBetweenCharacters) {
    const Font f = font();
    const std::string word(80, 'W');
    const auto lines = detail::wrapText(word, f, 100.0f);
    ASSERT_GT(lines.size(), 1u);
    std::string joined;
    for (const std::string& line : lines) {
        EXPECT_LE(f.measureText(line).width, 100.0f);
        joined += line;
    }
    EXPECT_EQ(joined, word);
}

TEST(LinuxMessageBox, MultiByteCharactersAreNotSplit) {
    const std::string word = "ééééééééééééééééééééééééééééééééééééééééééééééééé";
    std::string joined;
    for (const std::string& line : detail::wrapText(word, font(), 60.0f)) {
        joined += line;
        for (std::size_t i = 0; i + 1 < line.size(); i += 2) {
            EXPECT_EQ(static_cast<unsigned char>(line[i]), 0xC3u);
        }
        EXPECT_EQ(line.size() % 2, 0u);
    }
    EXPECT_EQ(joined, word);
}

TEST(LinuxMessageBox, BuildsNamedViewsWithTheFirstButtonDefaultAndFocused) {
    Dialog dialog;
    detail::buildMessageBox(dialog, "Save the changes?", "Untitled", MessageBoxButtons::YesNoCancel, MessageBoxIcon::Question);
    EXPECT_EQ(dialog.rootView().name(), "messageBoxRoot");
    EXPECT_NE(findNamed(dialog.rootView(), "messageBoxIcon"), nullptr);
    auto* line = dynamic_cast<Label*>(findNamed(dialog.rootView(), "messageBoxLine0"));
    ASSERT_NE(line, nullptr);
    EXPECT_EQ(line->text(), "Save the changes?");

    Button* yes = button(dialog, "messageBoxYes");
    Button* no = button(dialog, "messageBoxNo");
    Button* cancel = button(dialog, "messageBoxCancel");
    ASSERT_TRUE(yes && no && cancel);
    EXPECT_TRUE(yes->isDefaultControl());
    EXPECT_FALSE(no->isDefaultControl());
    EXPECT_TRUE(cancel->isCancelControl());
    EXPECT_FALSE(yes->isCancelControl());
    EXPECT_EQ(dialog.rootView().focusedSubView(), yes);
}

TEST(LinuxMessageBox, NoIconMeansNoIconView) {
    Dialog dialog;
    detail::buildMessageBox(dialog, "Hi", "T", MessageBoxButtons::Ok, MessageBoxIcon::None);
    EXPECT_EQ(findNamed(dialog.rootView(), "messageBoxIcon"), nullptr);
    Button* ok = button(dialog, "messageBoxOk");
    ASSERT_NE(ok, nullptr);
    EXPECT_TRUE(ok->isDefaultControl());
    EXPECT_TRUE(ok->isCancelControl());   // Escape on an OK-only box is OK
}

TEST(LinuxMessageBox, ItsButtonsAreTheStandardHeight) {
    Dialog dialog;
    detail::buildMessageBox(dialog, "Hi", "T", MessageBoxButtons::OkCancel, MessageBoxIcon::None);
    Button plain;
    EXPECT_FLOAT_EQ(button(dialog, "messageBoxOk")->desiredSize().height, plain.desiredSize().height);
}

TEST(LinuxMessageBox, TheSizeGrowsWithTheTextAndTheButtons) {
    Dialog small, tall, wide;
    const Size a = detail::buildMessageBox(small, "Short.", "T", MessageBoxButtons::Ok, MessageBoxIcon::Information);
    const Size b = detail::buildMessageBox(tall, "Line\nLine\nLine\nLine\nLine", "T", MessageBoxButtons::Ok, MessageBoxIcon::Information);
    const Size c = detail::buildMessageBox(wide, "Short.", "T", MessageBoxButtons::AbortRetryIgnore, MessageBoxIcon::Information);
    EXPECT_GT(b.height, a.height);
    EXPECT_GE(c.width, a.width);
    EXPECT_GE(a.width, 300.0f);
    EXPECT_LE(b.width, 24.0f * 2 + 32.0f + 16.0f + 402.0f);   // never wider than the wrap width allows
}

TEST(LinuxMessageBox, ClickingAButtonClosesWithItsResult) {
    Dialog dialog;
    detail::buildMessageBox(dialog, "Retry?", "T", MessageBoxButtons::RetryCancel, MessageBoxIcon::Warning);
    button(dialog, "messageBoxRetry")->click();
    EXPECT_TRUE(dialog.isClosed());
    EXPECT_EQ(dialog.result(), DialogResult::Retry);
}

TEST(LinuxMessageBox, AYesNoBoxRefusesToCloseWithoutAnAnswer) {
    Dialog dialog;
    detail::buildMessageBox(dialog, "Sure?", "T", MessageBoxButtons::YesNo, MessageBoxIcon::Question);
    bool canClose = true;
    dialog.onClosing(dialog, canClose);
    EXPECT_FALSE(canClose);

    Dialog other;
    detail::buildMessageBox(other, "Sure?", "T", MessageBoxButtons::YesNoCancel, MessageBoxIcon::Question);
    canClose = true;
    other.onClosing(other, canClose);
    EXPECT_TRUE(canClose);
}

TEST(LinuxMessageBox, TheShownHookSeesTheRootView) {
    RootView* seen = nullptr;
    detail::setMessageBoxShownHook([&seen](RootView& root) { seen = &root; });
    Dialog dialog;
    detail::buildMessageBox(dialog, "Hi", "T", MessageBoxButtons::Ok, MessageBoxIcon::None);
    detail::messageBoxShown(dialog.rootView());
    EXPECT_EQ(seen, &dialog.rootView());
    detail::setMessageBoxShownHook(nullptr);
}
