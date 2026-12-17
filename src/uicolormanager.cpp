#include "newui/uicolormanager.h"
#include "newui/themedata.h"

#include <algorithm>
#include <atomic>
#include <cmath>

#include <dwmapi.h>
#include <uxtheme.h>
#include <vssym32.h>

namespace {

	// Undocumented uxtheme.dll ordinal exports - see enableProcessDarkModeSupport()/
	// enableDarkModeForWindow()'s own doc comments in uicolormanager.h for why
	// these can't just be declared normally and #included.
	enum class PreferredAppMode { Default, AllowDark, ForceDark, ForceLight, Max };
	using SetPreferredAppModeFn = PreferredAppMode(WINAPI*)(PreferredAppMode);
	using AllowDarkModeForWindowFn = BOOL(WINAPI*)(HWND, BOOL);
	using RefreshImmersiveColorPolicyStateFn = void(WINAPI*)();
	using FlushMenuThemesFn = void(WINAPI*)();

	// Resolved once, lazily - loaded (never freed; this DLL is already
	// permanently mapped into every themed process via comctl32/uxtheme's
	// own normal use elsewhere in this codebase, e.g. OpenThemeData()) on
	// first use rather than at static-init time, so a build/run on a
	// Windows version old enough to be missing uxtheme.dll entirely
	// still starts up fine - callers only find out (and degrade
	// silently) the first time they actually try to use it.
	HMODULE uxthemeModule() {
		static HMODULE mod = ::LoadLibraryW(L"uxtheme.dll");
		return mod;
	}

	// One GetProcAddress() per ordinal for the whole process, not one per
	// call - each of these four functions used to re-resolve its own
	// ordinal from scratch on every single call (GetProcAddress() against
	// an already-loaded module is cheap, but still real work: a name/
	// ordinal table walk inside uxtheme.dll every time). Worst offender
	// was AllowDarkModeForWindowFn, previously re-resolved on every
	// single ContextMenu::show() - i.e. every top-level menu-bar click.
	// Same "resolve lazily, once, via a function-local static" idiom
	// uxthemeModule() itself already uses just above - each of these
	// piggybacks on it rather than loading the module a second time.
	SetPreferredAppModeFn setPreferredAppModeFn() {
		static SetPreferredAppModeFn fn = (uxthemeModule() != nullptr)
			? reinterpret_cast<SetPreferredAppModeFn>(::GetProcAddress(uxthemeModule(), MAKEINTRESOURCEA(135)))
			: nullptr;
		return fn;
	}

	AllowDarkModeForWindowFn allowDarkModeForWindowFn() {
		static AllowDarkModeForWindowFn fn = (uxthemeModule() != nullptr)
			? reinterpret_cast<AllowDarkModeForWindowFn>(::GetProcAddress(uxthemeModule(), MAKEINTRESOURCEA(133)))
			: nullptr;
		return fn;
	}

	RefreshImmersiveColorPolicyStateFn refreshImmersiveColorPolicyStateFn() {
		static RefreshImmersiveColorPolicyStateFn fn = (uxthemeModule() != nullptr)
			? reinterpret_cast<RefreshImmersiveColorPolicyStateFn>(::GetProcAddress(uxthemeModule(), MAKEINTRESOURCEA(104)))
			: nullptr;
		return fn;
	}

	FlushMenuThemesFn flushMenuThemesFn() {
		static FlushMenuThemesFn fn = (uxthemeModule() != nullptr)
			? reinterpret_cast<FlushMenuThemesFn>(::GetProcAddress(uxthemeModule(), MAKEINTRESOURCEA(136)))
			: nullptr;
		return fn;
	}

	// Marks an HWND as already opted into dark chrome - see
	// enableDarkModeForWindow()'s own comment for why this needs to
	// happen at most once per real window rather than on every call. A
	// window property rather than e.g. a static std::unordered_set<HWND>:
	// Windows discards a window's whole property list for free when it's
	// destroyed, so the marker's lifetime is automatically tied to the
	// real HWND's own - a std::unordered_set would instead need its own
	// explicit cleanup on WM_DESTROY (nothing currently hooks that here)
	// to avoid stale entries wrongly "skipping" a later, genuinely
	// different window that happens to reuse the same HWND value.
	constexpr wchar_t kDarkModeEnabledPropName[] = L"newui.DarkModeEnabledForWindow";

