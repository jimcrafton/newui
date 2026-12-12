#include "newui/menus.h"
#include "newui/application.h"
#include "newui/rootview.h"
#include "newui/frame.h"
#include "newui/viewstyle.h"
#include "newui/layout.h"
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/uicolormanager.h"
#include "newui/graphics.h"
#include "menus_platform.h"

#include <algorithm>

#include <blend2d/blend2d.h>

#include <utility>

namespace {

// A MenuBar bar-button's label, shaped once against the real system menu
// font - shared by MenuBarButtonView::paint() (drawing) and
// MakeMenuBarButton() (sizing), so the two never disagree about how wide
// a label actually is. font is owned by FontManager's cache (see
// newui::Font::blFont()'s doc comment) and stays valid for the rest of
// the process's lifetime, independent of the local newui::Font value
// used to resolve it here.
struct ShapedMenuBarLabel {
    BLFont* font = nullptr;
    float width = 0.0f;
    float ascent = 0.0f;
    float descent = 0.0f;
    bool valid = false;
};

ShapedMenuBarLabel ShapeMenuBarLabel(const std::string& text) {
    ShapedMenuBarLabel result;

    newui::Font font = newui::FontManager::getSystemFont(newui::SystemUIFont::Menu);
    result.font = font.blFont();
    if (result.font == nullptr) {
        return result;
    }

    newui::TextMetrics tm = font.measureText(text);
    result.width = tm.width;
    result.ascent = tm.ascent;
    result.descent = tm.descent;
    result.valid = true;
    return result;
}

// Internal to MenuBar - not declared in menus.h, same "keep implementation
// machinery out of the public header" convention cursor.cpp already uses
// for its own anonymous-namespace helpers.
class MenuBarButtonView : public newui::SubView {
public:
    // Non-owning - points into the owning MenuBar's own root_ tree, which
    // outlives this button (rebuilt/destroyed together in
    // MenuBar::setMenuItems()).
    newui::MenuItem* menuItem = nullptr;

    // Without this, RootView::mouseDown() unconditionally calls
    // setFocusedSubView(this) the instant a menu bar button is hit -
    // before MenuBarButtonClicked() (below) even opens the dropdown -
    // stealing focus away from whatever document/control the user was
    // actually working in. A command reached through that dropdown
    // (Copy, say) that dispatches against "whatever's currently
    // focused" (RootView::performCommand()) would then silently find
    // nothing to act on. Real menu bars never take focus away from the
    // document this way - matches that.
    bool canBecomeFocused() const override {
        return false;
    }

    void paint(BLContext& ctx) override {
        if (menuItem == nullptr) {
            return;
        }

        const std::string label = newui::stripMnemonics(menuItem->text());
        ShapedMenuBarLabel shaped = ShapeMenuBarLabel(label);
        if (!shaped.valid) {
            return;
        }

        newui::Rect bounds = getClientBounds();
        float x = bounds.left() + (bounds.size().width - shaped.width) * 0.5f;
        float textHeight = shaped.ascent + shaped.descent;
        float baselineY = bounds.top() + (bounds.size().height - textHeight) * 0.5f + shaped.ascent;

        // GetSysColor(COLOR_MENUTEXT) doesn't track Light/Dark mode at
        // all (see UIColorManager's own class comment in
        // uicolormanager.h for why) - the item's background (drawn via
        // ThemedMenuBarItemStyle, i.e. paintStyle(), which runs before
        // this paint() override) already follows it through
        // ThemedViewStyle::paint()'s dark-mode fake, so the label needs
        // its own theme-aware color to match instead of staying fixed.
        newui::Color textColor = newui::UIColorManager::colorFor(newui::UIColorRole::ControlText);
        ctx.set_fill_style(textColor.toBLRgba32());
        ctx.fill_utf8_text(BLPoint(x, baselineY), *shaped.font, label.c_str());
    }
};

// Builds a ContextMenu on the fly ("dynamically" - a single, short-lived
// instance per click, never cached) from the clicked button's own
// menuItem, right under it. Needs no MenuBar-instance state at all - the
// clicked button (sender) already carries everything (which MenuItem,
// and via rootView() the live HWND/screen position to show at).
newui::SyncReturn MenuBarButtonClicked(newui::View& sender, const newui::Point&, std::uint32_t, std::uint32_t) {
    auto& button = static_cast<MenuBarButtonView&>(sender);
    if (button.menuItem == nullptr || !button.menuItem->hasChildren()) {
        return newui::SyncReturn::Ignored;
    }

    newui::RootView* root = button.rootView();
    if (root == nullptr || root->windowHandle() == nullptr) {
        return newui::SyncReturn::Ignored;
    }

    // TrackPopupMenu's owner has to be the real top-level window, not
    // RootView's own (WS_CHILD) HWND - WM_MEASUREITEM/WM_DRAWITEM for an
    // ownerDrawn dropdown item are handled in Frame::handleMessage(),
    // which only ever sees messages sent to Frame's own HWND. Passing
    // RootView's HWND here left those unanswered, so the item never got a
    // real size or a paint - it just collapsed to a blank cell.
    newui::Frame* frame = root->getFrame();
    if (frame == nullptr || frame->frameHandle() == nullptr) {
        return newui::SyncReturn::Ignored;
    }

    newui::Point screenPt = root->localToScreen(
        root->accumulatedOffset(&button) + newui::Point(0.0f, button.bounds().size().height));

    newui::ContextMenu popup;
    popup.show(frame->frameHandle(), *button.menuItem, int(screenPt.x), int(screenPt.y));
    return newui::SyncReturn::Handled;
}

}  // namespace

