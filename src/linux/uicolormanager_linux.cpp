// The Linux half of UIColorManager: the Fluent palette (light and dark), as the Fluent look Linux draws with expects
// (docs/linux-wayland-port-plan.md 7.10).
// TODO(linuxport): the system's light/dark choice and accent colour from the settings portal
// (org.freedesktop.appearance color-scheme / accent-color, Phase 2a). Until then: light, with the default Fluent blue.
#include "newui/uicolormanager.h"
#include "../uicolormanager_platform.h"
#include "newui/themedata.h"

namespace newui {

    namespace detail {

        bool systemIsDarkMode() { return false; }

        void darkModeChanged() {
            // As on Windows: what loads its palette from the mode (Themes/dark.theme or light.theme) follows at once.
            ThemeData::instance().reloadForCurrentMode();
        }

        Color platformColorFor(UIColorRole role) {
            const bool dark = UIColorManager::isDarkMode();
            const auto pick = [dark](std::uint32_t lightRgb, std::uint32_t darkRgb) {
                return Color(dark ? darkRgb : lightRgb, false);
            };

            // A loaded theme file wins, as on Windows; the accent pair isn't in theme files (it's the user's choice).
            if (role != UIColorRole::HighlightBackground && role != UIColorRole::HighlightText) {
                Color themed;
                if (ThemeData::instance().tryColorFor(role, themed)) {
                    return themed;
                }
            }

            // Windows 11's Fluent values for the default blue accent (#0078D4): the accent fill is its darker shade in
            // light mode and its lighter shade in dark mode, and text on it is white or black to match.
            const Color accent = pick(0x005FB8u, 0x60CDFFu);
            switch (role) {
                case UIColorRole::WindowBackground:    return pick(0xF3F3F3u, 0x202020u);
                case UIColorRole::WindowText:          return pick(0x1B1B1Bu, 0xFFFFFFu);
                case UIColorRole::ControlBackground:   return pick(0xFFFFFFu, 0x2D2D2Du);
                case UIColorRole::ControlText:         return pick(0x1B1B1Bu, 0xFFFFFFu);
                case UIColorRole::ControlBorder:       return pick(0xD1D1D1u, 0x454545u);
                case UIColorRole::DisabledText:        return pick(0xA0A0A0u, 0x787878u);
                case UIColorRole::HighlightBackground: return accent;
                case UIColorRole::HighlightText:
                    return accent.luminosity() < 0.5f ? Color(0xFFFFFFu, false) : Color(0x000000u, false);
                case UIColorRole::LinkText:            return pick(0x003E92u, 0x99EBFFu);
                case UIColorRole::LinkHoverText:       return pick(0x005FB8u, 0x60CDFFu);
                default:                               break;
            }
            return pick(0x1B1B1Bu, 0xFFFFFFu);
        }

    }  // namespace detail

    // There is no native window chrome to switch yet (Phase 1 draws its own decorations from these colours).
    void enableProcessDarkModeSupport() {}
    void enableDarkModeForWindow(NativeWindowHandle) {}
    void refreshNativeMenuDarkModePolicy() {}

}
