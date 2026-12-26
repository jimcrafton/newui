// The Linux half of UIColorManager: the Fluent palette (light and dark), as the Fluent look Linux draws with expects
// (docs/linux-wayland-port-plan.md 7.10), with the desktop's light/dark choice and accent colour from the settings
// portal. A desktop that reports neither: light, with the default Fluent blue. GNOME's double-click time, caret blink and
// text scaling come with them (appearance_linux.h).
#include "newui/uicolormanager.h"
#include "../uicolormanager_platform.h"
#include "appearance_linux.h"
#include "portal_linux.h"
#include "newui/application.h"
#include "newui/fontmanager.h"
#include "newui/themedata.h"

#include <algorithm>
#include <atomic>
#include <cmath>
#include <mutex>

namespace newui {

    namespace detail {

        namespace {

            // What the portal last reported. Read from any thread, as the colours are.
            std::atomic<bool> systemDark{ false };
            std::atomic<std::uint32_t> systemAccent{ 0 };   // 0: none; else 0xFF000000 | RGB
            std::atomic<std::int32_t> doubleClickMs{ 0 };   // 0: not reported
            std::atomic<bool> caretBlinks{ true };
            std::atomic<std::int32_t> caretBlinkTimeMs{ 0 };   // a whole cycle; 0: not reported
            std::atomic<double> textScaling{ 1.0 };
            std::once_flag firstRead;

            // The first colour an application asks for may come before its run loop (building its window): the portal is
            // asked then and there. One that doesn't answer in time is heard later, through followSystemAppearance().
            void ensureRead() {
                std::call_once(firstRead, [] {
                    constexpr int kTimeoutMs = 500;
                    PortalAppearance now;
                    if (readPortalAppearance(now, kTimeoutMs)) {
                        adoptAppearance(now);
                    }
                });
            }

        }

        std::optional<bool> systemDarkMode() {
            ensureRead();
            return systemDark.load();
        }

        AppearanceChange adoptAppearance(const PortalAppearance& reported) {
            AppearanceChange change;
            if (reported.colorScheme.has_value()) {
                const bool dark = *reported.colorScheme == 1;
                change.mode = systemDark.exchange(dark) != dark;
            }
            if (reported.accent.has_value()) {
                const auto inRange = [](double v) { return v >= 0.0 && v <= 1.0; };
                const auto channel = [](double v) { return std::uint32_t(std::lround(v * 255.0)); };
                const PortalAppearance::Rgb& c = *reported.accent;
                const std::uint32_t accent = inRange(c.r) && inRange(c.g) && inRange(c.b)
                    ? 0xFF000000u | (channel(c.r) << 16) | (channel(c.g) << 8) | channel(c.b) : 0u;
                change.accent = systemAccent.exchange(accent) != accent;
            }
            if (reported.doubleClickMs.has_value()) {
                doubleClickMs = std::max(*reported.doubleClickMs, 0);
            }
            if (reported.caretBlink.has_value()) {
                caretBlinks = *reported.caretBlink;
            }
            if (reported.caretBlinkTimeMs.has_value()) {
                caretBlinkTimeMs = std::max(*reported.caretBlinkTimeMs, 0);
            }
            if (reported.textScaling.has_value()) {
                const double factor = *reported.textScaling > 0.0 ? *reported.textScaling : 1.0;
                change.textScaling = textScaling.exchange(factor) != factor;
            }
            return change;
        }

        unsigned desktopDoubleClickMs() {
            ensureRead();
            const std::int32_t ms = doubleClickMs.load();
            return ms > 0 ? unsigned(ms) : 500u;
        }

        unsigned desktopCaretBlinkMs() {
            ensureRead();
            if (!caretBlinks.load()) {
                return 0;
            }
            const std::int32_t cycle = caretBlinkTimeMs.load();
            return cycle > 0 ? std::max(unsigned(cycle) / 2u, 1u) : 530u;
        }

        double desktopTextScaling() {
            ensureRead();
            return textScaling.load();
        }

        // Windows' order: the theme data of the new mode, everything redrawn, then the application told.
        void appearanceReported(const PortalAppearance& reported) {
            const AppearanceChange change = adoptAppearance(reported);
            if (change.textScaling) {
                FontManager::refreshSystemUiFont();   // tells onUiFontChanged when the UI font's size changed
            }
            if (!change.mode && !change.accent) {
                return;
            }
            if (change.mode) {
                ThemeData::instance().reloadForCurrentMode();
            }
            UIColorManager::instance().notifyThemeChanged();
            Application& application = Application::instance();
            if (change.mode) {
                application.onThemeChanged(application);
            }
            if (change.accent) {
                application.onColorizationColorChanged(application, platformColorFor(UIColorRole::HighlightBackground), true);
            }
        }

        void followSystemAppearance() {
            static bool following = false;
            if (!following) {
                ensureRead();
                following = watchPortalAppearance(&appearanceReported);
            }
        }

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
            // light mode and its lighter shade in dark mode, and text on it is white or black to match. The user's own
            // accent is used as it is in both, as on Windows.
            ensureRead();
            const std::uint32_t chosen = systemAccent.load();
            const Color accent = chosen != 0 ? Color(chosen & 0xFFFFFFu, false) : pick(0x005FB8u, 0x60CDFFu);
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

    // There is no native window chrome to switch: newui draws its decorations from these colours, again on each change.
    void enableProcessDarkModeSupport() {}
    void enableDarkModeForWindow(NativeWindowHandle) {}
    void refreshNativeMenuDarkModePolicy() {}

}
