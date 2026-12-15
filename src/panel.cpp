#include <newui/panel.h>

#include <newui/cursor.h>
#include <newui/layout.h>
#include <newui/mouse_constants.h>
#include <newui/uicolormanager.h>
#include <newui/viewstyle.h>

#include <algorithm>
#include <cmath>

namespace newui {

    PanelGlyphButton::PanelGlyphButton(PanelGlyph glyph) : glyph_(glyph) {
    }

    void PanelGlyphButton::setGlyph(PanelGlyph glyph) {
        if (glyph_ != glyph) {
            glyph_ = glyph;
            style().markDirty();
        }
    }

    void PanelGlyphButton::paint(BLContext& ctx) {
        ToolbarButton::paint(ctx);
        const Rect client = getClientBounds();
        if (client.width() <= 0.0f || client.height() <= 0.0f) {
            return;
        }
        const double cx = client.left() + client.width() * 0.5;
        const double cy = client.top() + client.height() * 0.5;
        const BLRgba32 color = UIColorManager::colorFor(isEnabled() ? UIColorRole::IconColor : UIColorRole::DisabledText).toBLRgba32();
        ctx.save();
        ctx.set_fill_style(color);
        ctx.set_stroke_style(color);
        switch (glyph_) {
        case PanelGlyph::CaretOpen: {
            BLPath path;
            path.move_to(cx - 4.0, cy - 2.0);
            path.line_to(cx + 4.0, cy - 2.0);
            path.line_to(cx, cy + 3.0);
            path.close();
            ctx.fill_path(path);
            break;
        }
        case PanelGlyph::CaretClosed: {
            BLPath path;
            path.move_to(cx - 2.0, cy - 4.0);
            path.line_to(cx + 3.0, cy);
            path.line_to(cx - 2.0, cy + 4.0);
            path.close();
            ctx.fill_path(path);
            break;
        }
        case PanelGlyph::Grip:
            for (int row = -1; row <= 1; ++row) {
                for (int column = 0; column < 2; ++column) {
                    ctx.fill_circle(cx - 2.0 + column * 4.0, cy + row * 4.0, 1.1);
                }
            }
            break;
        case PanelGlyph::Menu:
            for (int column = -1; column <= 1; ++column) {
                ctx.fill_circle(cx + column * 4.5, cy, 1.3);
            }
            break;
        case PanelGlyph::Close:
            ctx.set_stroke_width(1.25);
            ctx.stroke_line(cx - 3.5, cy - 3.5, cx + 3.5, cy + 3.5);
            ctx.stroke_line(cx + 3.5, cy - 3.5, cx - 3.5, cy + 3.5);
            break;
        }
        ctx.restore();
    }

