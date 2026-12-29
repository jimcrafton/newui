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
            if (parts_[i].splitter != nullptr) {
                parts_[i].resizable = parts_[i].splitter->isResizable();
            }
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
            if (parts_[int(spec.side)].body == nullptr) {
                throw std::runtime_error(std::string("DockController: panel \"") + spec.id + "\" needs a view named \"" + sideName(spec.side) + "AreaBody\"");
            }
            ensureDock(spec.side);
        }
        built_ = true;
        for (int i = 0; i < DockState::kDockCount; ++i) {
            parts_[i].shut = layout_.docked(DockSide(i)).empty();
            applyDock(DockSide(i));
        }
        connect(layout_.onChanged, [this](DockLayout&) {
            syncSides();
            syncAreas();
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

    PanelDock& DockController::ensureDock(DockSide side) {
        PanelDock*& dock = docks_[int(side)];
        if (dock != nullptr) {
            return *dock;
        }
        SubView* body = parts_[int(side)].body;
        if (body == nullptr) {
            throw std::runtime_error(std::string("DockController::ensureDock: there is no view named \"") + sideName(side) + "AreaBody\"");
        }
        dock = styles_[int(side)] == DockStyle::Tabbed ? new TabbedPanelDock(layout_, side) : new PanelDock(layout_, side);
        dock->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
        body->addChild(dock);
        connect(dock->onPanelMenu, [this](PanelDock&, Panel& panel, const Point& at) {
            showPanelMenu(panel, at);
            return SyncReturn::Handled;
        });
        connect(dock->onPanelResized, [this](PanelDock&, Panel&) {
            changed();
            return SyncReturn::Handled;
        });
        connect(dock->onPanelDragged, [this](PanelDock& from, Panel& panel, const Point& screen, bool released) {
            const PanelInfo* info = layout_.find(panel.id());
            std::optional<DockSide> side = info != nullptr && info->canTearOff ? dropSideAt(screen) : std::nullopt;
            if (side == from.side()) {
                side.reset();   // its own business
            }
            showDrop(&panel, released ? std::nullopt : side, screen);
            if (released && side) {
                dropOn(panel.id(), *side, screen);
            }
            return side ? SyncReturn::Handled : SyncReturn::Ignored;
        });
        return *dock;
    }

    void DockController::syncSides() {
        const std::vector<PanelInfo> infos = layout_.panels();   // a copy: a panel set up for its new dock may report a change
        for (const PanelInfo& info : infos) {
            Panel* p = panel(info.id);
            if (p == nullptr || (docks_[int(info.side)] != nullptr && docks_[int(info.side)]->panel(info.id) == p)) {
                continue;
            }
            PanelDock& to = ensureDock(info.side);
            for (PanelDock* from : docks_) {
                if (from != nullptr && from->panel(info.id) == p) {
                    from->releasePanel(*p);
                }
            }
            to.adoptPanel(*p);
        }
    }

    void DockController::syncAreas() {
        for (int i = 0; i < DockState::kDockCount; ++i) {
            const bool shut = layout_.docked(DockSide(i)).empty();
            if (parts_[i].shut != shut) {
                parts_[i].shut = shut;
                applyDock(DockSide(i));
            }
        }
    }

    bool DockController::isOpen(DockSide side) const {
        return docks_[int(side)] != nullptr && !parts_[int(side)].shut && !dockCollapsed(side);
    }

    bool DockController::takesPanels(DockSide side) const {
        const Part& part = parts_[int(side)];
        if (part.body == nullptr || part.splitter == nullptr || part.area == nullptr) {
            return false;
        }
        const auto here = [side](const PanelSpec& spec) { return spec.side == side; };
        return std::none_of(specs_.begin(), specs_.end(), here) ||
               std::any_of(specs_.begin(), specs_.end(), [&here](const PanelSpec& spec) { return here(spec) && spec.canTearOff; });
    }

    void DockController::movePanel(const std::string& id, DockSide side, std::size_t index) {
        const PanelInfo* info = layout_.find(id);
        if (info == nullptr || !info->canTearOff || !takesPanels(side)) {
            throw std::runtime_error("DockController::movePanel: \"" + id + "\" can't go to the " + sideName(side));
        }
        layout_.setUserHidden(id, false);
        layout_.dockTo(id, side, index);
        ensureShown(side);
        layout_.select(id);
    }

    std::optional<DockSide> DockController::dropSideAt(const Point& screen) const {
        for (int i = 0; i < DockState::kDockCount; ++i) {
            if (isOpen(DockSide(i)) && takesPanels(DockSide(i)) && docks_[i]->containsScreen(screen)) {
                return DockSide(i);
            }
        }
        std::optional<DockSide> nearest;
        float least = kEdgeDrop;
        for (int i = 0; i < DockState::kDockCount; ++i) {
            const DockSide side = DockSide(i);
            if (isOpen(side) || !takesPanels(side)) {
                continue;
            }
            const Splitter& splitter = *parts_[i].splitter;
            const Point at = splitter.screenToLocal(screen);
            const float width = splitter.bounds().width();
            const float height = splitter.bounds().height();
            if (at.x < 0.0f || at.y < 0.0f || at.x > width || at.y > height) {
                continue;
            }
            const float distance = side == DockSide::Left ? at.x : side == DockSide::Right ? width - at.x : side == DockSide::Top ? at.y : height - at.y;
            if (distance <= least) {
                least = distance;
                nearest = side;
            }
        }
        return nearest;
    }

    void DockController::showDrop(const Panel* panel, std::optional<DockSide> side, const Point& screen) {
        for (int i = 0; i < DockState::kDockCount; ++i) {
            if (docks_[i] != nullptr && (!side || *side != DockSide(i) || !isOpen(*side))) {
                docks_[i]->hideDropTarget();
            }
        }
        const bool atEdge = side && !isOpen(*side);
        if (edgeDrop_ != nullptr && !atEdge) {
            edgeDrop_->setVisible(false);
        }
        if (!side) {
            return;
        }
        if (!atEdge) {
            docks_[int(*side)]->showDropTarget(*panel, screen);
            return;
        }
        if (edgeDrop_ == nullptr) {
            edgeDrop_ = new SubView();
            edgeDrop_->setLayoutIgnored(true);
            edgeDrop_->setRaised(true);
            edgeDrop_->style().setBorderWidth(2.0f);
            edgeDrop_->style().setBorderRole("HighlightBackground");
            frame_.rootView().addChild(edgeDrop_);
        }
        const Splitter& splitter = *parts_[int(*side)].splitter;
        const Point origin = frame_.rootView().screenToLocal(splitter.localToScreen(Point(0.0f, 0.0f)));
        const float width = splitter.bounds().width();
        const float height = splitter.bounds().height();
        const bool across = *side == DockSide::Left || *side == DockSide::Right;
        const float extent = across ? width : height;
        const float size = dockSize(*side) < extent ? dockSize(*side) : extent;
        const float left = *side == DockSide::Right ? origin.x + width - size : origin.x;
        const float top = *side == DockSide::Bottom ? origin.y + height - size : origin.y;
        edgeDrop_->setBounds(Rect(left, top, across ? size : width, across ? height : size));
        edgeDrop_->setVisible(true);
    }

    void DockController::dropOn(const std::string& id, DockSide side, const Point& screen) {
        const Panel* p = panel(id);
        movePanel(id, side, p != nullptr && isOpen(side) ? docks_[int(side)]->dropIndexAt(*p, screen) : DockLayout::kEnd);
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
            for (int i = 0; i < DockState::kDockCount; ++i) {
                if (state.side == sideName(DockSide(i)) && info->canTearOff && takesPanels(DockSide(i))) {
                    layout_.dockTo(state.id, DockSide(i));
                    info = layout_.find(state.id);   // the list was re-ordered
                }
            }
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
            const auto spec = std::find_if(specs_.begin(), specs_.end(), [&info](const PanelSpec& one) { return one.id == info.id; });
            if (spec != specs_.end() && spec->side != info.side) {
                state.side = sideName(info.side);
            }
            states.push_back(state);
        }
        state_.panels = std::move(states);
        for (int i = 0; i < DockState::kDockCount; ++i) {
            state_.selected[i] = styles_[i] == DockStyle::Tabbed ? layout_.selected(DockSide(i)) : std::string();
        }
    }

    Panel* DockController::panel(const std::string& id) const {
        for (const PanelDock* dock : docks_) {
            Panel* found = dock == nullptr ? nullptr : dock->panel(id);
            if (found != nullptr) {
                return found;
            }
        }
        return nullptr;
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
            if (!built_ || !parts_[int(side)].shut) {
                setDockCollapsed(side, !dockCollapsed(side));
            }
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
        if (built_ && part.shut) {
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
            part.splitter->setResizable(part.resizable);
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
        if (splitter == nullptr || (built_ && parts_[int(side)].shut)) {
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
        if (splitter == nullptr || state.collapsed || (built_ && parts_[int(side)].shut)) {
            return;
        }
        state.size = (std::max)(splitter->splitPosition(), kMinDockSize);
        docksChanged();
    }

    void DockController::ensureShown(DockSide side) {
        setDockCollapsed(side, false);
    }

    void DockController::toggle(DockSide side) {
        std::string label = sideName(side);
        label[0] = char(std::toupper(static_cast<unsigned char>(label[0])));
        if (built_ && parts_[int(side)].shut) {
            onStatusText(*this, label + " area has no panels");
            return;
        }
        setDockCollapsed(side, !dockCollapsed(side));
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
        const Panel* p = panel(id);
        if (p != nullptr && floatingFrames_.count(id) != 0) {
            showDrop(p, dropSideAt(screen), screen);
        }
    }

    void DockController::dropFloating(const std::string& id, const Point& screen) {
        const PanelInfo* info = layout_.find(id);
        if (panel(id) == nullptr || floatingFrames_.count(id) == 0) {
            return;
        }
        showDrop(nullptr, std::nullopt, screen);
        const std::optional<DockSide> side = dropSideAt(screen);
        if (info->floating && side) {
            dropOn(id, *side, screen);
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
            layout_.setUserHidden(spec.id, false);
            if (layout_.find(spec.id)->canTearOff) {
                layout_.dockTo(spec.id, spec.side);   // one after another, in table order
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
            if (!info->floating) {
                PopupMenuEntry place;
                place.text = "Float";
                place.run = [this, id = panel.id(), floatAt]() { layout_.tearOff(id, floatAt.x, floatAt.y); };
                entries.push_back(place);
            }
            for (const DockSide side : {DockSide::Left, DockSide::Right, DockSide::Top, DockSide::Bottom}) {
                if (!takesPanels(side) || (!info->floating && side == info->side)) {
                    continue;
                }
                std::string name = sideName(side);
                name[0] = char(std::toupper(static_cast<unsigned char>(name[0])));
                PopupMenuEntry place;
                place.text = (info->floating ? "Dock " : "Move to ") + name;
                place.run = [this, id = panel.id(), side]() { movePanel(id, side); };
                entries.push_back(place);
            }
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
