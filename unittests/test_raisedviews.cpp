#include "newui/newui.h"
#include "newui/reflection.h"
#include "newui/reflectionio.h"
#include "newui/rootview.h"
#include "newui/subview.h"

#include <gtest/gtest.h>

#include <cstdint>
#include <cstdlib>
#include <string>
#include <vector>

// Raised views (View::isRaised()): painted by the RootView after the whole tree, unclipped by their ancestors,
// and hit-tested before the tree. Headless, like test_rootview.cpp: a RootView with no Frame, sized with
// setBounds() so it has a buffer, and its protected repaint/mouse entry points opened up by a subclass.

namespace {

class RaisedRoot : public newui::RootView {
public:
    using newui::RootView::RootView;
    using newui::RootView::mouseDown;
    using newui::RootView::mouseMove;
    using newui::RootView::cursorTargetAt;
    using newui::RootView::repaint;
    using newui::RootView::repaintNow;
    using newui::RootView::setRepaintMode;
    using newui::RootView::setVerifyRepaint;
    using newui::RootView::dirtyRect;
};

constexpr std::uint32_t kRed = 0xFFFF0000u;
constexpr std::uint32_t kGreen = 0xFF00FF00u;
constexpr std::uint32_t kBlue = 0xFF0000FFu;

class Fill : public newui::SubView {
public:
    explicit Fill(std::uint32_t color) : color_(color) {}
    void paint(BLContext& ctx) override {
        ctx.set_fill_style(BLRgba32(color_));
        ctx.fill_rect(BLRect(0, 0, bounds().size().width, bounds().size().height));
    }

private:
    std::uint32_t color_;
};

// Only its left half is on it: the right half lets points through.
class LeftHalf : public Fill {
public:
    using Fill::Fill;
    bool hitsAt(const newui::Point& localPt) const override { return localPt.x < bounds().size().width / 2.0f; }
};

template<typename T>
T* add(newui::View& parent, const newui::Rect& bounds, T* view) {
    view->setBounds(bounds);
    view->setVisible(true);
    parent.addChild(view);
    return view;
}

newui::SubView* addPlain(newui::View& parent, const newui::Rect& bounds) {
    return add(parent, bounds, new newui::SubView());
}

Fill* addFill(newui::View& parent, const newui::Rect& bounds, std::uint32_t color) {
    return add(parent, bounds, new Fill(color));
}

std::uint32_t pixel(newui::RootView& root, int x, int y) {
    BLImageData data;
    root.getImageBuffer().get_data(&data);
    const auto* row = reinterpret_cast<const std::uint32_t*>(static_cast<const std::uint8_t*>(data.pixel_data) + intptr_t(y) * data.stride);
    return row[x];
}

std::vector<std::uint8_t> bytesOf(newui::RootView& root) {
    BLImageData data;
    root.getImageBuffer().get_data(&data);
    std::vector<std::uint8_t> bytes;
    for (int y = 0; y < data.size.h; ++y) {
        const auto* row = static_cast<const std::uint8_t*>(data.pixel_data) + intptr_t(y) * data.stride;
        bytes.insert(bytes.end(), row, row + size_t(data.size.w) * 4);
    }
    return bytes;
}

int largestDelta(const std::vector<std::uint8_t>& a, const std::vector<std::uint8_t>& b) {
    if (a.size() != b.size()) {
        return 1 << 30;
    }
    int largest = 0;
    for (size_t i = 0; i < a.size(); ++i) {
        const int delta = std::abs(int(a[i]) - int(b[i]));
        largest = delta > largest ? delta : largest;
    }
    return largest;
}

// A 200x100 root holding `bar` (0,0 200x20, like a top bar) with `dock` inside it: dock is 40x60 at (20,0), so
// all but its top 20 px lie below the bar. `under` (green) is a later sibling of bar that the dock overlaps.
struct BarFixture {
    RaisedRoot* root = new RaisedRoot(nullptr, newui::Rect(0, 0, 10, 10), "raised");
    newui::SubView* bar = nullptr;
    Fill* dock = nullptr;
    Fill* under = nullptr;

    explicit BarFixture(bool raised = true) {
        root->setRepaintMode(newui::RepaintMode::Dirty);
        root->setVerifyRepaint(false);
        bar = addPlain(*root, newui::Rect(0, 0, 200, 20));
        dock = new Fill(kRed);
        dock->setRaised(raised);
        add(*bar, newui::Rect(20, 0, 40, 60), dock);
        under = addFill(*root, newui::Rect(0, 30, 200, 70), kGreen);
        root->setBounds(newui::Rect(0, 0, 200, 100));
        root->repaintNow();
    }

    ~BarFixture() {
        root->destroy();
        delete root;
    }

    // Repaints what was invalidated and expects exactly what a full repaint gives.
    void expectPrunedEqualsFull(const char* what) {
        root->repaint();
        const auto pruned = bytesOf(*root);
        root->setRepaintMode(newui::RepaintMode::Full);
        root->repaintNow();
        const auto full = bytesOf(*root);
        root->setRepaintMode(newui::RepaintMode::Dirty);
        EXPECT_LE(largestDelta(pruned, full), 2) << "after: " << what;
    }