    Panel::Panel(std::string id, std::string title, PanelBody body) : id_(std::move(id)), title_(std::move(title)) {
        setName(id_);
        setVisible(true);

        box_ = new SubView();
        box_->setVisible(true);
        box_->setLayout(std::make_unique<FlexLayout>(Orientation::Vertical));
        box_->style().setBorderWidth(kBorder);
        addChild(box_);

        titleBar_ = new SubView();
        titleBar_->setVisible(true);
        auto titleLayout = std::make_unique<FlexLayout>(Orientation::Horizontal);
        titleLayout->setCrossAxisAlignment(CrossAxisAlignment::Center);
        titleLayout->setSpacing(4.0f);
        titleLayout->setPadding(1.0f);
        titleBar_->setLayout(std::move(titleLayout));
        titleBar_->setDesiredSize(Size(0.0f, kTitleHeight));
        titleBar_->style().setBackgroundRole("TitleBackground");
        box_->addChild(titleBar_);

        const auto glyphButton = [this](PanelGlyph glyph, float width) {
            auto* button = new PanelGlyphButton(glyph);
            button->setDesiredSize(Size(width, kTitleHeight - 2.0f));
            titleBar_->addChild(button);
            return button;
        };
        caret_ = glyphButton(PanelGlyph::CaretOpen, 18.0f);
        grip_ = glyphButton(PanelGlyph::Grip, 12.0f);
        titleLabel_ = new Label();
        titleLabel_->setText(title_);
        titleLabel_->setTextAlignment(TextAlignment::Left);
        titleLabel_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
        titleBar_->addChild(titleLabel_);
        menu_ = glyphButton(PanelGlyph::Menu, 20.0f);
        close_ = glyphButton(PanelGlyph::Close, 20.0f);

        if (body == PanelBody::Fill) {
            body_ = new SubView();
            body_->setLayout(std::make_unique<FlexLayout>(Orientation::Vertical));
        } else {
            body_ = new ScrollView();
        }
        body_->setVisible(true);
        body_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
        box_->addChild(body_);

        caret_->onClick += [this](Control&) {
            toggleCollapsed();
            return SyncReturn::Handled;
        };
        menu_->onClick += [this](Control&) {
            onMenuRequested(*this, menu_->localToScreen(Point(0.0f, menu_->bounds().height())));
            return SyncReturn::Handled;
        };
        close_->onClick += [this](Control&) {
            onCloseRequested(*this);
            return SyncReturn::Handled;
        };
        bindDragSource(*titleBar_);
        bindDragSource(*grip_);
        bindDragSource(*titleLabel_);

        resizer_ = new SubView();
        resizer_->setCursor(Cursor(CursorKind::SizeNS));
        addChild(resizer_);
        resizer_->onMouseDown += [this, r = resizer_](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            if ((buttons & mbmLeftButton) == 0) {
                return SyncReturn(SyncReturn::Ignored);
            }
            pressResize(r->localToScreen(pt));
            return SyncReturn(SyncReturn::Handled);
        };
        resizer_->onMouseMove += [this, r = resizer_](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            moveResize(r->localToScreen(pt), (buttons & mbmLeftButton) != 0);
            return SyncReturn(SyncReturn::Ignored);
        };
        resizer_->onMouseUp += [this](View&, const Point&, std::uint32_t, std::uint32_t) {
            releaseResize();
            return SyncReturn(SyncReturn::Ignored);
        };
        updateResizer();
        updateLook();

        onSizeChanged += [this](View&, const Size&) {
            layoutContent();
            return SyncReturn::Ignored;
        };
        for (View* view : {static_cast<View*>(this), static_cast<View*>(box_), static_cast<View*>(body_)}) {
            view->onMouseDown += [this](View&, const Point&, std::uint32_t, std::uint32_t) {
                onActivateRequested(*this);
                return SyncReturn(SyncReturn::Ignored);
            };
        }

        setBounds(Rect(0.0f, 0.0f, 268.0f, desiredHeight()));
        updateSize();
    }

    void Panel::bindDragSource(View& view) {
        view.onMouseDown += [this, &view](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            if ((buttons & mbmLeftButton) == 0) {
                return SyncReturn(SyncReturn::Ignored);
            }
            pressTitle(view.localToScreen(pt));
            return SyncReturn(SyncReturn::Handled);
        };
        view.onMouseMove += [this, &view](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            moveTitle(view.localToScreen(pt), (buttons & mbmLeftButton) != 0);
            return SyncReturn(SyncReturn::Ignored);
        };
        view.onMouseUp += [this, &view](View&, const Point& pt, std::uint32_t, std::uint32_t) {
            releaseTitle(view.localToScreen(pt));
            return SyncReturn(SyncReturn::Ignored);
        };
    }

    void Panel::setTitle(const std::string& title) {
        title_ = title;
        titleLabel_->setText(title_);
    }

    void Panel::setCollapsible(bool collapsible) {
        collapsible_ = collapsible;
        caret_->setVisible(collapsible_);
        setCollapsed(false);
        titleBar_->updateLayout();
    }

    void Panel::setTitleBarVisible(bool visible) {
        if (titleBarVisible_ == visible) {
            return;
        }
        titleBarVisible_ = visible;
        titleBar_->setVisible(visible);
        updateSize();
        layoutContent();
    }

    void Panel::setActive(bool active) {
        if (active_ != active) {
            active_ = active;
            updateLook();
        }
    }

