#include "newui/items.h"
#include "newui/win32/winheaders.h"
#include "newui/bundle.h"
#include "newui/controllers.h"
#include "newui/models.h"

#include <any>
#include <filesystem>
#include <fstream>
#include <string>
#include <vector>

#include <gtest/gtest.h>

#include "testowner.h"

using namespace newui;

namespace {

// Real BLContext shared by every paint test below - Item::paint()/
// ListItem::paint() etc. need one to draw into, even though these tests
// only care that painting doesn't crash, not the resulting pixels - same
// "shared headless BLContext" pattern test_viewstyle.cpp already uses.
BLContext& SharedContext() {
    static BLImage image(64, 64, BL_FORMAT_PRGB32);
    static BLContext ctx(image);
    return ctx;
}

// Model stub returning a fixed string for a given std::size_t index - just
// enough real data for ListItem::paint() to exercise its
// controller.model()->value(index) path, same "test-local stub" pattern
// test_controllers.cpp's RecordingController already uses. ListModel, not
// plain Model - ListController::setModel() requires it.
class StubListModel : public ListModel {
public:
    std::vector<std::string> rows = { "Alpha", "Bravo", "Charlie" };

    std::any value(const std::any& key) override {
        if (const std::size_t* index = std::any_cast<std::size_t>(&key)) {
            if (*index < rows.size()) {
                return rows[*index];
            }
        }
        return std::any();
    }

    std::size_t size() const override { return rows.size(); }
};

// Model stub for a small, fixed 2-level hierarchy: the root has 2
// children (0, 1); child 0 has 2 children of its own (0/0, 0/1); child 1
// and both of 0's children are leaves. Enough real structure to exercise
// TreeController's own visible-row flattening across expand/collapse.
class StubTreeModel : public TreeModel {
public:
    std::size_t childCount(const std::vector<std::size_t>& path) const override {
        if (path.empty()) {
            return 2;
        }
        if (path.size() == 1 && path[0] == 0) {
            return 2;
        }
        return 0;
    }

    std::any value(const std::any& key) override {
        if (const std::vector<std::size_t>* path = std::any_cast<std::vector<std::size_t>>(&key)) {
            std::string label = "node";
            for (std::size_t i : *path) {
                label += "-" + std::to_string(i);
            }
            return label;
        }
        return std::any();
    }
};

}  // namespace

// ---------------------------------------------------------------------
// ItemController / ListController / TreeController / TableController
// ---------------------------------------------------------------------

TEST(ListController, DefaultItemClassNameIsListItem) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    EXPECT_EQ(controller.defaultItemClassName(), "ListItem");
}

TEST(TreeController, DefaultItemClassNameIsTreeItem) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    EXPECT_EQ(controller.defaultItemClassName(), "TreeItem");
}

TEST(TableController, DefaultItemClassNameIsTableItem) {
    TestOwner owner;
    auto& controller = *owner.make<TableController>();
    EXPECT_EQ(controller.defaultItemClassName(), "TableItem");
}

// iconFor()/iconSize()/iconGap() - a plain ItemController/ListController/
// TreeController/TableController has no icons at all by default (nullopt/
// 0.0f), same "no behavior change for any existing caller" contract every
// other virtual added to these classes has kept.
TEST(ListController, IconForDefaultsToNulloptAndIconSizeIsZero) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    EXPECT_FALSE(controller.iconFor(0).has_value());
    EXPECT_FLOAT_EQ(controller.iconSize(), 0.0f);
    EXPECT_FLOAT_EQ(controller.iconGap(), 6.0f);
}

TEST(TreeController, IconForDefaultsToNullopt) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    EXPECT_FALSE(controller.iconFor({0u}).has_value());
}

TEST(TableController, IconForDefaultsToNullopt) {
    TestOwner owner;
    auto& controller = *owner.make<TableController>();
    EXPECT_FALSE(controller.iconFor(0, 0).has_value());
}

