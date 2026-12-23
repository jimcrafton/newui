#include "newui/menus.h"
#include "newui/reflectionio.h"
#include "newui/win32/winheaders.h"
#include "newui/win32/menus_win32.h"
#include "newui/win32/nativehandles.h"
#include "newui/viewstyle.h"
#include "newui/win32/themedstyles.h"
#include "newui/layout.h"

#include "testowner.h"

#include <gtest/gtest.h>

// Native menu-tree building (ContextMenu) needs no live HWND
// (CreatePopupMenu()/InsertMenuItemA() all work headlessly, same as
// Cursor's HCURSOR-building constructors - see test_cursor.cpp) -
// everything here runs against real Win32 menu handles, just never
// actually shown. ContextMenu::show()'s real TrackPopupMenuEx()
// interaction blocks on real user input and isn't covered here -
// buildNativeMenu() (protected, exposed below via TestableContextMenu)
// is the same "build" logic show() itself calls, without the blocking
// half - same gap/workaround already established for
// ThemedViewStyle::paint()/RootView live-window features. MenuBar is an
// ordinary SubView now (no native menu of its own at all), so its own
// tests are plain View-tree assertions, no live window needed either.

namespace {

// Exposes ContextMenu's protected buildNativeMenu() for direct testing -
// same "protected seam + test-local subclass" convention
// TestableRootView/TestableThemedButtonStyle already use elsewhere in
// this codebase.
class TestableContextMenu : public newui::ContextMenu {
public:
    using ContextMenu::buildNativeMenu;
};

// Delegate::FunctionPtr is a plain function pointer (no capturing
// lambdas), so state observed by a callback has to live at namespace
// scope - same convention test_view.cpp's RecordDestroyed()/
// g_destroyedCount already uses.
std::vector<UINT> g_clickLog;

newui::SyncReturn RecordClick(newui::MenuItem& item) {
    g_clickLog.push_back(item.commandId());
    return newui::SyncReturn::Handled;
}

int g_measureCallCount = 0;
newui::Size g_lastMeasuredDefault;

newui::SyncReturn RecordMeasure(newui::MenuItem&, newui::Size& outSize) {
    ++g_measureCallCount;
    g_lastMeasuredDefault = outSize;
    outSize = newui::Size(123.0f, 45.0f);
    return newui::SyncReturn::Handled;
}

int g_drawCallCount = 0;

newui::Rect g_lastDrawRect;

newui::SyncReturn RecordDraw(newui::MenuItem& item, BLContext&, const newui::Rect& r) {
    ++g_drawCallCount;
    g_lastDrawRect = r;

    return newui::SyncReturn::Handled;
}

// Counts the items freed while it is subscribed.
void countFreeing(newui::MenuItem& item, int& freed) {
    item.onFreeing() += [&freed](newui::Component&) {
        ++freed;
        return newui::SyncReturn::Handled;
    };
}

}  // namespace

// ---------------------------------------------------------------------------
// MenuItem - plain tree/model behavior, no ContextMenu/MenuBar involved.
// ---------------------------------------------------------------------------

TEST(MenuItem, AddChildSetsParentAndReturnsTheChild) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* child = root.addChild(new newui::MenuItem("Child"));

    ASSERT_EQ(root.children().size(), 1u);
    EXPECT_EQ(root.children()[0], child);
    EXPECT_EQ(child->parent(), &root);
    EXPECT_EQ(child->owner(), &root);
    EXPECT_TRUE(root.hasChildren());
    EXPECT_FALSE(child->hasChildren());
}

TEST(MenuItem, SeparatorFactorySetsIsSeparator) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* sep = root.addChild(newui::MenuItem::Separator());
    EXPECT_TRUE(sep->isSeparator());
}

TEST(MenuItem, DefaultCommandIdIsZeroBeforeAnyBuild) {
    TestOwner owner;
    auto& item = *owner.make<newui::MenuItem>("Unbuilt");
    EXPECT_EQ(item.commandId(), 0u);
}

// ---------------------------------------------------------------------------
// ContextMenu - native tree building (via buildNativeMenu(), see
// TestableContextMenu above).
// ---------------------------------------------------------------------------

