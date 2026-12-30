#include "newui/application.h"
#include "newui/dockcontroller.h"
#include "newui/frame.h"
#include "newui/layout.h"
#include "newui/rootview.h"
#include "newui/splitter.h"
#include "newui/win32/winheaders.h"
#include "newui/win32/nativehandles.h"

#include <gtest/gtest.h>

#include <stdexcept>

using newui::DockController;
using newui::DockSide;
using newui::DockState;
using newui::DockStyle;
using newui::Panel;
using newui::PanelSpec;

namespace {

    // A window laid out as an app's .newui would be: a left dock (stacked) and a bottom dock (tabbed) around a centre.
    class DockingTest : public ::testing::Test {
    protected:
        void SetUp() override {
            newui::RootView& root = frame_.rootView();
            root.setLayout(std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical));

            auto* bottomSplitter = new newui::Splitter();
            bottomSplitter->setName("bottomSplitter");
            bottomSplitter->setOrientation(newui::Orientation::Vertical);
            bottomSplitter->setFixedPane(newui::SplitterFixedPane::Second);
            bottomSplitter->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
            root.addChild(bottomSplitter);

            auto* leftSplitter = new newui::Splitter();
            leftSplitter->setName("leftSplitter");
            leftSplitter->setFixedPane(newui::SplitterFixedPane::First);
            bottomSplitter->addChild(leftSplitter);
            leftSplitter->addChild(area("left"));
            auto* centre = new newui::SubView();
            centre->setName("centre");
            leftSplitter->addChild(centre);
            bottomSplitter->addChild(area("bottom"));

            root.setBounds(newui::Rect(0.0f, 0.0f, 1000.0f, 700.0f));
            root.updateLayout();
            docks_ = root.createOwned<DockController>(frame_);
        }

        // A frame whose window is up is torn down through its window; drain what that posts (WM_QUIT included).
        void TearDown() override {
            if (frame_.frameHandle() != nullptr) {
                ::DestroyWindow(newui::win32::toHWND(frame_.frameHandle()));
            }
            MSG message;
            while (::PeekMessage(&message, nullptr, 0, 0, PM_REMOVE)) {
                if (message.message != WM_QUIT) {
                    ::DispatchMessage(&message);
                }
            }
            newui::Application::instance().setFrame(nullptr);
        }

        static newui::SubView* area(const std::string& side) {
            auto* area = new newui::SubView();
            area->setName(side + "Area");
            area->setVisible(true);
            area->setLayout(std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical));
            auto* body = new newui::SubView();
            body->setName(side + "AreaBody");
            body->setVisible(true);
            body->setLayout(std::make_unique<newui::FlexLayout>(newui::Orientation::Vertical));
            body->setLayoutParams(std::make_unique<newui::FlexLayoutParams>(1.0f));
            area->addChild(body);
            return area;
        }

        Panel* add(const std::string& id, DockSide side, bool collapsed = false) {
            PanelSpec spec;
            spec.id = id;
            spec.title = id + " title";
            spec.side = side;
            spec.collapsed = collapsed;
            spec.panel = new Panel(id, spec.title);
            docks_->add(spec);
            return spec.panel;
        }

        // explorer + outline on the left, output + problems + debug in the bottom tabs.
        void buildIde(const DockState& saved = DockState()) {
            docks_->setDockStyle(DockSide::Bottom, DockStyle::Tabbed);
            add("explorer", DockSide::Left);
            add("outline", DockSide::Left);
            add("output", DockSide::Bottom);
            add("problems", DockSide::Bottom);
            add("debug", DockSide::Bottom);
            docks_->build();
            docks_->restore(saved);
            frame_.rootView().updateLayout();
        }

        newui::TabbedPanelDock& bottom() { return dynamic_cast<newui::TabbedPanelDock&>(*docks_->dock(DockSide::Bottom)); }

        newui::Frame frame_;
        DockController* docks_ = nullptr;
    };

}

TEST_F(DockingTest, EachSideWithPanelsGetsItsKindOfDock) {
    buildIde();
    ASSERT_NE(docks_->dock(DockSide::Left), nullptr);
    EXPECT_EQ(dynamic_cast<newui::TabbedPanelDock*>(docks_->dock(DockSide::Left)), nullptr);
    EXPECT_NE(dynamic_cast<newui::TabbedPanelDock*>(docks_->dock(DockSide::Bottom)), nullptr);
    EXPECT_EQ(docks_->dock(DockSide::Right), nullptr);
    EXPECT_EQ(docks_->dock(DockSide::Left)->parent(), frame_.rootView().findView("leftAreaBody"));
}

