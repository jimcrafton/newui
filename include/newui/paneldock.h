#pragma once

#include <newui/delegate.h>
#include <newui/docklayout.h>
#include <newui/panel.h>
#include <newui/runloop.h>
#include <newui/subview.h>

#include <string>
#include <unordered_map>
#include <vector>

namespace newui {

    // The view of one dock area. It shows the panels the DockLayout puts in its side and turns what the user does to a panel into
    // DockLayout changes: Close hides it, dragging its title re-orders it or tears it off. It decides nothing itself; every change goes
    // through the layout and comes back through DockLayout::onChanged -> sync().
    //
    // This one stacks the panels top to bottom (each collapsible and resizable); TabbedPanelDock shows one at a time behind tabs.
    // The panel views are its children; one nothing owns is deleted with the dock.
    // @reflect ignore=true
    class PanelDock : public SubView {
    public:
        static constexpr float kSpacing = 6.0f;
        static constexpr float kDropLineThickness = 2.0f;
        // Where the pointer sits in a torn-off window: on its title bar.
        static constexpr float kTearOffGrabX = 60.0f;
        static constexpr float kTearOffGrabY = 30.0f;
        // The wheel scrolls the stack when the panels are taller than the dock; a thin bar shows where you are for kHintMs.
        static constexpr float kWheelStep = 40.0f;
        static constexpr int kHintMs = 700;
        static constexpr float kHintWidth = 3.0f;

        PanelDock(DockLayout& layout, DockSide side);

        DockSide side() const { return side_; }

        // Shows the panel in this dock. It must already be in the layout under its id, or it is freed and this throws.
        // A panel that is destroyed, docked or floating, is dropped from the dock as it goes.
        void addPanel(Panel* panel);
        // Null for an unknown id, and once that panel has been destroyed.
        Panel* panel(const std::string& id) const;
        // Hands a panel to another dock: this one no longer knows it, that one has it from now on (adoptPanel). The view moves unless it floats.
        void releasePanel(Panel& panel);
        void adoptPanel(Panel& panel);
        // Moves a panel that floated back into this dock and sets it up for it.
        void takeBack(Panel& panel);

        // Places the panels again from the layout (collapsed, hidden, order).
        void sync();

        // The drop line while a title is dragged (bounds in this view's coordinates).
        bool dropLineShowing() const { return dropLine_->isVisible(); }
        Rect dropLineBounds() const { return dropLine_->bounds(); }
        // Where the dragged panel would land: its index among the other shown panels of this dock.
        virtual std::size_t dropIndexAt(const Panel& dragged, const Point& screen) const;

        // `notches` as the wheel reports them (positive = content moves down). Returns whether the dock scrolled.
        bool scrollBy(float notches);
        float scrollOffset() const { return scroll_; }
        float contentHeight() const { return contentHeight_; }
        bool positionHintShowing() const { return hint_->isVisible(); }

        // A floating panel's window is being dragged: outlines this dock while the pointer is over it, with the line where it would land.
        void showDropTarget(const Panel& floating, const Point& screen);
        void hideDropTarget();
        bool containsScreen(const Point& screen) const;
        bool dropTargetShowing() const { return outline_->isVisible(); }

        // A panel's menu button, for the owner to open a menu at a screen point.
        Delegate<PanelDock, Panel&, const Point&> onPanelMenu;
        // A panel's title is dragged (or, with `released`, let go) at a screen point. Handled: the owner took it, for another dock; else
        // this dock re-orders it or tears it off.
        Delegate<PanelDock, Panel&, const Point&, bool> onPanelDragged;
        // The user finished dragging a panel's resize strip.
        Delegate<PanelDock, Panel&> onPanelResized;

    protected:
        void beforeDestruction() override;

        // Sets a panel up for this kind of dock (title bar, caret, resize strip).
        virtual void configurePanel(Panel& panel);
        virtual void placePanels();
        virtual void showDropLine(const Panel& dragged, const Point& screen);
        // Close on a docked panel puts it away; on a floating one, docks it back.
        void requestClose(Panel& panel);

        // The shown panels docked here that are children of this view, in layout order.
        std::vector<Panel*> dockedPanels() const;
        void raiseOverlays();

        DockLayout& layout_;
        DockSide side_;
        SubView* dropLine_ = nullptr;

    private:
        void layoutPanels();
        void listenTo(Panel* panel);
        bool wouldTearOff(const Panel& dragged, const Point& screen) const;
        void updateHint();

        std::unordered_map<std::string, Panel*> panels_;
        std::unordered_map<std::string, Connections> listening_;   // to each of panels_
        SubView* outline_ = nullptr;
        SubView* hint_ = nullptr;
        float scroll_ = 0.0f;
        float contentHeight_ = 0.0f;
        bool placing_ = false;
        bool placeAgain_ = false;
        RunLoop::TimerHandle hintTimer_ = RunLoop::kInvalidTimerHandle;
        RunLoop* loop_ = nullptr;   // the one the hint's timer was queued on
    };

    // A dock that shows one panel at a time behind a strip of tabs (an IDE's output and debug area). The strip stands in for the panels'
    // own title bars: a click selects, a drag re-orders or tears off, and the strip's menu and close buttons act on the selected panel.
    // @reflect ignore=true
    class TabbedPanelDock : public PanelDock {
    public:
        static constexpr float kStripHeight = 26.0f;
        static constexpr float kTabPadding = 24.0f;
        static constexpr float kMinTabWidth = 32.0f;   // tabs that don't fit get narrower down to this, the widest first

        TabbedPanelDock(DockLayout& layout, DockSide side);

        // The tab showing each panel, in strip order (hidden tabs are spares).
        std::size_t tabCount() const;
        ToolbarButton* tab(std::size_t index) const;
        const std::string& tabPanelId(std::size_t index) const;

        std::size_t dropIndexAt(const Panel& dragged, const Point& screen) const override;

    protected:
        void configurePanel(Panel& panel) override;
        void placePanels() override;
        void showDropLine(const Panel& dragged, const Point& screen) override;

    private:
        ToolbarButton* makeTab();
        Panel* tabPanel(const ToolbarButton& button) const;
        Panel* selectedPanel() const;
        void fitTabs(float room);

        SubView* strip_ = nullptr;
        SubView* tabs_ = nullptr;
        PanelGlyphButton* menu_ = nullptr;
        PanelGlyphButton* close_ = nullptr;
        std::vector<ToolbarButton*> buttons_;   // pooled: never freed while the dock lives (a tab's own handler may change the list)
        std::vector<std::string> buttonIds_;
        std::vector<float> tabWidths_;          // what each of buttons_ would like
    };

}
