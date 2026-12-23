#pragma once
// The desktop's light/dark choice and accent colour, and GNOME's double-click time, caret blink and text scaling
// (uicolormanager_linux.cpp), from the settings portal (portal_linux.h). Internal: not installed with the public
// headers.

namespace newui {

    namespace detail {

        struct PortalAppearance;

        // Follows the desktop's settings from now on, on the calling thread's run loop: a change reloads the theme data,
        // redraws everything and tells the application, as Windows' messages do. Called at startup; later calls do
        // nothing.
        void followSystemAppearance();

        // Takes on what the portal reported; whether that changed the mode, the accent or the text scaling. Without
        // telling anybody. A value out of range (a double-click time or blink time of 0 or less, a scaling factor of 0
        // or less) means the default again.
        struct AppearanceChange {
            bool mode = false;
            bool accent = false;
            bool textScaling = false;
        };
        AppearanceChange adoptAppearance(const PortalAppearance& reported);

        // The same, and then tells everybody what changed (text scaling: FontManager::refreshSystemUiFont()).
        void appearanceReported(const PortalAppearance& reported);

        // What the desktop says, or the defaults where it says nothing (another desktop, or no portal).
        unsigned desktopDoubleClickMs();     // 500 by default, as Windows'
        unsigned desktopCaretBlinkMs();      // each half of the blink; 0: the caret doesn't blink. 530 by default
        double desktopTextScaling();         // 1 by default

    }

}
