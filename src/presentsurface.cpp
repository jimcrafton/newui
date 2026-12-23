#include "newui/presentsurface.h"

#include <atomic>
#include <cctype>

#include "newui/utils.h"

namespace {

	// -1 = never set; otherwise a PresentBackend value.
	std::atomic<int> g_defaultOverride{ -1 };

	newui::PresentBackend readEnvironmentBackend() {
		const std::string value = newui::environmentVariable("NEWUI_PRESENT");
		newui::PresentBackend backend = newui::PresentBackend::Gdi;
		if (!value.empty() && value.size() < 32) {
			newui::parsePresentBackend(value, backend);
		}
		return backend;
	}

}

namespace newui {

	bool parsePresentBackend(const std::string& text, PresentBackend& out) {
		std::string lower;
		for (char c : text) {
			lower += char(std::tolower(static_cast<unsigned char>(c)));
		}
		if (lower == "gdi") {
			out = PresentBackend::Gdi;
			return true;
		}
		if (lower == "dxgi") {
			out = PresentBackend::Dxgi;
			return true;
		}
		if (lower == "metal") {
			out = PresentBackend::Metal;
			return true;
		}
		if (lower == "memory") {
			out = PresentBackend::Memory;
			return true;
		}
		return false;
	}

	PresentBackend defaultPresentBackend() {
		const int override = g_defaultOverride.load();
		if (override >= 0) {
			return static_cast<PresentBackend>(override);
		}
		static const PresentBackend fromEnvironment = readEnvironmentBackend();
		return fromEnvironment;
	}

	void setDefaultPresentBackend(PresentBackend backend) {
		g_defaultOverride.store(static_cast<int>(backend));
	}

}