    newui::SubView* hit(float x, float y) {
        newui::Point local;
        return root->hitTest(newui::Point(x, y), local);
    }
};

int g_dockDowns = 0;
newui::SyncReturn countDockDown(newui::View&, const newui::Point&, std::uint32_t, std::uint32_t) {
    ++g_dockDowns;
    return newui::SyncReturn::Handled;
}

}

TEST(RaisedViews, ARaisedViewPaintsPastItsParentAndOverLaterSiblings) {
    BarFixture f;
    EXPECT_EQ(pixel(*f.root, 30, 10), kRed) << "inside the bar";
    EXPECT_EQ(pixel(*f.root, 30, 50), kRed) << "below the bar, over the later green sibling";
    EXPECT_EQ(pixel(*f.root, 100, 50), kGreen) << "the sibling elsewhere";
}

TEST(RaisedViews, AViewThatIsNotRaisedStaysClippedToItsParent) {
    BarFixture f(false);
    EXPECT_EQ(pixel(*f.root, 30, 10), kRed);
    EXPECT_EQ(pixel(*f.root, 30, 50), kGreen);
}

TEST(RaisedViews, ARaisedViewIsHitTestedPastItsParentAndBeforeLaterSiblings) {
    BarFixture f;
    EXPECT_EQ(f.hit(30, 50), f.dock);
    EXPECT_EQ(f.hit(30, 10), f.dock);
    EXPECT_EQ(f.hit(100, 50), f.under);
    EXPECT_EQ(f.root->cursorTargetAt(newui::Point(30, 50)), f.dock);

    newui::Point local;
    f.root->hitTest(newui::Point(30, 50), local);
    EXPECT_FLOAT_EQ(local.x, 10.0f);
    EXPECT_FLOAT_EQ(local.y, 50.0f);
}

TEST(RaisedViews, MouseDownBelowTheParentReachesTheRaisedView) {
    BarFixture f;
    g_dockDowns = 0;
    f.dock->onMouseDown += countDockDown;
    f.root->mouseDown(newui::Point(30, 50), 1, 0);
    EXPECT_EQ(g_dockDowns, 1);
}

TEST(RaisedViews, NotRaisedThePointBelowTheParentGoesToTheSibling) {
    BarFixture f(false);
    EXPECT_EQ(f.hit(30, 50), f.under);
}

TEST(RaisedViews, HitsAtFalseLetsThePointThroughToWhatIsBeneath) {
    BarFixture f;
    auto* half = new LeftHalf(kBlue);
    half->setRaised(true);
    add(*f.bar, newui::Rect(100, 0, 40, 60), half);
    EXPECT_EQ(f.hit(105, 50), half);
    EXPECT_EQ(f.hit(135, 50), f.under) << "the right half is see-through";
    EXPECT_EQ(f.hit(135, 10), f.bar) << "and inside the bar the bar is beneath";
}

TEST(RaisedViews, HitsAtAppliesToViewsThatAreNotRaisedToo) {
    BarFixture f(false);
    auto* half = add(*f.root, newui::Rect(0, 40, 100, 40), new LeftHalf(kBlue));
    EXPECT_EQ(f.hit(20, 50), half);
    EXPECT_EQ(f.hit(80, 50), f.under);
}

TEST(RaisedViews, HidingAnAncestorHidesTheRaisedViewAndItsHits) {
    BarFixture f;
    f.bar->setVisible(false);
    f.expectPrunedEqualsFull("hiding the bar");
    EXPECT_EQ(pixel(*f.root, 30, 50), kGreen);
    EXPECT_EQ(f.hit(30, 50), f.under);
    EXPECT_FALSE(f.root->showsRaised(*f.dock));

    f.bar->setVisible(true);
    f.expectPrunedEqualsFull("showing the bar");
    EXPECT_EQ(pixel(*f.root, 30, 50), kRed);
}

TEST(RaisedViews, TheLastRaisedIsOnTopAndARaisedViewInsideARaisedViewIsAboveIt) {
    BarFixture f;
    auto* other = new Fill(kBlue);
    add(*f.root, newui::Rect(40, 40, 40, 40), other);
    other->setRaised(true);
    f.root->repaintNow();
    EXPECT_EQ(pixel(*f.root, 50, 50), kBlue) << "raised after the dock";
    EXPECT_EQ(f.hit(50, 50), other);

    // A view raised inside the dock, then the dock raised again: the inner one stays above the dock.
    auto* inner = new Fill(kGreen);
    inner->setRaised(true);
    add(*f.dock, newui::Rect(0, 40, 10, 10), inner);
    f.dock->setRaised(false);
    f.dock->setRaised(true);
    const auto& order = f.root->raisedViews();
    ASSERT_EQ(order.size(), 3u);
    EXPECT_EQ(order[0], other);
    EXPECT_EQ(order[1], f.dock);
    EXPECT_EQ(order[2], inner);
    f.root->repaintNow();
    EXPECT_EQ(pixel(*f.root, 25, 45), kGreen);
    EXPECT_EQ(f.hit(25, 45), inner);
}

