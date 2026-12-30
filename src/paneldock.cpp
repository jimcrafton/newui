#include <newui/paneldock.h>

#include <newui/layout.h>
#include <newui/mouse_constants.h>
#include <newui/viewstyle.h>

#include <algorithm>
#include <cmath>
#include <stdexcept>

namespace newui {

    PanelDock::PanelDock(DockLayout& layout, DockSide side) : layout_(layout), side_(side) {
        setVisible(true);
        dropLine_ = new SubView();
        dropLine_->setVisible(false);
        dropLine_->style().setBackgroundRole("HighlightBackground");
        addChild(dropLine_);
        outline_ = new SubView();
        outline_->setVisible(false);
        outline_->style().setBorderWidth(2.0f);
        outline_->style().setBorderRole("HighlightBackground");
        addChild(outline_);
        hint_ = new SubView();
        hint_->setVisible(false);
        hint_->style().setBackgroundRole("HighlightBackground");
        addChild(hint_);
        onMouseWheel += [this](View&, const Point&, float delta) {
            return scrollBy(delta / 120.0f) ? SyncReturn::Handled : SyncReturn::Ignored;
        };
        onSizeChanged += [this](View&, const Size&) {
            layoutPanels();
            return SyncReturn::Ignored;
        };
    }

    void PanelDock::beforeDestruction() {
        if (loop_ != nullptr) {
            loop_->cancelPosts(this);
        }
        listening_.clear();
        SubView::beforeDestruction();
    }

    bool PanelDock::scrollBy(float notches) {
        const float most = (std::max)(0.0f, contentHeight_ - bounds().height());
        const float before = scroll_;
        scroll_ = (std::max)(0.0f, (std::min)(most, scroll_ - notches * kWheelStep));
        if (most <= 0.0f) {
            return false;
        }
        layoutPanels();
        updateHint();
        return scroll_ != before || notches != 0.0f;
    }

    void PanelDock::updateHint() {
        const float height = bounds().height();
        if (contentHeight_ <= height || height <= 0.0f) {
            hint_->setVisible(false);
            return;
        }
        const float length = (std::max)(16.0f, height * height / contentHeight_);
        const float top = (height - length) * scroll_ / (contentHeight_ - height);
        hint_->setBounds(Rect(bounds().width() - kHintWidth - 1.0f, top, kHintWidth, length));
        hint_->setVisible(true);
        if (!RunLoop::current()) {
            return;   // no loop (a window under test): the hint stays until the next scroll
        }
        RunLoop& loop = RunLoop::current();
        if (hintTimer_ != RunLoop::kInvalidTimerHandle) {
            loop.cancelDelayed(hintTimer_);
        }
        try {
            hintTimer_ = loop.postDelayed(this, std::chrono::milliseconds(kHintMs), [this]() {
                hintTimer_ = RunLoop::kInvalidTimerHandle;
                hint_->setVisible(false);
                style().markDirty();
                return true;
            });
            loop_ = &loop;
        } catch (const std::exception&) {
            // postDelayed throws before the loop runs: the hint then stays until the next scroll
        }
    }

    Panel* PanelDock::panel(const std::string& id) const {
        const auto found = panels_.find(id);
        return found == panels_.end() ? nullptr : found->second;
    }

    void PanelDock::raiseOverlays() {
        reorderChild(outline_, ~std::size_t(0));   // clamped to the end: the outline and the lines draw over the panels
        reorderChild(dropLine_, ~std::size_t(0));
        reorderChild(hint_, ~std::size_t(0));
    }

    void PanelDock::configurePanel(Panel& panel) {
        const PanelInfo* info = layout_.find(panel.id());
        panel.setTitleBarVisible(true);
        panel.setMovable(info != nullptr && info->canTearOff);
        panel.setCollapsible(true);
        panel.setResizable(true);
        panel.setCollapsed(info != nullptr && info->collapsed);
    }

    void PanelDock::takeBack(Panel& panel) {
        if (panel.parent() != this) {
            panel.setParent(this);
            raiseOverlays();
        }
        configurePanel(panel);
    }

