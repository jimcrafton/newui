#include <newui/dockcontroller.h>

#include <newui/layout.h>
#include <newui/rootview.h>

#include <algorithm>
#include <cctype>
#include <cmath>
#include <stdexcept>
#include <utility>

namespace newui {

    const char* DockController::sideName(DockSide side) {
        switch (side) {
        case DockSide::Top:
            return "top";
        case DockSide::Left:
            return "left";
        case DockSide::Right:
            return "right";
        case DockSide::Bottom:
            return "bottom";
        }
        return "";
    }

    DockController::DockController(Frame& frame) : frame_(frame) {
        for (int i = 0; i < DockState::kDockCount; ++i) {
            const std::string prefix = sideName(DockSide(i));
            parts_[i].splitter = dynamic_cast<Splitter*>(frame.rootView().findView(prefix + "Splitter"));
            parts_[i].area = dynamic_cast<SubView*>(frame.rootView().findView(prefix + "Area"));
            parts_[i].body = dynamic_cast<SubView*>(frame.rootView().findView(prefix + "AreaBody"));
            bindDock(DockSide(i));
            applyDock(DockSide(i));
        }
    }

    void DockController::setDockStyle(DockSide side, DockStyle style) {
        if (built_) {
            throw std::logic_error("DockController::setDockStyle: after build()");
        }
        styles_[int(side)] = style;
    }

    void DockController::add(PanelSpec spec) {
        if (built_) {
            throw std::logic_error("DockController::add: after build()");
        }
        PanelInfo info;
        info.id = spec.id;
        info.title = spec.title;
        info.side = spec.side;
        info.collapsed = spec.collapsed;
        info.canTearOff = spec.canTearOff;
        layout_.add(info);
        specs_.push_back(std::move(spec));
    }

    void DockController::build() {
        for (const PanelSpec& spec : specs_) {
            const int side = int(spec.side);
            if (parts_[side].body == nullptr) {
                throw std::runtime_error(std::string("DockController: panel \"") + spec.id + "\" needs a view named \"" + sideName(spec.side) + "AreaBody\"");
            }
            if (docks_[side] == nullptr) {
                PanelDock* dock = styles_[side] == DockStyle::Tabbed ? new TabbedPanelDock(layout_, spec.side) : new PanelDock(layout_, spec.side);
                dock->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
                parts_[side].body->addChild(dock);
                connect(dock->onPanelMenu, [this](PanelDock&, Panel& panel, const Point& at) {
                    showPanelMenu(panel, at);
                    return SyncReturn::Handled;
                });
                connect(dock->onPanelResized, [this](PanelDock&, Panel&) {
                    changed();
                    return SyncReturn::Handled;
                });
                docks_[side] = dock;
            }
        }
        built_ = true;
        for (int i = 0; i < DockState::kDockCount; ++i) {
            applyDock(DockSide(i));
        }
        connect(layout_.onChanged, [this](DockLayout&) {
            syncFloating();   // panels leave and enter their frames first, then the docks place what they have
            for (PanelDock* dock : docks_) {
                if (dock != nullptr) {
                    dock->sync();
                }
            }
            if (restored_) {
                onVisibilityChanged(*this);
                changed();
            }
            return SyncReturn(SyncReturn::Handled);
        });
        for (const PanelSpec& spec : specs_) {
            if (spec.panel != nullptr) {
                docks_[int(spec.side)]->addPanel(spec.panel);
            }
        }
    }

    void DockController::restore(const DockState& saved) {
        for (int i = 0; i < DockState::kDockCount; ++i) {
            state_.areas[i] = saved.areas[i];
            state_.areas[i].size = (std::max)(state_.areas[i].size, kMinDockSize);
            applyDock(DockSide(i));
        }
        applySaved(saved);
        restored_ = true;   // from here on changes are saved, so applying the saved state does not write a half-built one back
        capture();
        onVisibilityChanged(*this);
    }

