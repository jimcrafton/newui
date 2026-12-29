// The Windows half of the menus: the native HMENU popup (ContextMenu::show() and friends), owner-draw measure/draw dispatch, the GDI
// fallback measurement, and the uxtheme-backed menu bar styles. The MenuItem tree, MenuBar and command dispatch are src/menus.cpp.
#include "newui/menus.h"
#include "newui/utils.h"
#include "newui/win32/menus_win32.h"
#include "newui/application.h"
#include "newui/rootview.h"
#include "newui/frame.h"
#include "newui/viewstyle.h"
#include "newui/win32/themedstyles.h"
#include "newui/layout.h"
#include "newui/fontmanager.h"
#include "newui/font.h"
#include "newui/uicolormanager.h"
#include "newui/graphics.h"
#include "newui/win32/nativehandles.h"

#include <algorithm>

#include <blend2d/blend2d.h>

#include <utility>

#include "../menus_platform.h"

// Measurement fallback for an ownerDrawn MenuItem (inside a ContextMenu
// dropdown) that never wired an onMeasure handler - so ownerDrawn="true,
// onDraw=X" alone still gets a clickable/visible item instead of
// collapsing to nothing. Measured against the real menu font
// (NONCLIENTMETRICS's lfMenuFont) rather than whatever's currently
// selected into a stock DC, so the fallback size is at least in the right
// ballpark for a native-looking menu.
namespace {

newui::Size defaultMenuItemMeasure(const newui::MenuItem& item) {
    std::string label = item.shortcutText().empty()
        ? item.text()
        : item.text() + "    " + item.shortcutText();
    if (label.empty()) {
        label = " ";
    }

    HDC hdc = ::GetDC(nullptr);

    NONCLIENTMETRICSW ncm = {};
    ncm.cbSize = sizeof(ncm);
    HFONT font = nullptr;
    if (::SystemParametersInfoW(SPI_GETNONCLIENTMETRICS, sizeof(ncm), &ncm, 0)) {
        font = ::CreateFontIndirectW(&ncm.lfMenuFont);
    }
    HGDIOBJ oldFont = (font != nullptr) ? ::SelectObject(hdc, font) : nullptr;

    SIZE extent = {};
    const std::wstring wideLabel = newui::utf8ToWide(label);
    ::GetTextExtentPoint32W(hdc, wideLabel.c_str(), static_cast<int>(wideLabel.size()), &extent);

    if (font != nullptr) {
        ::SelectObject(hdc, oldFont);
        ::DeleteObject(font);
    }
    ::ReleaseDC(nullptr, hdc);

    return newui::Size(float(extent.cx) + 24.0f, float(extent.cy) + 8.0f);
}

}  // namespace

