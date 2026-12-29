#pragma once

#include <newui/controllers.h>
#include <newui/delegate.h>
#include <newui/docklayout.h>
#include <newui/frame.h>
#include <newui/menus.h>
#include <newui/panelframe.h>
#include <newui/paneldock.h>
#include <newui/splitter.h>
#include <newui/subview.h>

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace newui {

    // How a dock area shows its panels.
    enum class DockStyle { Stacked, Tabbed };

    // What is saved about the docks between sessions; the app persists it (DockController::state() / restore()).
    // @reflect ignore=true
    struct DockState {
        static constexpr int kDockCount = 4;

        // One dock area: the size it opens at, and whether it is hidden.
        struct Area {
            float size = 240.0f;
            bool collapsed = false;
        };
        // How the user left one panel. The list is in dock order; a panel the app no longer has is skipped when applied.
        struct PanelState {
            std::string id;
            bool collapsed = false;
            bool userHidden = false;
            bool floating = false;
            float floatX = 0.0f;
            float floatY = 0.0f;
            float bodyHeight = 0.0f;   // 0: the panel's own default
            std::string side;          // sideName() of the dock the user moved it to; empty: the one it has in the table
        };

        Area areas[kDockCount];
        std::vector<PanelState> panels;
        std::string selected[kDockCount];   // a tabbed dock's selected panel
    };

    // One row of the panel table, given to DockController::add().
    // @reflect ignore=true
    struct PanelSpec {
        std::string id;
        std::string title;
        DockSide side = DockSide::Right;   // where it starts; the user can move it to any side that takes panels
        bool collapsed = false;
        bool canTearOff = true;            // false: it stays on that side
        Panel* panel = nullptr;   // with this id; owned by the dock's view tree once built
    };

    // The window's dock areas and panels: the panel table, a dock view per side, the floating windows (it owns their frames), the panel
    // menus and the saved state. Owned by the root view.
    //
    // The window's view tree names the parts of each side (top, left, right, bottom): `<side>Splitter`, the Splitter whose fixed pane is
    // the area; `<side>Area`, that pane; `<side>AreaBody`, where the dock view goes. A side without them has no dock.
    // An area with no panel in it is shut: a panel dropped at that edge of the window opens it.
    // @reflect ignore=true
    class DockController : public Controller {
    public:
        static constexpr float kMinDockSize = 60.0f;
        static constexpr float kFloatWidth = 360.0f;
        static constexpr float kEdgeDrop = 48.0f;      // a panel dropped this near the edge of a shut area opens it there
        static constexpr float kFrameChrome = 36.0f;   // a floating window's caption and borders, added to the panel's height

        explicit DockController(Frame& frame);

        static const char* sideName(DockSide side);   // "top", "left", "right", "bottom"

        // Before build(): how a side shows its panels (Stacked by default).
        void setDockStyle(DockSide side, DockStyle style);
        // Rows go into the table, and into their dock, in the order they are added; all of them before build().
        void add(PanelSpec spec);
        // Makes the dock views and puts every panel in its dock. Throws when a panel's side has no `<side>AreaBody`.
        void build();
        // Applies a saved state (or none, for the defaults). From here on every change is captured into state() and reported.
        void restore(const DockState& saved);
        const DockState& state() const { return state_; }

        DockLayout& layout() { return layout_; }
        // Null for a side without a dock.
        PanelDock* dock(DockSide side) const { return docks_[int(side)]; }
        Panel* panel(const std::string& id) const;
        const std::vector<PanelSpec>& specs() const { return specs_; }

        // Dock areas.
        bool dockCollapsed(DockSide side) const { return state_.areas[int(side)].collapsed; }
        float dockSize(DockSide side) const { return state_.areas[int(side)].size; }
        void setDockCollapsed(DockSide side, bool collapsed);
        void setDockSize(DockSide side, float size);
        void ensureShown(DockSide side);
        void toggle(DockSide side);
        Splitter* dockSplitter(DockSide side) const { return parts_[int(side)].splitter; }
        SubView* dockArea(DockSide side) const { return parts_[int(side)].area; }

        // Whether the user can put a panel there: the side has a body, and isn't one for fixed panels only (toolbars, say).
        bool takesPanels(DockSide side) const;
        // Docks the panel on that side, opens it and selects the panel. Throws for a side that doesn't take it.
        void movePanel(const std::string& id, DockSide side, std::size_t index = DockLayout::kEnd);

        // Panels (a View menu runs these). Shown: not put away (it may still be in a hidden dock).
        bool panelShown(const std::string& id) const;
        // Puts a shown panel away, or shows a hidden one (opening its dock and, in a tabbed dock, selecting it).
        void togglePanel(const std::string& id);
        // Shows the panel, opens its dock and selects it.
        void showPanel(const std::string& id);
        // Every panel back as the table has it: docked in table order, shown, collapsed as its row says; every dock open.
        void resetLayout();

        // Floating windows. Null when the panel has never floated.
        ToolFrame* floatingFrame(const std::string& id) const;
        bool floatingShowing(const std::string& id) const;
        // The window's caption is dragged with the pointer at `screen`: outlines the dock under the pointer, or the one that
        // would open at that edge. dropFloating() is the release.
        void hoverFloating(const std::string& id, const Point& screen);
        void dropFloating(const std::string& id, const Point& screen);
        bool floatingPosition(const std::string& id, float& x, float& y) const;

        // The area that would open, outlined while a panel is dragged at its edge.
        bool edgeDropShowing() const { return edgeDrop_ != nullptr && edgeDrop_->isVisible(); }

        // A panel's own menu: Collapse / Expand, Float or Dock, the other sides, Hide. floatAt: where a torn-off window opens (screen coordinates).
        std::vector<PopupMenuEntry> panelMenuEntries(Panel& panel, const Point& floatAt);
        // popupMenu() unless an onPresentMenu listener returns Handled (tests do: popupMenu blocks).
        void presentMenu(const std::vector<PopupMenuEntry>& entries, const Point& screen);
        Delegate<DockController, const std::vector<PopupMenuEntry>&, const Point&> onPresentMenu;

        // Something in state() changed.
        Delegate<DockController> onStateChanged;
        // A dock area or a panel may have been shown or hidden.
        Delegate<DockController> onVisibilityChanged;
        // A short message for a status bar ("Bottom area hidden").
        Delegate<DockController, const std::string&> onStatusText;

    protected:
        // A floating frame frees itself once its window is gone.
        void notification(Component& component, Operation operation) override;

    private:
        struct Part {
            Splitter* splitter = nullptr;
            SubView* area = nullptr;
            SubView* body = nullptr;
            bool resizable = true;   // the splitter, as the app made it
            bool shut = false;       // no panel is docked there
        };

        void capture();
        void changed();
        void applySaved(const DockState& saved);
        void showPanelMenu(Panel& panel, const Point& screen);
        void docksChanged();
        PanelDock& ensureDock(DockSide side);
        // Panels go to the docks the layout has them in.
        void syncSides();
        void syncAreas();
        // Has panels and isn't hidden.
        bool isOpen(DockSide side) const;
        // Where a panel dropped at `screen` would go: an open dock under it, else a side without one whose edge is near.
        std::optional<DockSide> dropSideAt(const Point& screen) const;
        // Shows where `panel` would go, or nothing for no side.
        void showDrop(const Panel* panel, std::optional<DockSide> side, const Point& screen);
        void dropOn(const std::string& id, DockSide side, const Point& screen);
        void bindDock(DockSide side);
        void applyDock(DockSide side);
        void guardDockDrag(DockSide side);
        void dockDragged(DockSide side);
        void syncFloating();
        PanelFrame& ensureFloatingFrame(const PanelInfo& info, Panel& panel);

        Frame& frame_;
        DockState state_;
        DockLayout layout_;
        Part parts_[DockState::kDockCount];
        DockStyle styles_[DockState::kDockCount] = {DockStyle::Stacked, DockStyle::Stacked, DockStyle::Stacked, DockStyle::Stacked};
        PanelDock* docks_[DockState::kDockCount] = {};   // owned by their area's view tree
        SubView* edgeDrop_ = nullptr;   // owned by the root view; made when first shown
        std::map<std::string, PanelFrame*> floatingFrames_;   // owned by this; null once a frame freed itself
        std::vector<PanelSpec> specs_;
        bool built_ = false;
        bool restored_ = false;   // restore() ran: changes are captured from then on
    };

}