    void DockController::applySaved(const DockState& saved) {
        for (const DockState::PanelState& state : saved.panels) {
            Panel* p = panel(state.id);
            const PanelInfo* info = layout_.find(state.id);
            if (p == nullptr || info == nullptr) {
                continue;
            }
            if (state.bodyHeight > 0.0f) {
                p->restoreBodyHeight((std::max)(Panel::kMinBodyHeight, state.bodyHeight));
            }
            if (p->collapsible()) {
                p->setCollapsed(state.collapsed);
            }
            layout_.setUserHidden(state.id, state.userHidden);
            if (state.floating && info->canTearOff) {
                layout_.tearOff(state.id, state.floatX, state.floatY);
            } else if (!state.userHidden && info->canTearOff) {
                layout_.move(state.id, DockLayout::kEnd);   // in the saved order, one after another
            }
        }
        for (int i = 0; i < DockState::kDockCount; ++i) {
            const std::string& id = saved.selected[i];
            const PanelInfo* info = id.empty() ? nullptr : layout_.find(id);
            if (info != nullptr && int(info->side) == i) {
                layout_.select(id);
            }
        }
    }

    void DockController::changed() {
        if (!restored_) {
            return;
        }
        capture();
        onStateChanged(*this);
    }

    void DockController::capture() {
        std::vector<DockState::PanelState> states;
        for (const PanelInfo& info : layout_.panels()) {
            DockState::PanelState state;
            state.id = info.id;
            state.userHidden = info.userHidden;
            state.floating = info.floating;
            state.floatX = info.floatX;
            state.floatY = info.floatY;
            state.collapsed = info.collapsed;
            floatingPosition(info.id, state.floatX, state.floatY);
            if (const Panel* p = panel(info.id)) {
                state.collapsed = p->collapsed();
                state.bodyHeight = p->userResized() ? p->bodyHeight() : 0.0f;   // a height the content chose is not saved
            }
            states.push_back(state);
        }
        state_.panels = std::move(states);
        for (int i = 0; i < DockState::kDockCount; ++i) {
            state_.selected[i] = styles_[i] == DockStyle::Tabbed ? layout_.selected(DockSide(i)) : std::string();
        }
    }

    Panel* DockController::panel(const std::string& id) const {
        for (const PanelSpec& spec : specs_) {
            if (spec.id == id) {
                PanelDock* dock = docks_[int(spec.side)];
                return dock == nullptr ? nullptr : dock->panel(id);
            }
        }
        return nullptr;
    }

    PanelDock* DockController::dockFor(const std::string& id) const {
        const PanelInfo* info = layout_.find(id);
        return info == nullptr ? nullptr : docks_[int(info->side)];
    }

    void DockController::docksChanged() {
        if (restored_) {
            onStateChanged(*this);
        }
        onVisibilityChanged(*this);
    }

    void DockController::bindDock(DockSide side) {
        Splitter* splitter = parts_[int(side)].splitter;
        if (splitter == nullptr) {
            return;
        }
        connect(splitter->onMouseDblClick, [this, side](View&, const Point&, std::uint32_t, std::uint32_t) {
            setDockCollapsed(side, !dockCollapsed(side));
            return SyncReturn(SyncReturn::Handled);
        });
        connect(splitter->onMouseMove, [this, side](View&, const Point&, std::uint32_t, std::uint32_t) {
            guardDockDrag(side);
            return SyncReturn(SyncReturn::Ignored);
        });
        connect(splitter->onMouseUp, [this, side](View&, const Point&, std::uint32_t, std::uint32_t) {
            dockDragged(side);
            return SyncReturn(SyncReturn::Ignored);
        });
    }