TEST(ContextMenu, BeforeShowCanFillASubmenuEachTime) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* recent = root.addChild(new newui::MenuItem("Recent"));
    recent->addChild(new newui::MenuItem("placeholder"));
    int shows = 0;
    recent->onBeforeShow.add([&shows](newui::MenuItem& item) {
        item.deleteChildren();
        ++shows;
        for (int i = 0; i < shows; ++i) {
            item.addChild(new newui::MenuItem("Folder " + std::to_string(i + 1)));
        }
        return newui::SyncReturn::Handled;
    });
    for (int show = 1; show <= 2; ++show) {
        TestableContextMenu menu;
        menu.buildNativeMenu(root);
        EXPECT_EQ(shows, show);
        EXPECT_EQ(recent->children().size(), static_cast<std::size_t>(show));
    }
}

TEST(ContextMenu, BuildNativeMenuBuildsCorrectNestingAndText) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* file = root.addChild(new newui::MenuItem("File"));
    file->addChild(new newui::MenuItem("New"));
    file->addChild(newui::MenuItem::Separator());
    file->addChild(new newui::MenuItem("Exit"));

    newui::MenuItem* edit = root.addChild(new newui::MenuItem("Edit"));
    edit->addChild(new newui::MenuItem("Copy"));

    TestableContextMenu fileMenu;
    fileMenu.buildNativeMenu(*file);

    HMENU hmenu = newui::win32::toHMENU(fileMenu.handle());
    ASSERT_NE(hmenu, nullptr);
    EXPECT_EQ(::GetMenuItemCount(hmenu), 3);

    char buf[64] = {};
    ::GetMenuStringA(hmenu, 0, buf, sizeof(buf), MF_BYPOSITION);
    EXPECT_STREQ(buf, "New");

    // Separator: no command id assigned.
    EXPECT_EQ(::GetMenuItemID(hmenu, 1), 0u);

    ::GetMenuStringA(hmenu, 2, buf, sizeof(buf), MF_BYPOSITION);
    EXPECT_STREQ(buf, "Exit");

    TestableContextMenu editMenu;
    editMenu.buildNativeMenu(*edit);
    EXPECT_EQ(::GetMenuItemCount(newui::win32::toHMENU(editMenu.handle())), 1);
}

TEST(ContextMenu, LeafItemTextIncludesTabSeparatedShortcut) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* save = root.addChild(new newui::MenuItem("Save"));
    save->setShortcutText("Ctrl+S");

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    char buf[64] = {};
    ::GetMenuStringA(newui::win32::toHMENU(menu.handle()), 0, buf, sizeof(buf), MF_BYPOSITION);
    EXPECT_STREQ(buf, "Save\tCtrl+S");
}

TEST(ContextMenu, ParentItemsWithChildrenGetNoCommandId) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* file = root.addChild(new newui::MenuItem("File"));
    file->addChild(new newui::MenuItem("New"));

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    EXPECT_EQ(file->commandId(), 0u);
}

// ---------------------------------------------------------------------------
// ContextMenu::dispatchCommand() - onClick routing.
// ---------------------------------------------------------------------------

TEST(ContextMenu, DispatchCommandFiresOnlyTheMatchingItemsOnClick) {
    g_clickLog.clear();

    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* a = root.addChild(new newui::MenuItem("A"));
    a->onClick.add(&RecordClick);
    newui::MenuItem* b = root.addChild(new newui::MenuItem("B"));
    b->onClick.add(&RecordClick);

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    EXPECT_TRUE(menu.dispatchCommand(a->commandId()));
    ASSERT_EQ(g_clickLog.size(), 1u);
    EXPECT_EQ(g_clickLog[0], a->commandId());

    EXPECT_TRUE(menu.dispatchCommand(b->commandId()));
    ASSERT_EQ(g_clickLog.size(), 2u);
    EXPECT_EQ(g_clickLog[1], b->commandId());
}

TEST(ContextMenu, DispatchCommandReturnsFalseForUnknownId) {
    TestableContextMenu menu;
    EXPECT_FALSE(menu.dispatchCommand(999999));
}

// ---------------------------------------------------------------------------
// Radio groups / setChecked() / setEnabled().
// ---------------------------------------------------------------------------

TEST(ContextMenu, RadioGroupMembersGetRadioCheckMenuFlag) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* smallItem = root.addChild(new newui::MenuItem("Small"));
    smallItem->setRadioGroup(0);

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    MENUITEMINFOA mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_FTYPE;
    ASSERT_TRUE(::GetMenuItemInfoA(newui::win32::toHMENU(menu.handle()), smallItem->commandId(), FALSE, &mii));
    EXPECT_NE(mii.fType & MFT_RADIOCHECK, 0u);
}

