#pragma once

#include <cstddef>
#include <memory>
#include <optional>
#include <string>
#include <vector>

#include <blend2d/blend2d.h>

#include "newui/newui.h"
#include "newui/geometry.h"
#include "newui/viewstyle.h"

namespace newui {
    class ItemController;
    class ListController;
    class TreeController;
    class TableController;

    // A lightweight, non-View "cell renderer" - owned and recycled by an
    // ItemController (controllers.h), borrowed by whatever SubView is
    // walking a Model's visible range (a future ListView/TreeView/
    // TableView), never by the SubView itself - see items-plan.md and
    // ItemController's own class comment for the full ownership story.
    //
    // Deliberately holds no model data of its own: an Item's job is to
    // paint whatever the Model currently says for a given index, fetched
    // fresh every call via ItemController::model() - never cached here,
    // since the same Item instance is expected to be reused across many
    // different indices over its lifetime (that's the whole point of the
    // pool in ItemController).
    //
    // Does own a ViewStyle though, the same way View does (view.h) - even
    // without being a View itself, ViewStyle::paint()/computeClientBounds()
    // only ever need a Size/highlighted flag, not a live View, so the same
    // background/border/theme-chrome machinery View::paintStyle()/
    // getClientBounds() already provide works here unchanged for the
    // *unselected* case - the default plain ViewStyle just gives a
    // background fill/border, and a caller can swap in something themed
    // via setStyle() for that state. selected() below deliberately does
    // NOT go through style() at all, though - see paint()'s own doc
    // comment for why.
    //
    // No shared virtual paint(index, ...) here on purpose: ListItem/
    // TreeItem/TableItem below each take the index shape natural to their
    // own Controller (a plain std::size_t for a flat list, a row/col pair
    // for a table, a root-to-node path for a tree) rather than one
    // contrived common signature - nothing in this codebase ever needs to
    // treat a ListItem and a TableItem interchangeably through a single
    // pointer, since a ListView only ever holds ListItems (paired with its
    // own ListController), same for TreeView/TreeItem and TableView/
    // TableItem. paint(ctx, rect) below - no index - is the one part that
    // *is* shared: basic chrome, common to every kind of Item.
    class Item {
    public:
        Item();
        virtual ~Item() = default;

        ViewStyle& style() { return *style_; }
        const ViewStyle& style() const { return *style_; }

        // Swaps in a different ViewStyle (e.g. std::make_unique<ThemedListItemStyle>())
        // - see View::setStyle()'s own doc comment (view.h), same idea.
        // Unlike View::setStyle(), does NOT call style->setView() - Item
        // isn't a View, so there's no `this` to give it; the owning
        // SubView (ListView etc.) is responsible for calling
        // style().setView(this) itself before paint() if the installed
        // style is a ThemedViewStyle - see paint()'s own doc comment
        // below for why that call is required, not optional, for any
        // real (non-blank) native chrome to draw at all.
        void setStyle(std::unique_ptr<ViewStyle> style) { style_ = std::move(style); }

        void setHighlighted(bool highlighted) { highlighted_ = highlighted; }
        bool isHighlighted() const { return highlighted_; }

        // Set by the owning SubView (ListView::paint() etc.) before each
        // paint() call - see paint()'s own doc comment for what selected
        // actually changes about how this Item draws.
        void setSelected(bool selected) { selected_ = selected; }
        bool isSelected() const { return selected_; }

        void setEnabled(bool enabled) { enabled_ = enabled; }
        bool isEnabled() const { return enabled_; }

