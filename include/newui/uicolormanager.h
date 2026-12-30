#pragma once

#include <newui/newui.h>
#include <newui/color.h>
#include <newui/platform.h>
#include <newui/delegate.h>

#include <optional>

namespace newui {

    // Semantic color roles this toolkit's own app-drawn UI (panel
    // backgrounds/borders, text, selection highlights, ...) can ask for
    // instead of hardcoding a literal color - see
    // UIColorManager::colorFor(). Deliberately separate from SystemColor
    // (color_constants.h)/Color::fromSystemColor(): GetSysColor() values
    // are the legacy Windows 9x/2000-era "color scheme" concept and don't
    // track the modern Light/Dark mode setting at all (confirmed live -
    // toggling it leaves GetSysColor() unchanged) - UIColorManager exists
    // specifically to fill that gap with hand-picked light/dark palettes.
    enum class UIColorRole {
        WindowBackground,
        WindowText,
        ControlBackground,
        ControlText,
        ControlBorder,
        DisabledText,
        HighlightBackground,
        HighlightText,

        // A hyperlink-style Control's (Label::setHotLink(true), controls.h)
        // text color - LinkText at rest, LinkHoverText while hovered.
        // LinkText is the real system hyperlink color (COLOR_HOTLIGHT,
        // queried via GetThemeSysColor() - what Explorer/native dialogs
        // use for a link); LinkHoverText is that same value lightened,
        // since there's no separate system "hover" slot to query -
        // automatically dark-mode-adapted the same way every other role
        // is (see colorFor()'s own comment).
        LinkText,
        LinkHoverText,

        // Roles for an application's own surfaces. The defaults follow the system light/dark mode; a host with a palette of its
        // own overrides them (setColorOverride()) and calls notifyThemeChanged().
        TitleBackground,     // a raised strip on a panel: title bars, header bars
        ContentBackground,   // the area the main content sits in, apart from the panels and bars around it
        MutedText,           // secondary text
        IconColor,           // icons and glyphs at rest
        DimensionColor,      // measurements drawn over content (brackets, size labels)

        // A surface or text that must be impossible to miss: an error (a stopped service, a limit hit) or a warning.
        ErrorBackground,
        ErrorText,           // on ErrorBackground, and as an accent (a border, a line) on ordinary backgrounds
        WarningBackground,
        WarningText,         // on WarningBackground

        // A changed line's background in a diff (ordinary text on it).
        DiffAddedBackground,
        DiffRemovedBackground,
        DiffAddedWordBackground,    // what changed inside such a line
        DiffRemovedWordBackground,
        DiffReindentedBackground,   // only the spaces before it changed
        DiffReindentedText,         // a note about that, on it
        DiffAddedMark,              // a sign or a tick for such a line, on an ordinary background
        DiffRemovedMark,
        DiffReindentedMark,
        DiffFillerHatch,            // slanted lines where the other version has a line and this one doesn't

        // The two sides of a merge conflict: neither takes anything away, so not the diff's red and green.
        MergeMineBackground,
        MergeMineHeadBackground,    // the line that names the side
        MergeMineWordBackground,    // what the other side has otherwise
        MergeMineText,              // on the head line, and a mark on an ordinary background
        MergeTheirsBackground,
        MergeTheirsHeadBackground,
        MergeTheirsWordBackground,
        MergeTheirsText,
        MergeSeparatorBackground,   // the line between them

        // Lines that are told apart by color, on an ordinary background: a graph's branches, a chart's series.
        SeriesColor1,
        SeriesColor2,
        SeriesColor3,
        SeriesColor4,
        SeriesColor5,
        SeriesColor6,
        SeriesColor7,
        SeriesColor8,   // the last one: uicolormanager.cpp counts them by it
    };

    // Tracks Windows' system-wide Light/Dark mode setting and hands back
    // a UIColorRole's color for whichever one is currently active - the
    // "give app-drawn UI a theme-aware palette" half of dark-mode
    // support. See ThemedViewStyle::paint() (viewstyle.cpp) for the other
    // half: approximating a dark look for *native* uxtheme-rendered
    // controls, which have no real dark visual data to switch to in the
    // first place, so a semantic color role can't help them - that part
    // still needs the pixel-level fake.
    //
    // Meyer's singleton, like Bundle - no Win32 registration/uniqueness
    // constraint to guard, unlike Application.
    class UIColorManager {
    public:
        // Meyer's singleton (see the class comment above) with no real
        // per-instance state of its own - isDarkMode()/colorFor() below
        // are static for that reason, so a caller can reach either
        // directly (UIColorManager::isDarkMode()) without going through
        // instance() first; instance() itself is kept only for source
        // compatibility with existing UIColorManager::instance().foo()
        // call sites.
        static UIColorManager& instance();

        UIColorManager(const UIColorManager&) = delete;
        UIColorManager& operator=(const UIColorManager&) = delete;

        // Reads HKCU's AppsUseLightTheme fresh on every call rather than
        // caching - a single RegGetValueW() is cheap enough that there's
        // no real cost to always being current, and it sidesteps needing
        // to invalidate a cache in step with Frame's own
        // WM_SETTINGCHANGE("ImmersiveColorSet")/WM_THEMECHANGED handling
        // (see RootView::refreshThemes()) rather than possibly drifting
        // out of sync with it. Undocumented value (no official API
        // reports it), but extremely widely relied upon - every major
        // browser/Electron app reads this same key. 0 = dark; missing
        // key/value, or 1, = light - matches Microsoft's own default for
        // a system that's never had the setting touched.
        static bool isDarkMode();

