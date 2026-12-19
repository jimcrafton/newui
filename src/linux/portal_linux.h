#pragma once
// The XDG desktop portals (docs/linux-wayland-port-plan.md 7.10, 7.14), over D-Bus with sd-bus: the file chooser
// (org.freedesktop.portal.FileChooser), which shows the desktop's own Open/Save dialog in another process (GNOME's,
// KDE's, or GTK's) and answers with the files chosen; and the desktop's settings (org.freedesktop.portal.Settings):
// light/dark, accent colour, and GNOME's double-click time, caret blink and text scaling. Built without sd-bus (NEWUI_HAS_SDBUS 0), every request reports "no portal".
// Internal: not installed with the public headers.
#include <cstdint>
#include <functional>
#include <optional>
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

        // The desktop's settings, as the settings portal reports them: its look (org.freedesktop.appearance) and the
        // GNOME keys GTK reads through it too (org.gnome.desktop.interface, org.gnome.desktop.peripherals.mouse; other
        // desktops' portals don't have these). What isn't set wasn't reported: this desktop doesn't have it, or (from
        // watchPortalAppearance()) it didn't change.
        struct PortalAppearance {
            struct Rgb {
                double r = 0, g = 0, b = 0;   // 0 to 1; anything outside means the user has no accent colour
            };
            std::optional<std::uint32_t> colorScheme;   // 0 no preference, 1 dark, 2 light
            std::optional<Rgb> accent;
            std::optional<std::int32_t> doubleClickMs;      // mouse double-click: the longest gap, ms
            std::optional<bool> caretBlink;                 // interface cursor-blink
            std::optional<std::int32_t> caretBlinkTimeMs;   // interface cursor-blink-time: one whole on-and-off cycle, ms
            std::optional<double> textScaling;              // interface text-scaling-factor (1 = none)
        };

        // Asks the portal and waits at most timeoutMs for it, on a connection of its own: from any thread, with or
        // without a run loop. False if nothing answered in time.
        bool readPortalAppearance(PortalAppearance& out, int timeoutMs);

        // Calls reported on the calling thread's run loop with what the portal says now (once it answers) and with each
        // change from then on. False without a session bus.
        bool watchPortalAppearance(std::function<void(const PortalAppearance&)> reported);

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