    void PanelDock::requestClose(Panel& panel) {
        const PanelInfo* info = layout_.find(panel.id());
        if (info != nullptr && info->floating) {
            layout_.dock(panel.id());
        } else {
            layout_.setUserHidden(panel.id(), true);
        }
    }

    void PanelDock::addPanel(Panel* panel) {
        if (layout_.find(panel->id()) == nullptr) {
            const std::string id = panel->id();
            panel->free();
            throw std::runtime_error("PanelDock: the layout has no panel \"" + id + "\"");
        }
        panels_[panel->id()] = panel;
        listenTo(panel);
        addChild(panel);
        raiseOverlays();
        configurePanel(*panel);
        sync();
    }

    void PanelDock::releasePanel(Panel& panel) {
        listening_.erase(panel.id());
        panels_.erase(panel.id());
    }

    void PanelDock::adoptPanel(Panel& panel) {
        panels_[panel.id()] = &panel;
        listenTo(&panel);
        const PanelInfo* info = layout_.find(panel.id());
        if (info != nullptr && !info->floating) {
            takeBack(panel);
        }
    }

    void PanelDock::listenTo(Panel* panel) {
        Connections& listening = listening_[panel->id()];
        // Only the address is compared: the panel may be no more than its Component part by now.
        listening.add(panel->onFreeing(), [this, panel](Component&) {
            for (auto entry = panels_.begin(); entry != panels_.end(); ++entry) {
                if (entry->second == panel) {
                    listening_.erase(entry->first);
                    panels_.erase(entry);
                    break;
                }
            }
            return SyncReturn::Handled;
        });
        listening.add(panel->onCollapsedChanged, [this](Panel& p) {
            layout_.setCollapsed(p.id(), p.collapsed());
            return SyncReturn::Handled;
        });
        listening.add(panel->onActivateRequested, [this](Panel& p) {
            layout_.setActive(p.id());
            return SyncReturn::Handled;
        });
        listening.add(panel->onResizeFinished, [this](Panel& p) {
            onPanelResized(*this, p);
            return SyncReturn::Handled;
        });
        listening.add(panel->onBodyHeightChanged, [this](Panel&) {
            layoutPanels();
            return SyncReturn::Handled;
        });
        listening.add(panel->onCloseRequested, [this](Panel& p) {
            requestClose(p);
            return SyncReturn::Handled;
        });
        listening.add(panel->onMenuRequested, [this](Panel& p, const Point& at) {
            onPanelMenu(*this, p, at);
            return SyncReturn::Handled;
        });
        listening.add(panel->onTitleDragged, [this](Panel& p, const Point& screen) {
            if (onPanelDragged.syncCallFirst(*this, p, screen, false).handled() || wouldTearOff(p, screen)) {
                dropLine_->setVisible(false);
                return SyncReturn::Handled;
            }
            showDropLine(p, screen);
            return SyncReturn::Handled;
        });
        listening.add(panel->onTitleDragEnded, [this](Panel& p, const Point& screen) {
            dropLine_->setVisible(false);
            if (onPanelDragged.syncCallFirst(*this, p, screen, true).handled()) {
                return SyncReturn::Handled;
            }
            if (wouldTearOff(p, screen)) {
                // The window opens with its caption under the pointer.
                layout_.tearOff(p.id(), screen.x - kTearOffGrabX, screen.y - kTearOffGrabY);
            } else {
                layout_.move(p.id(), dropIndexAt(p, screen));
            }
            return SyncReturn::Handled;
        });
    }

    std::vector<Panel*> PanelDock::dockedPanels() const {
        std::vector<Panel*> result;
        for (const std::string& id : layout_.docked(side_)) {
            Panel* p = panel(id);
            if (p != nullptr && p->parent() == this) {
                result.push_back(p);
            }
        }
        return result;
    }

    void PanelDock::showDropLine(const Panel& dragged, const Point& screen) {
        const std::size_t index = dropIndexAt(dragged, screen);
        float lineY = kSpacing * 0.5f - scroll_;
        std::size_t i = 0;
        for (Panel* other : dockedPanels()) {
            if (other == &dragged) {
                continue;
            }
            if (i++ == index) {
                break;
            }
            lineY = other->bounds().top() + other->bounds().height() + kSpacing * 0.5f;
        }
        dropLine_->setBounds(Rect(0.0f, lineY - kDropLineThickness * 0.5f, bounds().width(), kDropLineThickness));
        dropLine_->setVisible(true);
    }

