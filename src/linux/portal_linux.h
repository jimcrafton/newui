#pragma once
// The XDG desktop portals (docs/linux-wayland-port-plan.md 7.14), over D-Bus with sd-bus: for now the file chooser
// (org.freedesktop.portal.FileChooser), which shows the desktop's own Open/Save dialog in another process (GNOME's,
// KDE's, or GTK's) and answers with the files chosen. Built without sd-bus (NEWUI_HAS_SDBUS 0), every request reports
// "no portal". Internal: not installed with the public headers.
#include <string>
#include <utility>
#include <vector>

#include "newui/dialogs.h"
#include "newui/platform.h"

namespace newui {

    namespace detail {

        struct PortalFileRequest {
            enum class Kind { Open, Save, Folder };
            Kind kind = Kind::Open;
            bool multiple = false;          // Open: more than one file
            FileDialogOptions options;
            // The window the dialog belongs to, as the portal names it ("wayland:<xdg-foreign handle>"); empty: none.
            std::string parentWindow;
        };

        enum class PortalOutcome {
            Chosen,       // paths holds what was chosen
            Cancelled,    // the user cancelled (or the portal ended the request)
            Unavailable,  // no session bus, no portal, or the request failed
        };

        // Shows the portal's file chooser and waits for the answer. While it waits the run loop keeps running (if one
        // is), through RunLoop::runModal() with owner; making owner refuse input meanwhile is the caller's (Wayland:
        // dialogs_wayland.cpp). A quit request ends the wait (the portal's dialog is closed) as Cancelled.
        PortalOutcome runPortalFileChooser(const PortalFileRequest& request, NativeWindowHandle owner,
                                           std::vector<std::string>& paths);

        // The pieces, for the tests.

        // A file: URI's path, percent-decoded ("file:///home/a%20b" -> "/home/a b"); empty for any other URI.
        std::string pathFromFileUri(const std::string& uri);

        // A FileDialogFilter as the portal's (name, [glob, ...]): pattern "*.txt;*.md" -> ["*.txt", "*.md"].
        std::vector<std::pair<std::string, std::vector<std::string>>> portalFilters(const std::vector<FileDialogFilter>& filters);

        // A saved path given defaultExtension (no dot) when its file name has none, as the Windows dialog does.
        std::string withDefaultExtension(const std::string& path, const std::string& extension);

        // The portal's request path for a sender's unique bus name and a token
        // (":1.42", "t" -> "/org/freedesktop/portal/desktop/request/1_42/t").
        std::string portalRequestPath(const std::string& uniqueName, const std::string& token);

    }

}