	// Queries propId from themeClassName's partId/stateId via a
	// throwaway HTHEME (OpenThemeData(NULL, ...) works fine without a
	// live HWND - it just can't be per-monitor-DPI-aware, which this
	// doesn't need). Returns false (outColor untouched) if theming is
	// unavailable, or the current visual style simply doesn't define
	// that property for that part/state - not every combination is
	// populated by every style, so this is a "try it, fall back if not"
	// helper, not a guarantee.
	bool queryThemeColor(const wchar_t* themeClassName, int partId, int stateId, int propId, newui::Color& outColor) {
		HTHEME theme = ::OpenThemeData(nullptr, themeClassName);
		if (theme == nullptr) {
			return false;
		}

		COLORREF ref = 0;
		bool ok = SUCCEEDED(::GetThemeColor(theme, partId, stateId, propId, &ref));
		if (ok) {
			outColor = newui::Color(
				float(GetRValue(ref)) / 255.0f,
				float(GetGValue(ref)) / 255.0f,
				float(GetBValue(ref)) / 255.0f,
				1.0f);
		}

		::CloseThemeData(theme);
		return ok;
	}

	// Distinct from queryThemeColor() above: GetThemeSysColor() reads a
	// theme's own [SysMetrics]-section rendition of a classic winuser.h
	// COLOR_* system color slot (falling back to the plain global system
	// color if hTheme is null) rather than one specific part/state's own
	// fill/text/edge property. Used for WindowBackground/ControlBackground
	// below after TAB/TABP_PANE's own TMT_FILLCOLOR turned out unreliable
	// in practice - verified live (color picker against a running
	// instance) to come back a plain medium blue (#4c85c7) rather than a
	// neutral panel gray on at least one real Windows 11 install/visual
	// style, i.e. TABP_PANE's fill apparently isn't the plain neutral
	// background this role is meant to represent everywhere - some tab
	// control skins tint it toward the accent color instead.
	// GetThemeSysColor() always succeeds (COLORREF, not a BOOL/HRESULT) -
	// no "unpopulated property" failure mode to report the way
	// queryThemeColor() has, so no bool return here.
	newui::Color queryThemeSysColor(const wchar_t* themeClassName, int sysColorId) {
		HTHEME theme = ::OpenThemeData(nullptr, themeClassName);
		COLORREF ref = ::GetThemeSysColor(theme, sysColorId);
		if (theme != nullptr) {
			::CloseThemeData(theme);
		}

		return newui::Color(
			float(GetRValue(ref)) / 255.0f,
			float(GetGValue(ref)) / 255.0f,
			float(GetBValue(ref)) / 255.0f,
			1.0f);
	}

	// Inverts HSL lightness, hue/alpha untouched - the same "smart
	// invert" heuristic ThemedViewStyle::paint() applies to a whole
	// native-control pixel buffer (see its own doc comment in
	// viewstyle.cpp), applied here to a single semantic color instead.
	// Used to turn whatever queryThemeColor()/a fixed fallback returns
	// (always the current, non-dark-aware visual style's actual color -
	// see UIColorManager::colorFor()'s own doc comment) into an
	// approximate dark equivalent.
	newui::Color invertLightness(const newui::Color& color) {
		newui::HSLColor hsl = color.toHSL();
		hsl.l = 1.0f - hsl.l;
		return newui::Color::fromHSL(hsl);
	}

}

namespace newui {

	UIColorManager& UIColorManager::instance() {
		static UIColorManager instance;
		return instance;
	}

	namespace {
		// -1: follow Windows; 0 light; 1 dark.
		std::atomic<int> g_darkModeOverride{ -1 };
	}

	namespace {
		// Per role: 0 = none, else (1 << 32) | 0xRRGGBB.
		constexpr std::size_t kRoleCount = static_cast<std::size_t>(UIColorRole::DiffRemovedBackground) + 1;
		std::atomic<std::uint64_t> g_colorOverride[kRoleCount];

		std::uint32_t channel(float v) {
			return static_cast<std::uint32_t>(std::lround(std::clamp(v, 0.0f, 1.0f) * 255.0f));
		}
	}

	void UIColorManager::setColorOverride(UIColorRole role, std::optional<Color> color) {
		const std::size_t index = static_cast<std::size_t>(role);
		if (index >= kRoleCount) {
			return;
		}
		g_colorOverride[index].store(color.has_value()
			? (1ull << 32) | (channel(color->r) << 16) | (channel(color->g) << 8) | channel(color->b)
			: 0ull);
	}

	std::optional<Color> UIColorManager::colorOverride(UIColorRole role) {
		const std::size_t index = static_cast<std::size_t>(role);
		const std::uint64_t forced = index < kRoleCount ? g_colorOverride[index].load() : 0;
		if (forced == 0) {
			return std::nullopt;
		}
		return Color(static_cast<std::uint32_t>(forced & 0xFFFFFFu), false);
	}

	void UIColorManager::setDarkModeOverride(std::optional<bool> dark) {
		g_darkModeOverride.store(dark.has_value() ? (*dark ? 1 : 0) : -1);
		// What loads its palette from the mode (Themes/dark.theme or light.theme) follows at once.
		ThemeData::instance().reloadForCurrentMode();
	}

