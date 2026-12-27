// What an input method does to a text control, and what it is told about it (src/linux/wayland/textinput_wayland.h),
// without a compositor.
#include "textinput_wayland.h"

#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/texthistory.h"

#include <gtest/gtest.h>

#include <algorithm>

#include "testowner.h"

using namespace newui;
using namespace newui::detail;

namespace {

    struct Fixture {
        TestOwner owner;
        Frame& frame = *owner.make<Frame>();
        TextField* field = new TextField();
        TextComposition composition;

        Fixture() {
            frame.rootView().addChild(field);
            field->setBounds(Rect(20, 40, 200, 24));
            frame.rootView().setFocusedSubView(field);
        }
        RootView& root() { return frame.rootView(); }
        TextController& control() { return field->controller(); }
        std::u16string text() { return control().model().text(); }
        std::size_t caret() { return control().caret().position().offset(); }
        void setText(const std::u16string& value, std::size_t caretAt) {
            control().model().setText(value);
            control().caret().setPosition(text::TextPosition(caretAt));
        }
        void apply(const TextInputChange& change) {
            applyTextInputChange(root(), composition, change, [] { return true; });
        }
        void preedit(const std::string& value, int at) {
            TextInputChange change;
            change.preedit = value;
            change.cursorBegin = change.cursorEnd = at;
            apply(change);
        }
        void commit(const std::string& value) {
            TextInputChange change;
            change.commit = value;
            apply(change);
        }
        TextInputState state() { return textInputState(root(), composition); }
    };

}

TEST(WaylandTextInput, ComposedTextIsUnderlinedUntilCommittedAndUndoesInOneStep) {
    Fixture f;
    f.control().setModel(new text::HistoryTextModel());
    f.commit("x");
    f.control().model().breakCoalescing();
    f.preedit("に", 3);
    f.preedit("にほん", 6);   // the caret after the second character
    EXPECT_EQ(f.text(), u"xにほん");
    EXPECT_EQ(f.caret(), 3u);
    EXPECT_EQ(f.control().decorations().size(), 1u);
    f.commit("日本");
    EXPECT_EQ(f.text(), u"x日本");
    EXPECT_EQ(f.caret(), 3u);
    EXPECT_FALSE(f.composition.active());
    EXPECT_TRUE(f.control().decorations().empty());
    f.control().undo();
    EXPECT_EQ(f.text(), u"x");
}

// cursor_end past cursor_begin marks the clause being converted: underlined thicker than the rest of what is composed.
TEST(WaylandTextInput, TheClauseBeingConvertedIsUnderlinedThicker) {
    Fixture f;
    f.commit("x");
    TextInputChange change;
    change.preedit = "日本語を";     // the second and third characters are the clause: bytes 3 to 9
    change.cursorBegin = 3;
    change.cursorEnd = 9;
    f.apply(change);
    EXPECT_EQ(f.text(), u"x日本語を");
    EXPECT_EQ(f.caret(), 2u);
    auto marks = f.control().decorations();
    ASSERT_EQ(marks.size(), 3u);
    std::sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    EXPECT_EQ(marks[0].start, 1u);
    EXPECT_EQ(marks[0].length, 1u);
    EXPECT_EQ(marks[1].start, 2u);
    EXPECT_EQ(marks[1].length, 2u);
    EXPECT_GT(marks[1].thickness, marks[0].thickness);
    EXPECT_EQ(marks[2].start, 4u);
    EXPECT_EQ(marks[2].length, 1u);
    EXPECT_EQ(marks[2].thickness, marks[0].thickness);

    f.preedit("日本語を", 12);      // no clause any more: one thin underline
    ASSERT_EQ(f.control().decorations().size(), 1u);
    EXPECT_EQ(f.control().decorations()[0].length, 4u);
    f.commit("日本語を");
    EXPECT_TRUE(f.control().decorations().empty());
}

TEST(WaylandTextInput, OneChangeCanCommitAndComposeOn) {
    Fixture f;
    f.setText(u"ab", 1);
    f.preedit("가", 3);
    TextInputChange next;   // Hangul: the syllable is done, the next has begun
    next.commit = "각";
    next.preedit = "나";
    next.cursorBegin = next.cursorEnd = -1;
    f.apply(next);
    EXPECT_EQ(f.text(), u"a각나b");
    EXPECT_EQ(f.composition.start(), 2u);
    EXPECT_EQ(f.caret(), 3u);
    f.apply(TextInputChange());   // nothing: what was composed goes
    EXPECT_EQ(f.text(), u"a각b");
    EXPECT_EQ(f.caret(), 2u);
    EXPECT_FALSE(f.composition.active());
}