TEST_F(DockingTest, APanelOnASideWithoutABodyIsRefused) {
    add("inspector", DockSide::Right);
    EXPECT_THROW(docks_->build(), std::runtime_error);
}

TEST_F(DockingTest, StackedPanelsStackInTableOrder) {
    buildIde();
    Panel& explorer = *docks_->panel("explorer");
    Panel& outline = *docks_->panel("outline");
    EXPECT_TRUE(explorer.titleBarVisible());
    EXPECT_FLOAT_EQ(explorer.bounds().top() + explorer.desiredHeight() + newui::PanelDock::kSpacing, outline.bounds().top());
    const float before = outline.bounds().top();
    explorer.setCollapsed(true);
    EXPECT_LT(outline.bounds().top(), before);
    EXPECT_TRUE(docks_->layout().find("explorer")->collapsed);
}

TEST_F(DockingTest, ATabbedDockShowsOnlyTheSelectedPanelUnderItsTabs) {
    buildIde();
    ASSERT_EQ(bottom().tabCount(), 3u);
    EXPECT_EQ(bottom().tabPanelId(0), "output");
    EXPECT_EQ(bottom().tab(1)->text(), "problems title");
    EXPECT_TRUE(bottom().tab(0)->isChecked());

    Panel& output = *docks_->panel("output");
    Panel& problems = *docks_->panel("problems");
    EXPECT_FALSE(output.titleBarVisible()) << "the tab stands in for it";
    EXPECT_FALSE(output.collapsible());
    EXPECT_TRUE(output.isVisible());
    EXPECT_FALSE(problems.isVisible());
    EXPECT_FLOAT_EQ(output.bounds().top(), newui::TabbedPanelDock::kStripHeight);
    EXPECT_FLOAT_EQ(output.bounds().height(), bottom().bounds().height() - newui::TabbedPanelDock::kStripHeight);

    docks_->layout().select("problems");
    EXPECT_FALSE(output.isVisible());
    EXPECT_TRUE(problems.isVisible());
    EXPECT_TRUE(bottom().tab(1)->isChecked());
    EXPECT_FALSE(bottom().tab(0)->isChecked());
}

TEST_F(DockingTest, HidingATabbedPanelDropsItsTab) {
    buildIde();
    docks_->layout().select("problems");
    docks_->layout().setUserHidden("problems", true);
    ASSERT_EQ(bottom().tabCount(), 2u);
    EXPECT_EQ(bottom().tabPanelId(1), "debug");
    EXPECT_TRUE(docks_->panel("output")->isVisible()) << "the first shown one is selected again";
    EXPECT_FALSE(docks_->panel("problems")->isVisible());
    docks_->layout().setUserHidden("debug", true);
    EXPECT_EQ(frame_.rootView().findView("debugDockTab"), nullptr) << "a spare tab keeps no panel's name";
}

TEST_F(DockingTest, ShowingAPanelOpensItsDockAndSelectsIt) {
    buildIde();
    docks_->toggle(DockSide::Bottom);
    docks_->layout().setUserHidden("debug", true);
    ASSERT_TRUE(docks_->dockCollapsed(DockSide::Bottom));
    docks_->togglePanel("debug");
    EXPECT_FALSE(docks_->dockCollapsed(DockSide::Bottom));
    EXPECT_TRUE(docks_->panelShown("debug"));
    EXPECT_EQ(docks_->layout().selected(DockSide::Bottom), "debug");
    EXPECT_TRUE(docks_->panel("debug")->isVisible());
}

TEST_F(DockingTest, TogglingADockHidesItsAreaAndSaysSo) {
    buildIde();
    std::string said;
    docks_->onStatusText += [&](DockController&, const std::string& text) {
        said = text;
        return newui::SyncReturn(newui::SyncReturn::Handled);
    };
    docks_->toggle(DockSide::Left);
    EXPECT_TRUE(docks_->dockCollapsed(DockSide::Left));
    EXPECT_FALSE(docks_->dockArea(DockSide::Left)->isVisible());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), 0.0f);
    EXPECT_EQ(said, "Left area hidden");
    docks_->toggle(DockSide::Left);
    EXPECT_TRUE(docks_->dockArea(DockSide::Left)->isVisible());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), docks_->dockSize(DockSide::Left));
}