TEST(ListController, CreateItemReturnsNonNull) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    ListItem* item = controller.createItem(0);
    ASSERT_NE(item, nullptr);
    controller.releaseItem(item);
}

TEST(ListController, ReleaseItemThenCreateItemReusesSamePointer) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    ListItem* first = controller.createItem(0);
    ASSERT_NE(first, nullptr);

    controller.releaseItem(first);
    ListItem* second = controller.createItem(1);

    EXPECT_EQ(first, second) << "expected the pooled Item to be reused, not reallocated";
    controller.releaseItem(second);
}

TEST(ListController, UnknownDefaultItemClassNameMakesCreateItemThrow) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    controller.setDefaultItemClassName("NoSuchItemClass");
    EXPECT_THROW(controller.createItem(0), std::runtime_error);
}

TEST(ListController, BlankDefaultItemClassNameMakesCreateItemThrow) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    controller.setDefaultItemClassName("");
    EXPECT_THROW(controller.createItem(0), std::runtime_error);
}

TEST(TableController, CreateItemPoolsAndReuses) {
    TestOwner owner;
    auto& controller = *owner.make<TableController>();
    TableItem* first = controller.createItem(0, 0);
    ASSERT_NE(first, nullptr);

    controller.releaseItem(first);
    TableItem* second = controller.createItem(1, 2);

    EXPECT_EQ(first, second);
    controller.releaseItem(second);
}

TEST(TreeController, CreateItemPoolsAndReuses) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    TreeItem* first = controller.createItem({});
    ASSERT_NE(first, nullptr);

    controller.releaseItem(first);
    TreeItem* second = controller.createItem({ 0, 1 });

    EXPECT_EQ(first, second);
    controller.releaseItem(second);
}

// ---------------------------------------------------------------------
// TreeController - flattening a real hierarchy (StubTreeModel) into a
// visible-row space, driven by expand/collapse state.
// ---------------------------------------------------------------------

TEST(TreeController, VisibleCountIsRootChildCountByDefaultAllCollapsed) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    ASSERT_EQ(controller.visibleCount(), 2u);
    EXPECT_EQ(controller.pathAt(0), (std::vector<std::size_t>{ 0u }));
    EXPECT_EQ(controller.pathAt(1), (std::vector<std::size_t>{ 1u }));
}

TEST(TreeController, ExpandingANodeRevealsItsChildrenInPlace) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    controller.setExpanded({ 0u }, true);

    ASSERT_EQ(controller.visibleCount(), 4u);
    EXPECT_EQ(controller.pathAt(0), (std::vector<std::size_t>{ 0u }));
    EXPECT_EQ(controller.pathAt(1), (std::vector<std::size_t>{ 0u, 0u }));
    EXPECT_EQ(controller.pathAt(2), (std::vector<std::size_t>{ 0u, 1u }));
    EXPECT_EQ(controller.pathAt(3), (std::vector<std::size_t>{ 1u }));
}

TEST(TreeController, SettingAllExpandedPathsTellsOnce) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);
    int told = 0;
    controller.onDataChanged += [&told](TreeController&) {
        ++told;
        return SyncReturn(SyncReturn::Ignored);
    };

    controller.setExpandedPaths({ { 0u }, { 1u } });
    EXPECT_EQ(told, 1);
    EXPECT_EQ(controller.visibleCount(), 4u);
    EXPECT_TRUE(controller.isExpanded({ 1u }));

    controller.setExpandedPaths({ { 0u }, { 1u } });
    EXPECT_EQ(told, 1);

    controller.setExpandedPaths({});
    EXPECT_EQ(told, 2);
    EXPECT_EQ(controller.visibleCount(), 2u);
}

TEST(TreeController, CollapsingHidesChildrenAgain) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    controller.toggleExpanded({ 0u });
    ASSERT_EQ(controller.visibleCount(), 4u);

    controller.toggleExpanded({ 0u });
    EXPECT_EQ(controller.visibleCount(), 2u);
}

