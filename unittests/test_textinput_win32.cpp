// What an input method does to a text control on Windows (src/win32/textinput_win32.h), and what it is told about it, without an
// input method: the changes are applied directly, the messages are sent to the window.
#include "textinput_win32.h"

#include "newui/controls.h"
#include "newui/keyboard_constants.h"
#include "newui/rootview.h"
#include "newui/texthistory.h"
#include "newui/win32/nativehandles.h"
#include "testowner.h"

#include <gtest/gtest.h>

#include <imm.h>

#include <algorithm>
#include <string>
#include <vector>

using namespace newui;
using newui::detail::ImeChange;
using newui::detail::Win32TextInput;

namespace {

    ImeChange composing(const std::u16string& text) {
        ImeChange change;
        change.composition = text;
        change.caret = text.size();
        return change;
    }

    ImeChange chosen(const std::u16string& text) {
        ImeChange change;
        change.result = text;
        return change;
    }

    // Two fields in a hidden window of their own; the first has the focus and an undo history.
    class Win32TextInputTest : public ::testing::Test {
    protected:
        void SetUp() override {
            HINSTANCE module = ::GetModuleHandleW(nullptr);
            parent_ = ::CreateWindowExW(0, L"STATIC", L"", WS_POPUP, 100, 100, 400, 100, nullptr, nullptr, module, nullptr);
            ASSERT_NE(parent_, nullptr);
            root_ = owner_.make<RootView>(win32::toNativeHandle(parent_), win32::toNativeInstance(module), Rect(0, 0, 400, 100), "textInputRoot");
            ASSERT_TRUE(root_->initialize());
            field_ = addField(4);
            other_ = addField(40);
            text().setModel(new text::HistoryTextModel());
            focus(field_);
            input_ = std::make_unique<Win32TextInput>(*root_, window());
        }

        void TearDown() override {
            input_.reset();
            if (root_ != nullptr) {
                root_->free();
            }
            ::DestroyWindow(parent_);
        }

        TextField* addField(float y) {
            auto* field = new TextField();
            root_->addChild(field);
            field->setBounds(Rect(10, y, 350, 24));
            return field;
        }

        HWND window() const { return win32::toHWND(root_->windowHandle()); }
        LRESULT send(UINT message, WPARAM wParam = 0, LPARAM lParam = 0) { return ::SendMessageW(window(), message, wParam, lParam); }
        // Any message makes the window look at the focus again.
        void focus(SubView* view) {
            root_->setFocusedSubView(view);
            send(WM_NULL);
        }
        bool inputMethodOn() const {
            HIMC context = ::ImmGetContext(window());
            if (context == nullptr) {
                return false;
            }
            ::ImmReleaseContext(window(), context);
            return true;
        }

        TextController& text() { return field_->controller(); }
        std::size_t caret() { return text().caret().position().offset(); }
        void setText(const std::u16string& value, std::size_t caretAt) {
            text().model().setText(value);
            text().caret().setPosition(text::TextPosition(caretAt));
        }

        TestOwner owner_;
        HWND parent_ = nullptr;
        RootView* root_ = nullptr;
        TextField* field_ = nullptr;
        TextField* other_ = nullptr;
        std::unique_ptr<Win32TextInput> input_;   // apart from the window's own, to apply changes to
    };

}

TEST(Win32TextInputClause, IsTheFirstRunOfTargets) {
    using Attributes = std::vector<std::uint8_t>;
    using Clause = std::pair<std::size_t, std::size_t>;
    EXPECT_EQ(detail::convertedClause({}), Clause(0, 0));
    EXPECT_EQ(detail::convertedClause(Attributes{ATTR_INPUT, ATTR_INPUT}), Clause(0, 0)) << "typed, nothing converted yet";
    EXPECT_EQ(detail::convertedClause(Attributes{ATTR_CONVERTED, ATTR_TARGET_CONVERTED, ATTR_TARGET_CONVERTED, ATTR_CONVERTED}), Clause(1, 2));
    EXPECT_EQ(detail::convertedClause(Attributes{ATTR_TARGET_NOTCONVERTED, ATTR_TARGET_NOTCONVERTED}), Clause(0, 2));
}