TEST_F(DockingTest, ChangesAreCapturedAndReportedAfterRestore) {
    buildIde();
    int reports = 0;
    docks_->onStateChanged += [&](DockController&) {
        ++reports;
        return newui::SyncReturn(newui::SyncReturn::Handled);
    };
    docks_->layout().setUserHidden("outline", true);
    docks_->layout().select("debug");
    docks_->setDockSize(DockSide::Bottom, 300.0f);
    EXPECT_GE(reports, 3);
    const DockState& state = docks_->state();
    ASSERT_EQ(state.panels.size(), 5u);
    EXPECT_EQ(state.panels[1].id, "outline");
    EXPECT_TRUE(state.panels[1].userHidden);
    EXPECT_EQ(state.selected[int(DockSide::Bottom)], "debug");
    EXPECT_EQ(state.selected[int(DockSide::Left)], "") << "a stacked dock selects nothing";
    EXPECT_FLOAT_EQ(state.areas[int(DockSide::Bottom)].size, 300.0f);
}

TEST_F(DockingTest, ASavedStateIsAppliedOnRestore) {
    DockState saved;
    saved.areas[int(DockSide::Left)].size = 320.0f;
    saved.areas[int(DockSide::Bottom)].collapsed = true;
    DockState::PanelState outline;
    outline.id = "outline";
    outline.collapsed = true;
    DockState::PanelState explorer;
    explorer.id = "explorer";
    DockState::PanelState gone;
    gone.id = "noLongerThere";
    DockState::PanelState output;
    output.id = "output";
    output.userHidden = true;
    saved.panels = {outline, explorer, gone, output};
    saved.selected[int(DockSide::Bottom)] = "debug";
    buildIde(saved);

    EXPECT_EQ(docks_->layout().docked(DockSide::Left), (std::vector<std::string>{"outline", "explorer"}));
    EXPECT_TRUE(docks_->panel("outline")->collapsed());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), 320.0f);
    EXPECT_TRUE(docks_->dockCollapsed(DockSide::Bottom));
    EXPECT_FALSE(docks_->panelShown("output"));
    EXPECT_EQ(docks_->layout().selected(DockSide::Bottom), "debug");
}

TEST_F(DockingTest, ATabbedPanelsMenuHasNoCollapse) {
    buildIde();
    const auto entries = docks_->panelMenuEntries(*docks_->panel("output"), newui::Point(0.0f, 0.0f));
    ASSERT_EQ(entries.size(), 3u);
    EXPECT_EQ(entries[0].text, "Float");
    EXPECT_EQ(entries[1].text, "Move to Left");
    EXPECT_EQ(entries[2].text, "Hide");
    const auto stacked = docks_->panelMenuEntries(*docks_->panel("explorer"), newui::Point(0.0f, 0.0f));
    ASSERT_EQ(stacked.size(), 4u);
    EXPECT_EQ(stacked[2].text, "Move to Bottom");
    EXPECT_EQ(stacked[0].text, "Collapse");
}

TEST_F(DockingTest, AFloatedPanelGoesBackToItsTabbedDockAsATab) {
    ASSERT_TRUE(frame_.initialize());
    ::ShowWindow(newui::win32::toHWND(frame_.frameHandle()), SW_HIDE);
    buildIde();
    Panel& output = *docks_->panel("output");
    docks_->layout().tearOff("output", 100.0f, 100.0f);
    ASSERT_NE(docks_->floatingFrame("output"), nullptr);
    EXPECT_EQ(output.parent(), &docks_->floatingFrame("output")->rootView());
    EXPECT_TRUE(output.titleBarVisible()) << "a floating panel has its own title bar";
    EXPECT_EQ(bottom().tabCount(), 2u);

    docks_->layout().dock("output", 0);
    EXPECT_EQ(output.parent(), &bottom());
    EXPECT_FALSE(output.titleBarVisible());
    EXPECT_EQ(bottom().tabPanelId(0), "output");
    EXPECT_FALSE(docks_->floatingShowing("output"));
}

