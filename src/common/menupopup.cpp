// A menu newui draws itself: see menupopup.h. Each open level is a PopupFrame whose root view holds one MenuView; the
// root level takes the keyboard and hands keys to the innermost open level.
#include "menupopup.h"

#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/keyboard_constants.h"
#include "newui/layout.h"
#include "newui/menus.h"
#include "newui/popupframe.h"
#include "newui/rootview.h"
#include "newui/runloop.h"
#include "newui/subview.h"
#include "newui/uicolormanager.h"

#include <blend2d/blend2d.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <cmath>
#include <memory>
#include <mutex>

namespace newui::detail {

    namespace {

        // Pixels, as the system font's size is (Fluent's context menu, at 100%).
        constexpr float kPadding = 4.0f;           // above the first row and below the last
        constexpr float kItemHeight = 28.0f;
        constexpr float kSeparatorHeight = 9.0f;
        constexpr float kInset = 4.0f;             // the highlight's distance from the sides
        constexpr float kCheckCenter = 20.0f;      // the check mark's column
        constexpr float kTextLeft = 36.0f;
        constexpr float kShortcutGap = 32.0f;      // between the longest label and the longest shortcut
        constexpr float kArrowColumn = 28.0f;      // the submenu arrow's column, on the right
        constexpr float kMinWidth = 160.0f;
        constexpr float kFrameAllowance = 2.0f;    // a popup window's 1px border on each side, around the client area
        constexpr auto kSubmenuDelay = std::chrono::milliseconds(300);

        Font menuFont() { return FontManager::getSystemFont(SystemUIFont::Menu); }

        bool isSeparator(const MenuItem& item) { return item.isSeparator(); }
        bool opensSubmenu(const MenuItem& item) { return !item.isSeparator() && item.hasChildren() && item.state().isEnabled(); }
        bool isChoosable(const MenuItem& item) { return !item.isSeparator() && !item.hasChildren() && item.state().isEnabled(); }

        BLRgba32 color(UIColorRole role) { return UIColorManager::colorFor(role).toBLRgba32(); }

        class MenuLevel;

        struct MenuSession {
            MenuItem* chosen = nullptr;
            bool done = false;
            bool pressed = false;      // a button went down on the menu: the release that follows may choose
            std::unique_ptr<MenuLevel> root;

            MenuLevel* innermost() const;
            void publish() const;
        };

        MenuSession* openSession = nullptr;     // the menu open now (UI thread)

        // What openMenuItems() answers, kept up to date on the UI thread for the automation thread.
        std::mutex snapshotMutex;
        bool snapshotOpen = false;
        std::vector<OpenMenuItem> snapshot;

        class MenuView : public SubView {
        public:
            explicit MenuView(MenuLevel& level) : level_(level) { setVisible(true); }
            bool canBecomeFocused() const override { return false; }   // the owner's focus stays where it was
            void paint(BLContext& ctx) override;

        private:
            MenuLevel& level_;
        };

        class MenuLevel {
        public:
            MenuLevel(MenuSession& session, MenuItem& items, MenuLevel* parent)
                : session_(session), items_(items), parent_(parent) {}

            ~MenuLevel() {
                cancelTimer();
                child_.reset();
                if (frame_ != nullptr) {
                    frame_->free();
                }
            }

            MenuLevel(const MenuLevel&) = delete;
            MenuLevel& operator=(const MenuLevel&) = delete;