    void DockController::applyDock(DockSide side) {
        const Part& part = parts_[int(side)];
        const DockState::Area& state = state_.areas[int(side)];
        if (built_ && docks_[int(side)] == nullptr) {   // no panels on this side: its area stays shut
            if (part.splitter != nullptr) {
                part.splitter->setMinPaneSize(0.0f);
                part.splitter->setSplitPosition(0.0f);
                part.splitter->setResizable(false);
            }
            if (part.area != nullptr) {
                part.area->setVisible(false);
            }
            return;
        }
        if (part.splitter != nullptr) {
            // The minimum keeps a dragged divider off the window edge; a hidden area is the one case below it.
            part.splitter->setMinPaneSize(state.collapsed ? 0.0f : kMinDockSize);
            part.splitter->setSplitPosition(state.collapsed ? 0.0f : state.size);
        }
        if (part.area != nullptr) {
            part.area->setVisible(!state.collapsed);
        }
    }

    void DockController::setDockCollapsed(DockSide side, bool collapsed) {
        if (built_ && docks_[int(side)] == nullptr) {
            return;
        }
        DockState::Area& state = state_.areas[int(side)];
        if (state.collapsed == collapsed) {
            return;
        }
        state.collapsed = collapsed;
        applyDock(side);
        docksChanged();
    }

    void DockController::setDockSize(DockSide side, float size) {
        DockState::Area& state = state_.areas[int(side)];
        state.size = (std::max)(size, kMinDockSize);
        state.collapsed = false;
        applyDock(side);
        docksChanged();
    }

    // A drag step that would leave the area smaller than the minimum, or the other side too small, is undone: the divider stays where
    // it last was valid. Dragging a hidden area's divider opens it.
    void DockController::guardDockDrag(DockSide side) {
        DockState::Area& state = state_.areas[int(side)];
        Splitter* splitter = parts_[int(side)].splitter;
        if (splitter == nullptr) {
            return;
        }
        if (state.collapsed) {
            if (splitter->splitPosition() > 1.0f) {
                state.collapsed = false;
                state.size = (std::max)(splitter->splitPosition(), kMinDockSize);
                applyDock(side);
                docksChanged();
            }
            return;
        }
        const Size client = splitter->getClientBounds().size();
        const float extent = (splitter->orientation() == Orientation::Horizontal) ? client.width : client.height;
        const float position = splitter->splitPosition();
        const float most = extent - splitter->dividerThickness() - kMinDockSize;
        const bool valid = std::isfinite(position) && position >= kMinDockSize && position <= (std::max)(most, kMinDockSize);
        if (valid) {
            state.size = position;
        } else {
            splitter->setSplitPosition(state.size);
        }
    }

    void DockController::dockDragged(DockSide side) {
        DockState::Area& state = state_.areas[int(side)];
        Splitter* splitter = parts_[int(side)].splitter;
        if (splitter == nullptr || state.collapsed) {
            return;
        }
        state.size = (std::max)(splitter->splitPosition(), kMinDockSize);
        docksChanged();
    }

    void DockController::ensureShown(DockSide side) {
        setDockCollapsed(side, false);
    }

    void DockController::toggle(DockSide side) {
        if (built_ && docks_[int(side)] == nullptr) {
            return;
        }
        setDockCollapsed(side, !dockCollapsed(side));
        std::string label = sideName(side);
        label[0] = char(std::toupper(static_cast<unsigned char>(label[0])));
        onStatusText(*this, label + " area " + (dockCollapsed(side) ? "hidden" : "shown"));
    }

    ToolFrame* DockController::floatingFrame(const std::string& id) const {
        const auto found = floatingFrames_.find(id);
        return found == floatingFrames_.end() ? nullptr : found->second;
    }

    void DockController::notification(Component& component, Operation operation) {
        if (operation == Operation::Removing) {
            for (auto& entry : floatingFrames_) {
                if (entry.second == &component) {
                    entry.second = nullptr;
                }
            }
        }
        Controller::notification(component, operation);
    }

    bool DockController::floatingShowing(const std::string& id) const {
        const ToolFrame* f = floatingFrame(id);
        return f != nullptr && f->isVisible();
    }