TEST_F(DockingTest, ResetLayoutBringsEveryPanelBack) {
    buildIde();
    docks_->layout().setUserHidden("problems", true);
    docks_->layout().move("outline", 0);
    docks_->toggle(DockSide::Left);
    docks_->resetLayout();
    EXPECT_EQ(docks_->layout().docked(DockSide::Left), (std::vector<std::string>{"explorer", "outline"}));
    EXPECT_TRUE(docks_->panelShown("problems"));
    EXPECT_FALSE(docks_->dockCollapsed(DockSide::Left));
}

TEST_F(DockingTest, ASideWithoutPanelsKeepsItsAreaShut) {
    docks_->setDockStyle(DockSide::Bottom, DockStyle::Tabbed);
    add("output", DockSide::Bottom);
    docks_->build();
    docks_->restore(DockState());
    EXPECT_FALSE(docks_->dockArea(DockSide::Left)->isVisible());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), 0.0f);
    docks_->toggle(DockSide::Left);
    EXPECT_FALSE(docks_->dockArea(DockSide::Left)->isVisible()) << "nothing to show";
    EXPECT_TRUE(docks_->dockArea(DockSide::Bottom)->isVisible());
}

TEST_F(DockingTest, APanelMovesToAnotherSideAndIsSavedThere) {
    buildIde();
    Panel& explorer = *docks_->panel("explorer");
    explorer.setCollapsed(true);
    docks_->toggle(DockSide::Bottom);
    docks_->movePanel("explorer", DockSide::Bottom, 1);

    EXPECT_EQ(explorer.parent(), &bottom());
    EXPECT_EQ(docks_->panel("explorer"), &explorer);
    EXPECT_FALSE(explorer.titleBarVisible()) << "set up for tabs";
    EXPECT_FALSE(docks_->dockCollapsed(DockSide::Bottom)) << "shown where it went";
    ASSERT_EQ(bottom().tabCount(), 4u);
    EXPECT_EQ(bottom().tabPanelId(1), "explorer");
    EXPECT_TRUE(explorer.isVisible());
    EXPECT_GT(explorer.bodyHeight(), 0.0f);
    EXPECT_EQ(docks_->dock(DockSide::Left)->panel("explorer"), nullptr);

    // Its old dock no longer listens: one close, one change.
    int reports = 0;
    docks_->onStateChanged += [&](DockController&) {
        ++reports;
        return newui::SyncReturn(newui::SyncReturn::Handled);
    };
    explorer.onCloseRequested(explorer);
    EXPECT_FALSE(docks_->panelShown("explorer"));
    EXPECT_EQ(reports, 1);

    for (const DockState::PanelState& state : docks_->state().panels) {
        EXPECT_EQ(state.side, state.id == "explorer" ? "bottom" : "") << state.id;
    }
    docks_->resetLayout();
    EXPECT_EQ(docks_->layout().docked(DockSide::Left), (std::vector<std::string>{"explorer", "outline"}));
    EXPECT_EQ(explorer.parent(), docks_->dock(DockSide::Left));
    EXPECT_TRUE(explorer.titleBarVisible());
}

TEST_F(DockingTest, ASavedSideIsAppliedAndAnUnknownOneIsnt) {
    DockState saved;
    DockState::PanelState debug;
    debug.id = "debug";
    debug.side = "left";
    DockState::PanelState output;
    output.id = "output";
    output.side = "right";   // no such area in this window
    saved.panels = {debug, output};
    buildIde(saved);
    EXPECT_EQ(docks_->layout().docked(DockSide::Left), (std::vector<std::string>{"explorer", "outline", "debug"}));
    EXPECT_EQ(docks_->panel("debug")->parent(), docks_->dock(DockSide::Left));
    EXPECT_EQ(docks_->layout().find("output")->side, DockSide::Bottom);
}

TEST_F(DockingTest, AnAreaWithoutPanelsShutsAndOpensAgain) {
    buildIde();
    docks_->movePanel("explorer", DockSide::Bottom);
    EXPECT_TRUE(docks_->dockArea(DockSide::Left)->isVisible());
    docks_->movePanel("outline", DockSide::Bottom);
    EXPECT_FALSE(docks_->dockArea(DockSide::Left)->isVisible());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), 0.0f);
    EXPECT_FALSE(docks_->dockSplitter(DockSide::Left)->isResizable());
    docks_->movePanel("output", DockSide::Left);
    EXPECT_TRUE(docks_->dockArea(DockSide::Left)->isVisible());
    EXPECT_FLOAT_EQ(docks_->dockSplitter(DockSide::Left)->splitPosition(), docks_->dockSize(DockSide::Left));
    EXPECT_TRUE(docks_->dockSplitter(DockSide::Left)->isResizable());
}