TEST_F(Win32TextInputTest, ComposedTextIsInTheFieldUntilChosenAndUndoesInOneStep) {
    input_->apply(chosen(u"x"));
    text().model().breakCoalescing();
    input_->apply(composing(u"\u306b"));
    input_->apply(composing(u"\u306b\u307b\u3093"));
    EXPECT_EQ(field_->text(), u"x\u306b\u307b\u3093");
    EXPECT_EQ(caret(), 4u);
    EXPECT_EQ(text().decorations().size(), 1u) << "underlined";
    input_->apply(chosen(u"\u65e5\u672c"));
    EXPECT_EQ(field_->text(), u"x\u65e5\u672c");
    EXPECT_EQ(caret(), 3u);
    EXPECT_FALSE(input_->composition().active());
    EXPECT_TRUE(text().decorations().empty());
    text().undo();
    EXPECT_EQ(field_->text(), u"x");
}

TEST_F(Win32TextInputTest, TheClauseBeingConvertedIsUnderlinedThicker) {
    ImeChange change = composing(u"\u65e5\u672c\u8a9e\u3092");
    change.clauseStart = 1;
    change.clauseLength = 2;
    input_->apply(change);
    auto marks = text().decorations();
    ASSERT_EQ(marks.size(), 3u);
    std::sort(marks.begin(), marks.end(), [](const auto& a, const auto& b) { return a.start < b.start; });
    EXPECT_EQ(marks[1].start, 1u);
    EXPECT_EQ(marks[1].length, 2u);
    EXPECT_GT(marks[1].thickness, marks[0].thickness);
}

TEST_F(Win32TextInputTest, AKoreanSyllableIsChosenWhileTheNextIsComposed) {
    setText(u"ab", 1);
    input_->apply(composing(u"\uac00"));
    ImeChange next = composing(u"\ub098");
    next.result = u"\uac01";
    input_->apply(next);
    EXPECT_EQ(field_->text(), u"a\uac01\ub098b");
    EXPECT_EQ(input_->composition().start(), 2u);
    input_->apply(ImeChange());
    EXPECT_EQ(field_->text(), u"a\uac01" u"b") << "given up: what was composed goes";
    EXPECT_EQ(caret(), 2u);
    EXPECT_FALSE(input_->composition().active());
}

TEST_F(Win32TextInputTest, ComposingReplacesTheSelectionAndAnEmojiArrivesWhole) {
    setText(u"hello", 5);
    text().selectAll();
    input_->apply(composing(u"ni"));
    EXPECT_EQ(field_->text(), u"ni");
    input_->apply(chosen(u"\xd83d\xde00"));
    EXPECT_EQ(field_->text(), u"\xd83d\xde00");
}

TEST_F(Win32TextInputTest, MovingTheFocusOrClickingKeepsWhatIsComposed) {
    input_->apply(composing(u"nihao"));
    root_->setFocusedSubView(other_);
    input_->update();
    EXPECT_FALSE(input_->composition().active());
    EXPECT_EQ(field_->text(), u"nihao");
    EXPECT_EQ(other_->text(), u"");
    EXPECT_TRUE(text().decorations().empty());

    root_->setFocusedSubView(field_);
    input_->apply(composing(u"ma"));
    LRESULT result = 0;
    EXPECT_FALSE(input_->handleMessage(WM_LBUTTONDOWN, MK_LBUTTON, 0, result)) << "the click itself still goes on";
    EXPECT_FALSE(input_->composition().active());
    EXPECT_EQ(field_->text(), u"nihaoma");
}

TEST_F(Win32TextInputTest, AFieldRemovedWhileComposingIsForgotten) {
    input_->apply(composing(u"ni"));
    root_->removeChild(field_);
    field_->free();
    field_ = nullptr;
    input_->update();
    EXPECT_FALSE(input_->composition().active());
    root_->setFocusedSubView(other_);
    input_->apply(chosen(u"\u4f60"));
    EXPECT_EQ(other_->text(), u"\u4f60");
}

