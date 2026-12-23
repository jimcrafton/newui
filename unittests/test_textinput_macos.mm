// The NSTextInputClient side of a RootView's view, typing into a TextField as the input system would.
#import <AppKit/AppKit.h>

#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/texthistory.h"

#include <gtest/gtest.h>

namespace {

    struct Fixture {
        newui::Frame frame;
        newui::TextField* field = nullptr;

        Fixture() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
            field = new newui::TextField();
            frame.rootView().addChild(field);
            field->setBounds(newui::Rect(20, 40, 200, 24));
            frame.rootView().setFocusedSubView(field);
        }

        ~Fixture() { [window() close]; }

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }
        NSView<NSTextInputClient>* view() { return (NSView<NSTextInputClient>*)window().contentView; }
        std::u16string text() { return field->controller().model().text(); }
        std::size_t caret() { return field->controller().caret().position().offset(); }

        void type(NSString* string) { [view() insertText:string replacementRange:NSMakeRange(NSNotFound, 0)]; }
        void compose(NSString* string) {
            [view() setMarkedText:string selectedRange:NSMakeRange(string.length, 0) replacementRange:NSMakeRange(NSNotFound, 0)];
        }
        void key(unsigned short code, NSString* characters, NSEventModifierFlags flags = 0) {
            [window() sendEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0
                                             windowNumber:window().windowNumber context:nil characters:characters
                              charactersIgnoringModifiers:characters isARepeat:NO keyCode:code]];
        }
    };

}

TEST(MacTextInput, OrdinaryKeysStillTypeAndEdit) {
    Fixture f;
    f.key(0, @"a");
    f.key(11, @"b");
    EXPECT_EQ(f.text(), u"ab");
    f.key(51, @"\x7f");  // Backspace
    EXPECT_EQ(f.text(), u"a");
}

TEST(MacTextInput, ComposedTextIsUnderlinedUntilCommittedAndUndoesInOneStep) {
    Fixture f;
    f.field->controller().setModel(new newui::text::HistoryTextModel());  // a field has no undo by default
    f.type(@"x");
    f.field->controller().model().breakCoalescing();
    f.compose(@"´");
    EXPECT_TRUE(f.view().hasMarkedText);
    EXPECT_EQ(f.view().markedRange.location, 1u);
    EXPECT_EQ(f.text(), u"x´");
    EXPECT_EQ(f.field->controller().decorations().size(), 1u);

    f.type(@"é");
    EXPECT_FALSE(f.view().hasMarkedText);
    EXPECT_EQ(f.text(), u"xé");
    EXPECT_EQ(f.caret(), 2u);
    EXPECT_TRUE(f.field->controller().decorations().empty());

    f.field->controller().undo();
    EXPECT_EQ(f.text(), u"x");
}

TEST(MacTextInput, CompositionReplacesTheSelectionAndCanBeAbandonedOrKept) {
    Fixture f;
    f.type(@"hello");
    f.field->controller().selectAll();
    f.compose(@"ni");
    EXPECT_EQ(f.text(), u"ni");
    f.compose(@"");  // abandoned
    EXPECT_FALSE(f.view().hasMarkedText);
    EXPECT_EQ(f.text(), u"");

    f.compose(@"nihao");
    [f.view() unmarkText];
    EXPECT_EQ(f.text(), u"nihao");
    EXPECT_EQ(f.caret(), 5u);
}

TEST(MacTextInput, AnEmojiAndAReplacedRange) {
    Fixture f;
    f.type(@"e");
    // The accent picker: replace the letter just typed.
    [f.view() insertText:@"é" replacementRange:NSMakeRange(0, 1)];
    EXPECT_EQ(f.text(), u"é");
    f.type(@"\U0001F600");
    EXPECT_EQ(f.text(), u"é\U0001F600");
    EXPECT_EQ(f.view().selectedRange.location, 3u);
}

TEST(MacTextInput, TheCaretRectangleIsOnScreenInsideTheField) {
    Fixture f;
    f.type(@"abc");
    const NSRect rect = [f.view() firstRectForCharacterRange:NSMakeRange(3, 0) actualRange:nullptr];
    EXPECT_TRUE(NSPointInRect(rect.origin, f.window().frame));
    EXPECT_GT(rect.size.height, 0);
}

namespace {
    constexpr unsigned short kLeft = 123, kRight = 124, kDown = 125, kUp = 126, kBackspace = 51, kForwardDelete = 117;
    NSString* const kArrow = @"";  // the character is not looked at for these keys
    constexpr NSEventModifierFlags kOption = NSEventModifierFlagOption, kCommand = NSEventModifierFlagCommand;
    constexpr NSEventModifierFlags kShift = NSEventModifierFlagShift;
}