TEST(TreeController, VisibleIndexOfFindsAVisiblePathAndNulloptForAHiddenOne) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    EXPECT_EQ(controller.visibleIndexOf({ 0u, 0u }), std::nullopt) << "0/0 is hidden while 0 is collapsed";

    controller.setExpanded({ 0u }, true);
    ASSERT_TRUE(controller.visibleIndexOf({ 0u, 0u }).has_value());
    EXPECT_EQ(*controller.visibleIndexOf({ 0u, 0u }), 1u);
}

TEST(TreeController, OnDataChangedFiresWhenExpandStateActuallyChanges) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    int dataChangedCount = 0;
    controller.onDataChanged.add([&](TreeController&) {
        ++dataChangedCount;
        return SyncReturn::Handled;
        });

    controller.setExpanded({ 0u }, false);  // already collapsed - no-op
    EXPECT_EQ(dataChangedCount, 0);

    controller.setExpanded({ 0u }, true);
    EXPECT_EQ(dataChangedCount, 1);

    controller.toggleExpanded({ 0u });
    EXPECT_EQ(dataChangedCount, 2);
}

TEST(TreeController, TotalHeightItemOffsetAndIndexAtOverVisibleRows) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);
    controller.setDefaultItemHeight(20.0f);
    controller.setExpanded({ 0u }, true);  // 4 visible rows now

    EXPECT_FLOAT_EQ(controller.totalHeight(), 80.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(2), 40.0f);
    EXPECT_EQ(controller.indexAt(41.0f), 2u);
    EXPECT_EQ(controller.indexAt(80.0f), 4u) << "at/past totalHeight() -> one past the last visible row";
}

TEST(ListController, ItemCountIsZeroWithNoModel) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    EXPECT_EQ(controller.itemCount(), 0u);
}

TEST(ListController, ItemCountForwardsToModelSize) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    auto& model = *new StubListModel();
    controller.setModel(&model);

    EXPECT_EQ(controller.itemCount(), model.rows.size());
}

TEST(ListController, OnDataChangedFiresWhenModelChanges) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    auto& model = *new StubListModel();
    controller.setModel(&model);

    int dataChangedCount = 0;
    controller.onDataChanged.add([&](ListController&) {
        ++dataChangedCount;
        return SyncReturn::Handled;
        });

    model.setValue(std::any(), std::any());

    EXPECT_EQ(dataChangedCount, 1);
}

// ---------------------------------------------------------------------
// ListController - per-row height (itemHeight()/totalHeight()/
// itemOffset()/indexAt()) - a customized ListController subclass can vary
// a row's own height by content, not just by a single uniform constant.
// ---------------------------------------------------------------------

TEST(ListController, ItemHeightDefaultsToDefaultItemHeightForEveryIndex) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    controller.setDefaultItemHeight(30.0f);

    EXPECT_FLOAT_EQ(controller.itemHeight(0), 30.0f);
    EXPECT_FLOAT_EQ(controller.itemHeight(41), 30.0f);
}

TEST(ListController, TotalHeightItemOffsetAndIndexAtAgreeForAUniformHeightList) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    auto& model = *new StubListModel();  // 3 rows
    controller.setModel(&model);
    controller.setDefaultItemHeight(20.0f);

    EXPECT_FLOAT_EQ(controller.totalHeight(), 60.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(0), 0.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(1), 20.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(2), 40.0f);
    EXPECT_EQ(controller.indexAt(0.0f), 0u);
    EXPECT_EQ(controller.indexAt(19.9f), 0u);
    EXPECT_EQ(controller.indexAt(20.0f), 1u);
    EXPECT_EQ(controller.indexAt(59.9f), 2u);
    EXPECT_EQ(controller.indexAt(60.0f), 3u) << "at/past totalHeight() -> one past the last index";
}

