// Composing text in a view that is no text control (newui/textinputclient.h), without an input method.
#include "../src/textcomposition.h"

#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

#include "testowner.h"

using namespace newui;
using newui::detail::TextComposition;

namespace {

    class PlainText : public TextInputClient {
    public:
        std::u16string all;
        text::TextRange selected{0, 0};
        bool atStart = false;
        text::TextRange composed{0, 0}, clause{0, 0};
        int open = 0, groups = 0;

        std::size_t inputLength() const override { return all.size(); }
        std::u16string inputText(const text::TextRange& range) const override { return all.substr(range.start(), range.length()); }
        text::TextRange inputSelection() const override { return selected; }
        bool caretAtSelectionStart() const override { return atStart; }
        void selectInput(const text::TextRange& range) override { selected = range; }
        void replaceInput(const text::TextRange& range, const std::u16string& text) override { all.replace(range.start(), range.length(), text); }
        void beginComposition() override { ++open; ++groups; }
        void endComposition() override { --open; }
        void markComposition(const text::TextRange& marked, const text::TextRange& converted) override {
            composed = marked;
            clause = converted;
        }
        Rect caretScreenBounds(std::size_t offset) const override { return Rect(100.0f + 10.0f * float(offset), 50.0f, 1.0f, 20.0f); }
    };

    class TextInputClientTest : public ::testing::Test {
    protected:
        void SetUp() override {
            for (SubView* view : {canvas_, other_}) {
                view->setAcceptsFocus(true);
                root().addChild(view);
            }
            canvas_->setTextInputClient(&text_);
            root().setFocusedSubView(canvas_);
        }
        RootView& root() { return frame_.rootView(); }

        TestOwner owner_;
        Frame& frame_ = *owner_.make<Frame>();
        SubView* canvas_ = new SubView();
        SubView* other_ = new SubView();
        PlainText text_;
        TextComposition composition_;
    };

}

TEST_F(TextInputClientTest, OnlyAViewWithATextHasOne) {
    EXPECT_NE(detail::focusedText(root()), nullptr);
    root().setFocusedSubView(other_);
    EXPECT_EQ(detail::focusedText(root()), nullptr) << "letters there are shortcuts";
    root().setFocusedSubView(canvas_);
    canvas_->setTextInputClient(nullptr);
    EXPECT_EQ(detail::focusedText(root()), nullptr);
}

TEST_F(TextInputClientTest, ComposedTextReplacesTheSelectionAndIsMarked) {
    text_.all = u"one two";
    text_.selected = text::TextRange(4, 3);
    composition_.set(root(), u"\u306b\u307b\u3093", 3, 1, 2);
    EXPECT_EQ(text_.all, u"one \u306b\u307b\u3093");
    EXPECT_EQ(text_.selected, text::TextRange(7, 0));
    EXPECT_EQ(text_.composed, text::TextRange(4, 3));
    EXPECT_EQ(text_.clause, text::TextRange(5, 2));
    composition_.set(root(), u"\u65e5", 1);
    EXPECT_EQ(text_.all, u"one \u65e5");
    EXPECT_TRUE(text_.clause.isEmpty());
    composition_.finish(root());
    EXPECT_EQ(text_.all, u"one \u65e5");
    EXPECT_TRUE(text_.composed.isEmpty());
    EXPECT_EQ(text_.open, 0);
    EXPECT_EQ(text_.groups, 1) << "one undo step";
}

TEST_F(TextInputClientTest, ComposingNothingTakesItOut) {
    text_.all = u"ab";
    text_.selected = text::TextRange(1, 0);
    composition_.set(root(), u"\u306b", 1);
    composition_.set(root(), u"", 0);
    EXPECT_EQ(text_.all, u"ab");
    EXPECT_FALSE(composition_.active());
    EXPECT_EQ(text_.open, 0);
}

TEST_F(TextInputClientTest, ACompositionIsLostWithTheFocusOrTheText) {
    composition_.set(root(), u"\u306b", 1);
    EXPECT_FALSE(composition_.lost(root()));
    root().setFocusedSubView(other_);
    EXPECT_TRUE(composition_.lost(root()));
    composition_.finish(root());
    EXPECT_EQ(text_.all, u"\u306b") << "kept, though another view has the focus";
    EXPECT_EQ(text_.open, 0);

    root().setFocusedSubView(canvas_);
    composition_.set(root(), u"\u307b", 1);
    PlainText next;
    canvas_->setTextInputClient(&next);
    EXPECT_TRUE(composition_.lost(root())) << "the view edits another text now";
    composition_.finish(root());
    EXPECT_TRUE(next.all.empty());
    EXPECT_EQ(next.open, 0);
    canvas_->setTextInputClient(nullptr);
}

TEST_F(TextInputClientTest, TheCaretsPlaceIsTheTexts) {
    text_.all = u"abc";
    EXPECT_EQ(detail::caretScreenRect(root(), 2).left(), 120.0f);
    EXPECT_EQ(detail::caretScreenRect(root(), 99).left(), 130.0f) << "at most at its end";
}