	bool UIColorManager::isDarkMode() {
		const int forced = g_darkModeOverride.load();
		if (forced >= 0) {
			return forced == 1;
		}
		DWORD value = 1;
		DWORD size = sizeof(value);
		LONG status = ::RegGetValueW(
			HKEY_CURRENT_USER,
			L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
			L"AppsUseLightTheme",
			RRF_RT_REG_DWORD,
			nullptr,
			&value,
			&size);
		return status == ERROR_SUCCESS && value == 0;
	}

	Color UIColorManager::colorFor(UIColorRole role) {
		const std::uint64_t forced = g_colorOverride[static_cast<std::size_t>(role)].load();
		if (forced != 0) {
			return Color(static_cast<std::uint32_t>(forced & 0xFFFFFFu), false);
		}

		// ThemeData (themedata.h) is a pre-generated snapshot of a real
		// Windows install's actual theme (tools/themesgen/themesgen.py) -
		// consulted first, ahead of every live query below, whenever
		// something has actually been loaded. HighlightBackground/
		// HighlightText are deliberately excluded from that snapshot (see
		// themesgen.py's own doc comment - DwmGetColorizationColor is a
		// live, dynamic accent-color setting, not a static per-visual-
		// style value), so this check has to come after that pair's own
		// early-return below, not before it - a themed file, unlike the
		// switch further down, is already light-*or*-dark-correct on its
		// own (see reloadForCurrentMode()), no separate invert step here.
		if (role != UIColorRole::HighlightBackground && role != UIColorRole::HighlightText) {
			Color themed;
			if (ThemeData::instance().tryColorFor(role, themed)) {
				return themed;
			}
		}

		if (role == UIColorRole::HighlightBackground || role == UIColorRole::HighlightText) {
			DWORD colorizationColor = 0;
			BOOL opaqueBlend = FALSE;
			Color accent(0x0067C0u, false);  // fixed Windows-blue fallback if DWM isn't available
			if (SUCCEEDED(::DwmGetColorizationColor(&colorizationColor, &opaqueBlend))) {
				accent = Color(static_cast<std::uint32_t>(colorizationColor), true);
			}
			if (role == UIColorRole::HighlightBackground) {
				return accent;
			}
			// Light text on the accent color if it's dark enough to need
			// it, dark text otherwise.
			return accent.luminosity() < 0.5f ? Color(0xFFFFFFu, false) : Color(0x000000u, false);
		}

		// Every other role: query the current (non-dark-aware) visual
		// style's real color via GetThemeColor where there's a reliably
		// populated property to ask for, falling back to a fixed light
		// value otherwise - then invert lightness if the system is in
		// Dark mode. GetThemeColor alone can't distinguish light/dark
		// (the classic theme classes below don't carry separate dark
		// variants - confirmed live: toggling the system setting doesn't
		// change what they return), so the invert step is what actually
		// makes this respond to it; querying still means the light-mode
		// starting point (and therefore the derived dark one) reflects
		// the real current visual style instead of a hand-guessed value.
		// The application roles have no system counterpart: each is derived from one that has, in the current mode.
		switch (role) {
			case UIColorRole::TitleBackground:
			case UIColorRole::ContentBackground: {
				HSLColor hsl = colorFor(UIColorRole::ControlBackground).toHSL();
				const float step = role == UIColorRole::TitleBackground ? 0.04f : 0.08f;
				const float lightness = isDarkMode() ? hsl.l + step : hsl.l - step;
				hsl.l = lightness < 0.0f ? 0.0f : (lightness > 1.0f ? 1.0f : lightness);
				return Color::fromHSL(hsl);
			}

			case UIColorRole::MutedText: {
				const Color text = colorFor(UIColorRole::ControlText);
				const Color background = colorFor(UIColorRole::ControlBackground);
				return Color(text.r * 0.6f + background.r * 0.4f, text.g * 0.6f + background.g * 0.4f, text.b * 0.6f + background.b * 0.4f);
			}

			case UIColorRole::IconColor:
				return colorFor(UIColorRole::ControlText);

			case UIColorRole::DimensionColor:
				return colorFor(UIColorRole::LinkText);

			// Fluent's status colours (light / dark).
			case UIColorRole::ErrorBackground:
				return Color(isDarkMode() ? 0x5C1E22u : 0xFDE7E9u, false);
			case UIColorRole::ErrorText:
				return Color(isDarkMode() ? 0xFF99A4u : 0xA4262Cu, false);
			case UIColorRole::WarningBackground:
				return Color(isDarkMode() ? 0x4A3B12u : 0xFFF4CEu, false);
			case UIColorRole::WarningText:
				return Color(isDarkMode() ? 0xFCE100u : 0x7A4C00u, false);
			// As VS Code's default diff editor (light / dark).
			case UIColorRole::DiffAddedBackground:
				return Color(isDarkMode() ? 0x23382Au : 0xDDF5E3u, false);
			case UIColorRole::DiffRemovedBackground:
				return Color(isDarkMode() ? 0x4B2628u : 0xFBE2E2u, false);

			default:
				break;
		}

		Color base;
		switch (role) {
			case UIColorRole::WindowBackground:
			case UIColorRole::ControlBackground:
				// COLOR_WINDOW via the current theme's own [SysMetrics]
				// rendition (queryThemeSysColor()) - see its own doc
				// comment for why this replaced an earlier TAB/TABP_PANE/
				// TMT_FILLCOLOR query that turned out to return an
				// accent-tinted blue instead of a neutral panel color.
				base = queryThemeSysColor(L"WINDOW", COLOR_WINDOW);
				break;

			case UIColorRole::WindowText:
			case UIColorRole::ControlText:
				// BUTTON/BP_PUSHBUTTON's label text color - needed to
				// render a button's own caption, so reliably populated.
				if (!queryThemeColor(L"BUTTON", BP_PUSHBUTTON, PBS_NORMAL, TMT_TEXTCOLOR, base)) {
					base = Color(0x1B1B1Bu, false);
				}
				break;

			case UIColorRole::ControlBorder:
				if (!queryThemeColor(L"BUTTON", BP_PUSHBUTTON, PBS_NORMAL, TMT_EDGEFILLCOLOR, base)) {
					base = Color(0xC6C6C6u, false);
				}
				break;

			case UIColorRole::DisabledText:
				if (!queryThemeColor(L"BUTTON", BP_PUSHBUTTON, PBS_DISABLED, TMT_TEXTCOLOR, base)) {
					base = Color(0x8C8C8Cu, false);
				}
				break;

			// COLOR_HOTLIGHT via queryThemeSysColor() - the real system
			// hyperlink color (what Explorer/native dialogs use for a
			// link), same "ask the current theme's own [SysMetrics], not
			// a hand-picked guess" approach WindowBackground/
			// ControlBackground above already use, and the documented-
			// preferred way to source colors from uxtheme generally.
			case UIColorRole::LinkText:
				base = queryThemeSysColor(L"WINDOW", COLOR_HOTLIGHT);
				break;

			case UIColorRole::LinkHoverText: {
				// COLOR_HOTLIGHT itself, lightened - there's no separate
				// system "hyperlink hover" slot to query (the classic
				// system color table only has the one COLOR_HOTLIGHT),
				// so this derives a hover-distinguishable variant from
				// the same real value instead of an unrelated color.
				HSLColor hsl = queryThemeSysColor(L"WINDOW", COLOR_HOTLIGHT).toHSL();
				hsl.l = hsl.l + 0.15f > 1.0f ? 1.0f : hsl.l + 0.15f;
				base = Color::fromHSL(hsl);
				break;
			}

			default:
				base = Color(0x1B1B1Bu, false);
				break;
		}

		return isDarkMode() ? invertLightness(base) : base;
	}