namespace {

// A customized ListController: row 1 is twice as tall as every other row
// - e.g. because it represents a kind of content (an image, a header,
// ...) that genuinely needs more room, exactly the scenario itemHeight()
// exists for.
class DoubleHeightSecondRowController : public ListController {
public:
    float itemHeight(std::size_t index) const override {
        return index == 1 ? resolvedItemHeight() * 2.0f : resolvedItemHeight();
    }
};

}  // namespace

TEST(ListController, CustomizedItemHeightChangesTotalHeightItemOffsetAndIndexAt) {
    TestOwner owner;
    auto& controller = *owner.make<DoubleHeightSecondRowController>();
    auto& model = *new StubListModel();  // 3 rows: 0, 1, 2
    controller.setModel(&model);
    controller.setDefaultItemHeight(20.0f);

    // Row 0: [0, 20), row 1 (doubled): [20, 60), row 2: [60, 80).
    EXPECT_FLOAT_EQ(controller.totalHeight(), 80.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(1), 20.0f);
    EXPECT_FLOAT_EQ(controller.itemOffset(2), 60.0f);
    EXPECT_EQ(controller.indexAt(30.0f), 1u) << "still inside row 1's doubled span";
    EXPECT_EQ(controller.indexAt(60.0f), 2u);
}

// ---------------------------------------------------------------------
// Item / ListItem paint()
// ---------------------------------------------------------------------

TEST(ListItem, PaintWithNoModelDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    ListItem* item = controller.createItem(0);
    ASSERT_NE(item, nullptr);

    item->paint(SharedContext(), Rect(0.0f, 0.0f, 64.0f, 20.0f), 0, controller);

    controller.releaseItem(item);
}

TEST(ListItem, PaintWithStubModelDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    auto& model = *new StubListModel();
    controller.setModel(&model);

    ListItem* item = controller.createItem(1);
    ASSERT_NE(item, nullptr);

    item->paint(SharedContext(), Rect(0.0f, 0.0f, 64.0f, 20.0f), 1, controller);

    controller.releaseItem(item);
}

// A ListController that actually returns an icon - real Bundle-resolved
// SVG resource, same temp-file-under-resourcesDir() pattern test_bundle.cpp
// uses for its own SVG tests. Written/removed per-test (via
// IconReturningListModelFixture below) rather than once for the whole
// file, so no test here depends on file-system state another test left
// behind.
class IconReturningListController : public ListController {
public:
    std::optional<std::string> iconFor(std::size_t /*index*/) const override {
        return std::string("paintItemIconTest.svg");
    }
    float iconSize() const override { return 12.0f; }
};

class PaintItemIconFixture : public ::testing::Test {
protected:
    void SetUp() override {
        Bundle& bundle = Bundle::instance();
        std::error_code ec;
        std::filesystem::create_directories(bundle.resourcesDir(), ec);
        filePath_ = (std::filesystem::path(bundle.resourcesDir()) / "paintItemIconTest.svg").string();
        std::ofstream file(filePath_, std::ios::binary);
        file << "<svg xmlns=\"http://www.w3.org/2000/svg\" viewBox=\"0 0 10 10\">"
                "<rect width=\"10\" height=\"10\" fill=\"#ff0000\"/></svg>";
    }

    void TearDown() override {
        std::error_code ec;
        std::filesystem::remove(filePath_, ec);
        std::filesystem::remove(Bundle::instance().resourcesDir(), ec);   // only if now empty
    }

    std::string filePath_;
};

TEST_F(PaintItemIconFixture, PaintItemIconReturnsZeroForNoResource) {
    EXPECT_EQ(Item::paintItemIcon(SharedContext(), 0.0, 0.0, std::nullopt, 12.0f, 6.0f), 0.0);
}

TEST_F(PaintItemIconFixture, PaintItemIconReturnsZeroForAResourceThatFailsToLoad) {
    EXPECT_EQ(Item::paintItemIcon(SharedContext(), 0.0, 0.0, std::string("NoSuchIcon.svg"), 12.0f, 6.0f), 0.0);
}