            // bounds: its top left (the size is the menu's own); anchor: the row it is a submenu of, else empty.
            bool open(NativeWindowHandle owner, const Point& at, const Rect& anchor) {
                layout_ = layoutMenu(items_);
                frame_ = new PopupFrame();
                RootView& root = frame_->rootView();
                auto layout = std::make_unique<FlexLayout>(Orientation::Vertical);
                layout->setSpacing(0.0f);
                layout->setPadding(0.0f);
                root.setLayout(std::move(layout));
                root.style().setBackgroundColor(UIColorManager::colorFor(UIColorRole::WindowBackground));

                view_ = new MenuView(*this);
                view_->setLayoutParams(std::make_unique<FlexLayoutParams>(1.0f));
                view_->onMouseMove.add([this](View&, const Point& p, std::uint32_t, std::uint32_t) {
                    hover(rowAt(p.y));
                    return SyncReturn::Handled;
                });
                view_->onMouseDown.add([this](View&, const Point& p, std::uint32_t, std::uint32_t) {
                    session_.pressed = true;
                    press(rowAt(p.y));
                    return SyncReturn::Handled;
                });
                view_->onMouseUp.add([this](View&, const Point& p, std::uint32_t, std::uint32_t) {
                    release(rowAt(p.y));
                    return SyncReturn::Handled;
                });
                view_->onMouseLeft.add([this](View&, const Point&, std::uint32_t, std::uint32_t) {
                    setHighlight(-1);
                    return SyncReturn::Handled;
                });
                root.addChild(view_);

                if (parent_ == nullptr) {
                    // The root level has the keyboard; the innermost open level acts on it.
                    root.onKeyDown.add([this](View&, std::uint32_t, int, int, std::uint32_t vk) {
                        if (!session_.done) {
                            session_.innermost()->keyDown(vk);
                        }
                        return SyncReturn::Handled;
                    });
                    root.onKeyPress.add([this](View&, std::uint32_t keyMask, int character, int, std::uint32_t) {
                        if (!session_.done && (keyMask & (kmCtrl | kmAlt)) == 0) {
                            session_.innermost()->character(character);
                        }
                        return SyncReturn::Handled;
                    });
                }

                // The compositor ended it (a click outside), or its window went: the whole menu is over when the root
                // level goes; a submenu is closed by its parent later.
                frame_->onDismissed.add([this](PopupFrame&) {
                    dismissed_ = true;
                    if (parent_ == nullptr) {
                        session_.done = true;
                    }
                    session_.publish();
                    return SyncReturn::Handled;
                });

                frame_->setBounds(Rect(at.x, at.y, layout_.size.width + kFrameAllowance, layout_.size.height + kFrameAllowance));
                frame_->setAnchor(anchor);
                if (!frame_->initialize(owner)) {
                    return false;
                }
                if (parent_ == nullptr) {
                    takeKeyboardInPopup(frame_->frameHandle());
                }
                frame_->show();
                return frame_->isVisible();
            }

            // The open submenu, unless the compositor has closed it.
            MenuLevel* child() const { return child_ != nullptr && !child_->dismissed_ ? child_.get() : nullptr; }
            bool isShown() const { return frame_ != nullptr && !dismissed_; }

            void keyDown(std::uint32_t vk) {
                switch (vk) {
                    case vkDownArrow: moveHighlight(1); break;
                    case vkUpArrow: moveHighlight(-1); break;
                    case vkHome: highlighted_ = -1; moveHighlight(1); break;
                    case vkEnd: highlighted_ = -1; moveHighlight(-1); break;
                    case vkRightArrow:
                        if (highlighted_ >= 0 && opensSubmenu(*row(highlighted_).item)) {
                            openChild(highlighted_, true);
                        }
                        break;
                    case vkLeftArrow:
                    case vkEscape:
                        if (parent_ != nullptr) {
                            parent_->closeChild();
                        } else if (vk == vkEscape) {
                            session_.done = true;
                        }
                        break;
                    case vkReturn:
                    case vkSpaceBar:
                        if (highlighted_ >= 0) {
                            activate(highlighted_);
                        }
                        break;
                    default: break;
                }
            }

            // A typed character: the item with that mnemonic ("&Open"), else the items starting with it. One match is
            // activated; among several, the next one is highlighted.
            void character(int typed) {
                if (typed <= 0 || typed >= 0x80 || std::isalnum(typed) == 0) {
                    return;
                }
                const char wanted = char(std::tolower(typed));
                std::vector<int> matches;
                for (int i = 0; i < int(layout_.rows.size()); ++i) {
                    const MenuItem& item = *row(i).item;
                    if (!isSeparator(item) && mnemonicOf(item.text()) == wanted) {
                        matches.push_back(i);
                    }
                }
                if (matches.empty()) {
                    for (int i = 0; i < int(layout_.rows.size()); ++i) {
                        const MenuItem& item = *row(i).item;
                        const std::string label = stripMnemonics(item.text());
                        if (!isSeparator(item) && !label.empty() && std::tolower(static_cast<unsigned char>(label[0])) == wanted) {
                            matches.push_back(i);
                        }
                    }
                }
                if (matches.size() == 1) {
                    setHighlight(matches[0]);
                    activate(matches[0]);
                } else if (!matches.empty()) {
                    auto next = std::find_if(matches.begin(), matches.end(), [this](int i) { return i > highlighted_; });
                    setHighlight(next != matches.end() ? *next : matches[0]);
                }
            }

