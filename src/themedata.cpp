#include "newui/themedata.h"
#include "newui/bundle.h"
#include "themedata_platform.h"

#include <json5/json5.hpp>
#include <json5/json5_input.hpp>

#include <cstdlib>
#include <optional>

namespace {

	using newui::UIColorRole;


	const std::unordered_map<std::string, UIColorRole>& roleNameTable() {
		static const std::unordered_map<std::string, UIColorRole> table = {
			{"WindowBackground", UIColorRole::WindowBackground},
			{"WindowText", UIColorRole::WindowText},
			{"ControlBackground", UIColorRole::ControlBackground},
			{"ControlText", UIColorRole::ControlText},
			{"ControlBorder", UIColorRole::ControlBorder},
			{"DisabledText", UIColorRole::DisabledText},
			{"LinkText", UIColorRole::LinkText},
			{"LinkHoverText", UIColorRole::LinkHoverText},
			// HighlightBackground/HighlightText deliberately absent - see
			// themesgen.py's own doc comment for why (a live DWM accent-
			// color setting, not a static per-visual-style value).
		};
		return table;
	}

	// name is first looked up in table (the normal, symbolic-name path);
	// falling back to parsing name itself as a plain integer covers both
	// the handful of parts with no real state enum at all (state "0" -
	// STATUS/REBAR's RP_BAND/PP_BAR/etc., see themesgen.py's own
	// per-part notes) and gives anyone hand-editing a .theme file a raw-
	// number escape hatch if a symbol table entry is ever missing.
	std::optional<int> resolveSymbol(const std::unordered_map<std::string, int>& table, const std::string& name) {
		auto it = table.find(name);
		if (it != table.end()) {
			return it->second;
		}

		char* end = nullptr;
		long value = std::strtol(name.c_str(), &end, 10);
		if (end != name.c_str() && *end == '\0') {
			return static_cast<int>(value);
		}
		return std::nullopt;
	}

	std::string buildPartKey(const std::string& themeClassName, int partId, int stateId) {
		return themeClassName + ":" + std::to_string(partId) + ":" + std::to_string(stateId);
	}

	// Reads a "#RRGGBBAA" string value at key from obj into outColor if
	// present and valid - leaves outColor untouched otherwise, same
	// "unpopulated field just doesn't override anything" contract every
	// ThemePartData field has.
	void readOptionalColor(const json5::value& obj, const char* key, std::optional<newui::Color>& outColor) {
		newui::Color parsed;
		if (newui::Color::fromString(obj[key].get_c_str(""), parsed)) {
			outColor = parsed;
		}
	}

}

namespace newui {

	ThemeData& ThemeData::instance() {
		static ThemeData instance;
		return instance;
	}

	bool ThemeData::load(const std::string& relativePath) {
		std::string text = Bundle::instance().loadTextFile(relativePath);
		if (text.empty()) {
			return false;
		}

		json5::document doc;
		if (json5::from_string(text, doc)) {
			return false;
		}

		std::unordered_map<UIColorRole, Color> newRoles;
		for (auto [roleName, roleValue] : json5::object_view(doc["roles"])) {
			auto roleIt = roleNameTable().find(roleName);
			if (roleIt == roleNameTable().end()) {
				continue;
			}
			Color color;
			if (Color::fromString(roleValue.get_c_str(""), color)) {
				newRoles[roleIt->second] = color;
			}
		}

		std::unordered_map<std::string, ThemePartData> newParts;
		for (auto [className, classValue] : json5::object_view(doc["parts"])) {
			for (auto [partName, partValue] : json5::object_view(classValue)) {
				std::optional<int> partId = resolveSymbol(newui::detail::themePartNames(), partName);
				if (!partId) {
					continue;
				}

				for (auto [stateName, stateValue] : json5::object_view(partValue)) {
					std::optional<int> stateId = resolveSymbol(newui::detail::themeStateNames(), stateName);
					if (!stateId) {
						continue;
					}

					ThemePartData data;

					json5::value sizeVal = stateValue["size"];
					if (sizeVal.is_object()) {
						data.size = Size(sizeVal["width"].get<float>(0.0f), sizeVal["height"].get<float>(0.0f));
					}

					json5::value rectVal = stateValue["contentRect"];
					if (rectVal.is_object()) {
						data.contentLeft = rectVal["left"].get<float>(0.0f);
						data.contentTop = rectVal["top"].get<float>(0.0f);
						data.contentRight = rectVal["right"].get<float>(0.0f);
						data.contentBottom = rectVal["bottom"].get<float>(0.0f);
					}

					json5::value colorsVal = stateValue["colors"];
					if (colorsVal.is_object()) {
						readOptionalColor(colorsVal, "fillColor", data.fillColor);
						readOptionalColor(colorsVal, "edgeFillColor", data.edgeFillColor);
						readOptionalColor(colorsVal, "borderColor", data.borderColor);
						readOptionalColor(colorsVal, "textColor", data.textColor);
					}

					newParts[buildPartKey(className, *partId, *stateId)] = data;
				}
			}
		}

		roles_ = std::move(newRoles);
		parts_ = std::move(newParts);
		loaded_ = true;
		lastLoadedPath_ = relativePath;
		return true;
	}

	bool ThemeData::reload() {
		if (lastLoadedPath_.empty()) {
			return false;
		}
		// Deliberately doesn't clear lastLoadedPath_/loaded_ on failure -
		// see load()'s own "leave existing data untouched" contract.
		return load(lastLoadedPath_);
	}

	bool ThemeData::reloadForCurrentMode() {
		return load(UIColorManager::isDarkMode() ? "Themes/dark.theme" : "Themes/light.theme");
	}

	void ThemeData::unload() {
		loaded_ = false;
		lastLoadedPath_.clear();
		roles_.clear();
		parts_.clear();
	}

	bool ThemeData::tryColorFor(UIColorRole role, Color& outColor) const {
		if (!loaded_) {
			return false;
		}
		auto it = roles_.find(role);
		if (it == roles_.end()) {
			return false;
		}
		outColor = it->second;
		return true;
	}

	const ThemePartData* ThemeData::tryPartData(const std::string& themeClassName, int partId, int stateId) const {
		if (!loaded_) {
			return nullptr;
		}
		auto it = parts_.find(buildPartKey(themeClassName, partId, stateId));
		return it != parts_.end() ? &it->second : nullptr;
	}

}