        // Draws this Item's background chrome into rect (translating ctx
        // to rect's own top-left first, since ViewStyle::paint() itself
        // only ever draws at local (0,0) - see View::paintStyle(), the
        // same pattern). Call this first thing from a derived paint()
        // override (ListItem::paint() etc.), then draw whatever content
        // is specific to that Item (text, glyphs, ...) within
        // clientBounds() afterward, same "chrome, then content" split
        // View::paintStyle()/paint() already have.
        //
        // selected() deliberately bypasses style() entirely: a flat fill
        // in UIColorRole::HighlightBackground (uicolormanager.h) across
        // the whole rect, no border, no theme part - not
        // style()->paint(). An earlier version used a themed
        // ThemedListItemStyle (viewstyle.h) part here instead
        // (LVP_LISTITEM/LISS_SELECTED via "Explorer::ListView") - dropped
        // after live testing showed a visibly thick/disproportionate
        // border, since that native theme part isn't really designed to
        // be stretched across an arbitrary full-width custom row the way
        // a real ListView's own internal layout would constrain it. A
        // plain flat highlight fill is what most real custom-drawn list
        // controls actually use for row selection anyway.
        virtual void paint(BLContext& ctx, const Rect& rect);

        // The rect (in the same coordinate space paint()'s own rect
        // argument was in) left over for content after style()'s chrome -
        // only valid after paint() has run at least once for the current
        // rect, same "computed live from the last paint" contract as
        // View::getClientBounds() other than needing paint() to have run
        // first (View::getClientBounds() can be computed style()-only,
        // paint-free - this can't, since it needs rect's own position,
        // which nothing else here stores independently).
        const Rect& clientBounds() const { return clientBounds_; }

        // Paints a Bundle-resolved icon (resourceName, if it has a value)
        // at (left, centerY), sized iconSize x iconSize, vertically
        // centered on centerY - the shared "how to draw the thing a
        // Controller's iconFor() pointed at" implementation ListItem/
        // TreeItem/TableItem's own default paint() (items.cpp) call, and
        // that any fully custom Item::paint() override (cpp_codetools'
        // own ToolboxItem, e.g.) is equally free to call directly rather
        // than hand-rolling its own Bundle::loadCachedImage() call. A
        // static member (not a free function) since it needs no instance
        // state, and not virtual - every Item-derived class shares the
        // exact same "load, then blit" behavior, nothing here varies per
        // subclass. Loads via Bundle::instance().loadCachedImage()
        // (bundle.h) - one rasterize per distinct (resourceName,
        // iconSize) for the process's lifetime, not per call.
        //
        // Returns the horizontal space actually consumed - iconSize + gap
        // if an icon was really painted, 0.0 if resourceName is
        // nullopt/empty, iconSize <= 0, or the resource failed to load -
        // so a caller can add it directly onto whatever "how far the
        // row's leading edge has already been consumed" offset it was
        // already tracking (the same idiom TreeItem::paint()'s own
        // indent+glyph math already uses).
        static double paintItemIcon(BLContext& ctx, double left, double centerY,
            const std::optional<std::string>& resourceName, float iconSize, float gap);

        // The same with an SVG's currentColor drawn in `color` (black in the overload above).
        static double paintItemIcon(BLContext& ctx, double left, double centerY,
            const std::optional<std::string>& resourceName, float iconSize, float gap, BLRgba32 color);

    private:
        std::unique_ptr<ViewStyle> style_;
        bool highlighted_ = false;
        bool selected_ = false;
        bool enabled_ = true;
        Rect clientBounds_;
    };

    // Item for a flat, 0-based-indexed list (ListController's own kind of
    // Model access) - paint() calls Item::paint() for chrome, then fetches
    // controller.model()->value(index) (index boxes into the std::any key
    // Model::value() already takes, models.h) and draws it as left-
    // aligned, vertically centered text within clientBounds(), same
    // BLFont/glyph-buffer/fill_utf8_text drawing this toolkit's own
    // LabelStyle::paint() uses (viewstyle.h).
    class ListItem : public Item {
    public:
        // Explicit even though = default - reflectgen's constructor walk
        // only sees a class's constructors when at least one is written
        // out, not purely-implicit ones (the same odr-use limitation
        // documented in tools/reflectgen/reflectgen.py for implicit copy
        // constructors) - without this, ItemController::instantiateItem()
        // couldn't construct a ListItem by name via reflection at all.
        // Item's own default plain ViewStyle is what this ends up using
        // for its (unselected-state) chrome - see Item::paint()'s own
        // doc comment for why selected state doesn't go through style()
        // at all.
        ListItem() = default;

