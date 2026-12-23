#pragma once

// Derived from include/newui/win32/themedstyles.h (see docs/macport-handoff.md): the Themed*/Fluent* style state classes
// without the uxtheme drawing, for platforms that have none. Hand-maintained from here on.

#include "newui/viewstyle.h"
namespace newui {

    // Every platform but Windows: no uxtheme. The state-carrying classes below keep the same public fields and enums as
    // the Windows ones, so controls.h/.cpp compile unchanged (mirror any public member the Windows header gains). The
    // Themed* ones are drawn per platform with Blend2D (the macOS look: src/apple/themedstyles_apple.cpp); the Fluent*
    // ones are pure Blend2D and shared with Windows (src/fluentstyles.cpp).
    class ThemedViewStyle : public ViewStyle {
    public:
        explicit ThemedViewStyle(std::string themeClassName) : themeClassName_(std::move(themeClassName)) {}
        void closeTheme() {}
        virtual Size partSize(const Size& fallback) const { return fallback; }
    protected:
        // Windows: a loaded theme file's colours for this part and state. No part/state tables here, so never.
        virtual bool paintFromThemeData(BLContext&, const Size&, bool) const { return false; }
    private:
        std::string themeClassName_;
    };

    class ThemedButtonStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        Rect computeClientBounds(const Size& size) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedToolbarDropDownButtonStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarDropDownButtonGlyphStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedToolbarDropDownButtonGlyphStyle() : ThemedViewStyle("TOOLBAR") {}
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSplitButtonStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedToolbarSplitButtonStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSplitButtonDropDownStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedToolbarSplitButtonDropDownStyle() : ThemedViewStyle("TOOLBAR") {}
        bool checked = false;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedToolbarSeparatorStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedToolbarSeparatorStyle() : ThemedViewStyle("TOOLBAR") {}
        bool horizontal = true;
    };
    class ThemedStatusPaneStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedStatusPaneStyle() : ThemedViewStyle("STATUS") {}
    };
    class ThemedRebarBandStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedRebarBandStyle() : ThemedViewStyle("REBAR") {}
    };
    class ThemedRebarChevronStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedRebarChevronStyle() : ThemedViewStyle("REBAR") {}
        bool horizontal = true;
        bool pressed = false;
    };
    class ThemedTooltipStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedTooltipStyle() : ThemedViewStyle("TOOLTIP") {}
        bool linked = false;
    };
    class ThemedSpinButtonStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedSpinButtonStyle() : ThemedViewStyle("SPIN") {}
        bool isUpButton = true;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedEditStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        Rect computeClientBounds(const Size& size) const override;
        ThemedEditStyle() : ThemedViewStyle("EDIT") {}

        // A code editor's own colors, off (Color::null()) by default - see the Windows header (win32/themedstyles.h).
        const Color& codeBackground() const { return codeBackground_; }
        void setCodeBackground(const Color& color) { codeBackground_ = color; }
        const Color& selectionColor() const { return selectionColor_; }
        void setSelectionColor(const Color& color) { selectionColor_ = color; }
        const Color& currentLineColor() const { return currentLineColor_; }
        void setCurrentLineColor(const Color& color) { currentLineColor_ = color; }
        const Color& lineNumberColor() const { return lineNumberColor_; }
        void setLineNumberColor(const Color& color) { lineNumberColor_ = color; }

        // Apple and Linux: a list-like control (list, tree, table): content runs to the 1px border instead of sitting in text padding.
        bool listLike = false;
        bool focused = false;
        bool readOnly = false;
        bool enabled = true;

    protected:
        // Fills with codeBackground() when it is set; false (nothing drawn) otherwise.
        bool paintCodeBackground(BLContext& ctx, const Size& size, Rect& clientBounds) const;

    private:
        Color codeBackground_ = Color::null();
        Color selectionColor_ = Color::null();
        Color currentLineColor_ = Color::null();
        Color lineNumberColor_ = Color::null();
    };
    class FluentEditStyle : public ThemedEditStyle {
    public:
        Rect computeClientBounds(const Size& size) const override;
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedListItemStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedListItemStyle() : ThemedViewStyle("Explorer::ListView") {}
        bool selected = false;
        bool enabled = true;
    };
    class ThemedHeaderItemStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedHeaderItemStyle() : ThemedViewStyle("HEADER") {}
        bool pressed = false;
        bool sorted = false;
    };
    class ThemedHeaderSortArrowStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedHeaderSortArrowStyle() : ThemedViewStyle("HEADER") {}
        bool sortedAscending = true;
    };
    class ThemedTreeItemStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedTreeItemStyle() : ThemedViewStyle("Explorer::TreeView") {}
        bool selected = false;
        bool enabled = true;
    };
    class ThemedTreeGlyphStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedTreeGlyphStyle() : ThemedViewStyle("TREEVIEW") {}
        bool expanded = false;
    };
    class ThemedTabItemStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        Rect computeClientBounds(const Size& size) const override;
        ThemedTabPaneStyle() : ThemedViewStyle("TAB") {}
    };

    // Fluent tab strip item, painted from the role colors: a hover/pressed state layer and, on the selected tab, an
    // accent bar along the edge that faces the content. position is ignored (no rounded outer corners).
    // Opt in with TabControl::useFluentStyle().
    class FluentTabItemStyle : public ThemedTabItemStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // The pane behind a Fluent tab control: a flat window-background fill.
    class FluentTabPaneStyle : public ThemedTabPaneStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedTrackbarTrackStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedTrackbarTrackStyle() : ThemedViewStyle("TRACKBAR") {}
        bool horizontal = true;
        // How far along the track the thumb is (0..1; -1: unknown), for a style that shades the part up to it (Apple's slider
        // fills it with the accent colour). Set by Slider; the Windows themed track ignores it.
        float fillFraction = -1.0f;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        Size partSize(const Size& fallback) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedTrackbarTicksStyle() : ThemedViewStyle("TRACKBAR") {}
        bool horizontal = true;
        int tickCount = 10;
    };
    class ThemedProgressBarTrackStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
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
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedScrollbarThumbStyle() : ThemedViewStyle("SCROLLBAR") {}
        bool horizontal = true;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedScrollbarArrowStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        Size partSize(const Size& fallback) const override;
        enum class Direction { Up, Down, Left, Right };
        ThemedScrollbarArrowStyle() : ThemedViewStyle("SCROLLBAR") {}
        Direction direction = Direction::Up;
        bool pressed = false;
        bool enabled = true;
    };
    class ThemedScrollbarTrackStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        enum class Position { Lower, Upper };
        ThemedScrollbarTrackStyle() : ThemedViewStyle("SCROLLBAR") {}
        bool horizontal = true;
        Position position = Position::Lower;
        bool pressed = false;
        bool enabled = true;
    };

    // Fluent scrollbar parts, painted from the role colors (no uxtheme bitmaps), so a host palette reaches them.
    // Subclasses of the Themed parts so ScrollBar can hold either; opt in with ScrollBar::useFluentStyle().
    // Track: transparent, the parent shows through.
    class FluentScrollbarTrackStyle : public ThemedScrollbarTrackStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Thumb: a slim pill, stronger when hot or pressed.
    class FluentScrollbarThumbStyle : public ThemedScrollbarThumbStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };

    // Arrow: a chevron, with a state-layer square behind it when hot or pressed.
    class FluentScrollbarArrowStyle : public ThemedScrollbarArrowStyle {
    public:
        Rect computeClientBounds(const Size& size) const override { return ViewStyle::computeClientBounds(size); }
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
    };
    class ThemedMenuBarItemStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedMenuBarItemStyle() : ThemedViewStyle("MENU") {}
        bool pressed = false;
        bool enabled = true;
        float highlightInset = 2.0f;
        float highlightCornerRadius = 4.0f;
    };
    class ThemedMenuBarBackgroundStyle : public ThemedViewStyle {
    public:
        void paint(BLContext& ctx, const Size& size, bool highlighted, Rect& clientBounds) const override;
        ThemedMenuBarBackgroundStyle() : ThemedViewStyle("MENU") {}
    };
} // namespace newui
