// UIColorManager's platform-neutral part: the host's overrides. Where the colors come from is per platform
// (src/win32/uicolormanager_win32.cpp, src/apple/uicolormanager_apple.cpp).
#include "newui/uicolormanager.h"
#include "uicolormanager_platform.h"

#include <algorithm>
#include <atomic>
#include <cmath>

namespace newui {

	UIColorManager& UIColorManager::instance() {
		static UIColorManager instance;
		return instance;
	}

	namespace {
		// -1: follow the system; 0 light; 1 dark.
		std::atomic<int> g_darkModeOverride{ -1 };
	}

	namespace {
		// Per role: 0 = none, else (1 << 32) | 0xRRGGBB.
		constexpr std::size_t kRoleCount = static_cast<std::size_t>(UIColorRole::SeriesColor8) + 1;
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
		detail::darkModeChanged();
	}

	bool UIColorManager::isDarkMode() {
		const int forced = g_darkModeOverride.load();
		if (forced >= 0) {
			return forced == 1;
		}
		return systemDarkMode().value_or(false);
	}

	std::optional<bool> UIColorManager::systemDarkMode() {
		return detail::systemDarkMode();
	}

	Color UIColorManager::colorFor(UIColorRole role) {
		if (const std::optional<Color> forced = colorOverride(role)) {
			return *forced;
		}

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
			case UIColorRole::DiffAddedWordBackground:
				return Color(isDarkMode() ? 0x35704Au : 0x9FE0B0u, false);
			case UIColorRole::DiffRemovedWordBackground:
				return Color(isDarkMode() ? 0x8B3A40u : 0xF4B0B0u, false);
			case UIColorRole::DiffReindentedBackground:
				return Color(isDarkMode() ? 0x262B45u : 0xE9ECFFu, false);
			case UIColorRole::DiffReindentedText:
				return Color(isDarkMode() ? 0xC5CCFFu : 0x38449Cu, false);
			case UIColorRole::DiffAddedMark:
				return Color(isDarkMode() ? 0x58B877u : 0x2C8A48u, false);
			case UIColorRole::DiffRemovedMark:
				return Color(isDarkMode() ? 0xE36A6Au : 0xC43C3Cu, false);
			case UIColorRole::DiffReindentedMark:
				return Color(isDarkMode() ? 0x8C98F5u : 0x6673D9u, false);
			case UIColorRole::DiffFillerHatch:
				return Color(isDarkMode() ? 0x3C3C3Cu : 0xDADADAu, false);
			case UIColorRole::MergeMineBackground:
				return Color(isDarkMode() ? 0x24364Bu : 0xE2EEFCu, false);
			case UIColorRole::MergeMineHeadBackground:
				return Color(isDarkMode() ? 0x2C4A6Cu : 0xC4DCF8u, false);
			case UIColorRole::MergeMineWordBackground:
				return Color(isDarkMode() ? 0x3F6D9Fu : 0x9CC5F3u, false);
			case UIColorRole::MergeMineText:
				return Color(isDarkMode() ? 0x9CCAFFu : 0x0A56ADu, false);
			case UIColorRole::MergeTheirsBackground:
				return Color(isDarkMode() ? 0x3C2F47u : 0xF3E8FAu, false);
			case UIColorRole::MergeTheirsHeadBackground:
				return Color(isDarkMode() ? 0x543C66u : 0xE3CDF1u, false);
			case UIColorRole::MergeTheirsWordBackground:
				return Color(isDarkMode() ? 0x7A5495u : 0xD3AEEAu, false);
			case UIColorRole::MergeTheirsText:
				return Color(isDarkMode() ? 0xDCB5F7u : 0x7A2EA3u, false);
			case UIColorRole::MergeSeparatorBackground:
				return Color(isDarkMode() ? 0x383838u : 0xECECECu, false);
			case UIColorRole::SeriesColor1:
				return Color(isDarkMode() ? 0x4CA0FFu : 0x0A64C8u, false);
			case UIColorRole::SeriesColor2:
				return Color(isDarkMode() ? 0xFF7B72u : 0xB3261Eu, false);
			case UIColorRole::SeriesColor3:
				return Color(isDarkMode() ? 0x6CC47Fu : 0x1E7B34u, false);
			case UIColorRole::SeriesColor4:
				return Color(isDarkMode() ? 0xD2A0F5u : 0x8E3BB8u, false);
			case UIColorRole::SeriesColor5:
				return Color(isDarkMode() ? 0xFFAB5Cu : 0xB35C00u, false);
			case UIColorRole::SeriesColor6:
				return Color(isDarkMode() ? 0x4FD0E0u : 0x00798Cu, false);
			case UIColorRole::SeriesColor7:
				return Color(isDarkMode() ? 0xFF8AC0u : 0xC2246Fu, false);
			case UIColorRole::SeriesColor8:
				return Color(isDarkMode() ? 0xC8D64Fu : 0x5B6B00u, false);

			default:
				break;
		}

		return detail::platformColorFor(role);
	}

}
