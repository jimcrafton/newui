// The Linux menus (src/common/menupopup.h, src/linux/wayland/menus_wayland.cpp) without a compositor: how a menu level
// is laid out, mnemonics, and what ContextMenu::buildNativeMenu() prepares (the "native menu" is the MenuItem a level
// lists). Showing one needs a compositor: examples/tests/gui/test_command1_gui.py.
#include "newui/action.h"
#include "newui/menus.h"
#include "newui/uiinputmanager.h"
#include "../src/common/menupopup.h"

#include "testowner.h"

#include <gtest/gtest.h>

#include <string>
#include <vector>

using namespace newui;

namespace {

    class TestableContextMenu : public ContextMenu {
    public:
        using ContextMenu::buildNativeMenu;
    };

}

TEST(LinuxMenus, MnemonicIsTheCharacterAfterASingleAmpersand) {
    EXPECT_EQ(detail::mnemonicOf("&Open"), 'o');
    EXPECT_EQ(detail::mnemonicOf("Save &As"), 'a');
    EXPECT_EQ(detail::mnemonicOf("R&&D &x"), 'x');
    EXPECT_EQ(detail::mnemonicOf("A && B"), 0);
    EXPECT_EQ(detail::mnemonicOf("Trailing&"), 0);
    EXPECT_EQ(detail::mnemonicOf("Plain"), 0);
}

TEST(LinuxMenus, RowsStackBelowThePaddingWithThinSeparators) {
    TestOwner owner;
    auto& root = *owner.make<MenuItem>();
    root.addChild(new MenuItem("&Copy"))->setShortcutText("Ctrl+C");
    root.addChild(MenuItem::Separator());
    root.addChild(new MenuItem("Lock"));
    root.addChild(new MenuItem("Insert"))->addChild(new MenuItem("Hello"));

    const detail::MenuLayout layout = detail::layoutMenu(root);
    ASSERT_EQ(layout.rows.size(), 4u);
    const float tops[] = { 4.0f, 32.0f, 41.0f, 69.0f };
    const float heights[] = { 28.0f, 9.0f, 28.0f, 28.0f };
    for (std::size_t i = 0; i < 4; ++i) {
        EXPECT_EQ(layout.rows[i].item, root.children()[i]);
        EXPECT_FLOAT_EQ(layout.rows[i].top, tops[i]) << i;
        EXPECT_FLOAT_EQ(layout.rows[i].height, heights[i]) << i;
    }
    EXPECT_FLOAT_EQ(layout.size.height, 101.0f);
    EXPECT_GE(layout.size.width, 160.0f);
    EXPECT_FLOAT_EQ(layout.shortcutRight, layout.size.width - 28.0f);
}

TEST(LinuxMenus, LongerLabelsAndShortcutsWidenTheMenu) {
    TestOwner owner;
    auto& narrow = *owner.make<MenuItem>();
    narrow.addChild(new MenuItem("Copy"));
    auto& wide = *owner.make<MenuItem>();
    wide.addChild(new MenuItem("Copy the whole document as formatted text"));
    auto& withShortcut = *owner.make<MenuItem>();
    withShortcut.addChild(new MenuItem("Copy the whole document as formatted text"))->setShortcutText("Ctrl+Shift+Alt+C");

    const float narrowWidth = detail::layoutMenu(narrow).size.width;
    const float wideWidth = detail::layoutMenu(wide).size.width;
    EXPECT_FLOAT_EQ(narrowWidth, 160.0f);
    EXPECT_GT(wideWidth, narrowWidth);
    EXPECT_GT(detail::layoutMenu(withShortcut).size.width, wideWidth + 32.0f);
}

TEST(LinuxMenus, AnOwnerDrawnItemTakesTheSizeItsMeasureHandlerGives) {
    TestOwner owner;
    auto& root = *owner.make<MenuItem>();
    MenuItem* item = root.addChild(new MenuItem("Swatch"));
    item->setOwnerDrawn(true);
    Size offered;
    item->onMeasure.add([&offered](MenuItem&, Size& size) {
        offered = size;
        size = Size(300.0f, 40.0f);
        return SyncReturn::Handled;
    });

    const detail::MenuLayout layout = detail::layoutMenu(root);
    EXPECT_FLOAT_EQ(offered.height, 28.0f);   // the default it may change
    EXPECT_GT(offered.width, 24.0f);
    ASSERT_EQ(layout.rows.size(), 1u);
    EXPECT_FLOAT_EQ(layout.rows[0].height, 40.0f);
    EXPECT_GE(layout.size.width, 308.0f);
}

TEST(LinuxMenus, BuildNativeMenuNumbersTheLeavesDepthFirst) {
    TestOwner owner;
    auto& root = *owner.make<MenuItem>();
    MenuItem* copy = root.addChild(new MenuItem("Copy"));
    MenuItem* separator = root.addChild(MenuItem::Separator());
    MenuItem* insert = root.addChild(new MenuItem("Insert"));
    MenuItem* hello = insert->addChild(new MenuItem("Hello"));
    MenuItem* goodbye = insert->addChild(new MenuItem("Goodbye"));
    MenuItem* lock = root.addChild(new MenuItem("Lock"));

    TestableContextMenu menu;
    menu.buildNativeMenu(root);
    EXPECT_EQ(menu.handle(), &root);
    EXPECT_EQ(copy->commandId(), 1000u);
    EXPECT_EQ(separator->commandId(), 0u);
    EXPECT_EQ(insert->commandId(), 0u);       // a submenu, not a command
    EXPECT_EQ(hello->commandId(), 1001u);
    EXPECT_EQ(goodbye->commandId(), 1002u);
    EXPECT_EQ(lock->commandId(), 1003u);

    std::vector<std::string> clicked;
    goodbye->onClick.add([&clicked](MenuItem& item) {
        clicked.push_back(item.text());
        return SyncReturn::Handled;
    });
    EXPECT_TRUE(menu.dispatchCommand(1002u));
    EXPECT_FALSE(menu.dispatchCommand(4242u));
    EXPECT_EQ(clicked, std::vector<std::string>{ "Goodbye" });
}

TEST(LinuxMenus, BuildNativeMenuTakesEnabledStatesFromActions) {
    TestOwner owner;
    auto& root = *owner.make<MenuItem>();
    MenuItem* item = root.addChild(new MenuItem("Copy"));
    Action action("Copy");
    bool allowed = false;
    action.onActionUpdated.add([&allowed](Action&, bool& enabled) {
        enabled = allowed;
        return SyncReturn::Handled;
    });
    item->setAction(&action);

    TestableContextMenu menu;
    menu.buildNativeMenu(root);
    EXPECT_FALSE(item->state().isEnabled());
    allowed = true;
    menu.buildNativeMenu(root);
    EXPECT_TRUE(item->state().isEnabled());
    item->setAction(nullptr);
    UIInputManager::instance().unregisterAction(&action);   // setAction() registered it
}

TEST(LinuxMenus, NoMenuIsOpenOutsideShow) {
    std::vector<detail::OpenMenuItem> items;
    EXPECT_FALSE(detail::openMenuItems(items));
    EXPECT_TRUE(items.empty());
}