TEST(ContextMenu, DispatchCommandOnRadioGroupMemberUnchecksSiblingsInModelAndNativeMenu) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();

    newui::MenuItem* smallItem = root.addChild(new newui::MenuItem("Small"));
    smallItem->setRadioGroup(0);
    smallItem->setChecked(true);

    newui::MenuItem* mediumItem = root.addChild(new newui::MenuItem("Medium"));
    mediumItem->setRadioGroup(0);

    newui::MenuItem* largeItem = root.addChild(new newui::MenuItem("Large"));
    largeItem->setRadioGroup(0);

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    // Build-time native state matches the model (smallItem started checked).
    EXPECT_NE(::GetMenuState(newui::win32::toHMENU(menu.handle()), smallItem->commandId(), MF_BYCOMMAND) & MF_CHECKED, 0u);

    menu.dispatchCommand(mediumItem->commandId());

    EXPECT_FALSE(smallItem->isChecked());
    EXPECT_TRUE(mediumItem->isChecked());
    EXPECT_FALSE(largeItem->isChecked());

    EXPECT_EQ(::GetMenuState(newui::win32::toHMENU(menu.handle()), smallItem->commandId(), MF_BYCOMMAND) & MF_CHECKED, 0u);
    EXPECT_NE(::GetMenuState(newui::win32::toHMENU(menu.handle()), mediumItem->commandId(), MF_BYCOMMAND) & MF_CHECKED, 0u);
    EXPECT_EQ(::GetMenuState(newui::win32::toHMENU(menu.handle()), largeItem->commandId(), MF_BYCOMMAND) & MF_CHECKED, 0u);
}

TEST(ContextMenu, SetCheckedAndSetEnabledUpdateModelAndNativeMenu) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* wrap = root.addChild(new newui::MenuItem("Word Wrap"));

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    menu.setChecked(*wrap, true);
    EXPECT_TRUE(wrap->isChecked());
    EXPECT_NE(::GetMenuState(newui::win32::toHMENU(menu.handle()), wrap->commandId(), MF_BYCOMMAND) & MF_CHECKED, 0u);

    menu.setEnabled(*wrap, false);
    EXPECT_FALSE(wrap->state().isEnabled());
    EXPECT_NE(::GetMenuState(newui::win32::toHMENU(menu.handle()), wrap->commandId(), MF_BYCOMMAND) & MF_GRAYED, 0u);
}

// ---------------------------------------------------------------------------
// Owner-draw (MFT_OWNERDRAW) - DispatchMenuMeasureItem()/DispatchMenuDrawItem()
// free functions (menus.h) - not tied to any ContextMenu instance.
// ---------------------------------------------------------------------------

TEST(ContextMenu, OwnerDrawnItemGetsOwnerDrawFlagAndItemDataPointer) {
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>();
    newui::MenuItem* custom = root.addChild(new newui::MenuItem("Custom"));
    custom->setOwnerDrawn(true);

    TestableContextMenu menu;
    menu.buildNativeMenu(root);

    MENUITEMINFOA mii = {};
    mii.cbSize = sizeof(mii);
    mii.fMask = MIIM_FTYPE | MIIM_DATA;
    ASSERT_TRUE(::GetMenuItemInfoA(newui::win32::toHMENU(menu.handle()), custom->commandId(), FALSE, &mii));
    EXPECT_NE(mii.fType & MFT_OWNERDRAW, 0u);
    EXPECT_EQ(reinterpret_cast<newui::MenuItem*>(mii.dwItemData), custom);
}