namespace newui {

// --- ContextMenu -----------------------------------------------------

ContextMenu::~ContextMenu() {
    if (hmenu_ != nullptr) {
        ::DestroyMenu(win32::toHMENU(hmenu_));
    }
}

void ContextMenu::buildMenuLevel(NativeMenuHandle hmenu, MenuItem& parentItem) {
    int position = 0;
    for (MenuItem* childPtr : parentItem.children_) {
        MenuItem& item = *childPtr;
        item.ownerMenu_ = hmenu;
        item.onBeforeShow.syncCall(item);

        // An item wired to an Action (setAction()) re-derives its
        // enabled state fresh every time the menu opens - this is
        // exactly what Action::update()/onActionUpdated is for ("so a
        // listener can reconsider whether this Action currently makes
        // sense", action.h) - so a caller never has to remember to
        // call state.setEnabled() itself on every focus/content
        // change; this one call, right before the native item is
        // built below, is the only place that needs to.
        if (item.action() != nullptr) {
            item.action()->update();
            item.state().setEnabled(item.action()->enabled());
        }

        MENUITEMINFOW mii = {};
        mii.cbSize = sizeof(mii);
        mii.fMask = MIIM_FTYPE | MIIM_STATE;
        mii.fState = (item.state().isEnabled() ? MFS_ENABLED : MFS_DISABLED)
            | (item.isChecked() ? MFS_CHECKED : MFS_UNCHECKED);

        std::wstring label;  // must outlive the InsertMenuItemW() call below

        if (item.isSeparator()) {
            mii.fType = MFT_SEPARATOR;
        } else {
            mii.fType = (item.isOwnerDrawn() ? MFT_OWNERDRAW : MFT_STRING)
                | (item.radioGroup() >= 0 ? MFT_RADIOCHECK : 0);

            if (item.isOwnerDrawn()) {
                mii.fMask |= MIIM_DATA;
                mii.dwItemData = reinterpret_cast<ULONG_PTR>(&item);
            } else {
                label = utf8ToWide(item.shortcutText().empty() ? item.text() : item.text() + "\t" + item.shortcutText());
                mii.fMask |= MIIM_STRING;
                mii.dwTypeData = label.data();
                mii.cch = static_cast<UINT>(label.size());

                if (item.bitmap() != nullptr) {
                    mii.fMask |= MIIM_BITMAP;
                    mii.hbmpItem = win32::toHBITMAP(item.bitmap());
                }
            }

            if (item.hasChildren()) {
                mii.fMask |= MIIM_SUBMENU;
                mii.hSubMenu = ::CreatePopupMenu();
            } else {
                item.commandId_ = nextCommandId_++;
                commandMap_[item.commandId_] = &item;
                mii.fMask |= MIIM_ID;
                mii.wID = item.commandId_;
            }
        }

        ::InsertMenuItemW(win32::toHMENU(hmenu), static_cast<UINT>(position), TRUE, &mii);

        if (!item.isSeparator() && item.hasChildren()) {
            buildMenuLevel(win32::toNativeMenu(mii.hSubMenu), item);
        }

        ++position;
    }
}

void ContextMenu::buildNativeMenu(MenuItem& parentItem) {
    if (hmenu_ != nullptr) {
        ::DestroyMenu(win32::toHMENU(hmenu_));
        hmenu_ = nullptr;
    }
    commandMap_.clear();
    nextCommandId_ = 1000;

    parentItem.onBeforeShow.syncCall(parentItem);
    hmenu_ = win32::toNativeMenu(::CreatePopupMenu());
    buildMenuLevel(hmenu_, parentItem);
}

bool ContextMenu::show(NativeWindowHandle ownerNative, MenuItem& parentItem, int screenX, int screenY) {
    HWND owner = newui::win32::toHWND(ownerNative);
    buildNativeMenu(parentItem);

    // Opts owner into real native dark chrome (uicolormanager.h) right
    // before showing the popup - TrackPopupMenuEx() below reads dark-mode
    // eligibility off its owner window, not off hmenu_ itself, and this
    // is cheap/idempotent enough to just redo on every show() rather than
    // caching whether some particular owner has already been opted in.
    enableDarkModeForWindow(newui::win32::toNativeHandle(owner));

    ::SetForegroundWindow(owner);
    if (firstHighlighted_) {
        // The menu's own loop reads it first: Down highlights the first item.
        ::PostMessageW(owner, WM_KEYDOWN, VK_DOWN, 0);
    }
    UINT id = UINT(::TrackPopupMenuEx(win32::toHMENU(hmenu_), TPM_RETURNCMD | TPM_LEFTALIGN | TPM_TOPALIGN,
        screenX, screenY, owner, nullptr));
    // Documented MSDN workaround: without this, the popup can reappear on
    // the user's very next click into owner.
    ::PostMessageW(owner, WM_NULL, 0, 0);

    onClosed(*this);
    bool clicked = (id != 0) && dispatchCommand(id);

    ::DestroyMenu(win32::toHMENU(hmenu_));
    hmenu_ = nullptr;

    return clicked;
}

bool DispatchMenuMeasureItem(MEASUREITEMSTRUCT& mis) {
    if (mis.CtlType != ODT_MENU) {
        return false;
    }
    MenuItem* item = reinterpret_cast<MenuItem*>(mis.itemData);
    if (item == nullptr) {
        return false;
    }

    Size size = defaultMenuItemMeasure(*item);
    item->onMeasure.syncCall(*item, size);

    mis.itemWidth = static_cast<UINT>(size.width);
    mis.itemHeight = static_cast<UINT>(size.height);
    return true;
}

bool DispatchMenuDrawItem(const DRAWITEMSTRUCT& dis) {
    if (dis.CtlType != ODT_MENU) {
        return false;
    }
    MenuItem* item = reinterpret_cast<MenuItem*>(dis.itemData);
    if (item == nullptr) {
        return false;
    }

    int width = int(dis.rcItem.right - dis.rcItem.left);
    int height = int(dis.rcItem.bottom - dis.rcItem.top);
    if (width <= 0 || height <= 0) {
        return true;
    }

    // The "trap" itself: build a private, blank Image (graphics.h) sized
    // to the real item rect, hand the handler a BLContext over it (so it
    // draws with Blend2D, never touching an HDC), then blit the result
    // onto dis.hDC via the Image's own memDC() - the exact
    // Image+BLContext+BitBlt pattern this class's own doc comment already
    // described as the "Blend2D-quality" option, now done once here
    // instead of duplicated by every onDraw handler.
    gfx::Image itemImage(width, height);
    if (!itemImage.isValid()) {
        return true;  // couldn't allocate a DIB-backed buffer - draw nothing rather than crash
    }


    item->state().setDisabled((dis.itemState & ODS_DISABLED) == ODS_DISABLED);
    item->state().setInactive((dis.itemState & ODS_INACTIVE) == ODS_INACTIVE);
    item->state().setGreyedOut((dis.itemState & ODS_GRAYED) == ODS_GRAYED);
    item->state().setFocused((dis.itemState & ODS_FOCUS) == ODS_FOCUS);
    item->state().setHighlighted((dis.itemState & ODS_HOTLIGHT) == ODS_HOTLIGHT);
    //item->state.setSelected((dis.itemState & ODS_SELECTED) == ODS_SELECTED);


    BLContext ctx(itemImage.blImage());
    item->onDraw.syncCall(*item, ctx, Rect(0.0f, 0.0f, float(width), float(height)));
    ctx.end();

    ::BitBlt(dis.hDC, dis.rcItem.left, dis.rcItem.top, width, height, newui::win32::toHDC(itemImage.memDC()), 0, 0, SRCCOPY);
    return true;
}

namespace detail {

    bool menuBarIsNative() { return false; }
    void menuBarChanged(MenuBar&) {}

std::unique_ptr<ViewStyle> createMenuBarBackgroundStyle() {
    return std::make_unique<ThemedMenuBarBackgroundStyle>();
}

std::unique_ptr<ViewStyle> createMenuBarItemStyle() {
    return std::make_unique<ThemedMenuBarItemStyle>();
}

void checkNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool checked) {
    ::CheckMenuItem(win32::toHMENU(menu), commandId, MF_BYCOMMAND | (checked ? MF_CHECKED : MF_UNCHECKED));
}

void enableNativeMenuItem(NativeMenuHandle menu, std::uint32_t commandId, bool enabled) {
    ::EnableMenuItem(win32::toHMENU(menu), commandId, MF_BYCOMMAND | (enabled ? MF_ENABLED : MF_GRAYED));
}

}  // namespace detail

}  // namespace newui