TEST_F(DockingTest, AFloatingPanelDocksOnTheSideItIsDroppedOn) {
    ASSERT_TRUE(frame_.initialize());
    ::ShowWindow(newui::win32::toHWND(frame_.frameHandle()), SW_HIDE);
    buildIde();
    frame_.rootView().setBounds(newui::Rect(0.0f, 0.0f, 1000.0f, 700.0f));   // the hidden window has no size
    frame_.rootView().updateLayout();
    Panel& output = *docks_->panel("output");
    docks_->layout().tearOff("output", 100.0f, 100.0f);
    newui::View& left = *docks_->dock(DockSide::Left);
    const newui::Point over = left.localToScreen(newui::Point(20.0f, left.bounds().height() - 5.0f));
    docks_->hoverFloating("output", over);
    EXPECT_TRUE(docks_->dock(DockSide::Left)->dropTargetShowing());
    EXPECT_FALSE(bottom().dropTargetShowing());
    docks_->dropFloating("output", over);
    EXPECT_FALSE(docks_->dock(DockSide::Left)->dropTargetShowing());
    EXPECT_EQ(output.parent(), docks_->dock(DockSide::Left));
    EXPECT_FALSE(docks_->floatingShowing("output"));

    // A hidden area: near its edge of the window.
    docks_->toggle(DockSide::Left);
    docks_->layout().tearOff("output", 100.0f, 100.0f);
    newui::View& splitter = *docks_->dockSplitter(DockSide::Left);
    docks_->hoverFloating("output", splitter.localToScreen(newui::Point(DockController::kEdgeDrop + 5.0f, 50.0f)));
    EXPECT_FALSE(docks_->edgeDropShowing());
    const newui::Point edge = splitter.localToScreen(newui::Point(10.0f, 50.0f));
    docks_->hoverFloating("output", edge);
    EXPECT_TRUE(docks_->edgeDropShowing());
    docks_->dropFloating("output", edge);
    EXPECT_FALSE(docks_->edgeDropShowing());
    EXPECT_FALSE(docks_->dockCollapsed(DockSide::Left));
    EXPECT_EQ(output.parent(), docks_->dock(DockSide::Left));
}

TEST_F(DockingTest, AFixedPanelStaysAndItsSideTakesNoOthers) {
    PanelSpec bar;
    bar.id = "bar";
    bar.title = "bar";
    bar.side = DockSide::Left;
    bar.canTearOff = false;
    bar.panel = new Panel("bar", "bar");
    docks_->add(bar);
    add("output", DockSide::Bottom);
    docks_->build();
    docks_->restore(DockState());
    EXPECT_FALSE(docks_->takesPanels(DockSide::Left));
    EXPECT_THROW(docks_->movePanel("output", DockSide::Left), std::runtime_error);
    EXPECT_THROW(docks_->movePanel("bar", DockSide::Bottom), std::runtime_error);
    EXPECT_THROW(docks_->layout().dockTo("bar", DockSide::Bottom), std::runtime_error);
}

TEST_F(DockingTest, TabsThatDontFitGetNarrowerWidestFirst) {
    buildIde();
    const float problems = bottom().tab(1)->bounds().width();   // the longest title
    const float debug = bottom().tab(2)->bounds().width();
    ASSERT_GT(problems, debug);
    newui::RootView& root = frame_.rootView();
    const float enough = bottom().tab(2)->bounds().left() + debug;
    root.setBounds(newui::Rect(0.0f, 0.0f, enough + 44.0f, 700.0f));   // less the menu and close buttons
    root.updateLayout();
    EXPECT_LT(bottom().tab(1)->bounds().width(), problems);
    EXPECT_FLOAT_EQ(bottom().tab(2)->bounds().width(), debug) << "only as much as it takes";
    root.setBounds(newui::Rect(0.0f, 0.0f, 1000.0f, 700.0f));
    root.updateLayout();
    EXPECT_FLOAT_EQ(bottom().tab(1)->bounds().width(), problems);
}
