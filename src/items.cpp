#include "newui/items.h"

#include <any>
#include <string>
#include <utility>

#include "newui/bundle.h"
#include "newui/controllers.h"
#include "newui/fontmanager.h"
#include "newui/uicolormanager.h"

namespace newui {

    namespace {
        // Text color for an Item's own content, given its current
        // selected/enabled state - the same priority (disabled beats
        // selected beats normal) real list controls use, and the same
        // "switch to a light color on a colored highlight background"
        // convention every real selected list row uses so its text stays
        // readable against UIColorRole::HighlightBackground (Item::paint()'s
        // own doc comment, items.h).
        BLRgba32 itemTextColor(const Item& item) {
            UIColorRole role = !item.isEnabled() ? UIColorRole::DisabledText
                : item.isSelected() ? UIColorRole::HighlightText
                : UIColorRole::ControlText;
            return UIColorManager::colorFor(role).toBLRgba32();
        }

        // Shared by ListItem/TreeItem/TableItem::paint() below - draws
        // text left-aligned, vertically centered in rect, same BLFont/
        // glyph-buffer/fill_utf8_text idiom LabelStyle::paint() already
        // uses (viewstyle.h) for a Control's own label text.
        // In the UI font at the control size of the list, tree or table the item paints for (Controller::ownerControlSize()).
        void paintItemText(BLContext& ctx, const Rect& rect, const std::string& text, BLRgba32 color, ControlSize size) {
            if (text.empty() || rect.size().width <= 0.0f || rect.size().height <= 0.0f) {
                return;
            }

            Font font = FontManager::uiFont(size);
            BLFont* blFont = font.blFont();
            if (blFont == nullptr || !blFont->is_valid()) {
                return;
            }

            BLGlyphBuffer glyphBuffer;
            glyphBuffer.set_utf8_text(text.c_str(), text.size());
            blFont->shape(glyphBuffer);

            const BLFontMetrics& fontMetrics = blFont->metrics();
            double textHeight = fontMetrics.ascent + fontMetrics.descent;

            double x = rect.left();
            double y = rect.top() + (rect.size().height - textHeight) * 0.5 + fontMetrics.ascent;

            ctx.save();
            ctx.set_fill_style(color);
            ctx.fill_utf8_text(pixelSnappedText(ctx, BLPoint(x, y)), *blFont, text.c_str(), text.size());
            ctx.restore();
        }

        // Best-effort std::any -> std::string for whatever Model::value()
        // handed back - a concrete Model is free to store its data however
        // it likes; this is just the one shape Item's own MVP paint()
        // knows how to render.
        std::string valueToString(const std::any& value) {
            if (!value.has_value()) {
                return std::string();
            }
            if (const std::string* s = std::any_cast<std::string>(&value)) {
                return *s;
            }
            return std::string();
        }

        // Small filled triangle - pointing right when collapsed, down
        // when expanded - centered at (centerX, centerY). Hand-drawn
        // (BLPath), not a themed TVP_GLYPH part - see TreeItem::paint()'s
        // own doc comment (items.h) for why.
        void paintExpandGlyph(BLContext& ctx, double centerX, double centerY, double size, bool expanded, BLRgba32 color) {
            double half = size * 0.5;
            BLPath path;
            if (expanded) {
                path.move_to(centerX - half, centerY - half * 0.6);
                path.line_to(centerX + half, centerY - half * 0.6);
                path.line_to(centerX, centerY + half * 0.6);
            } else {
                path.move_to(centerX - half * 0.6, centerY - half);
                path.line_to(centerX - half * 0.6, centerY + half);
                path.line_to(centerX + half * 0.6, centerY);
            }
            path.close();

            ctx.save();
            ctx.set_fill_style(color);
            ctx.fill_path(path);
            ctx.restore();
        }
    }

    double Item::paintItemIcon(BLContext& ctx, double left, double centerY,
        const std::optional<std::string>& resourceName, float iconSize, float gap) {
        if (!resourceName.has_value() || resourceName->empty() || iconSize <= 0.0f) {
            return 0.0;
        }

        BLImage image;
        int pixelSize = int(iconSize + 0.5f);
        if (!Bundle::instance().loadCachedImage(*resourceName, image, pixelSize, pixelSize)) {
            return 0.0;
        }

        ctx.blit_image(BLPoint(left, centerY - double(iconSize) * 0.5), image);
        return double(iconSize) + double(gap);
    }

    Item::Item() : style_(std::make_unique<ViewStyle>()) {
    }

