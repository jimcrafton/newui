#pragma once
// The desktop's light/dark choice and accent colour (uicolormanager_linux.cpp), from the settings portal
// (portal_linux.h). Internal: not installed with the public headers.

namespace newui {

    namespace detail {

        struct PortalAppearance;

        // Follows the desktop's settings from now on, on the calling thread's run loop: a change reloads the theme data,
        // redraws everything and tells the application, as Windows' messages do. Called at startup; later calls do
        // nothing.
        void followSystemAppearance();

        // Takes on what the portal reported; whether that changed the mode or the accent. Without telling anybody.
        struct AppearanceChange {
            bool mode = false;
            bool accent = false;
        };
        AppearanceChange adoptAppearance(const PortalAppearance& reported);

        // The same, and then tells everybody what changed.
        void appearanceReported(const PortalAppearance& reported);

    }

}
