#pragma once

#include <newui/controls.h>
#include <newui/delegate.h>
#include <newui/subview.h>

#include <string>

namespace newui {

    // The small vector glyphs on a panel's title bar, drawn in the IconColor role so they need no image files.
    enum class PanelGlyph { CaretOpen, CaretClosed, Grip, Menu, Close };

    // A ToolbarButton that draws a PanelGlyph instead of an icon or text.
    // @reflect ignore=true
    class PanelGlyphButton : public ToolbarButton {
    public:
        explicit PanelGlyphButton(PanelGlyph glyph);

        PanelGlyph glyph() const { return glyph_; }
        void setGlyph(PanelGlyph glyph);

        void paint(BLContext& ctx) override;

    private:
        PanelGlyph glyph_;
    };

    // What a panel's body is: a ScrollView for content of a fixed height, or a plain view for content that fills the panel and
    // scrolls itself (a tree, a text editor).
    enum class PanelBody { Scrolling, Fill };

    // A dockable panel: a title bar (collapse caret, grip, title, menu, close) over a scrollable body. Content goes into body(). The panel
    // knows nothing of docks: it reports what the user did and its owner (a PanelDock, or a PanelFrame) decides what that means.
    // Points in the drag events are screen coordinates, so they stay meaningful while the panel itself moves.
    // @reflect ignore=true
    class Panel : public SubView {
    public:
        static constexpr float kTitleHeight = 22.0f;
        static constexpr float kBorder = 1.0f;
        static constexpr float kDefaultBodyHeight = 120.0f;
        static constexpr float kMinBodyHeight = 40.0f;
        static constexpr float kResizeHeight = 6.0f;
        // How far the pointer must move after a press on the title before it counts as a drag.
        static constexpr float kDragThreshold = 3.0f;

        Panel(std::string id, std::string title, PanelBody body = PanelBody::Scrolling);

        const std::string& id() const { return id_; }
        const std::string& title() const { return title_; }
        void setTitle(const std::string& title);

        bool collapsed() const { return collapsed_; }
        // Only the title bar shows when collapsed.
        void setCollapsed(bool collapsed);
        void toggleCollapsed() { setCollapsed(!collapsed_); }

        // False for a panel that stays where it is: no grip, and a press on the title does not start a drag.
        bool movable() const { return movable_; }
        void setMovable(bool movable);

        // False while floating or in a tabbed dock: the caret is hidden and the panel stays expanded.
        bool collapsible() const { return collapsible_; }
        void setCollapsible(bool collapsible);

        // False in a tabbed dock, whose tab strip stands in for the title bar.
        bool titleBarVisible() const { return titleBarVisible_; }
        void setTitleBarVisible(bool visible);

        // The panel the user last pressed in draws an accent outline; the owner decides which one is active.
        bool active() const { return active_; }
        void setActive(bool active);
        // A press anywhere in the panel.
        Delegate<Panel> onActivateRequested;

        // True while in a stacked dock: a strip under the body can be dragged to change bodyHeight(). Hidden when collapsed.
        bool resizable() const { return resizable_; }
        void setResizable(bool resizable);
        bool resizeHandleVisible() const { return resizer_->isVisible(); }
        bool resizing() const { return resizing_; }

        // Where the content goes (vertical FlexLayout in a Fill body).
        SubView& body() { return *body_; }
        // The body as a ScrollView (call setContentSize() when the content's height changes); null for a Fill body.
        ScrollView* scrollBody() { return dynamic_cast<ScrollView*>(body_); }
        // How tall the body wants to be when expanded; the panel's desired height follows.
        float bodyHeight() const { return bodyHeight_; }
        void setBodyHeight(float height);
        // What the content needs. It becomes the body height unless the user has resized the panel by hand.
        void setPreferredBodyHeight(float height);
        // True once the user resized the body (or a saved height was restored): only then is the height worth saving.
        bool userResized() const { return userResized_; }
        void restoreBodyHeight(float height);
        float desiredHeight() const;

        SubView& titleBar() { return *titleBar_; }
        std::string titleText() const { return titleLabel_->text(); }
        PanelGlyphButton& caret() { return *caret_; }
        PanelGlyphButton& grip() { return *grip_; }
        PanelGlyphButton& menuButton() { return *menu_; }
        PanelGlyphButton& closeButton() { return *close_; }

        // Fired after the collapsed state changed.
        Delegate<Panel> onCollapsedChanged;
        // The close button was pressed: the owner hides the panel (docked) or docks it back (floating).
        Delegate<Panel> onCloseRequested;
        // The menu button was pressed; `at` is where to open the menu (screen coordinates, under the button).
        Delegate<Panel, const Point&> onMenuRequested;
        // A press on the title moved past kDragThreshold; then every move; then the release.
        Delegate<Panel, const Point&> onTitleDragStarted;
        Delegate<Panel, const Point&> onTitleDragged;
        Delegate<Panel, const Point&> onTitleDragEnded;

        // The title gestures as the mouse handlers run them (screen points).
        void pressTitle(const Point& screen);
        void moveTitle(const Point& screen, bool buttonDown);
        void releaseTitle(const Point& screen);
        bool dragging() const { return dragging_; }

        // Fired while the user drags the resize strip (the owner stacks its panels again).
        Delegate<Panel> onBodyHeightChanged;
        // The user let go of the strip: the height to keep.
        Delegate<Panel> onResizeFinished;
        void pressResize(const Point& screen);
        void moveResize(const Point& screen, bool buttonDown);
        void releaseResize();

    private:
        void updateResizer();
        void updateLook();
        void bindDragSource(View& view);
        void layoutContent();
        void updateSize();

        std::string id_;
        std::string title_;
        bool collapsed_ = false;
        bool movable_ = true;
        bool collapsible_ = true;
        bool titleBarVisible_ = true;
        bool resizable_ = true;
        bool resizing_ = false;
        bool active_ = false;
        float resizeStartY_ = 0.0f;
        float resizeStartHeight_ = 0.0f;
        float bodyHeight_ = kDefaultBodyHeight;
        bool userResized_ = false;

        SubView* box_ = nullptr;
        SubView* titleBar_ = nullptr;
        PanelGlyphButton* caret_ = nullptr;
        PanelGlyphButton* grip_ = nullptr;
        Label* titleLabel_ = nullptr;
        PanelGlyphButton* menu_ = nullptr;
        PanelGlyphButton* close_ = nullptr;
        SubView* body_ = nullptr;
        SubView* resizer_ = nullptr;

        bool pressed_ = false;
        bool dragging_ = false;
        Point pressPoint_;
    };

}
