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
// The message box is one newui draws (common/messagebox.h); the file pickers are the desktop's own, through the portal
// (portal_linux.h), or where there is no portal (or NEWUI_FILE_DIALOG=newui) one newui draws (common/filedialog.h).
#include "wayland.h"
#include "newui/application.h"
#include "newui/dialogs.h"
#include "../../dialogs_platform.h"
#include "../../common/filedialog.h"
#include "../../common/messagebox.h"
#include "../portal_linux.h"

#include <cstdlib>
#include <string>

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

    namespace {

        // A file dialog newui draws (common/filedialog.h), modal over owner. False when cancelled.
        bool chooseWithOwnDialog(detail::PortalFileRequest::Kind kind, bool multiple, NativeWindowHandle owner,
                                 const FileDialogOptions& options, std::vector<std::string>& paths) {
            const detail::FileDialogKind dialogKind = kind == detail::PortalFileRequest::Kind::Save ? detail::FileDialogKind::Save
                : kind == detail::PortalFileRequest::Kind::Folder ? detail::FileDialogKind::Folder : detail::FileDialogKind::Open;
            Dialog dialog;
            std::vector<std::string> chosen;
            const Size client = detail::buildFileDialog(dialog, dialogKind, multiple, options, chosen);
            detail::WaylandWindow* ownerWindow = detail::windowOf(owner);
            const float scale = ownerWindow != nullptr ? ownerWindow->toplevel()->scale() : 1.0f;
            const Size extra = detail::WaylandWindow::decorationExtent(scale);
            dialog.setBounds(Rect(0.0f, 0.0f, client.width + extra.width, client.height + extra.height));
            detail::messageBoxShown(dialog.rootView());   // GUI automation exposes it, as a message box
            if (dialog.showModal(owner) != DialogResult::Ok || chosen.empty()) {
                return false;
            }
            paths = std::move(chosen);
            return true;
        }

        bool ownDialogWanted() {
            const char* setting = std::getenv("NEWUI_FILE_DIALOG");
            return setting != nullptr && std::string(setting) == "newui";
        }

        // The desktop's file chooser through the portal (portal_linux.h), belonging to owner's window where the
        // compositor can say so (xdg-foreign); with no portal to ask (or NEWUI_FILE_DIALOG=newui), one newui draws.
        // False when cancelled.
        bool chooseFiles(detail::PortalFileRequest::Kind kind, bool multiple, NativeWindowHandle owner,
                         const FileDialogOptions& options, std::vector<std::string>& paths) {
            if (detail::WaylandConnection::get() == nullptr) {
                return false;
            }
            if (ownDialogWanted()) {
                return chooseWithOwnDialog(kind, multiple, owner, options, paths);
            }
            detail::PortalFileRequest request;
            request.kind = kind;
            request.multiple = multiple;
            request.options = options;
            detail::WaylandWindow* window = detail::windowOf(owner);
            if (window != nullptr) {
                window = window->toplevel();
                const std::string handle = window->exportedHandle();
                if (!handle.empty()) {
                    request.parentWindow = "wayland:" + handle;
                }
                // The chooser is another program's window: owner refuses input until it answers, as under our own
                // modal dialogs (runModal() only does that for a window of ours).
                window->disable();
            }
            std::vector<std::string> chosen;
            const detail::PortalOutcome outcome = detail::runPortalFileChooser(request, owner, chosen);
            // Still there: it refused its close button meanwhile, and the app was waiting here.
            if (window != nullptr) {
                window->enable();
            }
            if (outcome == detail::PortalOutcome::Unavailable) {
                return chooseWithOwnDialog(kind, multiple, owner, options, paths);
            }
            if (outcome != detail::PortalOutcome::Chosen) {
                return false;
            }
            paths = std::move(chosen);
            return true;
        }

    }

    bool Dialog::nativeOpenFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
        std::vector<std::string> paths;
        if (!chooseFiles(detail::PortalFileRequest::Kind::Open, false, owner, options, paths)) {
            return false;
        }
        outPath = paths.front();
        return true;
    }

    bool Dialog::nativeOpenFileMulti(NativeWindowHandle owner, const FileDialogOptions& options, std::vector<std::string>& outPaths) {
        return chooseFiles(detail::PortalFileRequest::Kind::Open, true, owner, options, outPaths);
    }

    // The extension is added as the Windows dialog adds it: when the name typed has none.
    bool Dialog::nativeSaveFile(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath, std::size_t* outFilter) {
        std::vector<std::string> paths;
        if (!chooseFiles(detail::PortalFileRequest::Kind::Save, false, owner, options, paths)) {
            return false;
        }
        outPath = detail::withDefaultExtension(paths.front(), options.defaultExtension);
        if (outFilter != nullptr) {
            *outFilter = options.filter;
        }
        return true;
    }

    bool Dialog::nativeBrowseForFolder(NativeWindowHandle owner, const FileDialogOptions& options, std::string& outPath) {
        std::vector<std::string> paths;
        if (!chooseFiles(detail::PortalFileRequest::Kind::Folder, false, owner, options, paths)) {
            return false;
        }
        outPath = paths.front();
        return true;
    }

    Size Dialog::chromeSize() { return detail::WaylandWindow::decorationExtent(1.0f); }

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
        window->prepare(title_, detail::applicationId(), bounds_.size(), owner);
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
            window->activate();
        }
        return true;
    }

    // Nothing delivers native messages on Wayland.
    bool Dialog::handleMessage(NativeMessage message, NativeWParam wParam, NativeLParam lParam, NativeLResult& outLRESULT) {
        return Frame::handleMessage(message, wParam, lParam, outLRESULT);
    }

}
