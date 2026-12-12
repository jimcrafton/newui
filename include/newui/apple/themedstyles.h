#pragma once

// Generated from include/newui/win32/themedstyles.h (see docs/macport-handoff.md): the Themed*/Fluent* style state classes
// without the uxtheme drawing, for platforms that have none.

#include "newui/viewstyle.h"
namespace newui {

    // Apple: no uxtheme. The state-carrying classes below keep the same public fields and enums as the Windows ones, so
    // controls.h/.cpp compile unchanged. The Themed* ones draw as a plain ViewStyle for now; the Fluent* ones are pure
    // Blend2D and shared with Windows (src/fluentstyles.cpp).
    // TODO(macport): draw the Themed* family (or make the controls default to Fluent* on Apple).
    class ThemedViewStyle : public ViewStyle {
    public:
        explicit ThemedViewStyle(std::string themeClassName) : themeClassName_(std::move(themeClassName)) {}
        void closeTheme() {}
        Size partSize(const Size& fallback) const { return fallback; }
    protected:
        // Windows: a loaded theme file's colours for this part and state. No part/state tables here, so never.
        virtual bool paintFromThemeData(BLContext&, const Size&, bool) const { return false; }
    private:
        std::string themeClassName_;
    };

    class ThemedButtonStyle : public ThemedViewStyle {
    public:
        ThemedButtonStyle() : ThemedViewStyle("BUTTON") {}
        bool pressed = false;
        bool enabled = true;
        bool defaulted = false;   // the window's default button (Control::isDefaultControl()): drawn emphasised until hovered or pressed
    };
    class FluentButtonStyle : public ThemedButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedCheckBoxStyle : public ThemedViewStyle {
    public:
        ThemedCheckBoxStyle() : ThemedViewStyle("BUTTON") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class FluentCheckBoxStyle : public ThemedCheckBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedRadioButtonStyle : public ThemedViewStyle {
    public:
        ThemedRadioButtonStyle() : ThemedViewStyle("BUTTON") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class FluentRadioButtonStyle : public ThemedRadioButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedGroupBoxStyle : public ThemedViewStyle {
    public:
        ThemedGroupBoxStyle() : ThemedViewStyle("BUTTON") {}
        bool enabled = true;
    };
    class FluentGroupBoxStyle : public ThemedGroupBoxStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class FluentCardStyle : public ViewStyle {
    public:
        FluentCardStyle();
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedToolbarButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarButtonStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class FluentToolbarButtonStyle : public ThemedToolbarButtonStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedToolbarDropDownButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarDropDownButtonStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarDropDownButtonGlyphStyle : public ThemedViewStyle {
    public:
        ThemedToolbarDropDownButtonGlyphStyle() : ThemedViewStyle("TOOLBAR") {}
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSplitButtonStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSplitButtonStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSplitButtonDropDownStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSplitButtonDropDownStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSeparatorStyle : public ThemedViewStyle {
    public:
        ThemedToolbarSeparatorStyle() : ThemedViewStyle("TOOLBAR") {}
        bool horizontal = true;
    };
    class ThemedStatusPaneStyle : public ThemedViewStyle {
    public:
        ThemedStatusPaneStyle() : ThemedViewStyle("STATUS") {}
    };
    class ThemedRebarBandStyle : public ThemedViewStyle {
    public:
        ThemedRebarBandStyle() : ThemedViewStyle("REBAR") {}
    };
    class ThemedRebarChevronStyle : public ThemedViewStyle {
    public:
        ThemedRebarChevronStyle() : ThemedViewStyle("REBAR") {}
        bool horizontal = true;
        bool pressed = false;
    };
    class ThemedTooltipStyle : public ThemedViewStyle {
    public:
        ThemedTooltipStyle() : ThemedViewStyle("TOOLTIP") {}
        bool linked = false;
    };
    class ThemedSpinButtonStyle : public ThemedViewStyle {
    public:
        ThemedSpinButtonStyle() : ThemedViewStyle("SPIN") {}
        bool isUpButton = true;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedEditStyle : public ThemedViewStyle {
    public:
        ThemedEditStyle() : ThemedViewStyle("EDIT") {}
        bool focused = false;
        bool readOnly = false;
        bool enabled = true;
    };
    class FluentEditStyle : public ThemedEditStyle {
    public:
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedListItemStyle : public ThemedViewStyle {
    public:
        ThemedListItemStyle() : ThemedViewStyle("Explorer::ListView") {}
        bool selected = false;
        bool enabled = true;
    };
    class ThemedHeaderItemStyle : public ThemedViewStyle {
    public:
        ThemedHeaderItemStyle() : ThemedViewStyle("HEADER") {}
        bool pressed = false;
        bool sorted = false;
    };
    class ThemedHeaderSortArrowStyle : public ThemedViewStyle {
    public:
        ThemedHeaderSortArrowStyle() : ThemedViewStyle("HEADER") {}
        bool sortedAscending = true;
    };
    class ThemedTreeItemStyle : public ThemedViewStyle {
    public:
        ThemedTreeItemStyle() : ThemedViewStyle("Explorer::TreeView") {}
        bool selected = false;
        bool enabled = true;
    };
    class ThemedTreeGlyphStyle : public ThemedViewStyle {
    public:
        ThemedTreeGlyphStyle() : ThemedViewStyle("TREEVIEW") {}
        bool expanded = false;
    };
    class ThemedTabItemStyle : public ThemedViewStyle {
    public:
        enum class Position {
            Middle,  // has neighbors on both sides
            Left,    // leftmost of the strip
            Right,   // rightmost of the strip
            Only     // the only tab in the strip
        };
        enum class TabAlignment {
            Top,
            Bottom,
            Left,
            Right
        };
        ThemedTabItemStyle() : ThemedViewStyle("TAB") {}
        TabAlignment alignment = TabAlignment::Top;
        Position position = Position::Middle;
        bool selected = false;
        bool enabled = true;
    };
    class ThemedTabPaneStyle : public ThemedViewStyle {
    public:
        ThemedTabPaneStyle() : ThemedViewStyle("TAB") {}
    };
    class ThemedTrackbarTrackStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarTrackStyle() : ThemedViewStyle("TRACKBAR") {}
        bool horizontal = true;
    };
    class FluentTrackbarTrackStyle : public ThemedTrackbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedTrackbarThumbStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarThumbStyle() : ThemedViewStyle("TRACKBAR") {}
        bool horizontal = true;
        bool pressed = false;
        bool enabled = true;
    };
    class FluentTrackbarThumbStyle : public ThemedTrackbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedTrackbarTicksStyle : public ThemedViewStyle {
    public:
        ThemedTrackbarTicksStyle() : ThemedViewStyle("TRACKBAR") {}
        bool horizontal = true;
        int tickCount = 10;
    };
    class ThemedProgressBarTrackStyle : public ThemedViewStyle {
    public:
        ThemedProgressBarTrackStyle() : ThemedViewStyle("PROGRESS") {}
        bool horizontal = true;
    };
    class FluentProgressBarTrackStyle : public ThemedProgressBarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedProgressBarFillStyle : public ThemedViewStyle {
    public:
        enum class FillState {
            Normal,
            Error,
            Paused
        };
        ThemedProgressBarFillStyle() : ThemedViewStyle("PROGRESS") {}
        bool horizontal = true;
        FillState state = FillState::Normal;
    };
    class FluentProgressBarFillStyle : public ThemedProgressBarFillStyle {
    public:
        Rect computeClientBounds(const Size& size) const override {
            return ViewStyle::computeClientBounds(size);
        }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedScrollbarThumbStyle : public ThemedViewStyle {
    public:
        ThemedScrollbarThumbStyle() : ThemedViewStyle("SCROLLBAR") {}
        bool horizontal = true;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedScrollbarArrowStyle : public ThemedViewStyle {
    public:
        enum class Direction { Up, Down, Left, Right };
        ThemedScrollbarArrowStyle() : ThemedViewStyle("SCROLLBAR") {}
        Direction direction = Direction::Up;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedScrollbarTrackStyle : public ThemedViewStyle {
    public:
        enum class Position { Lower, Upper };
        ThemedScrollbarTrackStyle() : ThemedViewStyle("SCROLLBAR") {}
        bool horizontal = true;
        Position position = Position::Lower;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedMenuBarItemStyle : public ThemedViewStyle {
    public:
        ThemedMenuBarItemStyle() : ThemedViewStyle("MENU") {}
        bool pressed = false;
        bool enabled = true;
        float highlightInset = 2.0f;
        float highlightCornerRadius = 4.0f;
    };
    class ThemedMenuBarBackgroundStyle : public ThemedViewStyle {
    public:
        ThemedMenuBarBackgroundStyle() : ThemedViewStyle("MENU") {}
    };
} // namespace newui