        // Takes ListController& specifically, not the generic
        // ItemController& this used to take - needs ListController's own
        // iconFor()/iconSize()/iconGap() (controllers.h) to paint an icon
        // before text, same reasoning TreeItem::paint() already has for
        // taking TreeController& instead of the generic base.
        virtual void paint(BLContext& ctx, const Rect& rect, std::size_t index, ListController& controller);
    };

    // Geometry TreeItem::paint() (items.cpp) uses to lay out each row's
    // indent and expand/collapse glyph - exposed here, not local to
    // items.cpp, so TreeView::isOverGlyph() (controls.cpp) can hit-test a
    // click against the exact same numbers this used to draw it, rather
    // than a second, easily-drifting copy.
    constexpr float kTreeIndentWidth = 16.0f;
    constexpr float kTreeGlyphWidth = 12.0f;

    // A root-level node's own path is one element long (e.g. {0} - the
    // first child of the invisible root), not zero - path.size() alone
    // would indent every root-level row as though it were already one
    // level deep. This is the "how many levels of real indent" a path
    // actually represents - 0 for a root-level node, 1 for its own
    // children, and so on. Empty path (the root itself) never appears as
    // a real, painted row (TreeController::appendVisibleChildren() only
    // ever pushes a *child's* path, controllers.cpp) - guarded here
    // anyway so a direct paint(..., {}, ...) call (as in this codebase's
    // own headless tests) can't underflow path.size() - 1.
    inline std::size_t treeDepthOf(const std::vector<std::size_t>& path) {
        return path.empty() ? 0 : path.size() - 1;
    }

    // Item for a tree, addressed by path: the sequence of child indices
    // from the root down to this node (an empty path is the root itself).
    // paint() takes TreeController& specifically, not the generic
    // ItemController& ListItem/TableItem use - unlike those two, this
    // class genuinely needs tree-specific TreeModel::hasChildren()/
    // TreeController::isExpanded() (both unreachable through the generic
    // ItemController/Model pair) to know whether/how to draw its own
    // expand/collapse glyph.
    class TreeItem : public Item {
    public:
        // See ListItem::ListItem()'s own comment - same reflectgen reason.
        TreeItem() = default;

        // Item::paint() first (inherited chrome - the selected/hovered
        // flat highlight fill, same as ListItem gets for free). Then, if
        // the node has children, a small filled-triangle glyph (hand-
        // drawn - see this session's HANDOFF.md for why not a themed
        // TVP_GLYPH part) - right when collapsed, down when
        // controller.isExpanded(path) - indented by path.size() *
        // indentWidth from clientBounds().left(); a leaf still reserves
        // that same indent space (just draws no glyph in it), so
        // siblings/leaves stay vertically aligned regardless. Text draws
        // after the glyph's own reserved width (paintItemText(), shared
        // with ListItem/TableItem, items.cpp).
        virtual void paint(BLContext& ctx, const Rect& rect, const std::vector<std::size_t>& path, TreeController& controller);
    };

    // Item for a table, addressed by (row, col). Same paint() shape as
    // ListItem otherwise - see its own comment.
    class TableItem : public Item {
    public:
        // See ListItem::ListItem()'s own comment - same reflectgen reason.
        TableItem() = default;

        // Takes TableController& specifically - see ListItem::paint()'s
        // own comment just above for why (same reasoning, needs
        // TableController::iconFor(row, col)).
        virtual void paint(BLContext& ctx, const Rect& rect, std::size_t row, std::size_t col, TableController& controller);
    };
}