    void Panel::updateLook() {
        box_->style().setBackgroundRole("ControlBackground");
        body_->style().setBackgroundRole("ControlBackground");
        box_->style().setBorderRole(active_ ? "HighlightBackground" : "ControlBorder");
        resizer_->style().setBackgroundRole(resizing_ ? "HighlightBackground" : "TitleBackground");
        style().markDirty();
    }

    void Panel::setResizable(bool resizable) {
        resizable_ = resizable;
        resizing_ = false;
        updateResizer();
        updateLook();
    }

    void Panel::updateResizer() {
        resizer_->setVisible(resizable_ && !collapsed_);
    }

    void Panel::pressResize(const Point& screen) {
        onActivateRequested(*this);
        resizing_ = true;
        updateLook();
        resizeStartY_ = screen.y;
        resizeStartHeight_ = bodyHeight_;
    }

    void Panel::moveResize(const Point& screen, bool buttonDown) {
        if (!resizing_) {
            return;
        }
        if (!buttonDown) {
            releaseResize();
            return;
        }
        userResized_ = true;
        setBodyHeight((std::max)(kMinBodyHeight, resizeStartHeight_ + screen.y - resizeStartY_));
        onBodyHeightChanged(*this);
    }

    void Panel::releaseResize() {
        const bool was = resizing_;
        resizing_ = false;
        updateLook();
        if (was) {
            onResizeFinished(*this);
        }
    }

    void Panel::setCollapsed(bool collapsed) {
        if (collapsed_ == collapsed || (collapsed && !collapsible_)) {
            return;
        }
        collapsed_ = collapsed;
        updateResizer();
        body_->setVisible(!collapsed_);
        caret_->setGlyph(collapsed_ ? PanelGlyph::CaretClosed : PanelGlyph::CaretOpen);
        updateSize();
        onCollapsedChanged(*this);
    }

    void Panel::setMovable(bool movable) {
        movable_ = movable;
        grip_->setVisible(movable_);
        titleBar_->updateLayout();
        if (!movable_) {
            pressed_ = false;
            dragging_ = false;
        }
    }

    void Panel::setBodyHeight(float height) {
        bodyHeight_ = (std::max)(0.0f, height);
        updateSize();
    }

    void Panel::setPreferredBodyHeight(float height) {
        if (!userResized_ && height != bodyHeight_) {
            setBodyHeight(height);
            onBodyHeightChanged(*this);   // a dock places its panels only when told
        }
    }

    void Panel::restoreBodyHeight(float height) {
        userResized_ = true;
        setBodyHeight(height);
    }

    float Panel::desiredHeight() const {
        const float title = titleBarVisible_ ? kTitleHeight : 0.0f;
        return 2.0f * kBorder + title + (collapsed_ ? 0.0f : bodyHeight_);
    }

    void Panel::updateSize() {
        setDesiredSize(Size(0.0f, desiredHeight()));
        if (View* owner = parent()) {
            owner->updateLayout();
        }
        style().markDirty();
    }

    void Panel::layoutContent() {
        const Rect own = bounds();
        box_->setBounds(Rect(0.0f, 0.0f, own.width(), own.height()));
        resizer_->setBounds(Rect(kBorder, own.height() - kBorder - kResizeHeight, (std::max)(0.0f, own.width() - 2.0f * kBorder), kResizeHeight));
    }

    void Panel::pressTitle(const Point& screen) {
        if (!movable_) {
            return;
        }
        onActivateRequested(*this);
        pressed_ = true;
        dragging_ = false;
        pressPoint_ = screen;
    }

    void Panel::moveTitle(const Point& screen, bool buttonDown) {
        if (!pressed_) {
            return;
        }
        if (!buttonDown) {   // the release happened where nobody told us
            releaseTitle(screen);
            return;
        }
        if (!dragging_) {
            if (std::hypot(screen.x - pressPoint_.x, screen.y - pressPoint_.y) < kDragThreshold) {
                return;
            }
            dragging_ = true;
            onTitleDragStarted(*this, screen);
        }
        onTitleDragged(*this, screen);
    }

    void Panel::releaseTitle(const Point& screen) {
        const bool was = dragging_;
        pressed_ = false;
        dragging_ = false;
        if (was) {
            onTitleDragEnded(*this, screen);
        }
    }

}