TEST(MenuFreeFunctions, DispatchMeasureItemAndDrawItemRouteToTheRightMenuItem) {
    g_measureCallCount = 0;
    g_drawCallCount = 0;

    TestOwner owner;
    auto& custom = *owner.make<newui::MenuItem>("Custom");
    custom.onMeasure.add(&RecordMeasure);
    custom.onDraw.add(&RecordDraw);

    MEASUREITEMSTRUCT mis = {};
    mis.CtlType = ODT_MENU;
    mis.itemData = reinterpret_cast<ULONG_PTR>(&custom);
    EXPECT_TRUE(newui::DispatchMenuMeasureItem(mis));
    EXPECT_EQ(g_measureCallCount, 1);
    EXPECT_EQ(mis.itemWidth, 123u);
    EXPECT_EQ(mis.itemHeight, 45u);
    // The default measured fallback (from text against the real menu
    // font) was non-empty before RecordMeasure() overwrote it.
    EXPECT_GT(g_lastMeasuredDefault.width, 0.0f);

    DRAWITEMSTRUCT dis = {};
    dis.CtlType = ODT_MENU;
    dis.itemData = reinterpret_cast<ULONG_PTR>(&custom);
    dis.rcItem = RECT{ 1, 2, 101, 22 };
    dis.itemAction = ODA_DRAWENTIRE;
    dis.itemState = ODS_SELECTED;
    EXPECT_TRUE(newui::DispatchMenuDrawItem(dis));
    EXPECT_EQ(g_drawCallCount, 1);

    // (0,0)-(width,height), local to DispatchMenuDrawItem()'s own private
    // per-item Image - not dis.rcItem's original DC-relative (1,2)
    // origin (see MenuItem::onDraw's doc comment, menus.h).
    EXPECT_FLOAT_EQ(g_lastDrawRect.left(), 0.0f);
    EXPECT_FLOAT_EQ(g_lastDrawRect.top(), 0.0f);
    EXPECT_FLOAT_EQ(g_lastDrawRect.size().width, 100.0f);
    EXPECT_FLOAT_EQ(g_lastDrawRect.size().height, 20.0f);
}

TEST(MenuFreeFunctions, DispatchMeasureItemReturnsFalseForNonMenuCtlType) {
    MEASUREITEMSTRUCT mis = {};
    mis.CtlType = ODT_BUTTON;
    EXPECT_FALSE(newui::DispatchMenuMeasureItem(mis));
}

TEST(MenuFreeFunctions, DispatchDrawItemReturnsFalseForNonMenuCtlType) {
    DRAWITEMSTRUCT dis = {};
    dis.CtlType = ODT_BUTTON;
    EXPECT_FALSE(newui::DispatchMenuDrawItem(dis));
}

// ---------------------------------------------------------------------------
// MenuBar - a SubView tree (no native menu of its own), one button per
// top-level MenuItem. Real click -> ContextMenu interaction needs a live
// window (a click's onMouseDown handler calls rootView()/windowHandle()),
// so it isn't covered here - same live-only gap as everywhere else in
// this file/project.
// ---------------------------------------------------------------------------

TEST(MenuBar, ConstructedVisibleWithThemedBackgroundStyleAndHorizontalLayout) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();

    EXPECT_TRUE(bar->isVisible());
    EXPECT_NE(dynamic_cast<const newui::ThemedMenuBarBackgroundStyle*>(&bar->style()), nullptr);
    EXPECT_NE(dynamic_cast<const newui::FlexLayout*>(bar->layout()), nullptr);
    EXPECT_GT(bar->desiredSize().height, 0.0f);
    EXPECT_TRUE(bar->childViews().empty());
}

TEST(MenuBar, AcceptsFocusByDefault) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    EXPECT_TRUE(bar->acceptsFocus());
}

TEST(MenuBar, OwnsItsRootItem) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    EXPECT_EQ(bar->root().owner(), bar);
}

TEST(MenuBar, SetMenuItemsBuildsOneThemedButtonPerTopLevelItem) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    bar->setMenuItems({ new newui::MenuItem("File"), new newui::MenuItem("Edit"), new newui::MenuItem("View") });

    ASSERT_EQ(bar->root().children().size(), 3u);
    ASSERT_EQ(bar->childViews().size(), 3u);

    for (std::size_t i = 0; i < bar->childViews().size(); ++i) {
        const newui::SubView* button = bar->childViews()[i];
        EXPECT_TRUE(button->isVisible());
        EXPECT_NE(dynamic_cast<const newui::ThemedMenuBarItemStyle*>(&button->style()), nullptr);
        EXPECT_GT(button->desiredSize().width, 0.0f);
        EXPECT_EQ(button->name(), bar->root().children()[i]->text());
        EXPECT_EQ(bar->root().children()[i]->owner(), &bar->root());
    }
}