TEST(RaisedViews, TheRegistryFollowsAttachDetachAndTheFlag) {
    BarFixture f;
    EXPECT_EQ(f.root->raisedViews(), std::vector<newui::SubView*>{f.dock});

    f.bar->removeChild(f.dock);
    EXPECT_TRUE(f.root->raisedViews().empty());
    f.bar->addChild(f.dock);
    EXPECT_EQ(f.root->raisedViews(), std::vector<newui::SubView*>{f.dock});

    f.dock->setRaised(false);
    EXPECT_TRUE(f.root->raisedViews().empty());

    // A subtree built off the tree registers its raised views when it is attached, outer first.
    auto* card = new newui::SubView();
    card->setRaised(true);
    auto* inside = new newui::SubView();
    inside->setRaised(true);
    card->addChild(inside);
    f.root->addChild(card);
    const std::vector<newui::SubView*> expected{card, inside};
    EXPECT_EQ(f.root->raisedViews(), expected);

    card->free();
    EXPECT_TRUE(f.root->raisedViews().empty());
}

TEST(RaisedViews, ADetachedRaisedViewPaintsInItsParentAsUsual) {
    auto* parent = new newui::SubView();
    parent->setBounds(newui::Rect(0, 0, 50, 50));
    auto* child = new Fill(kRed);
    child->setRaised(true);
    add(*parent, newui::Rect(0, 0, 10, 10), child);
    newui::Point local;
    EXPECT_EQ(parent->hitTestChildren(newui::Point(5, 5), local), child);
    parent->free();
}

TEST(RaisedViews, MovingTheParentRepaintsWhereTheRaisedViewWasAndIsNow) {
    BarFixture f;
    f.bar->setBounds(newui::Rect(60, 0, 140, 20));
    f.expectPrunedEqualsFull("moving the bar");
    EXPECT_EQ(pixel(*f.root, 30, 50), kGreen) << "gone from where it was";
    EXPECT_EQ(pixel(*f.root, 90, 50), kRed) << "drawn where it is";
}

TEST(RaisedViews, MovingResizingAndRemovingTheRaisedViewPrunesToAFullRepaint) {
    BarFixture f;
    f.dock->setBounds(newui::Rect(100, 0, 60, 80));
    f.expectPrunedEqualsFull("moving and growing the dock");
    f.dock->setVisible(false);
    f.expectPrunedEqualsFull("hiding the dock");
    f.dock->setVisible(true);
    f.expectPrunedEqualsFull("showing the dock");
    f.dock->setRaised(false);
    f.expectPrunedEqualsFull("lowering the dock");
    f.dock->setRaised(true);
    f.expectPrunedEqualsFull("raising the dock");
    f.bar->removeChild(f.dock);
    f.expectPrunedEqualsFull("removing the dock");
    f.dock->free();
}

TEST(RaisedViews, ScrollingAnAncestorRepaintsTheRaisedView) {
    BarFixture f;
    f.bar->setOrigin(newui::Point(-30, 0));
    f.expectPrunedEqualsFull("scrolling the bar");
    EXPECT_EQ(pixel(*f.root, 60, 50), kRed);
    EXPECT_EQ(f.hit(60, 50), f.dock);
}

TEST(RaisedViews, VerifiedPrunedRepaintsStayQuiet) {
    BarFixture f;
    f.root->setVerifyRepaint(true);
    f.bar->setBounds(newui::Rect(10, 0, 190, 20));
    f.root->repaint();
    f.dock->setBounds(newui::Rect(0, 0, 80, 90));
    f.root->repaint();
    f.bar->setVisible(false);
    f.root->repaint();
    EXPECT_EQ(f.root->repaintVerifyMismatches(), 0u);
}

TEST(RaisedViews, RaisedIsAReflectedPropertyThatRoundTripsAndDefaultsToFalse) {
    auto* view = new newui::SubView();
    view->setRaised(true);
    newui::reflection::ObjectWriter writer;
    writer.write(view);
    const std::string text = json5::to_string(writer.doc);
    EXPECT_NE(text.find("raised: true"), std::string::npos) << text;

    newui::reflection::ObjectReader reader;
    ASSERT_FALSE(json5::from_string(text, reader.doc));
    newui::View* fresh = reader.readNew<newui::View>();
    ASSERT_NE(fresh, nullptr);
    EXPECT_TRUE(fresh->isRaised());

    newui::reflection::ObjectReader plain;
    ASSERT_FALSE(json5::from_string("{ type: \"SubView\" }", plain.doc));
    newui::View* defaulted = plain.readNew<newui::View>();
    ASSERT_NE(defaulted, nullptr);
    EXPECT_FALSE(defaulted->isRaised());

    for (newui::View* v : { fresh, defaulted, static_cast<newui::View*>(view) }) {
        v->destroy();
        delete v;
    }
}