            void paint(BLContext& ctx, const Rect& client) {
                ctx.set_fill_style(color(UIColorRole::WindowBackground));
                ctx.fill_rect(BLRect(client.left(), client.top(), client.width(), client.height()));

                Font font = menuFont();
                BLFont* blFont = font.blFont();
                const TextMetrics line = font.measureText("Xg");
                const BLRgba32 text = color(UIColorRole::ControlText);
                const BLRgba32 disabled = color(UIColorRole::DisabledText);
                const BLRgba32 muted = color(UIColorRole::MutedText);
                const BLRgba32 hover(text.r(), text.g(), text.b(), 0x1A);

                for (int i = 0; i < int(layout_.rows.size()); ++i) {
                    const MenuRow& r = row(i);
                    MenuItem& item = *r.item;
                    const float top = client.top() + r.top;
                    if (item.isSeparator()) {
                        const float y = std::floor(top + r.height / 2.0f) + 0.5f;
                        ctx.set_stroke_style(color(UIColorRole::ControlBorder));
                        ctx.set_stroke_width(1.0);
                        ctx.stroke_line(client.left() + kInset, y, client.right() - kInset, y);
                        continue;
                    }
                    if (i == highlighted_) {
                        ctx.set_fill_style(hover);
                        ctx.fill_round_rect(BLRoundRect(client.left() + kInset, top + 1.0f, client.width() - 2.0f * kInset,
                                                        r.height - 2.0f, 4.0f));
                    }
                    const Rect rowRect(client.left(), top, client.width(), r.height);
                    if (item.isOwnerDrawn()) {
                        ctx.save();
                        item.onDraw.syncCall(item, ctx, rowRect);
                        ctx.restore();
                        continue;
                    }
                    const BLRgba32 ink = item.state().isEnabled() ? text : disabled;
                    const float middle = top + r.height / 2.0f;
                    if (item.isChecked()) {
                        const float cx = client.left() + kCheckCenter;
                        ctx.set_fill_style(ink);
                        ctx.set_stroke_style(ink);
                        if (item.radioGroup() >= 0) {
                            ctx.fill_circle(cx, middle, 3.5);
                        } else {
                            BLPath check;
                            check.move_to(cx - 5.0, middle);
                            check.line_to(cx - 1.5, middle + 3.5);
                            check.line_to(cx + 5.0, middle - 4.0);
                            ctx.set_stroke_width(1.5);
                            ctx.stroke_path(check);
                        }
                    }
                    if (blFont == nullptr) {
                        continue;
                    }
                    const float baseline = std::round(middle - (line.ascent + line.descent) / 2.0f + line.ascent);
                    const std::string label = stripMnemonics(item.text());
                    ctx.set_fill_style(ink);
                    ctx.fill_utf8_text(pixelSnappedText(ctx, BLPoint(client.left() + kTextLeft, baseline)), *blFont, label.c_str());
                    if (!item.shortcutText().empty()) {
                        const float width = font.measureText(item.shortcutText()).width;
                        ctx.set_fill_style(item.state().isEnabled() ? muted : disabled);
                        ctx.fill_utf8_text(pixelSnappedText(ctx, BLPoint(client.left() + layout_.shortcutRight - width, baseline)),
                                           *blFont, item.shortcutText().c_str());
                    }
                    if (item.hasChildren()) {
                        const float x = client.right() - kArrowColumn / 2.0f;
                        BLPath arrow;
                        arrow.move_to(x - 2.0, middle - 4.0);
                        arrow.line_to(x + 2.0, middle);
                        arrow.line_to(x - 2.0, middle + 4.0);
                        ctx.set_stroke_style(ink);
                        ctx.set_stroke_width(1.25);
                        ctx.stroke_path(arrow);
                    }
                }
                session_.publish();   // placed (or moved) by the compositor since it was last drawn
            }

            void appendItems(std::vector<OpenMenuItem>& items) const {
                for (int i = 0; i < int(layout_.rows.size()); ++i) {
                    const MenuItem& item = *row(i).item;
                    OpenMenuItem entry;
                    entry.text = stripMnemonics(item.text());
                    entry.separator = item.isSeparator();
                    entry.enabled = item.state().isEnabled();
                    entry.checked = item.isChecked();
                    entry.hasSubmenu = item.hasChildren();
                    entry.box = rowOnScreen(i);
                    items.push_back(std::move(entry));
                }
            }