TEST(MenuBar, SetMenuItemsCalledAgainReplacesButtonsAndFreesTheOldItems) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    auto* file = new newui::MenuItem("File");
    auto* edit = new newui::MenuItem("Edit");
    int freed = 0;
    countFreeing(*file, freed);
    countFreeing(*edit, freed);
    bar->setMenuItems({ file, edit });
    ASSERT_EQ(bar->childViews().size(), 2u);

    bar->setMenuItems({ new newui::MenuItem("Help") });
    EXPECT_EQ(freed, 2);
    ASSERT_EQ(bar->root().children().size(), 1u);
    ASSERT_EQ(bar->childViews().size(), 1u);
    EXPECT_EQ(bar->childViews()[0]->name(), "Help");
}

TEST(MenuBar, ItsGeneratedButtonsAreInternalNonSelectableParts) {
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    bar->setMenuItems({ new newui::MenuItem("File") });

    ASSERT_EQ(bar->childViews().size(), 1u);
    EXPECT_TRUE(bar->childViews()[0]->isInternal());
    EXPECT_FALSE(bar->childViews()[0]->isSelectableAtDesignTime());
    EXPECT_FALSE(bar->isInternal());
}

TEST(MenuItemTree, AddChildTakesOwnershipAndMovesAnItemFromItsPreviousParent)
{
    TestOwner owner;
    auto& a = *owner.make<newui::MenuItem>("a");
    auto& b = *owner.make<newui::MenuItem>("b");
    auto* child = new newui::MenuItem("child");

    a.addChild(child);
    EXPECT_EQ(child->parent(), &a);
    EXPECT_EQ(child->owner(), &a);

    b.addChild(child);
    EXPECT_EQ(child->parent(), &b);
    EXPECT_EQ(child->owner(), &b);
    EXPECT_TRUE(a.children().empty());
    ASSERT_EQ(b.children().size(), 1u);
    EXPECT_EQ(b.children()[0], child);
}

TEST(MenuItemTree, AddChildTakesAnItemOwnedElsewhere)
{
    TestOwner owner;
    auto& parent = *owner.make<newui::MenuItem>("parent");
    auto* child = owner.make<newui::MenuItem>("child");

    EXPECT_EQ(parent.addChild(child), child);
    EXPECT_EQ(child->owner(), &parent);
    EXPECT_EQ(child->parent(), &parent);
}

TEST(MenuItemTree, RemoveChildDetachesAndGivesTheItemUp)
{
    TestOwner owner;
    auto& parent = *owner.make<newui::MenuItem>("parent");
    auto* child = parent.addChild(new newui::MenuItem("child"));

    parent.removeChild(child);

    EXPECT_TRUE(parent.children().empty());
    EXPECT_EQ(child->parent(), nullptr);
    EXPECT_EQ(child->owner(), nullptr);
    EXPECT_EQ(child->text(), "child");   // still alive - the caller owns it again
    child->free();
}

TEST(MenuItemTree, AChildFreedWhileAttachedLeavesItsParent)
{
    TestOwner owner;
    auto& parent = *owner.make<newui::MenuItem>("parent");
    auto* a = parent.addChild(new newui::MenuItem("a"));
    auto* b = parent.addChild(new newui::MenuItem("b"));

    a->free();

    EXPECT_EQ(parent.children(), (std::vector<newui::MenuItem*>{ b }));
}

TEST(MenuItemTree, FreeingAnItemFreesItsWholeSubtree)
{
    auto* root = new newui::MenuItem("root");
    auto* a = root->addChild(new newui::MenuItem("a"));
    auto* b = a->addChild(new newui::MenuItem("b"));
    int freed = 0;
    countFreeing(*a, freed);
    countFreeing(*b, freed);

    root->free();

    EXPECT_EQ(freed, 2);
}

TEST(MenuItemTree, DeleteChildrenFreesEveryChild)
{
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>("root");
    int freed = 0;
    countFreeing(*root.addChild(new newui::MenuItem("a")), freed);
    countFreeing(*root.addChild(new newui::MenuItem("b")), freed);

    root.deleteChildren();

    EXPECT_EQ(freed, 2);
    EXPECT_TRUE(root.children().empty());
}

TEST(MenuItemTree, AddChildRefusesTheItemItselfAndItsParents)
{
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>("root");
    auto* a = root.addChild(new newui::MenuItem("a"));

    EXPECT_EQ(a->addChild(&root), nullptr);
    EXPECT_EQ(a->addChild(a), nullptr);
    EXPECT_EQ(a->parent(), &root);
    EXPECT_TRUE(a->children().empty());
}