TEST(MacTextKeys, OptionMovesByWordAndCommandToTheLineEnds) {
    Fixture f;
    f.type(@"one two_2, café");
    f.key(kLeft, kArrow, kOption);
    EXPECT_EQ(f.caret(), 11u);
    f.key(kLeft, kArrow, kOption);
    EXPECT_EQ(f.caret(), 4u);
    f.key(kRight, kArrow, kOption);
    EXPECT_EQ(f.caret(), 9u);
    f.key(kLeft, kArrow, kCommand);
    EXPECT_EQ(f.caret(), 0u);
    f.key(kRight, kArrow, kCommand);
    EXPECT_EQ(f.caret(), 15u);
    f.key(kLeft, kArrow, kOption | kShift);
    ASSERT_FALSE(f.field->controller().selection().isEmpty());
    EXPECT_EQ(f.field->controller().selection().ranges()[0].start(), 11u);
    EXPECT_EQ(f.field->controller().selection().ranges()[0].length(), 4u);
    EXPECT_EQ(f.text(), u"one two_2, café");  // none of it typed anything
}

TEST(MacTextKeys, OptionAndCommandDeleteByWordAndToTheLineStart) {
    Fixture f;
    f.type(@"one two three");
    f.key(kBackspace, @"\x7f", kOption);
    EXPECT_EQ(f.text(), u"one two ");
    f.key(kLeft, kArrow, kCommand);
    f.key(kForwardDelete, @"", kOption);
    EXPECT_EQ(f.text(), u" two ");
    f.key(kRight, kArrow, kCommand);
    f.key(kBackspace, @"\x7f", kCommand);
    EXPECT_EQ(f.text(), u"");

    f.type(@"keep this");
    f.field->controller().selectAll();
    f.key(kBackspace, @"\x7f", kOption);
    EXPECT_EQ(f.text(), u"");
}

TEST(MacTextKeys, ArrowsInATextControlReachParagraphsAndTheDocumentEnds) {
    Fixture f;
    auto* editor = new newui::TextControl();
    f.frame.rootView().addChild(editor);
    editor->setBounds(newui::Rect(20, 80, 300, 100));
    f.frame.rootView().setFocusedSubView(editor);
    editor->controller().model().insert(0, u"first\nsecond\nthird");
    const auto caret = [&] { return editor->controller().caret().position().offset(); };

    f.key(kUp, kArrow, kCommand);
    EXPECT_EQ(caret(), 0u);
    f.key(kDown, kArrow, kOption);
    EXPECT_EQ(caret(), 5u);
    f.key(kDown, kArrow, kOption);
    EXPECT_EQ(caret(), 12u);
    f.key(kUp, kArrow, kOption);
    EXPECT_EQ(caret(), 6u);
    f.key(kDown, kArrow, kCommand);
    EXPECT_EQ(caret(), 18u);
}

TEST(MacTextKeys, ControlAEAndKWorkWithinTheParagraph) {
    Fixture f;
    auto* editor = new newui::TextControl();
    f.frame.rootView().addChild(editor);
    editor->setBounds(newui::Rect(20, 80, 300, 100));
    f.frame.rootView().setFocusedSubView(editor);
    editor->controller().model().insert(0, u"first\nsecond\r\nthird");
    const auto caret = [&] { return editor->controller().caret().position().offset(); };
    const auto text = [&] { return editor->controller().model().text(); };
    const auto control = [&](unsigned short code, NSString* characters, NSEventModifierFlags more = 0) {
        f.key(code, characters, NSEventModifierFlagControl | more);
    };

    f.key(kUp, kArrow, kCommand);
    f.key(kRight, kArrow);
    control(0, @"a");
    control(0, @"a");  // already there: stays
    EXPECT_EQ(caret(), 0u);
    control(14, @"e");
    control(14, @"e");
    EXPECT_EQ(caret(), 5u);
    control(0, @"a", kShift);
    ASSERT_FALSE(editor->controller().selection().isEmpty());
    EXPECT_EQ(editor->controller().selection().ranges()[0].length(), 5u);

    control(40, @"k");  // takes the selection
    EXPECT_EQ(text(), u"\nsecond\r\nthird");
    control(40, @"k");  // an empty line: its break
    EXPECT_EQ(text(), u"second\r\nthird");
    f.key(kRight, kArrow);
    control(40, @"k");
    EXPECT_EQ(text(), u"s\r\nthird");
    control(40, @"k");  // both halves of the break
    EXPECT_EQ(text(), u"sthird");
    EXPECT_EQ(caret(), 1u);
    control(40, @"k");
    control(40, @"k");  // at the very end: nothing
    EXPECT_EQ(text(), u"s");
}

TEST(MacTextKeys, ControlIsNotTheShortcutKey) {
    Fixture f;
    f.type(@"abc");
    f.key(0, @"\x01", NSEventModifierFlagControl);
    EXPECT_TRUE(f.field->controller().selection().isEmpty());
    f.key(0, @"a", kCommand);
    EXPECT_FALSE(f.field->controller().selection().isEmpty());
    EXPECT_EQ(f.text(), u"abc");
}