            void refresh() {
                if (view_ != nullptr) {
                    view_->style().markDirty();
                }
                if (child_ != nullptr) {
                    child_->refresh();
                }
            }

            void closeChild() {
                if (child_ == nullptr) {
                    return;
                }
                cancelTimer();
                child_.reset();
                childRow_ = -1;
                session_.publish();
            }

        private:
            const MenuRow& row(int i) const { return layout_.rows[static_cast<std::size_t>(i)]; }

            int rowAt(float y) const {
                for (int i = 0; i < int(layout_.rows.size()); ++i) {
                    if (y >= row(i).top && y < row(i).top + row(i).height) {
                        return isSeparator(*row(i).item) ? -1 : i;
                    }
                }
                return -1;
            }

            Rect rowOnScreen(int i) const {
                RootView& root = frame_->rootView();
                const Point topLeft = root.localToScreen(root.accumulatedOffset(view_) + Point(0.0f, row(i).top));
                return Rect(topLeft.x, topLeft.y, view_->bounds().size().width, row(i).height);
            }

            // With a submenu open, its row stays highlighted while the pointer is elsewhere.
            void setHighlight(int i) {
                if (i < 0 && child() != nullptr) {
                    i = childRow_;
                }
                if (i != highlighted_) {
                    highlighted_ = i;
                    view_->style().markDirty();
                }
            }

            void moveHighlight(int step) {
                const int count = int(layout_.rows.size());
                const int start = highlighted_ >= 0 ? highlighted_ : (step > 0 ? -1 : count);
                for (int k = 1; k <= count; ++k) {
                    const int i = ((start + step * k) % count + count) % count;
                    if (!isSeparator(*row(i).item)) {
                        setHighlight(i);
                        return;
                    }
                }
            }

            // The pointer is over row i (-1: none): highlighted, and after a pause its submenu opens (or the open one
            // closes), as on Windows.
            void hover(int i) {
                setHighlight(i);
                if (i < 0) {
                    return;
                }
                if (i == childRow_ && child() != nullptr) {
                    cancelTimer();
                    return;
                }
                if (i == timerRow_ && timer_ != RunLoop::kInvalidTimerHandle) {
                    return;
                }
                cancelTimer();
                if (opensSubmenu(*row(i).item) || child_ != nullptr) {
                    timerRow_ = i;
                    timer_ = RunLoop::current().postDelayed(this, kSubmenuDelay, [this]() {
                        timer_ = RunLoop::kInvalidTimerHandle;
                        const int at = timerRow_;
                        timerRow_ = -1;
                        if (opensSubmenu(*row(at).item)) {
                            openChild(at, false);
                        } else {
                            closeChild();
                        }
                        return true;
                    });
                }
            }

            void press(int i) {
                if (i >= 0 && opensSubmenu(*row(i).item) && !(i == childRow_ && child() != nullptr)) {
                    openChild(i, false);
                }
            }

            void release(int i) {
                if (session_.pressed && i >= 0 && isChoosable(*row(i).item)) {
                    choose(*row(i).item);
                }
            }

            void activate(int i) {
                MenuItem& item = *row(i).item;
                if (opensSubmenu(item)) {
                    openChild(i, true);
                } else if (isChoosable(item)) {
                    choose(item);
                }
            }

            void choose(MenuItem& item) {
                session_.chosen = &item;
                session_.done = true;
            }

            void openChild(int i, bool highlightFirst) {
                closeChild();
                const Rect anchor = rowOnScreen(i);
                childRow_ = i;
                setHighlight(i);
                child_ = std::make_unique<MenuLevel>(session_, *row(i).item, this);
                // Beside the row, its first item level with it; the platform flips it to the other side when there is
                // no room.
                if (!child_->open(frame_->frameHandle(), Point(anchor.right(), anchor.top() - kPadding - 1.0f), anchor)) {
                    child_.reset();
                    childRow_ = -1;
                    return;
                }
                if (highlightFirst) {
                    child_->moveHighlight(1);
                }
                session_.publish();
            }

            void cancelTimer() {
                if (timer_ != RunLoop::kInvalidTimerHandle) {
                    RunLoop::current().cancelDelayed(timer_);
                    timer_ = RunLoop::kInvalidTimerHandle;
                }
                timerRow_ = -1;
            }