    bool PanelDock::containsScreen(const Point& screen) const {
        if (!isVisible() || bounds().width() <= 0.0f || bounds().height() <= 0.0f) {
            return false;
        }
        const Point local = screenToLocal(screen);
        return local.x >= 0.0f && local.y >= 0.0f && local.x <= bounds().width() && local.y <= bounds().height();
    }

    void PanelDock::showDropTarget(const Panel& floating, const Point& screen) {
        if (!containsScreen(screen)) {
            hideDropTarget();
            return;
        }
        outline_->setBounds(Rect(0.0f, 0.0f, bounds().width(), bounds().height()));
        outline_->setVisible(true);
        showDropLine(floating, screen);
    }

    void PanelDock::hideDropTarget() {
        outline_->setVisible(false);
        dropLine_->setVisible(false);
    }

    bool PanelDock::wouldTearOff(const Panel& dragged, const Point& screen) const {
        const Point origin = localToScreen(Point(0.0f, 0.0f));
        DockBox box;
        box.left = origin.x;
        box.top = origin.y;
        box.right = origin.x + bounds().width();
        box.bottom = origin.y + bounds().height();
        return layout_.shouldTearOff(dragged.id(), box, screen.x, screen.y);
    }

    std::size_t PanelDock::dropIndexAt(const Panel& dragged, const Point& screen) const {
        const float y = screenToLocal(screen).y;
        std::vector<float> middles;
        for (const Panel* other : dockedPanels()) {
            if (other == &dragged) {
                continue;
            }
            const Rect r = other->bounds();
            middles.push_back(r.top() + r.height() * 0.5f);
        }
        return DockLayout::dropIndex(middles, y);
    }

    void PanelDock::sync() {
        layoutPanels();
    }

    // A panel may change its own height while it is being placed (its content measures itself against the width): the stack is then placed
    // again from the start, a few times at most.
    void PanelDock::layoutPanels() {
        if (placing_) {
            placeAgain_ = true;
            return;
        }
        placing_ = true;
        for (int pass = 0; pass < 4; ++pass) {
            placeAgain_ = false;
            placePanels();
            if (!placeAgain_) {
                break;
            }
        }
        placing_ = false;
    }

    void PanelDock::placePanels() {
        for (auto& entry : panels_) {
            entry.second->setActive(entry.first == layout_.activeId());
        }
        const std::vector<std::string> order = layout_.docked(side_);
        for (auto& entry : panels_) {
            if (entry.second->parent() == this) {   // a floating panel is in its frame, not ours
                entry.second->setVisible(std::find(order.begin(), order.end(), entry.first) != order.end());
            }
        }
        const std::vector<Panel*> shown = dockedPanels();
        float stack = kSpacing;
        for (const Panel* p : shown) {
            stack += p->desiredHeight() + kSpacing;
        }
        contentHeight_ = stack;
        scroll_ = (std::max)(0.0f, (std::min)(scroll_, contentHeight_ - bounds().height()));   // the dock grew or a panel shrank
        float top = kSpacing - scroll_;
        const float width = bounds().width();
        for (Panel* p : shown) {
            const float height = p->desiredHeight();
            p->setBounds(Rect(0.0f, top, width, height));
            top += height + kSpacing;
        }
    }

    // ---- TabbedPanelDock