TEST_F(PaintItemIconFixture, PaintItemIconReturnsIconSizePlusGapForARealResource) {
    double consumed = Item::paintItemIcon(SharedContext(), 0.0, 0.0, std::string("paintItemIconTest.svg"), 12.0f, 6.0f);
    EXPECT_DOUBLE_EQ(consumed, 18.0);
}

TEST_F(PaintItemIconFixture, ListItemPaintWithAnIconReturningControllerDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<IconReturningListController>();
    ListItem* item = controller.createItem(0);
    ASSERT_NE(item, nullptr);

    item->paint(SharedContext(), Rect(0.0f, 0.0f, 64.0f, 20.0f), 0, controller);

    controller.releaseItem(item);
}

TEST(Item, PaintSetsClientBoundsFromStyle) {
    TestOwner owner;
    auto& controller = *owner.make<ListController>();
    ListItem* item = controller.createItem(0);
    ASSERT_NE(item, nullptr);

    Rect rect(5.0f, 5.0f, 50.0f, 20.0f);
    item->paint(SharedContext(), rect, 0, controller);

    EXPECT_FLOAT_EQ(item->clientBounds().size().width, rect.size().width);
    EXPECT_FLOAT_EQ(item->clientBounds().size().height, rect.size().height);

    controller.releaseItem(item);
}

// ---------------------------------------------------------------------
// TreeItem paint() - takes TreeController&, not the generic
// ItemController& ListItem/TableItem use (see TreeItem's own class
// comment, items.h, for why).
// ---------------------------------------------------------------------

TEST(TreeItem, PaintWithNoModelDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    TreeItem* item = controller.createItem({});
    ASSERT_NE(item, nullptr);

    item->paint(SharedContext(), Rect(0.0f, 0.0f, 64.0f, 20.0f), {}, controller);

    controller.releaseItem(item);
}

TEST(TreeItem, PaintForALeafAndAnExpandableNodeBothDoNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);

    // Path {0} has children (expandable, draws a glyph); path {1} is a
    // leaf (no glyph, same reserved indent space).
    TreeItem* expandableItem = controller.createItem({ 0u });
    ASSERT_NE(expandableItem, nullptr);
    expandableItem->paint(SharedContext(), Rect(0.0f, 0.0f, 100.0f, 20.0f), { 0u }, controller);
    controller.releaseItem(expandableItem);

    TreeItem* leafItem = controller.createItem({ 1u });
    ASSERT_NE(leafItem, nullptr);
    leafItem->paint(SharedContext(), Rect(0.0f, 0.0f, 100.0f, 20.0f), { 1u }, controller);
    controller.releaseItem(leafItem);
}

TEST(TreeItem, PaintAtADeeperPathDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<TreeController>();
    auto& model = *new StubTreeModel();
    controller.setModel(&model);
    controller.setExpanded({ 0u }, true);

    TreeItem* item = controller.createItem({ 0u, 1u });
    ASSERT_NE(item, nullptr);
    item->paint(SharedContext(), Rect(0.0f, 0.0f, 100.0f, 20.0f), { 0u, 1u }, controller);
    controller.releaseItem(item);
}

namespace {
class IconReturningTreeController : public TreeController {
public:
    std::optional<std::string> iconFor(const std::vector<std::size_t>& /*path*/) const override {
        return std::string("paintItemIconTest.svg");
    }
    float iconSize() const override { return 12.0f; }
};
}  // namespace

TEST_F(PaintItemIconFixture, TreeItemPaintWithAnIconReturningControllerDoesNotCrash) {
    TestOwner owner;
    auto& controller = *owner.make<IconReturningTreeController>();
    TreeItem* item = controller.createItem({});
    ASSERT_NE(item, nullptr);

    item->paint(SharedContext(), Rect(0.0f, 0.0f, 100.0f, 20.0f), {}, controller);

    controller.releaseItem(item);
}
