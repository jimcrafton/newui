// The Apple half of UIColorManager: a fixed light and dark palette.
// TODO(macport): follow NSApp.effectiveAppearance and the system accent color (Phase 3).
#include "newui/uicolormanager.h"
#include "../uicolormanager_platform.h"

namespace newui {

    namespace detail {

        bool systemIsDarkMode() { return false; }

        void darkModeChanged() {}

        Color platformColorFor(UIColorRole role) {
            const bool dark = UIColorManager::isDarkMode();
            const auto pick = [dark](std::uint32_t lightRgb, std::uint32_t darkRgb) {
                return Color(dark ? darkRgb : lightRgb, false);
            };
            switch (role) {
                case UIColorRole::WindowBackground:    return pick(0xFFFFFFu, 0x1E1E1Eu);
                case UIColorRole::WindowText:          return pick(0x1B1B1Bu, 0xE4E4E4u);
                case UIColorRole::ControlBackground:   return pick(0xFFFFFFu, 0x1E1E1Eu);
                case UIColorRole::ControlText:         return pick(0x1B1B1Bu, 0xE4E4E4u);
                case UIColorRole::ControlBorder:       return pick(0xC6C6C6u, 0x4A4A4Au);
                case UIColorRole::DisabledText:        return pick(0x8C8C8Cu, 0x737373u);
                case UIColorRole::HighlightBackground: return pick(0x0067C0u, 0x0A6FCCu);
                case UIColorRole::HighlightText:       return Color(0xFFFFFFu, false);
                case UIColorRole::LinkText:            return pick(0x0066CCu, 0x4DA3FFu);
                case UIColorRole::LinkHoverText:       return pick(0x1A85FFu, 0x80BDFFu);
            }
            return pick(0x1B1B1Bu, 0xE4E4E4u);
        }

    }  // namespace detail

    // Native window chrome follows the system appearance by itself here.
    void enableProcessDarkModeSupport() {}
    void enableDarkModeForWindow(NativeWindowHandle) {}
    void refreshNativeMenuDarkModePolicy() {}

}