        // The system's own setting, whatever setDarkModeOverride() says; std::nullopt when it has none (Windows: the value
        // above is missing).
        static std::optional<bool> systemDarkMode();

        // Makes isDarkMode() answer `dark` instead of reading the Windows setting, for a host that has a theme of
        // its own (an IDE hosting this toolkit in a pane follows the IDE's theme, not the OS's). std::nullopt goes
        // back to the Windows setting. Any thread. Windows that already exist follow once the host calls
        // notifyThemeChanged() (below), which every RootView answers by recalibrating its views.
        static void setDarkModeOverride(std::optional<bool> dark);

        // Makes colorFor(role) answer `color` (opaque; its alpha is dropped) whatever the mode - the host's own palette,
        // for when inverting the light one is not what the host looks like. std::nullopt goes back to the computed
        // color. Any thread; the same timing as setDarkModeOverride().
        static void setColorOverride(UIColorRole role, std::optional<Color> color);

        // The color the host gave `role` with setColorOverride(), if it did.
        static std::optional<Color> colorOverride(UIColorRole role);

        // HighlightBackground/HighlightText follow the user's actual
        // Windows accent color (DwmGetColorizationColor(), a real,
        // documented Win32 API - no WinRT needed) rather than a fixed
        // blue, with HighlightText picked black/white by whichever gives
        // better contrast against it (see Color::luminosity()). Falls
        // back to a fixed Windows-blue accent if DWM isn't available.
        // Every other role is a fixed hand-picked light/dark pair.
        static Color colorFor(UIColorRole role);

        typedef Delegate<UIColorManager> ThemeChangedDelegate;

        // Fired when the system or the application changed the theme: Frame does it for WM_SETTINGCHANGE
        // ("ImmersiveColorSet"), WM_THEMECHANGED and WM_DWMCOLORIZATIONCOLORCHANGED, and an application that switches the
        // mode itself (setDarkModeOverride(), setColorOverride()) calls notifyThemeChanged() once it is done. Every
        // RootView subscribes and recalibrates its views (View::themeChanged()); anything else that derives something
        // from the theme can subscribe too. UI thread only.
        ThemeChangedDelegate onThemeChanged;
        void notifyThemeChanged() { onThemeChanged(*this); }

    private:
        UIColorManager() = default;
    };

    // ------------------------------------------------------------------
    // Real native Windows dark chrome opt-in - distinct from
    // UIColorManager/ThemedViewStyle's own "fake" dark mode above:
    // classic uxtheme parts (BUTTON/EDIT/TRACKBAR/...) have no real dark
    // asset at all, so ThemedViewStyle::paint() approximates one by
    // inverting pixels it already drew. A native TrackPopupMenuEx()
    // popup (ContextMenu, menus.h) isn't drawn by this toolkit at all -
    // it's the OS's own menu window - so that trick doesn't reach it;
    // Windows itself can render it with real dark chrome, but only for a
    // process that has explicitly opted in via these undocumented
    // uxtheme.dll ordinal exports (no header/import lib declares them -
    // resolved by ordinal number via GetProcAddress, the same approach
    // every other app supporting native Windows dark mode has to use -
    // Windows Terminal, Chromium, the widely-cited ysc3839/win32-darkmode
    // reference project). Ordinals are stable across Windows 10 1809+
    // builds but unsupported/unguaranteed by Microsoft; both functions
    // below degrade silently (do nothing) if resolving fails, same
    // "degrade, don't throw" convention Application::run()'s DPI-
    // awareness call already uses for a similarly OS-version-sensitive
    // feature.
    // ------------------------------------------------------------------

    // Opts this whole process into following the system Light/Dark mode
    // setting for native chrome wherever Windows itself supports it -
    // call once, early (see Application::run()). Doesn't force Dark
    // mode - a process that calls this on a system still set to Light
    // mode looks unaffected; it just stops *blocking* Windows from going
    // dark on its own native surfaces (a native TrackPopupMenuEx() popup
    // chief among them) when the system is in Dark mode.
    void enableProcessDarkModeSupport();

    // Opts a single window into real native dark chrome via
    // AllowDarkModeForWindow (ordinal). Deliberately no SetWindowTheme(hwnd,
    // L"DarkMode_Explorer") - that forces dark variants of the window's
    // themed controls even in Light mode, which a popup menu doesn't need.
    // enableProcessDarkModeSupport() must already have run once in this
    // process for this to have any visible effect. Call on a popup menu's
    // owner window before TrackPopupMenuEx() - see ContextMenu::show()
    // (menus.cpp). Idempotent and cheap to call on every show() - actual
    // work only happens the first time a given HWND is seen.
    void enableDarkModeForWindow(NativeWindowHandle hwnd);

    // Un-sticks native TrackPopupMenuEx() popups (ContextMenu, menus.h)
    // from whichever Light/Dark mode was active the first time this
    // process ever showed one. uxtheme.dll caches its own "is the system
    // in dark mode" policy flag plus a set of pre-built menu theme
    // handles internally, separate from (and not invalidated by) either
    // AllowDarkModeForWindow/SetWindowTheme above or this toolkit's own
    // RootView::refreshThemes() - so without this, every app-drawn/
    // uxtheme-part control updates live on a theme toggle but a native
    // popup menu keeps rendering stale until the process restarts.
    // RefreshImmersiveColorPolicyState (ordinal 104) refreshes that
    // cached policy flag; FlushMenuThemes (ordinal 136) forces cached
    // menu theme handles to be rebuilt from it. Call on
    // WM_SETTINGCHANGE("ImmersiveColorSet") - see Frame::handleMessage().
    // Same "degrade silently if resolving fails" convention as the two
    // functions above.
    void refreshNativeMenuDarkModePolicy();

}