	void enableProcessDarkModeSupport() {
		if (setPreferredAppModeFn() != nullptr) {
			setPreferredAppModeFn()(PreferredAppMode::AllowDark);
		}
	}

	void enableDarkModeForWindow(HWND hwnd) {
		if (hwnd == nullptr) {
			return;
		}

		// Idempotent per HWND, not per call - see kDarkModeEnabledPropName's
		// own comment for why a window property. Once opted in, Windows keeps a
		// window following the live system Light/Dark setting on its own from
		// then on (see refreshNativeMenuDarkModePolicy() for the process-wide
		// half of that) - a second AllowDarkModeForWindow call against the
		// same HWND has nothing further to change.
		//
		// Deliberately does NOT SetWindowTheme(hwnd, L"DarkMode_Explorer", ...): that
		// forces dark variants of every uxtheme part opened against this window
		// (a Button's face becomes #333333) even while the system is in Light mode
		// (confirmed with a standalone probe), and only styles that re-open their
		// theme afterwards pick it up - so it left a window's controls
		// inconsistently light and dark. A native popup menu doesn't need it: on a
		// Light system the popup was identical with and without it.
		if (::GetPropW(hwnd, kDarkModeEnabledPropName) != nullptr) {
			return;
		}

		if (allowDarkModeForWindowFn() != nullptr) {
			allowDarkModeForWindowFn()(hwnd, TRUE);
		}

		::SetPropW(hwnd, kDarkModeEnabledPropName, reinterpret_cast<HANDLE>(1));
	}

	void refreshNativeMenuDarkModePolicy() {
		if (refreshImmersiveColorPolicyStateFn() != nullptr) {
			refreshImmersiveColorPolicyStateFn()();
		}

		if (flushMenuThemesFn() != nullptr) {
			flushMenuThemesFn()();
		}
	}

}
