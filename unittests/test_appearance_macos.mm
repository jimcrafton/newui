// Light/Dark on the Mac: flipping the application's appearance under a live window.
#import <AppKit/AppKit.h>

#include "newui/application.h"
#include "newui/controls.h"
#include "newui/frame.h"
#include "newui/rootview.h"
#include "newui/uicolormanager.h"
#include "newui/viewstyle.h"

#include <gtest/gtest.h>

namespace {

    void setAppearance(NSAppearanceName name) {
        NSApp.appearance = name != nil ? [NSAppearance appearanceNamed:name] : nil;
    }

    struct Fixture {
        newui::Frame frame;

        Fixture() {
            [NSApplication sharedApplication];
            setAppearance(NSAppearanceNameAqua);
            frame.setBounds(newui::Rect(100, 100, 400, 300));
            EXPECT_TRUE(frame.initialize());
        }

        ~Fixture() {
            [(__bridge NSWindow*)frame.frameHandle() close];
            setAppearance(nil);
        }

        newui::Color background() { return frame.rootView().style().backgroundFill().color(); }
    };

    newui::Color role(newui::UIColorRole r) { return newui::UIColorManager::colorFor(r); }

}

TEST(MacAppearance, ModeColorsAndTheApplicationFollowTheAppearance) {
    Fixture f;
    EXPECT_FALSE(newui::UIColorManager::isDarkMode());
    const newui::Color light = role(newui::UIColorRole::WindowBackground);
    EXPECT_EQ(f.background(), light);

    int changes = 0;
    auto counter = newui::Application::instance().onThemeChanged.add([&](newui::Application&) {
        ++changes;
        return newui::SyncReturn::Handled;
    });

    setAppearance(NSAppearanceNameDarkAqua);
    EXPECT_TRUE(newui::UIColorManager::isDarkMode());
    EXPECT_NE(role(newui::UIColorRole::WindowBackground), light);
    EXPECT_EQ(f.background(), role(newui::UIColorRole::WindowBackground));
    EXPECT_EQ(changes, 1);

    setAppearance(NSAppearanceNameAqua);
    EXPECT_EQ(f.background(), light);
    EXPECT_EQ(changes, 2);
    newui::Application::instance().onThemeChanged.remove(counter);
}

TEST(MacAppearance, ABackgroundTheApplicationChoseStays) {
    Fixture f;
    const newui::Color mine(0.5f, 0.25f, 0.75f, 1.0f);
    f.frame.rootView().style().backgroundFill().setColor(mine);
    setAppearance(NSAppearanceNameDarkAqua);
    EXPECT_EQ(f.background(), mine);
}

TEST(MacAppearance, TextWithNoColorOfItsOwnFollowsAndSetColorsStay) {
    Fixture f;
    auto* label = new newui::Label();
    auto* own = new newui::Label();
    auto* field = new newui::TextField();
    f.frame.rootView().addChild(label);
    f.frame.rootView().addChild(own);
    f.frame.rootView().addChild(field);
    label->setBounds(newui::Rect(10, 10, 100, 20));
    own->setBounds(newui::Rect(10, 40, 100, 20));
    field->setBounds(newui::Rect(10, 70, 100, 24));
    own->setTextColor(BLRgba32(255, 0, 0));
    const auto drawn = [](newui::Label& l) { return dynamic_cast<newui::LabelStyle&>(l.style()).textColor(); };
    const newui::Color red = drawn(*own);
    const newui::Color light = role(newui::UIColorRole::ControlText);
    EXPECT_EQ(drawn(*label), light);
    EXPECT_EQ(field->controller().textColor(), light);

    setAppearance(NSAppearanceNameDarkAqua);
    f.frame.rootView().repaintNow();
    EXPECT_NE(role(newui::UIColorRole::ControlText), light);
    EXPECT_EQ(drawn(*label), role(newui::UIColorRole::ControlText));
    EXPECT_EQ(drawn(*own), red);
    EXPECT_EQ(field->controller().textColor(), role(newui::UIColorRole::ControlText));
}