TEST(WaylandTextInput, SurroundingTextIsDeletedByBytes) {
    Fixture f;
    f.setText(u"aé日\U0001F600|bc", 5);   // the caret after the emoji
    TextInputChange change;
    change.deleteBefore = 4 + 3;   // the emoji and the ideograph
    change.deleteAfter = 2;        // "|b"
    change.commit = "X";
    f.apply(change);
    EXPECT_EQ(f.text(), u"aéXc");
    EXPECT_EQ(f.caret(), 3u);
    change = TextInputChange();
    change.deleteBefore = 100;     // no further than the start
    f.apply(change);
    EXPECT_EQ(f.text(), u"c");
}

TEST(WaylandTextInput, TheSelectionIsReplaced) {
    Fixture f;
    f.setText(u"hello", 5);
    f.control().selectAll();
    f.preedit("ni", 2);
    EXPECT_EQ(f.text(), u"ni");
    EXPECT_EQ(f.composition.text(f.root()), u"ni");
    f.composition.finish(f.root());
    EXPECT_EQ(f.text(), u"ni");
    f.control().selectAll();
    f.commit("你");
    EXPECT_EQ(f.text(), u"你");
}

TEST(WaylandTextInput, TheStateHasTheTextWithoutWhatIsComposed) {
    Fixture f;
    f.setText(u"é日b", 2);
    TextInputState state = f.state();
    EXPECT_NE(state.control, nullptr);
    EXPECT_EQ(state.control, f.root().focusedSubView());
    EXPECT_EQ(state.surrounding, "é日b");
    EXPECT_EQ(state.cursor, 5);
    EXPECT_EQ(state.anchor, 5);
    f.preedit("xyz", 1);
    EXPECT_EQ(f.state(), state) << "composing changes nothing around it";
    f.preedit("", 0);
    EXPECT_EQ(f.state(), state);

    f.control().selectAll();
    state = f.state();
    EXPECT_EQ(std::min(state.cursor, state.anchor), 0);
    EXPECT_EQ(std::max(state.cursor, state.anchor), 6);
}

TEST(WaylandTextInput, TheSurroundingTextFitsAMessageAndKeepsWholeCharacters) {
    Fixture f;
    std::u16string text;
    for (int i = 0; i < 3000; ++i) { text += u"\U0001F600"; }
    f.setText(text, 3000);
    for (int odd = 0; odd < 2; ++odd) {
        const TextInputState state = f.state();
        EXPECT_LE(state.surrounding.size(), 4000u);
        EXPECT_GT(state.surrounding.size(), 1000u);
        EXPECT_EQ(state.surrounding.find("\xEF\xBF\xBD"), std::string::npos) << "half a character";
        f.setText(u"x" + text, 3001);
    }
    f.setText(std::u16string(3000, u'日'), 1500);
    f.control().selectAll();
    const TextInputState state = f.state();
    EXPECT_LE(state.surrounding.size(), 4000u);
    EXPECT_GE(state.anchor, 0);
    EXPECT_LE(std::size_t(std::max(state.anchor, state.cursor)), state.surrounding.size());
}

TEST(WaylandTextInput, PasswordsAreNotToldAndReadOnlyTextTakesNothing) {
    Fixture f;
    f.setText(u"secret", 6);
    f.control().inputTraits().setSecureTextEntry(true);
    const TextInputState state = f.state();
    EXPECT_NE(state.control, nullptr);
    EXPECT_EQ(state.control, f.root().focusedSubView());
    EXPECT_FALSE(state.hasSurrounding);
    EXPECT_TRUE(state.surrounding.empty());
    EXPECT_EQ(state.purpose, 8u);   // password
    f.control().inputTraits().setReadOnly(true);
    EXPECT_EQ(f.state().control, nullptr);
    f.control().inputTraits().setReadOnly(false);
    f.root().setFocusedSubView(nullptr);
    EXPECT_EQ(f.state().control, nullptr);
}