    bool DockController::floatingPosition(const std::string& id, float& x, float& y) const {
        const ToolFrame* f = floatingFrame(id);
        if (f == nullptr || !f->isVisible()) {
            return false;
        }
        const Rect rect = f->windowRect();
        if (rect.empty()) {
            return false;
        }
        x = rect.left();
        y = rect.top();
        return true;
    }

    PanelFrame& DockController::ensureFloatingFrame(const PanelInfo& info, Panel& panel) {
        PanelFrame*& slot = floatingFrames_[info.id];
        if (slot != nullptr) {
            return *slot;
        }
        PanelFrame& frame = *createOwned<PanelFrame>();
        frame.setTitle(info.title);
        frame.setBounds(Rect(info.floatX, info.floatY, kFloatWidth, panel.desiredHeight() + kFrameChrome));
        frame.setMinimumSize(Size(200.0f, 60.0f));
        if (frame_.frameHandle() == nullptr || !frame.initialize(frame_.frameHandle())) {
            frame.free();
            floatingFrames_.erase(info.id);
            throw std::runtime_error("DockController: the window for \"" + info.id + "\" could not be created");
        }
        slot = &frame;
        const std::string id = info.id;
        connect(frame.rootView().onSizeChanged, [this, id](View&, const Size& size) {
            if (Panel* p = this->panel(id)) {
                p->setBounds(Rect(0.0f, 0.0f, size.width, size.height));
            }
            return SyncReturn::Handled;
        });
        connect(frame.onClosed, [this, id](ToolFrame&) {
            layout_.dock(id);
            return SyncReturn::Handled;
        });
        connect(frame.onMoving, [this, id](PanelFrame&, const Point& at) {
            hoverFloating(id, at);
            return SyncReturn::Handled;
        });
        connect(frame.onMoveEnded, [this, id](PanelFrame&, const Point& at) {
            dropFloating(id, at);
            return SyncReturn::Handled;
        });
        return frame;
    }

    void DockController::hoverFloating(const std::string& id, const Point& screen) {
        PanelDock* dock = dockFor(id);
        Panel* p = dock == nullptr ? nullptr : dock->panel(id);
        if (p != nullptr && floatingFrames_.count(id) != 0) {
            if (dockCollapsed(dock->side())) {
                return;
            }
            dock->showDropTarget(*p, screen);
        }
    }

    void DockController::dropFloating(const std::string& id, const Point& screen) {
        const PanelInfo* info = layout_.find(id);
        PanelDock* dock = dockFor(id);
        Panel* p = dock == nullptr ? nullptr : dock->panel(id);
        if (p == nullptr || floatingFrames_.count(id) == 0) {
            return;
        }
        dock->hideDropTarget();
        if (info->floating && dock->containsScreen(screen)) {
            layout_.dock(id, dock->dropIndexAt(*p, screen));
        }
    }

    void DockController::syncFloating() {
        for (const PanelInfo& info : layout_.panels()) {
            PanelDock* dock = docks_[int(info.side)];
            if (dock == nullptr) {
                continue;
            }
            const bool floats = info.floating && layout_.shown(info.id);
            const auto existing = floatingFrames_.find(info.id);
            Panel* p = dock->panel(info.id);
            if (!floats) {
                if (existing == floatingFrames_.end()) {
                    continue;
                }
                PanelFrame* frame = existing->second;   // null once the frame freed itself
                if (p != nullptr && p->parent() != dock && !info.floating) {
                    dock->takeBack(*p);
                }
                if (frame != nullptr) {   // floating but put away: the panel waits in it
                    frame->hide();
                }
                continue;
            }
            if (p == nullptr) {
                if (existing == floatingFrames_.end()) {
                    throw std::runtime_error("DockController: the dock has no panel \"" + info.id + "\"");
                }
                continue;   // the panel has been destroyed
            }
            PanelFrame& frame = ensureFloatingFrame(info, *p);
            if (p->parent() != &frame.rootView()) {
                p->setParent(&frame.rootView());
                p->setTitleBarVisible(true);
                p->setMovable(false);   // the window's caption moves it
                p->setCollapsible(false);
                p->setResizable(false);   // the window's edge sizes it
                frame.moveTo(Rect(info.floatX, info.floatY, kFloatWidth, p->desiredHeight() + kFrameChrome));
                const Size size = frame.rootView().bounds().size();
                p->setBounds(Rect(0.0f, 0.0f, size.width, size.height));
            }
            p->setVisible(true);
            if (!frame.isVisible()) {
                frame.show();
            }
        }
    }

