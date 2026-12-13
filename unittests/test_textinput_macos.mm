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
        void key(unsigned short code, NSString* characters) {
            [window() sendEvent:[NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:0 timestamp:0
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
    f.field->controller().setModel(std::make_unique<newui::text::HistoryTextModel>());  // a field has no undo by default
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