            MenuSession& session_;
            MenuItem& items_;
            MenuLevel* const parent_;
            std::unique_ptr<MenuLevel> child_;
            int childRow_ = -1;
            PopupFrame* frame_ = nullptr;
            MenuView* view_ = nullptr;
            MenuLayout layout_;
            int highlighted_ = -1;
            bool dismissed_ = false;
            RunLoop::TimerHandle timer_ = RunLoop::kInvalidTimerHandle;
            int timerRow_ = -1;
        };

        void MenuView::paint(BLContext& ctx) {
            level_.paint(ctx, getClientBounds());
        }

        MenuLevel* MenuSession::innermost() const {
            MenuLevel* level = root.get();
            while (level != nullptr && level->child() != nullptr) {
                level = level->child();
            }
            return level;
        }

        void MenuSession::publish() const {
            std::vector<OpenMenuItem> items;
            MenuLevel* level = done ? nullptr : innermost();
            const bool open = level != nullptr && level->isShown();
            if (open) {
                level->appendItems(items);
            }
            std::lock_guard<std::mutex> lock(snapshotMutex);
            snapshotOpen = open;
            snapshot = std::move(items);
        }

    }

    char mnemonicOf(const std::string& text) {
        for (std::size_t i = 0; i + 1 < text.size(); ++i) {
            if (text[i] != '&') {
                continue;
            }
            if (text[i + 1] == '&') {
                ++i;   // "&&" is a plain '&'
                continue;
            }
            return char(std::tolower(static_cast<unsigned char>(text[i + 1])));
        }
        return 0;
    }

    MenuLayout layoutMenu(MenuItem& parentItem) {
        MenuLayout layout;
        Font font = menuFont();
        float labels = 0.0f, shortcuts = 0.0f, ownerDrawn = 0.0f;
        float y = kPadding;
        for (MenuItem* item : parentItem.children()) {
            MenuRow row;
            row.item = item;
            row.top = y;
            row.height = kItemHeight;
            if (item->isSeparator()) {
                row.height = kSeparatorHeight;
            } else if (item->isOwnerDrawn()) {
                // As Windows' fallback does: the label's size, which the item's onMeasure may change.
                Size size(font.measureText(stripMnemonics(item->text())).width + 24.0f, kItemHeight);
                item->onMeasure.syncCall(*item, size);
                row.height = std::max(1.0f, std::round(size.height));
                ownerDrawn = std::max(ownerDrawn, size.width);
            } else {
                labels = std::max(labels, font.measureText(stripMnemonics(item->text())).width);
                if (!item->shortcutText().empty()) {
                    shortcuts = std::max(shortcuts, font.measureText(item->shortcutText()).width);
                }
            }
            layout.rows.push_back(row);
            y += row.height;
        }
        float width = kTextLeft + labels + (shortcuts > 0.0f ? kShortcutGap + shortcuts : 0.0f) + kArrowColumn;
        width = std::ceil(std::max({width, ownerDrawn + 2.0f * kInset, kMinWidth}));
        layout.size = Size(width, y + kPadding);
        layout.shortcutRight = width - kArrowColumn;
        return layout;
    }

    MenuItem* runMenuPopup(NativeWindowHandle owner, MenuItem& parentItem, const Point& screenPoint) {
        if (openSession != nullptr || owner == nullptr || !parentItem.hasChildren()) {
            return nullptr;   // one menu at a time, as Windows' TrackPopupMenu allows
        }
        MenuSession session;
        openSession = &session;
        session.root = std::make_unique<MenuLevel>(session, parentItem, nullptr);
        if (session.root->open(owner, screenPoint, Rect())) {
            session.publish();
            RunLoop::current().runModal(nullptr, owner, [&session]() { return session.done; });
        }
        MenuItem* chosen = session.chosen;
        session.done = true;
        session.root.reset();
        openSession = nullptr;
        session.publish();
        return chosen;
    }

    bool openMenuItems(std::vector<OpenMenuItem>& items) {
        std::lock_guard<std::mutex> lock(snapshotMutex);
        items = snapshot;
        return snapshotOpen;
    }

    void refreshOpenMenus() {
        if (openSession != nullptr && openSession->root != nullptr) {
            openSession->root->refresh();
        }
    }

}
