// The Wayland half of Dialog (docs/linux-wayland-port-plan.md 7.14): a toplevel of its own (window_wayland.cpp) marked
// as a dialog (xdg_dialog_v1, where the compositor has it). Shown modally, it belongs to its owner's window
// (xdg_toplevel.set_parent) and is modal (xdg_dialog_v1.set_modal) while RunLoop::runModal() runs, which shows it and
// makes the owner's window refuse input (WaylandConnection::beginModal()). Shown with show(), or modally without an
// owner, it is a toplevel of its own, put up at once. The result/closed state, show/showModal flow and close() are
// src/dialogs.cpp.
//
// The compositor places toplevels (plan 7.11): DialogPosition and the dialog's bounds' position are not used; GNOME
// centres a dialog on its parent. Closing takes down only the window; the views stay until the Dialog is freed.
//
// The message box is one newui draws (common/messagebox.h). TODO(linuxport): the portal file chooser is the next step of
// Phase 2a; until then the pickers report "cancelled", as on headless Linux.
#include "wayland.h"
#include "newui/application.h"
#include "newui/dialogs.h"
#include "../../dialogs_platform.h"
#include "../../common/messagebox.h"

namespace newui {

    // A box newui draws (common/messagebox.h), shown modally over owner. DialogPosition is not used: the compositor
    // places it (GNOME centres it on owner).
    DialogResult Dialog::showMessageBox(NativeWindowHandle owner, const std::string& text, const std::string& title,
                                        MessageBoxButtons buttons, MessageBoxIcon icon, DialogPosition) {
        if (detail::WaylandConnection::get() == nullptr) {
            return DialogResult::None;
        }
        Dialog dialog;
        const Size client = detail::buildMessageBox(dialog, text, title, buttons, icon);
        // The window is the content's size plus the decorations, at the scale it opens at (its owner's).
        detail::WaylandWindow* ownerWindow = detail::windowOf(owner);
        const float scale = ownerWindow != nullptr ? ownerWindow->toplevel()->scale() : 1.0f;
        const Size extra = detail::WaylandWindow::decorationExtent(scale);
        dialog.setBounds(Rect(0.0f, 0.0f, client.width + extra.width, client.height + extra.height));
        detail::messageBoxShown(dialog.rootView());
        return detail::messageBoxResult(buttons, dialog.showModal(owner));
    }

    bool Dialog::showOpenFile(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::showOpenFileMulti(NativeWindowHandle, const FileDialogOptions&, std::vector<std::string>&) { return false; }

    bool Dialog::showSaveFile(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::showBrowseForFolder(NativeWindowHandle, const FileDialogOptions&, std::string&) { return false; }

    bool Dialog::initialize() {
        if (detail::WaylandConnection::get() == nullptr) {
            return false;
        }
        // The owner may be given as a view (showModal(View*)), or be a popup's: its toplevel owns the dialog.
        detail::WaylandWindow* owner = detail::windowOf(modalOwner_);
        if (owner != nullptr) {
            owner = owner->toplevel();
        }

        auto* window = new detail::WaylandWindow(*this);
        window->setDialog();
        window->prepare(title_, Application::instance().getName(), bounds_.size(), owner);
        frameHandle_ = window;
        if (!frameCreated()) {
            frameHandle_ = nullptr;
            delete window;
            return false;
        }
        updateViewBounds();
        // Owned: runModal() puts it up, modal. Otherwise there is no modal loop to do it.
        if (owner == nullptr) {
            if (!window->showToplevel()) {
                window->destroy();
                return false;
            }
            window->start();
        }
        return true;
    }

    // Nothing delivers native messages on Wayland.
    bool Dialog::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