    TabbedPanelDock::TabbedPanelDock(DockLayout& layout, DockSide side) : PanelDock(layout, side) {
        strip_ = new SubView();
        strip_->setVisible(true);
        auto stripLayout = std::make_unique<FlexLayout>(Orientation::Horizontal);
        stripLayout->setCrossAxisAlignment(CrossAxisAlignment::Center);
        stripLayout->setSpacing(2.0f);
        stripLayout->setPadding(1.0f);
        strip_->setLayout(std::move(stripLayout));
        strip_->style().setBackgroundRole("TitleBackground");
        addChild(strip_);

        tabs_ = new SubView();
        tabs_->setVisible(true);
        auto tabsLayout = std::make_unique<FlexLayout>(Orientation::Horizontal);
        tabsLayout->setCrossAxisAlignment(CrossAxisAlignment::Center);
        tabsLayout->setSpacing(1.0f);
        tabs_->setLayout(std::move(tabsLayout));
        tabs_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
        tabs_->setDesiredSize(Size(0.0f, kStripHeight - 2.0f));
        strip_->addChild(tabs_);

        menu_ = new PanelGlyphButton(PanelGlyph::Menu);
        menu_->setDesiredSize(Size(22.0f, kStripHeight - 4.0f));
        strip_->addChild(menu_);
        close_ = new PanelGlyphButton(PanelGlyph::Close);
        close_->setDesiredSize(Size(22.0f, kStripHeight - 4.0f));
        strip_->addChild(close_);

        menu_->onClick += [this](Control&) {
            if (Panel* p = selectedPanel()) {
                onPanelMenu(*this, *p, menu_->localToScreen(Point(0.0f, menu_->bounds().height())));
            }
            return SyncReturn::Handled;
        };
        close_->onClick += [this](Control&) {
            if (Panel* p = selectedPanel()) {
                requestClose(*p);
            }
            return SyncReturn::Handled;
        };
        raiseOverlays();
    }

    std::size_t TabbedPanelDock::tabCount() const {
        return buttonIds_.size();
    }

    ToolbarButton* TabbedPanelDock::tab(std::size_t index) const {
        return index < buttonIds_.size() ? buttons_[index] : nullptr;
    }

    const std::string& TabbedPanelDock::tabPanelId(std::size_t index) const {
        static const std::string none;
        return index < buttonIds_.size() ? buttonIds_[index] : none;
    }

    Panel* TabbedPanelDock::tabPanel(const ToolbarButton& button) const {
        for (std::size_t i = 0; i < buttonIds_.size(); ++i) {
            if (buttons_[i] == &button) {
                return panel(buttonIds_[i]);
            }
        }
        return nullptr;
    }

    Panel* TabbedPanelDock::selectedPanel() const {
        const std::string id = layout_.selected(side_);
        Panel* p = id.empty() ? nullptr : panel(id);
        return p != nullptr && p->parent() == this ? p : nullptr;
    }

    ToolbarButton* TabbedPanelDock::makeTab() {
        auto* button = new ToolbarButton();
        button->setToggleButton(true);
        tabs_->addChild(button);
        // A press on a tab drags its panel as a press on the panel's title would.
        button->onMouseDown += [this, button](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            if ((buttons & mbmLeftButton) != 0) {
                if (Panel* p = tabPanel(*button)) {
                    p->pressTitle(button->localToScreen(pt));
                }
            }
            return SyncReturn(SyncReturn::Ignored);
        };
        button->onMouseMove += [this, button](View&, const Point& pt, std::uint32_t buttons, std::uint32_t) {
            if (Panel* p = tabPanel(*button)) {
                p->moveTitle(button->localToScreen(pt), (buttons & mbmLeftButton) != 0);
            }
            return SyncReturn(SyncReturn::Ignored);
        };
        button->onMouseUp += [this, button](View&, const Point& pt, std::uint32_t, std::uint32_t) {
            if (Panel* p = tabPanel(*button)) {
                p->releaseTitle(button->localToScreen(pt));
            }
            return SyncReturn(SyncReturn::Ignored);
        };
        button->onClick += [this, button](Control&) {
            if (Panel* p = tabPanel(*button)) {
                layout_.select(p->id());
            }
            placePanels();   // the button toggled itself: put its checked state back if nothing changed
            return SyncReturn::Handled;
        };
        buttons_.push_back(button);
        tabWidths_.push_back(kMinTabWidth);
        return button;
    }

    void TabbedPanelDock::configurePanel(Panel& panel) {
        const PanelInfo* info = layout_.find(panel.id());
        panel.setTitleBarVisible(false);
        panel.setMovable(info != nullptr && info->canTearOff);
        panel.setCollapsible(false);
        panel.setResizable(false);
    }