TEST_F(Win32TextInputTest, TheInputMethodIsOnOnlyForAControlThatTakesText) {
    if (::GetSystemMetrics(SM_IMMENABLED) == 0) {
        GTEST_SKIP() << "no input method support in this session";
    }
    EXPECT_TRUE(inputMethodOn());
    focus(nullptr);
    EXPECT_FALSE(inputMethodOn()) << "a letter typed on a canvas is a shortcut";
    focus(other_);
    EXPECT_TRUE(inputMethodOn());
    other_->controller().inputTraits().setSecureTextEntry(true);
    send(WM_NULL);
    EXPECT_FALSE(inputMethodOn()) << "a password";
    other_->controller().inputTraits().setSecureTextEntry(false);
    other_->controller().inputTraits().setReadOnly(true);
    send(WM_NULL);
    EXPECT_FALSE(inputMethodOn()) << "read-only";
}

TEST_F(Win32TextInputTest, ItsWindowsGoToTheCaretAndFollowIt) {
    setText(u"abcdef", 6);
    IMECHARPOSITION at = {};
    at.dwSize = sizeof(at);
    ASSERT_NE(send(WM_IME_REQUEST, IMR_QUERYCHARPOSITION, reinterpret_cast<LPARAM>(&at)), 0);
    const Rect expected = detail::caretScreenRect(*root_, 6);
    EXPECT_EQ(at.pt.x, LONG(expected.left()));
    EXPECT_EQ(at.pt.y, LONG(expected.top()));
    EXPECT_GT(at.cLineHeight, 0u);
    const Rect field = field_->screenBounds();
    EXPECT_GE(at.pt.x, LONG(field.left()));
    EXPECT_GE(at.pt.y, LONG(field.top()));
    EXPECT_LT(at.pt.y, LONG(field.top() + field.height()));

    HIMC context = ::ImmGetContext(window());
    if (context == nullptr) {
        GTEST_SKIP() << "no input method support in this session";
    }
    send(WM_IME_STARTCOMPOSITION);
    COMPOSITIONFORM form = {};
    EXPECT_TRUE(::ImmGetCompositionWindow(context, &form));
    POINT client = at.pt;
    ::ScreenToClient(window(), &client);
    EXPECT_EQ(form.ptCurrentPos.x, client.x);
    EXPECT_EQ(form.ptCurrentPos.y, client.y);

    text().caret().setPosition(text::TextPosition(0));
    send(WM_IME_STARTCOMPOSITION);
    EXPECT_TRUE(::ImmGetCompositionWindow(context, &form));
    EXPECT_LT(form.ptCurrentPos.x, client.x);
    CANDIDATEFORM candidates = {};
    EXPECT_TRUE(::ImmGetCandidateWindow(context, 0, &candidates));
    EXPECT_EQ(candidates.dwStyle, DWORD(CFS_EXCLUDE));
    EXPECT_EQ(candidates.ptCurrentPos.x, form.ptCurrentPos.x);
    EXPECT_GT(candidates.rcArea.bottom, candidates.rcArea.top);
    ::ImmReleaseContext(window(), context);
}

TEST_F(Win32TextInputTest, AKeyTheInputMethodTookIsNotAKeyPress) {
    std::vector<std::uint32_t> keys;
    root_->onKeyDown.add([&keys](View&, std::uint32_t, int, int, std::uint32_t code) {
        keys.push_back(code);
        return SyncReturn::Ignored;
    });
    send(WM_KEYDOWN, VK_PROCESSKEY, 1);
    EXPECT_TRUE(keys.empty());
    send(WM_KEYDOWN, VK_HOME, 1);
    EXPECT_EQ(keys.size(), 1u);
}

TEST_F(Win32TextInputTest, ACompositionMessageWithNothingInItLeavesTheTextAlone) {
    setText(u"abc", 3);
    send(WM_IME_STARTCOMPOSITION);
    send(WM_IME_COMPOSITION, 0, 0);
    send(WM_IME_ENDCOMPOSITION);
    EXPECT_EQ(field_->text(), u"abc");
    EXPECT_EQ(caret(), 3u);
}
