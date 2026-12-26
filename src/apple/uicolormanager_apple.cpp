// The Apple half of UIColorManager: the macOS system palette, light and dark.
// TODO(macport): the system accent color (Phase 3). The Mac's systemDarkMode() is in src/macos/appearance_macos.mm.
#include "newui/uicolormanager.h"
#include "../uicolormanager_platform.h"
#include "newui/themedata.h"

#include <TargetConditionals.h>

namespace newui {

    namespace detail {

#if TARGET_OS_IPHONE
        std::optional<bool> systemDarkMode() { return std::nullopt; }  // TODO(macport): UITraitCollection
#endif

        void darkModeChanged() {
            // As on Windows: what loads its palette from the mode (Themes/dark.theme or light.theme) follows at once.
            ThemeData::instance().reloadForCurrentMode();
        }

        Color platformColorFor(UIColorRole role) {
            const bool dark = UIColorManager::isDarkMode();
            const auto pick = [dark](std::uint32_t lightRgb, std::uint32_t darkRgb) {
                return Color(dark ? darkRgb : lightRgb, false);
            };
            switch (role) {
                // The macOS system palette (Sonoma/Sequoia values; the accent is systemBlue, which is what the
                // "Multicolor" accent resolves to). TODO(macport): read these from NSColor / the user's accent colour.
                case UIColorRole::WindowBackground:    return pick(0xECECECu, 0x282828u);   // windowBackgroundColor
                case UIColorRole::WindowText:          return pick(0x262626u, 0xE5E5E5u);   // labelColor
                case UIColorRole::ControlBackground:   return pick(0xFFFFFFu, 0x1E1E1Eu);   // textBackgroundColor
                case UIColorRole::ControlText:         return pick(0x262626u, 0xE5E5E5u);
                case UIColorRole::ControlBorder:       return pick(0xC9C9C9u, 0x4E4E4Eu);   // a text field's hairline
                case UIColorRole::DisabledText:        return pick(0xA3A3A3u, 0x6B6B6Bu);   // disabledControlTextColor
                case UIColorRole::HighlightBackground: return pick(0x007AFFu, 0x0A84FFu);   // controlAccentColor
                case UIColorRole::HighlightText:       return Color(0xFFFFFFu, false);
                case UIColorRole::LinkText:            return pick(0x0068DAu, 0x419CFFu);   // linkColor
                case UIColorRole::LinkHoverText:       return pick(0x0A84FFu, 0x6CB2FFu);
            }
            return pick(0x1B1B1Bu, 0xE4E4E4u);
        }

    }  // namespace detail

    // Native window chrome follows the system appearance by itself here.
    void enableProcessDarkModeSupport() {}
    void enableDarkModeForWindow(NativeWindowHandle) {}
    void refreshNativeMenuDarkModePolicy() {}

}