    void TabbedPanelDock::placePanels() {
        const std::vector<Panel*> shown = dockedPanels();
        const std::string selected = layout_.selected(side_);

        buttonIds_.clear();
        for (std::size_t i = 0; i < shown.size(); ++i) {
            ToolbarButton* button = i < buttons_.size() ? buttons_[i] : makeTab();
            Panel* p = shown[i];
            buttonIds_.push_back(p->id());
            button->setName(p->id() + "DockTab");   // for automation
            if (button->text() != p->title()) {
                button->setText(p->title());
                const float width = button->style().resolvedFont().measureText(p->title()).width;
                tabWidths_[i] = width + kTabPadding;
            }
            button->setChecked(p->id() == selected);
            button->setVisible(true);
        }
        for (std::size_t i = shown.size(); i < buttons_.size(); ++i) {
            buttons_[i]->setName("");   // the panel's tab may be in another dock now
            buttons_[i]->setVisible(false);
        }
        Panel* current = selectedPanel();
        menu_->setVisible(current != nullptr);
        close_->setVisible(current != nullptr);

        const float width = bounds().width();
        const float height = bounds().height();
        strip_->setBounds(Rect(0.0f, 0.0f, width, kStripHeight));
        strip_->updateLayout();
        fitTabs(tabs_->bounds().width());
        tabs_->updateLayout();
        const std::string active = layout_.activeId();
        for (Panel* p : shown) {
            p->setActive(p->id() == active);
            p->setVisible(p == current);
        }
        // Panels this dock holds but the layout does not show here (put away, out of context).
        for (const PanelInfo& info : layout_.panels()) {
            Panel* p = info.side == side_ ? panel(info.id) : nullptr;
            if (p != nullptr && p->parent() == this && std::find(shown.begin(), shown.end(), p) == shown.end()) {
                p->setVisible(false);
            }
        }
        if (current != nullptr) {
            current->setBounds(Rect(0.0f, kStripHeight, width, (std::max)(0.0f, height - kStripHeight)));
        }
    }

    void TabbedPanelDock::fitTabs(float room) {
        const std::size_t count = buttonIds_.size();
        std::vector<float> widths(tabWidths_.begin(), tabWidths_.begin() + std::ptrdiff_t(count));
        std::sort(widths.begin(), widths.end());
        float left = room - float(count);   // the gaps between them
        float most = widths.empty() ? 0.0f : widths.back();
        for (std::size_t i = 0; i < count; ++i) {
            const float share = left / float(count - i);
            if (widths[i] > share) {   // this one and the wider ones share what is left
                most = std::floor(share);
                break;
            }
            left -= widths[i];
        }
        most = (std::max)(most, kMinTabWidth);
        for (std::size_t i = 0; i < count; ++i) {
            buttons_[i]->setDesiredSize(Size((std::min)(tabWidths_[i], most), kStripHeight - 4.0f));
        }
    }

    std::size_t TabbedPanelDock::dropIndexAt(const Panel& dragged, const Point& screen) const {
        const float x = screen.x;
        std::vector<float> middles;
        for (std::size_t i = 0; i < buttonIds_.size(); ++i) {
            if (buttonIds_[i] == dragged.id()) {
                continue;
            }
            const ToolbarButton* button = buttons_[i];
            const Point left = button->localToScreen(Point(0.0f, 0.0f));
            middles.push_back(left.x + button->bounds().width() * 0.5f);
        }
        return DockLayout::dropIndex(middles, x);
    }

    void TabbedPanelDock::showDropLine(const Panel& dragged, const Point& screen) {
        const std::size_t index = dropIndexAt(dragged, screen);
        float lineX = 0.0f;
        std::size_t i = 0;
        for (std::size_t t = 0; t < buttonIds_.size(); ++t) {
            if (buttonIds_[t] == dragged.id()) {
                continue;
            }
            const ToolbarButton* button = buttons_[t];
            const float left = screenToLocal(button->localToScreen(Point(0.0f, 0.0f))).x;
            if (i++ == index) {
                lineX = left;
                break;
            }
            lineX = left + button->bounds().width();
        }
        dropLine_->setBounds(Rect(lineX - kDropLineThickness * 0.5f, 2.0f, kDropLineThickness, kStripHeight - 4.0f));
        dropLine_->setVisible(true);
    }

}