namespace newui {

std::string stripMnemonics(const std::string& text) {
    std::string out;
    for (std::size_t i = 0; i < text.size(); ++i) {
        if (text[i] == '&' && i + 1 < text.size()) {
            ++i;   // "&&" keeps one '&'
        }
        out += text[i];
    }
    return out;
}

MenuItem::~MenuItem() {
    deleteChildren();
}

void MenuItem::addChild(MenuItem* child) {
    if (child == nullptr || child->parent_ == this) {
        return;
    }
    if (child->parent_ != nullptr) {
        child->parent_->removeChild(child);
    }
    child->parent_ = this;
    children_.push_back(child);
}

MenuItem* MenuItem::addChild(std::unique_ptr<MenuItem> child) {
    MenuItem* raw = child.release();
    addChild(raw);
    return raw;
}

void MenuItem::removeChild(MenuItem* child) {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) {
        return;
    }
    children_.erase(it);
    child->parent_ = nullptr;
}

void MenuItem::reorderChild(MenuItem* child, std::size_t newIndex) {
    auto it = std::find(children_.begin(), children_.end(), child);
    if (it == children_.end()) {
        return;
    }
    children_.erase(it);
    newIndex = newIndex < children_.size() ? newIndex : children_.size();
    children_.insert(children_.begin() + static_cast<std::ptrdiff_t>(newIndex), child);
}

void MenuItem::deleteChildren() {
    std::vector<MenuItem*> children = std::move(children_);
    children_.clear();
    for (MenuItem* child : children) {
        child->parent_ = nullptr;
        delete child;
    }
}

bool MenuItem::setParent(MenuItem* newParent) {
    if (newParent == parent_) {
        return true;
    }
    for (MenuItem* ancestor = newParent; ancestor != nullptr; ancestor = ancestor->parent_) {
        if (ancestor == this) {
            return false;  // would create a cycle
        }
    }
    if (parent_ != nullptr) {
        parent_->removeChild(this);
    }
    if (newParent != nullptr) {
        newParent->addChild(this);
    }
    return true;
}

void MenuItem::setAction(Action* action) {
    action_ = action;
    if (action != nullptr) {
        Application::instance().runLoop().registerAction(action);
    }
}

bool ContextMenu::dispatchCommand(std::uint32_t id) {
    auto it = commandMap_.find(id);
    if (it == commandMap_.end()) {
        return false;
    }
    MenuItem* item = it->second;

    if (item->radioGroup() >= 0 && item->parent_ != nullptr) {
        for (MenuItem* sibling : item->parent_->children_) {
            if (sibling->radioGroup() == item->radioGroup()) {
                setChecked(*sibling, sibling == item);
            }
        }
    }

    item->onClick.syncCall(*item);
    return true;
}
void ContextMenu::setChecked(MenuItem& item, bool checked) {
    item.setChecked(checked);
    // A parent/separator item never got a real commandId_ (stays 0) -
    // MF_BYCOMMAND against id 0 simply finds nothing in ownerMenu_ and
    // no-ops, so this is harmless to call on one, it just has no visible
    // effect (there is no native command id to look it up by afterward).
    if (item.ownerMenu_ != nullptr) {
        detail::checkNativeMenuItem(item.ownerMenu_, item.commandId_, checked);
    }
}

void ContextMenu::setEnabled(MenuItem& item, bool enabled) {
    item.state().setEnabled(enabled);
    if (item.ownerMenu_ != nullptr) {
        detail::enableNativeMenuItem(item.ownerMenu_, item.commandId_, enabled);
    }
}
// --- MenuBar -----------------------------------------------------------

MenuBar::MenuBar() {
    setName("MenuBar");
    setVisible(!detail::menuBarIsNative());
    setAcceptsFocus(true);
    setStyle(detail::createMenuBarBackgroundStyle());
    setLayout(std::make_unique<FlexLayout>(Orientation::Horizontal));
    setDesiredSize(Size(0.0f, 32.0f));  // caller can override via setDesiredSize() afterward
}

void MenuBar::setMenuItems(std::vector<std::unique_ptr<MenuItem>> items) {
    root_.deleteChildren();
    for (auto& item : items) {
        root_.addChild(std::move(item));
    }
    rebuildButtons();
}

void MenuBar::addMenu(MenuItem* item) {
    root_.addChild(item);
    rebuildButtons();
}

void MenuBar::removeMenu(MenuItem* item) {
    root_.removeChild(item);
    rebuildButtons();
}

void MenuBar::rebuildButtons() {
    // Detach + delete the previous button Views - removeChild() doesn't
    // delete (caller-managed, same convention as everywhere else raw
    // View ownership terminates - see View::destroy()'s own while-loop).
    while (!childViews().empty()) {
        SubView* child = childViews().front();
        removeChild(child);
        child->destroy();
        delete child;
    }

    for (MenuItem* topLevel : root_.children()) {
        ShapedMenuBarLabel shaped = ShapeMenuBarLabel(stripMnemonics(topLevel->text()));
        Size buttonSize = shaped.valid
            ? Size(shaped.width + 24.0f, shaped.ascent + shaped.descent + 12.0f)
            : Size(60.0f, 28.0f);

        auto* button = new MenuBarButtonView();
        button->setName(topLevel->text());
        button->setDesignTimeFlag(DesignTimeFlags::Internal | DesignTimeFlags::NotSelectable);
        button->setVisible(true);
        button->menuItem = topLevel;
        button->setStyle(detail::createMenuBarItemStyle());
        button->setDesiredSize(buttonSize);
        button->onMouseDown.add(&MenuBarButtonClicked);

        addChild(button);
    }

    detail::menuBarChanged(*this);
}

MenuBar::~MenuBar() {
    detail::menuBarChanged(*this);
}

}  // namespace newui