    void Item::paint(BLContext& ctx, const Rect& rect) {
        if (rect.size().width <= 0.0f || rect.size().height <= 0.0f) {
            clientBounds_ = rect;
            return;
        }

        if (selected_ || highlighted_) {
            // Flat highlight fill, no border, no theme part - see this
            // method's own doc comment (items.h) for why selected state
            // bypasses style() entirely. highlighted_ (hover, set by the
            // owning SubView's own mouse tracking - ListView::
            // handleMouseMove(), controls.cpp) uses the same color at
            // reduced opacity - a lighter tint rather than a second,
            // separate color, since there's no dedicated Windows system
            // color for "list row hover"; selected_ always wins at full
            // opacity when both are true (a selected row being hovered
            // doesn't get any dimmer).
            ctx.save();
            ctx.set_fill_style(UIColorManager::colorFor(UIColorRole::HighlightBackground).toBLRgba32());
            ctx.set_fill_alpha(selected_ ? 1.0 : 0.35);
            ctx.fill_rect(BLRect(rect.left(), rect.top(), rect.size().width, rect.size().height));
            ctx.restore();
            clientBounds_ = rect;
            return;
        }

        Rect localClientBounds;
        ctx.save();
        ctx.translate(rect.left(), rect.top());
        style_->paint(ctx, rect.size(), highlighted_, localClientBounds);
        ctx.restore();

        clientBounds_ = Rect(rect.left() + localClientBounds.left(), rect.top() + localClientBounds.top(),
                              localClientBounds.size().width, localClientBounds.size().height);
    }

    void ListItem::paint(BLContext& ctx, const Rect& rect, std::size_t index, ListController& controller) {
        Item::paint(ctx, rect);

        double centerY = clientBounds().top() + clientBounds().size().height * 0.5;
        double textLeft = clientBounds().left() + Item::paintItemIcon(ctx, clientBounds().left(), centerY,
            controller.iconFor(index), controller.iconSize(), controller.iconGap());
        Rect textRect(float(textLeft), clientBounds().top(),
            clientBounds().size().width - float(textLeft - clientBounds().left()), clientBounds().size().height);

        Model* model = controller.model();
        std::any value = model != nullptr ? model->value(index) : std::any();
        paintItemText(ctx, textRect, valueToString(value), itemTextColor(*this), controller.ownerControlSize());
    }

    void TreeItem::paint(BLContext& ctx, const Rect& rect, const std::vector<std::size_t>& path, TreeController& controller) {
        Item::paint(ctx, rect);

        TreeModel* model = controller.model();
        bool hasChildren = model != nullptr && model->hasChildren(path);

        double indent = double(treeDepthOf(path)) * kTreeIndentWidth;
        double glyphCenterX = clientBounds().left() + indent + kTreeGlyphWidth * 0.5;
        double glyphCenterY = clientBounds().top() + clientBounds().size().height * 0.5;

        if (hasChildren) {
            paintExpandGlyph(ctx, glyphCenterX, glyphCenterY, kTreeGlyphWidth * 0.8, controller.isExpanded(path), itemTextColor(*this));
        }

        double contentLeft = clientBounds().left() + indent + kTreeGlyphWidth;
        double textLeft = contentLeft + Item::paintItemIcon(ctx, contentLeft, glyphCenterY,
            controller.iconFor(path), controller.iconSize(), controller.iconGap());
        Rect textRect(float(textLeft), clientBounds().top(),
            clientBounds().size().width - float(textLeft - clientBounds().left()), clientBounds().size().height);

        std::any value = model != nullptr ? model->value(path) : std::any();
        paintItemText(ctx, textRect, valueToString(value), itemTextColor(*this), controller.ownerControlSize());
    }

    void TableItem::paint(BLContext& ctx, const Rect& rect, std::size_t row, std::size_t col, TableController& controller) {
        Item::paint(ctx, rect);

        double centerY = clientBounds().top() + clientBounds().size().height * 0.5;
        double textLeft = clientBounds().left() + Item::paintItemIcon(ctx, clientBounds().left(), centerY,
            controller.iconFor(row, col), controller.iconSize(), controller.iconGap());
        Rect textRect(float(textLeft), clientBounds().top(),
            clientBounds().size().width - float(textLeft - clientBounds().left()), clientBounds().size().height);

        Model* model = controller.model();
        std::any value = model != nullptr ? model->value(std::make_pair(row, col)) : std::any();
        paintItemText(ctx, textRect, valueToString(value), itemTextColor(*this), controller.ownerControlSize());
    }

}
