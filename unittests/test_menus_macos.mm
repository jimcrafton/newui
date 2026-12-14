// The global menu bar and NSMenu building, inspected through AppKit. Opening a menu needs a real user, so clicks are sent
// with performActionForItemAtIndex:, which is what AppKit does after a selection.
#import <AppKit/AppKit.h>

#include "newui/frame.h"
#include "newui/menus.h"
#include "newui/rootview.h"
#include "../src/macos/mainmenu.h"

#include <gtest/gtest.h>

#include <memory>
#include <vector>

namespace {

    int gClicks = 0;
    newui::SyncReturn countClick(newui::MenuItem&) { ++gClicks; return newui::SyncReturn::Handled; }

    NSArray<NSString*>* titles(NSMenu* menu) {
        NSMutableArray<NSString*>* result = [NSMutableArray array];
        for (NSMenuItem* item in menu.itemArray) {
            [result addObject:item.separatorItem ? @"-" : (item.submenu ? item.submenu.title : item.title)];
        }
        return result;
    }

    std::unique_ptr<newui::MenuItem> sample(const char* name) {
        auto menu = std::make_unique<newui::MenuItem>(name);
        auto* save = menu->addChild(std::make_unique<newui::MenuItem>("&Save"));
        save->setShortcutText("Ctrl+Shift+S");
        save->onClick.add(&countClick);
        menu->addChild(newui::MenuItem::Separator());
        for (const char* size : { "Small", "Large" }) {
            auto* item = menu->addChild(std::make_unique<newui::MenuItem>(size));
            item->setRadioGroup(0);
            item->setChecked(std::string(size) == "Small");
        }
        return menu;
    }

}

TEST(MacMenus, AMenuBarIsHiddenAndItsMenusGoToTheGlobalBar) {
    [NSApplication sharedApplication];
    newui::detail::installMainMenu("MenuTest");

    newui::Frame frame;
    ASSERT_TRUE(frame.initialize());
    auto* bar = new newui::MenuBar();
    EXPECT_FALSE(bar->isVisible());

    std::vector<std::unique_ptr<newui::MenuItem>> menus;
    menus.push_back(sample("File"));
    menus.push_back(std::make_unique<newui::MenuItem>("Help"));
    bar->setMenuItems(std::move(menus));
    frame.rootView().addChild(bar);
    newui::detail::refreshMainMenu();

    NSMenu* main = NSApp.mainMenu;
    ASSERT_EQ(main.numberOfItems, 4);
    EXPECT_TRUE([[[titles(main) subarrayWithRange:NSMakeRange(1, 3)] componentsJoinedByString:@","]
        isEqualToString:@"File,Window,Help"]);

    NSMenu* file = [main itemAtIndex:1].submenu;
    ASSERT_EQ(file.numberOfItems, 4);
    NSMenuItem* save = [file itemAtIndex:0];
    EXPECT_TRUE([save.title isEqualToString:@"Save"]);
    EXPECT_TRUE([save.keyEquivalent isEqualToString:@"s"]);
    EXPECT_EQ(save.keyEquivalentModifierMask, NSEventModifierFlagCommand | NSEventModifierFlagShift);

    gClicks = 0;
    [file performActionForItemAtIndex:0];
    EXPECT_EQ(gClicks, 1);

    // Choosing a radio item moves the check, and the menu shows it when next opened.
    [file performActionForItemAtIndex:3];
    [file.delegate menuNeedsUpdate:file];
    EXPECT_EQ([file itemAtIndex:2].state, NSControlStateValueOff);
    EXPECT_EQ([file itemAtIndex:3].state, NSControlStateValueOn);

    // Model changes made later show up when the menu opens.
    bar->menus()[0]->children()[0]->state().setEnabled(false);
    [file.delegate menuNeedsUpdate:file];
    EXPECT_FALSE([file itemAtIndex:0].enabled);

    [(__bridge NSWindow*)frame.frameHandle() close];
    newui::detail::refreshMainMenu();
    EXPECT_EQ(NSApp.mainMenu.numberOfItems, 2);  // application and Window
}