TEST(MenuItemTree, SetParentMovesAndRefusesACycle)
{
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>("root");
    auto* a = root.addChild(new newui::MenuItem("a"));
    auto* b = a->addChild(new newui::MenuItem("b"));

    EXPECT_FALSE(a->setParent(b)) << "a can't become a child of its own descendant";
    EXPECT_EQ(a->parent(), &root);

    EXPECT_TRUE(b->setParent(&root));
    EXPECT_EQ(b->parent(), &root);
    EXPECT_TRUE(a->children().empty());
    EXPECT_EQ(root.children().size(), 2u);

    EXPECT_TRUE(b->setParent(nullptr));
    EXPECT_EQ(b->parent(), nullptr);
    EXPECT_EQ(b->owner(), nullptr);
    EXPECT_EQ(root.children().size(), 1u);
    b->free();
}

TEST(MenuItemTree, ReorderChildMovesWithinTheSameParent)
{
    TestOwner owner;
    auto& root = *owner.make<newui::MenuItem>("root");
    auto* a = root.addChild(new newui::MenuItem("a"));
    auto* b = root.addChild(new newui::MenuItem("b"));
    auto* c = root.addChild(new newui::MenuItem("c"));

    root.reorderChild(c, 0);
    EXPECT_EQ(root.children(), (std::vector<newui::MenuItem*>{ c, a, b }));

    root.reorderChild(c, 99);   // clamped to the end
    EXPECT_EQ(root.children(), (std::vector<newui::MenuItem*>{ a, b, c }));
}

TEST(MenuItemTree, IsAComponentWithAName)
{
    TestOwner owner;
    auto& item = *owner.make<newui::MenuItem>("File");
    item.setName("fileMenu");
    newui::Component& component = item;
    EXPECT_EQ(component.name(), "fileMenu");
}

TEST(MenuBarMenus, AddAndRemoveMenuRebuildTheButtons)
{
    TestOwner owner;
    auto* bar = owner.make<newui::MenuBar>();
    auto* file = new newui::MenuItem("File");
    bar->addMenu(file);
    bar->addMenu(new newui::MenuItem("Edit"));
    EXPECT_EQ(bar->childViews().size(), 2u);
    EXPECT_EQ(file->parent(), &bar->root());

    bar->removeMenu(file);
    EXPECT_EQ(bar->menus().size(), 1u);
    EXPECT_EQ(bar->childViews().size(), 1u);
    EXPECT_EQ(file->parent(), nullptr);
    EXPECT_EQ(file->owner(), nullptr);
    file->free();

    bar->menus()[0]->setText("Edit2");
    bar->rebuildButtons();
    ASSERT_EQ(bar->childViews().size(), 1u);
    EXPECT_EQ(bar->childViews()[0]->name(), "Edit2");
}

TEST(MenuMnemonics, StripMnemonicsRemovesMarkersAndKeepsEscapedAmpersands)
{
    EXPECT_EQ(newui::stripMnemonics("&File"), "File");
    EXPECT_EQ(newui::stripMnemonics("Save && E&xit"), "Save & Exit");
    EXPECT_EQ(newui::stripMnemonics("Trailing&"), "Trailing&");
    EXPECT_EQ(newui::stripMnemonics(""), "");
}

// A signed int is saved as signed, and a file from before that (-1 written as 4294967295) still reads as -1.
TEST(MenuItem, ARadioGroupOfMinusOneSurvivesSaveAndOldFilesReadBack) {
    TestOwner owner;
    auto* item = owner.make<newui::MenuItem>();
    item->setText("Open");

    newui::reflection::ObjectWriter writer;
    writer.write(item, /*writeDefaults=*/true);
    const std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("radioGroup: -1"), std::string::npos) << text;

    for (const std::string& saved : { text, std::string(R"({ type: "MenuItem", text: "Old", radioGroup: 4294967295 })") }) {
        newui::reflection::ObjectReader reader;
        ASSERT_FALSE(json5::from_string(saved, reader.doc));
        auto* loaded = reader.readNew<newui::MenuItem>();
        ASSERT_NE(loaded, nullptr);
        owner.component().addComponent(loaded);
        EXPECT_EQ(loaded->radioGroup(), -1) << saved;
    }
}
