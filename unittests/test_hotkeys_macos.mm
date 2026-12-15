// Action hotkeys on the Mac: key events sent to a window holding a focused TextField.
#import <AppKit/AppKit.h>

#include "newui/action.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/uiinputmanager.h"

#include <gtest/gtest.h>

namespace {

    struct Fixture {
        newui::Frame frame;
        newui::TextField* field = nullptr;
        newui::Action action{ "test" };
        int performed = 0;

        Fixture() {
            [NSApplication sharedApplication];
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
            field = new newui::TextField();
            frame.rootView().addChild(field);
            field->setBounds(newui::Rect(20, 40, 200, 24));
            frame.rootView().setFocusedSubView(field);
            action.onActionPerformed.add([this](newui::Action&) {
                ++performed;
                return newui::SyncReturn::Handled;
            });
            newui::UIInputManager::instance().registerAction(&action);
        }

        ~Fixture() {
            newui::UIInputManager::instance().unregisterAction(&action);
            [window() close];
        }

        NSWindow* window() { return (__bridge NSWindow*)frame.frameHandle(); }
        std::u16string text() { return field->controller().model().text(); }

        NSEvent* key(unsigned short code, NSString* characters, NSEventModifierFlags flags) {
            return [NSEvent keyEventWithType:NSEventTypeKeyDown location:NSZeroPoint modifierFlags:flags timestamp:0
                                windowNumber:window().windowNumber context:nil characters:characters
                 charactersIgnoringModifiers:characters isARepeat:NO keyCode:code];
        }
        void press(unsigned short code, NSString* characters, NSEventModifierFlags flags = 0) {
            [window() sendEvent:key(code, characters, flags)];
        }
        // What NSApplication does first with a Command or Control key.
        BOOL equivalent(unsigned short code, NSString* characters, NSEventModifierFlags flags) {
            return [window() performKeyEquivalent:key(code, characters, flags)];
        }
    };

}

TEST(MacHotkeys, AMatchedKeyPerformsAndIsNotTyped) {
    Fixture f;
    f.action.setHotkey(newui::vkLetterB);
    f.press(0, @"a");
    f.press(11, @"b");
    EXPECT_EQ(f.performed, 1);
    EXPECT_EQ(f.text(), u"a");
}

TEST(MacHotkeys, CtrlInAHotkeyIsCommandAndModifiersMustMatchExactly) {
    Fixture f;
    f.action.setHotkey(newui::vkLetterC, newui::kmCtrl);
    EXPECT_TRUE(f.equivalent(8, @"c", NSEventModifierFlagCommand));
    EXPECT_EQ(f.performed, 1);
    EXPECT_FALSE(f.equivalent(8, @"c", NSEventModifierFlagControl));
    EXPECT_FALSE(f.equivalent(8, @"C", NSEventModifierFlagCommand | NSEventModifierFlagShift));
    EXPECT_EQ(f.performed, 1);

    f.action.setHotkey(newui::vkLetterC, newui::kmMacControl);
    EXPECT_TRUE(f.equivalent(8, @"c", NSEventModifierFlagControl));
    EXPECT_EQ(f.performed, 2);
}

TEST(MacHotkeys, ShiftedDigitsAndFunctionKeysMatch) {
    Fixture f;
    f.action.setHotkey(newui::vkNumber3, newui::kmCtrl | newui::kmShift);
    EXPECT_TRUE(f.equivalent(20, @"#", NSEventModifierFlagCommand | NSEventModifierFlagShift));
    EXPECT_EQ(f.performed, 1);

    f.action.setHotkey(newui::vkF1, newui::kmUndefined);  // the one-argument form keeps the mask
    f.press(122, @"\uF704", NSEventModifierFlagFunction);
    EXPECT_EQ(f.performed, 2);
}

TEST(MacHotkeys, ADisabledActionStillUsesUpItsKey) {
    Fixture f;
    f.action.setHotkey(newui::vkLetterB);
    f.action.setEnabled(false);
    f.press(11, @"b");
    EXPECT_EQ(f.performed, 0);
    EXPECT_EQ(f.text(), u"");
}

TEST(MacHotkeys, NothingMatchesOnceUnregistered) {
    Fixture f;
    f.action.setHotkey(newui::vkLetterB);
    newui::UIInputManager::instance().unregisterAction(&f.action);
    f.press(11, @"b");
    EXPECT_EQ(f.performed, 0);
    EXPECT_EQ(f.text(), u"b");
}