    bool DockController::panelShown(const std::string& id) const {
        const PanelInfo* info = layout_.find(id);
        return info != nullptr && !info->userHidden;
    }

    void DockController::showPanel(const std::string& id) {
        const PanelInfo* info = layout_.find(id);
        if (info == nullptr) {
            return;
        }
        layout_.setUserHidden(id, false);
        if (!info->floating) {
            ensureShown(info->side);
            layout_.select(id);
        }
        if (Panel* p = panel(id)) {
            if (p->collapsible()) {
                p->setCollapsed(false);
            }
        }
    }

    void DockController::togglePanel(const std::string& id) {
        const PanelInfo* info = layout_.find(id);
        if (info == nullptr) {
            return;
        }
        if (info->userHidden) {
            showPanel(id);
        } else {
            layout_.setUserHidden(id, true);
        }
    }

    void DockController::resetLayout() {
        for (const PanelSpec& spec : specs_) {
            const PanelInfo* info = layout_.find(spec.id);
            if (info == nullptr) {
                continue;
            }
            if (info->floating) {
                layout_.dock(spec.id);
            }
            layout_.setUserHidden(spec.id, false);
            if (layout_.find(spec.id)->canTearOff) {
                layout_.move(spec.id, DockLayout::kEnd);   // one after another, in table order
            }
            Panel* p = panel(spec.id);
            if (p != nullptr && p->collapsible()) {
                p->setCollapsed(spec.collapsed);
            }
        }
        for (int i = 0; i < DockState::kDockCount; ++i) {
            if (docks_[i] != nullptr) {
                ensureShown(DockSide(i));
            }
        }
    }

    std::vector<PopupMenuEntry> DockController::panelMenuEntries(Panel& panel, const Point& floatAt) {
        std::vector<PopupMenuEntry> entries;
        const PanelInfo* info = layout_.find(panel.id());
        if (info == nullptr) {
            return entries;
        }
        if (panel.collapsible()) {
            PopupMenuEntry collapse;
            collapse.text = panel.collapsed() ? "Expand" : "Collapse";
            collapse.run = [&panel]() { panel.toggleCollapsed(); };
            entries.push_back(collapse);
        }
        if (info->canTearOff) {
            PopupMenuEntry place;
            if (info->floating) {
                place.text = "Dock";
                place.run = [this, id = panel.id()]() { layout_.dock(id); };
            } else {
                place.text = "Float";
                place.run = [this, id = panel.id(), floatAt]() { layout_.tearOff(id, floatAt.x, floatAt.y); };
            }
            entries.push_back(place);
        }
        PopupMenuEntry hide;
        hide.text = "Hide";
        hide.run = [this, id = panel.id()]() { layout_.setUserHidden(id, true); };
        entries.push_back(hide);
        return entries;
    }

    void DockController::presentMenu(const std::vector<PopupMenuEntry>& entries, const Point& screen) {
        if (!onPresentMenu.syncCallFirst(*this, entries, screen).handled()) {
            popupMenu(frame_, entries, screen);
        }
    }

    void DockController::showPanelMenu(Panel& panel, const Point& screen) {
        const Point floatAt(screen.x - kFloatWidth * 0.5f, screen.y);
        presentMenu(panelMenuEntries(panel, floatAt), screen);
    }

}
